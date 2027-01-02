#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "automation_bridge.hpp"
#include "menu_ui.hpp"
#include "input_wndproc.hpp"
#include "game_tick.hpp"
#include "world_render.hpp"
#include "hud_and_inventory.hpp"

int find_best_tool_slot(const std::string& bn) {
    int cur_slot = g_selected_slot_atomic.load();
    if (g_client.gameMode == 1) return cur_slot;
    int best_slot = cur_slot;
    float best_inc = -1.0f;
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    for (int s = 0; s < 9; s++) {
        const SlotItem& it = g_client.player_slots[36 + s];
        std::string iname;
        if (it.id > 0 && it.count > 0 && it.id < (int)g_item_names.size()) {
            iname = g_item_names[it.id];
        }
        float inc = calc_break_progress_per_tick(bn, iname, true, false);
        if (inc > best_inc) {
            best_inc = inc;
            best_slot = s;
        }
    }
    return best_slot;
}
float estimate_break_ticks_for_block(const std::string& bn) {
    if (g_client.gameMode == 1) return 1.0f;
    if (bn.empty()) return 0.0f;
    int slot = find_best_tool_slot(bn);
    std::string iname;
    {
        std::lock_guard<std::mutex> l(g_client.slotsMtx);
        const SlotItem& it = g_client.player_slots[36 + slot];
        if (it.id > 0 && it.count > 0 && it.id < (int)g_item_names.size()) iname = g_item_names[it.id];
    }
    float inc = calc_break_progress_per_tick(bn, iname, true, false);
    if (inc <= 0.0001f) return 9999.0f;
    return 1.0f / inc;
}
int find_placeable_hotbar_slot(uint16_t& out_state) {
    out_state = 0;
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    auto slot_tier = [&](int s, uint16_t& st_out) -> int {
        const SlotItem& it = g_client.player_slots[36 + s];
        if (it.id <= 0 || it.count <= 0 || it.id >= (int)g_item_to_state.size()) return 0;
        uint16_t st = g_item_to_state[it.id];
        const Model* m = (st > 0) ? g_blockdata.model_of(st) : nullptr;
        if (!(m && !(m->flags & 1) && st < g_blockdata.nStates && g_blockdata.states[st].fluid == 0)) return 0;
        if (!g_altoclef.active) { st_out = st; return 1; }
        std::string n = (it.id < (int)g_item_names.size()) ? g_item_names[it.id] : "";
        auto ew = [&](const char* suf) {
            size_t sl = strlen(suf);
            return n.size() >= sl && n.compare(n.size() - sl, sl, suf) == 0;
        };
        if (n == "crafting_table" || n == "furnace" || n == "blast_furnace" || n == "smoker" ||
            n == "chest" || n == "barrel" || n == "anvil" || n == "enchanting_table" ||
            n == "shulker_box" || ew("_shulker_box") || ew("_bed") || ew("_ore") ||
            ew("_log") || ew("_planks") || ew("_stem") || ew("_wood") ||
            (n == "cobblestone" && it.count <= 8)) {
            return 0;
        }
        st_out = st;
        if (n == "dirt" || n == "coarse_dirt" || n == "netherrack" || n == "deepslate" ||
            n == "cobbled_deepslate" || n == "andesite" || n == "granite" || n == "diorite" ||
            n == "tuff" || n == "stone" || n == "sandstone") {
            return 3;
        }
        if (n == "cobblestone") return 2;
        return 1;
    };
    int best_s = -1, best_t = 0;
    uint16_t best_st = 0;
    auto consider = [&](int s) {
        uint16_t st = 0;
        int t = slot_tier(s, st);
        if (t > best_t) { best_t = t; best_s = s; best_st = st; }
    };
    consider(g_player.selected_slot);
    for (int s = 0; s < 9; s++) consider(s);
    out_state = best_st;
    return best_s;
}
bool try_place_block_at(int px, int py, int pz) {
    uint16_t place_st = 0;
    int pslot = find_placeable_hotbar_slot(place_st);
    if (pslot < 0 || place_st == 0) return false;
    if (pslot != g_player.selected_slot) {
        g_player.selected_slot = pslot;
        g_client.send_held_slot(pslot);
    }

    int min_bx = (int)std::floor(g_player.x - g_player.width * 0.5);
    int max_bx = (int)std::floor(g_player.x + g_player.width * 0.5);
    int min_by = (int)std::floor(g_player.y);
    int max_by = (int)std::floor(g_player.y + g_player.height);
    int min_bz = (int)std::floor(g_player.z - g_player.width * 0.5);
    int max_bz = (int)std::floor(g_player.z + g_player.width * 0.5);
    if (px >= min_bx && px <= max_bx && py >= min_by && py <= max_by && pz >= min_bz && pz <= max_bz) {
        return false;
    }

    // Prefer top face of block below (1), then cardinal side faces (2..5), then bottom (0)
    const int face_order[6] = { 1, 2, 3, 4, 5, 0 };
    for (int fi = 0; fi < 6; fi++) {
        int face = face_order[fi];
        int dx = 0, dy = 0, dz = 0;
        ChunkMesher::get_dir_delta(face, dx, dy, dz);
        int nx = px - dx, ny = py - dy, nz = pz - dz;
        uint16_t nst = g_world.get(nx, ny, nz);
        if (nst == 0 || g_blockdata.is_air(nst)) continue;
        if (nst < g_blockdata.nStates && g_blockdata.states[nst].fluid != 0) continue;
        const Model* m = g_blockdata.model_of(nst);
        if (!m || (m->flags & 1)) continue;

        float cx = 0.5f + 0.5f * (float)dx;
        float cy = 0.5f + 0.5f * (float)dy;
        float cz = 0.5f + 0.5f * (float)dz;
        g_client.send_place(nx, ny, nz, face, cx, cy, cz);
        g_client.send_swing();
        g_hand_swing = 0.001f;
        g_world.set(px, py, pz, place_st);
        return true;
    }
    return false;
}
std::vector<PathThreat> collect_baritone_threats() {
    std::vector<PathThreat> threats;
    if (!g_settings.baritone_avoid_mobs) return threats;
    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
    int self_id = g_client.entityId.load();
    for (const auto& kv : g_client.entities) {
        const Entity& e = kv.second;
        if (e.id == self_id) continue;
        if (classify_entity(e) != EntKind::HOSTILE) continue;
        std::string en;
        if (e.type >= 0 && e.type < (int)g_entity_renderer.entity_type_names.size()) {
            en = g_entity_renderer.entity_type_names[e.type];
        }
        bool is_cr = (en == "creeper");
        threats.push_back({e.x, e.y, e.z, is_cr ? 7.0 : 5.5, is_cr ? 95.0 : 45.0});
    }
    const auto* mpm = g_meteor.find("mobpredict");
    if (!mpm || mpm->get_bool("path_avoid", true)) {
        std::vector<MobDangerPoint> dps;
        g_mob_predictor.copy_danger_points(dps);
        for (const auto& dp : dps) {
            threats.push_back({(double)dp.x, (double)dp.y, (double)dp.z, (double)dp.radius, (double)dp.penalty});
        }
    }
    return threats;
}
void baritone_log_line(const std::string& s) {
    FILE* f = fopen("baritone.log", "a");
    if (!f) return;
    std::time_t now = std::time(nullptr);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &now);
#else
    localtime_r(&now, &tm_buf);
#endif
    fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d] %s\n",
            tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
            tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec, s.c_str());
    fclose(f);
}
std::string baritone_block_name(int x, int y, int z) {
    bool loaded = false;
    uint16_t st = g_world.get(x, y, z, &loaded);
    if (!loaded) return "chunk_unloaded";
    if (st == 0 || g_blockdata.is_air(st)) return "air";
    if (const std::string* n = g_blockdata.name_of(st)) return *n + "#" + std::to_string(st);
    return "state_" + std::to_string(st);
}
void dump_baritone_area(int sx, int sy, int sz, int gx, int gy, int gz) {
    FILE* f = fopen("baritone_area.txt", "w");
    if (!f) return;
    fprintf(f, "# player=(%.2f,%.2f,%.2f) start=(%d,%d,%d) goal=(%d,%d,%d)\n",
            g_player.x, g_player.y, g_player.z, sx, sy, sz, gx, gy, gz);
    fprintf(f, "# x,z,top_y,block\n");
    bool done[2] = {false, false};
    const int ax[2] = {sx, gx};
    const int ay[2] = {sy, gy};
    const int az[2] = {sz, gz};
    for (int a = 0; a < 2; a++) {
        if (done[a]) continue;
        done[a] = true;
        fprintf(f, "# --- area around (%d,%d,%d) ---\n", ax[a], ay[a], az[a]);
        for (int x = ax[a] - 8; x <= ax[a] + 8; x++) {
            for (int z = az[a] - 8; z <= az[a] + 8; z++) {
                for (int y = ay[a] + 4; y >= ay[a] - 16; y--) {
                    bool loaded = false;
                    uint16_t st = g_world.get(x, y, z, &loaded);
                    if (!loaded) continue;
                    if (st == 0 || g_blockdata.is_air(st)) continue;
                    const std::string* n = g_blockdata.name_of(st);
                    fprintf(f, "%d,%d,%d,%s#%u\n", x, z, y, n ? n->c_str() : "?", (unsigned)st);
                    break;
                }
            }
        }
    }
    fclose(f);
}
void traj_record_tick() {
    if (!g_traj_on) return;
    if ((g_traj_counter++ % 2) != 0) return;   // 20 TPS -> 10 Hz
    FILE* f = fopen("trajectory.csv", "a");
    if (!f) return;
    if (ftell(f) == 0) fprintf(f, "ms,eid,name,x,y,z,dist\n");
    long long ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    {
        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
        for (const auto& kv : g_client.entities) {
            const Entity& e = kv.second;
            if (e.name.empty()) continue;   // players only (mobs have no name here)
            double dx = e.x - g_player.x, dy = e.y - g_player.y, dz = e.z - g_player.z;
            double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 32.0) continue;
            fprintf(f, "%lld,%d,%s,%.3f,%.3f,%.3f,%.2f\n",
                    ms, e.id, e.name.c_str(), e.x, e.y, e.z, dist);
        }
    }
    fprintf(f, "%lld,-1,self,%.3f,%.3f,%.3f,0.00\n", ms, g_player.x, g_player.y, g_player.z);
    fclose(f);
}
bool plan_and_start_baritone(int gx, int gy, int gz, bool has_y) {
    if (has_y) g_baritone.set_goal_block(gx, gy, gz);
    else g_baritone.set_goal_xz(gx, gz);
    g_meteor.bar_x = std::to_string(gx);
    g_meteor.bar_y = has_y ? std::to_string(gy) : std::string("");
    g_meteor.bar_z = std::to_string(gz);
    g_meteor.sync_to_settings(g_settings);
    if (g_altoclef.is_baritone_break_forced()) {
        g_settings.baritone_break = true;
    }
    if (g_altoclef.is_baritone_place_forced()) {
        g_settings.baritone_place = true;
    }

    uint16_t dummy_st = 0;
    bool has_place = (find_placeable_hotbar_slot(dummy_st) >= 0);
    int sx = (int)std::floor(g_player.x);
    int sy = (int)std::floor(g_player.y + 0.15);
    int sz = (int)std::floor(g_player.z);
    dump_baritone_area(sx, sy, sz, gx, gy, gz);
    baritone_log_line(std::string("[GOAL] mode=") + (has_y ? "block" : "xz") +
                      " player=(" + std::to_string(g_player.x) + "," + std::to_string(g_player.y) + "," +
                      std::to_string(g_player.z) + ") start=(" + std::to_string(sx) + "," + std::to_string(sy) +
                      "," + std::to_string(sz) + ") start_below=" + baritone_block_name(sx, sy - 1, sz) +
                      " goal=(" + std::to_string(gx) + "," + std::to_string(gy) + "," + std::to_string(gz) +
                      ") goal_at=" + baritone_block_name(gx, gy, gz) +
                      " goal_below=" + baritone_block_name(gx, gy - 1, gz) +
                      " break=" + std::to_string((int)g_settings.baritone_break) +
                      " place=" + std::to_string((int)g_settings.baritone_place) +
                      " has_block=" + std::to_string((int)has_place) +
                      " parkour=" + std::to_string((int)g_settings.baritone_parkour) +
                      " sprint=" + std::to_string((int)g_settings.baritone_sprint) +
                      " hazards=" + std::to_string((int)g_settings.baritone_avoid_hazards) +
                      " jump_amp=" + std::to_string(g_client.jumpAmp.load()) +
                      " jump_mul=" + std::to_string(g_player.jump_mul) +
                      " speed_amp=" + std::to_string(g_client.speedAmp.load()) +
                      " speed_mul=" + std::to_string(g_settings.baritone_speed_mul));
    auto threats = collect_baritone_threats();
    g_baritone.start_async_plan(g_world, g_blockdata, sx, sy, sz, g_settings, has_place, estimate_break_ticks_for_block, threats, true);
    if (auto* bm = g_meteor.find("baritone")) bm->enabled = true;
    return true;
}
void toggle_freecam() {
    if (!g_client.sync.has_spawned) return;
    if (g_freecam.active) {
        g_freecam.exit();
        if (auto* fm = g_meteor.find("freecam")) fm->enabled = false;
        g_client.add_chat((const char*)u8"[灵魂出窍] 已关闭，视角已返回本体");
    } else {
        g_freecam.enter(g_player);
        if (auto* fm = g_meteor.find("freecam")) {
            fm->enabled = true;
            g_settings.freecam_speed = fm->get_float("speed", g_settings.freecam_speed);
        }
        g_client.add_chat((const char*)u8"[灵魂出窍] 已开启 (左键方块自动前往，右键前往并返回本体，滚轮调速)");
    }
}
void toggle_util_ui() {
    g_meteor.gui_open = !g_meteor.gui_open;
    g_meteor.search_focused = false;
    g_meteor.bar_focus = 0;
    g_meteor.binding_key = false;
    g_meteor_picker.close_all();
    if (g_meteor.gui_open) {
        g_menu_open = false;
        g_inventory_open = false;
        g_meteor.layout_columns(g_win_w, g_win_h, false);
        if (g_meteor.bar_x == "0" && g_meteor.bar_z == "0" && g_client.sync.has_spawned) {
            g_meteor.bar_x = std::to_string((int)std::floor(g_player.x));
            g_meteor.bar_y = std::to_string((int)std::floor(g_player.y));
            g_meteor.bar_z = std::to_string((int)std::floor(g_player.z));
        }
        lock_mouse(false);
    } else {
        g_meteor.settings_mod_idx = -1;
        if (!has_active_session()) {
            g_menu_open = true;
            lock_mouse(false);
        } else {
            lock_mouse(!g_chat_open && !g_menu_open && !g_inventory_open);
        }
    }
}
void pick_freecam_goal(bool keep_freecam) {
    if (!g_freecam.active) return;
    float cp = std::cos(g_freecam.pitch), sp = std::sin(g_freecam.pitch);
    float cy = std::cos(g_freecam.yaw), sy = std::sin(g_freecam.yaw);
    float dx = -sy * cp, dy = sp, dz = -cy * cp;
    RaycastResult hit = Player::raycast_from(g_world, g_blockdata,
                                             (float)g_freecam.x, (float)g_freecam.y, (float)g_freecam.z,
                                             dx, dy, dz, 128.0f);
    if (!hit.hit) {
        g_client.add_chat((const char*)u8"[灵魂出窍] 未指向任何方块 (最大探测距离 128 格)");
        return;
    }
    int odx = 0, ody = 0, odz = 0;
    ChunkMesher::get_dir_delta(hit.face, odx, ody, odz);
    int gx = hit.bx, gy = hit.by + 1, gz = hit.bz;
    if (hit.face != 1) {
        int tx = hit.bx + odx, ty = hit.by + ody, tz = hit.bz + odz;
        uint16_t st_below = g_world.get(tx, ty - 1, tz);
        uint16_t st_at = g_world.get(tx, ty, tz);
        if (st_at == 0 || g_blockdata.is_air(st_at)) {
            if (st_below != 0 && !g_blockdata.is_air(st_below)) {
                gx = tx; gy = ty; gz = tz;
            }
        }
    }
    plan_and_start_baritone(gx, gy, gz, true);
    if (!keep_freecam) {
        g_freecam.exit();
    }
}
void handle_baritone_command_single(const std::string& raw) {
    std::string s = ClientConfig::trim(raw);
    if (!s.empty() && (s[0] == '#' || s[0] == '@')) s = s.substr(1);
    s = ClientConfig::trim(s);
    if (s.empty()) return;
    std::istringstream iss(s);
    std::string cmd;
    iss >> cmd;
    for (char& c : cmd) c = (char)std::tolower((unsigned char)c);

    if (cmd == "goto" || cmd == "g") {
        std::vector<int> nums;
        std::string tok;
        while (iss >> tok) {
            try { nums.push_back(std::stoi(tok)); } catch (...) {}
        }
        bool use_alto = g_meteor.is_on("altoclef");
        if (nums.size() == 2) {
            if (use_alto) g_altoclef.start_expedition(nums[0], 64, nums[1], false);
            else plan_and_start_baritone(nums[0], 64, nums[1], false);
        } else if (nums.size() >= 3) {
            if (use_alto) g_altoclef.start_expedition(nums[0], nums[1], nums[2], true);
            else plan_and_start_baritone(nums[0], nums[1], nums[2], true);
        } else {
            g_client.add_chat((const char*)u8"[Baritone] 用法: get <物品> [数量] | goto <x> [y] <z>");
        }
    } else if (cmd == "get") {
        std::string rest;
        std::getline(iss, rest);
        for (char& c : rest) if (c == ',') c = ' ';
        std::istringstream riss(rest);
        std::vector<std::pair<std::string, int>> items;
        std::string tok;
        while (riss >> tok) {
            for (char& c : tok) c = (char)std::tolower((unsigned char)c);
            if (altoclef_is_food_pts_key(tok)) tok = "food_pts";
            int cnt = (tok == "food_pts") ? 20 : 1;
            std::streampos pos_before = riss.tellg();
            std::string nxt;
            if (riss >> nxt) {
                try {
                    size_t idx = 0;
                    int val = std::stoi(nxt, &idx);
                    if (idx == nxt.size() && val > 0) cnt = val;
                    else { riss.clear(); riss.seekg(pos_before); }
                } catch (...) {
                    riss.clear();
                    riss.seekg(pos_before);
                }
            }
            items.push_back({tok, cnt});
        }
        if (!items.empty()) g_altoclef.start_get_items(items);
        else g_client.add_chat((const char*)u8"[AltoClef] 用法: @get <物品/方块名> [数量] ...");
    } else if (cmd == "food") {
        int pts = 20;
        try { std::string tok; if (iss >> tok) pts = std::max(1, std::stoi(tok)); } catch (...) {}
        g_altoclef.start_get_item("food_pts", pts);
    } else if (cmd == "alto" || cmd == "survive") {
        std::string sub;
        iss >> sub;
        std::string sub_l = sub;
        for (char& c : sub_l) c = (char)std::tolower((unsigned char)c);
        if (sub_l == "stop" || sub_l == "cancel") {
            g_altoclef.stop();
            g_client.add_chat((const char*)u8"[AltoClef] 已停止生存远征");
        } else if (sub_l == "shelter" || sub_l == "box") {
            g_altoclef.trigger_shelter_now();
        } else if (sub_l == "food") {
            int pts = 20;
            try { if (iss >> sub) pts = std::max(1, std::stoi(sub)); } catch (...) {}
            g_altoclef.start_get_item("food_pts", pts);
        } else if (sub_l == "get") {
            std::string item_k;
            if (iss >> item_k) {
                for (char& c : item_k) c = (char)std::tolower((unsigned char)c);
                int cnt = 1;
                try { std::string ctok; if (iss >> ctok) cnt = std::max(1, std::stoi(ctok)); } catch (...) {}
                g_altoclef.start_get_item(item_k, cnt);
            } else {
                g_client.add_chat((const char*)u8"[AltoClef] 用法: #alto get <物品/方块名> [数量]");
            }
        } else if (sub_l == "tree") {
            std::string item_k;
            if (iss >> item_k) {
                for (char& c : item_k) c = (char)std::tolower((unsigned char)c);
                int cnt = 1;
                try { std::string ctok; if (iss >> ctok) cnt = std::max(1, std::stoi(ctok)); } catch (...) {}
                auto tree = g_altoclef.get_dependency_tree_lines(item_k, cnt);
                g_client.add_chat(std::string((const char*)u8"[AltoClef] 任务拆解树 -> ") + item_k + " x" + std::to_string(cnt));
                for (const auto& ln : tree) g_client.add_chat(ln);
            } else {
                g_client.add_chat((const char*)u8"[AltoClef] 用法: #alto tree <物品/方块名> [数量]");
            }
        } else if (sub_l == "list") {
            std::string filt;
            if (iss >> filt) for (char& c : filt) c = (char)std::tolower((unsigned char)c);
            std::string msg = (const char*)u8"[AltoClef] 可获取目录(";
            int shown = 0, total = 0;
            std::string items_str;
            for (const auto& e : altoclef_cat::all()) {
                if (!filt.empty() && e.name.find(filt) == std::string::npos) continue;
                total++;
                if (shown < 24) {
                    if (shown > 0) items_str += ", ";
                    items_str += e.name;
                    shown++;
                }
            }
            g_client.add_chat(msg + std::to_string(total) + "): " + items_str + (total > 24 ? " ..." : ""));
        } else if (sub_l == "status") {
            g_client.add_chat(g_altoclef.active ? (std::string("[AltoClef] ") + g_altoclef.get_hud_summary())
                                                : std::string((const char*)u8"[AltoClef] 当前空闲"));
        } else {
            std::vector<int> nums;
            try { if (!sub.empty()) nums.push_back(std::stoi(sub)); } catch (...) {}
            std::string tok;
            while (iss >> tok) { try { nums.push_back(std::stoi(tok)); } catch (...) {} }
            if (nums.size() == 2) g_altoclef.start_expedition(nums[0], 64, nums[1], false);
            else if (nums.size() >= 3) g_altoclef.start_expedition(nums[0], nums[1], nums[2], true);
            else g_client.add_chat((const char*)u8"[AltoClef] 用法: #get <物品> [数量] | #alto <x> [y] <z> | #alto tree <物品> | #alto shelter | #alto stop");
        }
    } else if (cmd == "stop" || cmd == "cancel") {
        g_cmd_queue.clear();
        g_cmd_steps_log.clear();
        g_altoclef.stop();
        g_baritone.clear_goal();
        g_client.add_chat((const char*)u8"[Baritone] 已停止寻路并清空队列");
    } else if (cmd == "pause") {
        if (g_baritone.running) { g_baritone.paused = true; g_client.add_chat((const char*)u8"[Baritone] 已暂停"); }
    } else if (cmd == "resume") {
        if (g_baritone.running) { g_baritone.paused = false; g_client.add_chat((const char*)u8"[Baritone] 已继续"); }
    } else if (cmd == "record" || cmd == "rec" || cmd == "traj") {
        g_traj_on = !g_traj_on;
        g_client.add_chat(std::string((const char*)u8"[Baritone] 轨迹录制: ") +
                          (g_traj_on ? std::string((const char*)u8"开 -> trajectory.csv (附近玩家 10Hz)")
                                     : std::string((const char*)u8"关")));
    } else if (cmd == "freecam" || cmd == "fc") {
        toggle_freecam();
    } else if (cmd == "set") {
        std::string k, v;
        iss >> k >> v;
        for (char& c : k) c = (char)std::tolower((unsigned char)c);
        for (char& c : v) c = (char)std::tolower((unsigned char)c);
        bool has_v = !v.empty();
        bool val = (v == "1" || v == "true" || v == "on");
        if (k == "break" || k == "mine") {
            g_settings.baritone_break = has_v ? val : !g_settings.baritone_break;
        } else if (k == "place" || k == "build") {
            g_settings.baritone_place = has_v ? val : !g_settings.baritone_place;
        } else if (k == "parkour") {
            g_settings.baritone_parkour = has_v ? val : !g_settings.baritone_parkour;
        } else if (k == "sprint") {
            g_settings.baritone_sprint = has_v ? val : !g_settings.baritone_sprint;
        } else if (k == "sprintjump" || k == "jump") {
            g_settings.baritone_sprint_jump = has_v ? val : !g_settings.baritone_sprint_jump;
        } else if (k == "hazards" || k == "avoid") {
            g_settings.baritone_avoid_hazards = has_v ? val : !g_settings.baritone_avoid_hazards;
        } else if (k == "mobs" || k == "avoidmobs") {
            g_settings.baritone_avoid_mobs = has_v ? val : !g_settings.baritone_avoid_mobs;
        } else if (k == "path" || k == "render") {
            g_settings.baritone_render_path = has_v ? val : !g_settings.baritone_render_path;
        } else {
            g_client.add_chat((const char*)u8"[Baritone] 可设置项: break / place / parkour / sprint / sprintjump / hazards / mobs / path");
            return;
        }
        g_settings.save();
        g_meteor.sync_from_settings(g_settings);
        g_client.add_chat(std::string((const char*)u8"[Baritone] 设置已更新: ") + k + " = " +
                          (v.empty() ? (const char*)u8"已切换" : (val ? "ON" : "OFF")));
    } else {
        g_client.add_chat((const char*)u8"[指令] #get 物品 数量; #goto x [y] z | 支持 ; 串联多条指令 | @/ # 均可");
    }
}

void handle_baritone_command(const std::string& raw) {
    // Support original AltoClef ';' sequential command chaining
    std::string trimmed = ClientConfig::trim(raw);
    if (trimmed.empty()) return;
    std::vector<std::string> parts;
    std::string cur;
    for (char c : trimmed) {
        if (c == ';') {
            std::string p = ClientConfig::trim(cur);
            if (!p.empty()) parts.push_back(p);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    std::string tail = ClientConfig::trim(cur);
    if (!tail.empty()) parts.push_back(tail);
    if (parts.empty()) return;

    if (parts.size() == 1) {
        g_cmd_queue.clear();
        g_cmd_steps_log = { {parts[0], 1} };
        handle_baritone_command_single(parts[0]);
        return;
    }

    g_cmd_queue.clear();
    g_cmd_steps_log.clear();
    for (size_t i = 0; i < parts.size(); i++) {
        g_cmd_steps_log.push_back({parts[i], i == 0 ? 1 : 0});
        if (i > 0) g_cmd_queue.push_back(parts[i]);
    }
    g_client.add_chat(std::string((const char*)u8"[队列] 共 ") + std::to_string(parts.size()) +
                      (const char*)u8" 步任务，先执行: " + parts[0]);
    handle_baritone_command_single(parts[0]);
}

void tick_command_queue() {
    if (g_altoclef.active || g_baritone.is_running()) return;
    // Mark current running step done
    for (auto& st : g_cmd_steps_log) {
        if (st.second == 1) st.second = 2;
    }
    if (g_cmd_queue.empty()) return;
    std::string nxt = std::move(g_cmd_queue.front());
    g_cmd_queue.pop_front();
    for (auto& st : g_cmd_steps_log) {
        if (st.second == 0) { st.second = 1; break; }
    }
    g_client.add_chat(std::string((const char*)u8"[队列] 自动执行下一步: ") + nxt);
    handle_baritone_command_single(nxt);
}
void mark_all_loaded_chunks_dirty() {
    std::unique_lock<std::shared_mutex> l(g_world.mtx);
    for (const auto& kv : g_world.chunks) {
        const auto& c = kv.second;
        if (!c) continue;
        for (int s = 0; s < c->nsec; s++) {
            g_world.dirtySections.insert({c->cx, c->cz, s});
        }
    }
}
void sync_xray_from_meteor() {
    const auto* xm = g_meteor.find("xray");
    bool en = xm && xm->enabled;
    bool ores = xm ? xm->get_bool("ores", true) : true;
    bool stor = xm ? xm->get_bool("storage", true) : true;
    bool flui = xm ? xm->get_bool("fluids", false) : false;
    if (en != g_mesher.xray_enabled || ores != g_mesher.xray_ores ||
        stor != g_mesher.xray_storage || flui != g_mesher.xray_fluids) {
        g_mesher.xray_enabled = en;
        g_mesher.xray_ores = ores;
        g_mesher.xray_storage = stor;
        g_mesher.xray_fluids = flui;
        g_xray_burst_remesh = 30;
        g_mesh_pool.bump_epoch();
        mark_all_loaded_chunks_dirty();
    }
}
EntKind classify_entity(const Entity& e) {
    if (e.is_item) return EntKind::ITEM;
    if (e.is_player) return EntKind::PLAYER;
    if (e.is_projectile) return EntKind::OTHER;
    std::string en;
    if (e.type >= 0 && e.type < (int)g_entity_renderer.entity_type_names.size()) {
        en = g_entity_renderer.entity_type_names[e.type];
    }
    if (en == "item") return EntKind::ITEM;
    if (en == "player" || en == "mannequin") return EntKind::PLAYER;
    static const std::unordered_set<std::string> kHostiles = {
        "zombie", "zombie_villager", "husk", "drowned", "skeleton", "stray", "bogged", "wither_skeleton",
        "parched", "creeper", "spider", "cave_spider", "enderman", "witch", "slime", "magma_cube",
        "blaze", "ghast", "phantom", "breeze", "pillager", "vindicator", "evoker", "ravager", "vex",
        "warden", "wither", "ender_dragon", "guardian", "elder_guardian", "piglin_brute", "hoglin",
        "zoglin", "shulker", "silverfish", "endermite", "zombified_piglin", "piglin", "creaking"
    };
    if (kHostiles.find(en) != kHostiles.end()) return EntKind::HOSTILE;
    static const std::unordered_set<std::string> kPassives = {
        "cow", "mooshroom", "pig", "sheep", "chicken", "rabbit", "horse", "donkey", "mule",
        "wolf", "cat", "ocelot", "fox", "bee", "villager", "wandering_trader", "iron_golem",
        "snow_golem", "squid", "glow_squid", "bat", "turtle", "axolotl", "frog", "tadpole",
        "camel", "sniffer", "armadillo", "goat", "llama", "trader_llama", "panda", "polar_bear",
        "dolphin", "parrot", "strider", "allay", "cod", "salmon", "pufferfish", "tropical_fish",
        "happy_ghast", "copper_golem", "nautilus", "zombie_nautilus"
    };
    if (kPassives.find(en) != kPassives.end()) return EntKind::PASSIVE;
    return EntKind::OTHER;
}
float get_weapon_dps_score(int item_id, bool prefer_axe) {
    if (item_id <= 0 || item_id >= (int)g_item_names.size()) return 1.0f;
    const std::string& n = g_item_names[item_id];
    auto ends = [&](const char* s) {
        size_t l = strlen(s);
        return n.size() >= l && n.compare(n.size() - l, l, s) == 0;
    };
    float base = 1.0f;
    if (n == "netherite_sword") base = 8.0f * 1.6f;
    else if (n == "diamond_sword") base = 7.0f * 1.6f;
    else if (n == "iron_sword") base = 6.0f * 1.6f;
    else if (n == "stone_sword") base = 5.0f * 1.6f;
    else if (n == "wooden_sword" || n == "golden_sword") base = 4.0f * 1.6f;
    else if (n == "netherite_axe") base = 10.0f * (prefer_axe ? 1.5f : 1.0f);
    else if (n == "diamond_axe") base = 9.0f * (prefer_axe ? 1.5f : 1.0f);
    else if (n == "iron_axe") base = 9.0f * (prefer_axe ? 1.3f : 0.9f);
    else if (n == "stone_axe") base = 9.0f * (prefer_axe ? 1.1f : 0.8f);
    else if (n == "wooden_axe" || n == "golden_axe") base = 7.0f * (prefer_axe ? 1.1f : 0.8f);
    else if (n == "trident") base = 9.0f * 1.1f;
    else if (n == "mace") base = 7.0f;
    else if (ends("_pickaxe")) base = 4.0f;
    else if (ends("_shovel")) base = 3.5f;
    return base;
}
int find_best_weapon_slot(bool prefer_axe) {
    int best = g_player.selected_slot;
    float best_sc = 0.0f;
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    int cur_h = 36 + g_player.selected_slot;
    if (cur_h >= 0 && cur_h < (int)g_client.player_slots.size() && g_client.player_slots[cur_h].count > 0) {
        best_sc = get_weapon_dps_score(g_client.player_slots[cur_h].id, prefer_axe);
    }
    for (int s = 0; s < 9; s++) {
        const SlotItem& it = g_client.player_slots[36 + s];
        if (it.id > 0 && it.count > 0) {
            float sc = get_weapon_dps_score(it.id, prefer_axe);
            if (sc > best_sc + 0.01f) { best_sc = sc; best = s; }
        }
    }
    return best;
}
bool is_always_edible_food(int item_id) {
    if (item_id < 0 || item_id >= (int)g_item_names.size()) return false;
    const std::string& n = g_item_names[item_id];
    return n == "golden_apple" || n == "enchanted_golden_apple" ||
           n == "chorus_fruit" || n == "honey_bottle";
}
int score_food_item(int item_id, bool need_heal, int cur_food) {
    if (!is_food_item(item_id)) return -1;
    const std::string& n = g_item_names[item_id];
    if (cur_food >= 20 && !is_always_edible_food(item_id)) return -1;
    if (n == "enchanted_golden_apple") return need_heal ? 100 : (cur_food >= 20 ? 100 : 12);
    if (n == "golden_apple") return need_heal ? 95 : (cur_food >= 20 ? 95 : 15);
    if (cur_food >= 20) return -1;
    if (n == "golden_carrot" || n == "cooked_beef" || n == "cooked_porkchop") return 80;
    if (n == "cooked_mutton" || n == "cooked_salmon" || n == "cooked_chicken" || n == "bread" || n == "baked_potato") return 65;
    if (n == "carrot" || n == "apple" || n == "melon_slice" || n == "sweet_berries") return 45;
    if (n == "beef" || n == "porkchop" || n == "mutton" || n == "chicken" || n == "rabbit") {
        if (g_altoclef.active && !need_heal && cur_food > 6) return -1; // reserve raw meat for furnace smelting
        return 20;
    }
    return 30;
}
int find_best_food_slot(bool need_heal, int cur_food) {
    int best_s = -1, best_sc = -1;
    int best_inv = -1, best_inv_sc = -1;
    {
        std::lock_guard<std::mutex> l(g_client.slotsMtx);
        for (int s = 0; s < 9; s++) {
            const SlotItem& it = g_client.player_slots[36 + s];
            if (it.id > 0 && it.count > 0) {
                int sc = score_food_item(it.id, need_heal, cur_food);
                if (sc > best_sc) { best_sc = sc; best_s = s; }
            }
        }
        if (best_s >= 0) return best_s;
        for (int idx = 9; idx < 36; idx++) {
            const SlotItem& it = g_client.player_slots[idx];
            if (it.id > 0 && it.count > 0) {
                int sc = score_food_item(it.id, need_heal, cur_food);
                if (sc > best_inv_sc) { best_inv_sc = sc; best_inv = idx; }
            }
        }
    }
    if (best_inv >= 0 && move_inv_item_to_slot(best_inv, 44)) {
        return 8;
    }
    return -1;
}
bool move_inv_item_to_slot(int from_slot, int to_slot) {
    if (from_slot == to_slot || from_slot < 0 || to_slot < 0) return false;
    if (!g_client.playing() || g_client.open_container_id.load() != 0) return false;
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    if (from_slot >= (int)g_client.player_slots.size() || to_slot >= (int)g_client.player_slots.size()) return false;
    if (g_client.carried_item.id > 0 && g_client.carried_item.count > 0) return false;
    SlotItem src = g_client.player_slots[from_slot];
    SlotItem dst = g_client.player_slots[to_slot];
    if (src.id <= 0 || src.count <= 0) return false;

    int st_id = g_client.player_state_id.load();
    // Click 1: pick up from_slot
    g_client.player_slots[from_slot] = {0, 0};
    g_client.carried_item = src;
    g_client.send_container_click(0, st_id, from_slot, 0, 0, src, {{(short)from_slot, {0, 0}}});

    // Click 2: place onto to_slot (leaves dst on cursor if non-empty)
    g_client.player_slots[to_slot] = src;
    g_client.carried_item = dst;
    g_client.send_container_click(0, st_id, to_slot, 0, 0, dst, {{(short)to_slot, src}});

    // Click 3: put swapped item back into from_slot if needed
    if (dst.id > 0 && dst.count > 0) {
        g_client.player_slots[from_slot] = dst;
        g_client.carried_item = {0, 0};
        g_client.send_container_click(0, st_id, from_slot, 0, 0, {0, 0}, {{(short)from_slot, dst}});
    }
    return true;
}
void update_storage_esp_cache(int radius) {
    g_storage_esp_cache.clear();
    int r = std::clamp(radius, 8, 48);
    int px = (int)std::floor(g_player.x);
    int py = (int)std::floor(g_player.y);
    int pz = (int)std::floor(g_player.z);
    int min_cx = (px - r) >> 4, max_cx = (px + r) >> 4;
    int min_cz = (pz - r) >> 4, max_cz = (pz + r) >> 4;
    int min_y = std::max(-64, py - 24), max_y = std::min(319, py + 24);
    for (int cx = min_cx; cx <= max_cx; cx++) {
        for (int cz = min_cz; cz <= max_cz; cz++) {
            auto ch = g_world.find(cx, cz);
            if (!ch) continue;
            int y0 = std::max(min_y, ch->minY);
            int y1 = std::min(max_y, ch->minY + ch->nsec * 16 - 1);
            for (int y = y0; y <= y1; y++) {
                for (int lz = 0; lz < 16; lz++) {
                    int wz = cz * 16 + lz;
                    if (std::abs(wz - pz) > r) continue;
                    for (int lx = 0; lx < 16; lx++) {
                        int wx = cx * 16 + lx;
                        if (std::abs(wx - px) > r) continue;
                        uint16_t st = ch->get(lx, y, lz);
                        if (st == 0) continue;
                        const std::string* pbn = g_blockdata.name_of(st);
                        if (!pbn) continue;
                        const std::string& bn = *pbn;
                        if (bn == "chest" || bn == "trapped_chest") {
                            g_storage_esp_cache.push_back({wx, y, wz, 0.96f, 0.72f, 0.14f});
                        } else if (bn == "ender_chest") {
                            g_storage_esp_cache.push_back({wx, y, wz, 0.72f, 0.25f, 0.98f});
                        } else if (bn == "barrel") {
                            g_storage_esp_cache.push_back({wx, y, wz, 0.85f, 0.50f, 0.20f});
                        } else if (bn.find("shulker_box") != std::string::npos) {
                            g_storage_esp_cache.push_back({wx, y, wz, 1.0f, 0.35f, 0.78f});
                        } else if (bn == "furnace" || bn == "blast_furnace" || bn == "smoker" || bn == "hopper" ||
                                   bn == "dispenser" || bn == "dropper") {
                            g_storage_esp_cache.push_back({wx, y, wz, 0.72f, 0.76f, 0.82f});
                        } else if (bn == "spawner" || bn == "trial_spawner") {
                            g_storage_esp_cache.push_back({wx, y, wz, 0.18f, 0.92f, 0.96f});
                        }
                    }
                }
            }
        }
    }
}
void init_meteor_callbacks() {
    g_meteor.on_chat_feedback = [](const std::string& msg) {
        g_client.add_chat(msg);
    };
    g_meteor.on_baritone_goto = [](int gx, int gy, int gz, bool has_y) {
        plan_and_start_baritone(gx, gy, gz, has_y);
    };
    g_meteor.on_baritone_pause = []() {
        if (g_baritone.running) g_baritone.paused = !g_baritone.paused;
    };
    g_meteor.on_baritone_stop = []() {
        g_cmd_queue.clear();
        g_cmd_steps_log.clear();
        g_altoclef.stop();
        g_baritone.clear_goal();
        if (auto* bm = g_meteor.find("baritone")) bm->enabled = false;
        if (auto* am = g_meteor.find("altoclef")) am->enabled = false;
    };
    g_meteor.on_run_command = [](const std::string& cmd) {
        handle_baritone_command(cmd);
    };
    g_meteor.on_open_item_picker = []() {
        g_meteor_picker.open = true;
        g_meteor_picker.confirm_open = false;
        g_meteor_picker.qty_focused = false;
        g_meteor_picker.cr.dragging_scroll = false;
        if (g_meteor_picker.cr.active_tab >= 10) g_meteor_picker.cr.active_tab = 0;
    };
    g_meteor.on_trigger_shelter = []() {
        g_altoclef.trigger_shelter_now();
    };
    g_meteor.on_get_task_snapshot = []() -> TaskTreeSnapshot {
        TaskTreeSnapshot snap = g_altoclef.get_live_task_tree_snapshot();
        if (!g_cmd_steps_log.empty()) {
            std::vector<TaskTreeNode> prefix;
            TaskTreeNode sec;
            sec.is_section = true;
            sec.title_zh = std::string(u8"命令队列 (") + std::to_string(g_cmd_steps_log.size()) + u8" 步)";
            prefix.push_back(std::move(sec));

            for (size_t i = 0; i < g_cmd_steps_log.size(); i++) {
                const auto& st = g_cmd_steps_log[i];
                TaskTreeNode qn;
                qn.depth = 0;
                qn.is_last_child = (i + 1 == g_cmd_steps_log.size());
                qn.status = (st.second == 2) ? TaskNodeStatus::DONE
                          : ((st.second == 1) ? TaskNodeStatus::ACTIVE : TaskNodeStatus::PENDING);
                qn.progress = (st.second == 2) ? 1.0f : 0.0f;

                // Parse common commands ("get <item> [count]" / "goto <x> [y] <z>") into Chinese
                std::istringstream iss(st.first);
                std::string tok;
                iss >> tok;
                if (tok == "get" || tok == "#get") {
                    std::string item; int cnt = 1;
                    iss >> item;
                    if (!(iss >> cnt)) cnt = 1;
                    qn.title_zh = std::string(u8"获取 ") + altoclef_zh_item_name(item) + u8" ×" + std::to_string(std::max(1, cnt));
                    qn.action_zh = u8"队列指令";
                    qn.item_id = altoclef_item_id_for_key(item);
                } else if (tok == "goto" || tok == "#goto") {
                    std::string a, b, c;
                    iss >> a >> b >> c;
                    if (!c.empty()) qn.title_zh = u8"前往 (" + a + ", " + b + ", " + c + ")";
                    else qn.title_zh = u8"前往 (" + a + ", ~, " + b + ")";
                    qn.action_zh = u8"寻路指令";
                } else {
                    qn.title_zh = st.first;
                    qn.action_zh = u8"队列指令";
                }
                qn.eta_sec = (st.second == 2) ? 0.0f : (st.second == 1 ? snap.total_eta_sec : 20.0f);
                prefix.push_back(std::move(qn));
            }
            if (!snap.nodes.empty()) {
                TaskTreeNode sec2;
                sec2.is_section = true;
                sec2.title_zh = u8"当前步骤拆解";
                prefix.push_back(std::move(sec2));
            }
            prefix.insert(prefix.end(), snap.nodes.begin(), snap.nodes.end());
            snap.nodes = std::move(prefix);
        }
        return snap;
    };
    g_meteor.on_draw_item_icon = [](float x, float y, float sz, int iid) {
        draw_item_icon(x, y, sz, iid, 1);
    };
    g_meteor.on_get_task_tree = []() -> std::vector<std::string> {
        std::vector<std::string> out;
        if (!g_cmd_steps_log.empty()) {
            out.push_back((const char*)u8"[命令队列]");
            for (const auto& st : g_cmd_steps_log) {
                const char* badge = (st.second == 2) ? "[OK] " : ((st.second == 1) ? "[>>] " : "[  ] ");
                out.push_back(std::string("  ") + badge + st.first);
            }
        }
        auto tree = g_altoclef.get_live_task_tree_lines();
        std::string join_s;
        for (const auto& ln : tree) join_s += ln + " ";
        if (join_s.find("netherite") != std::string::npos) {
            out.push_back((const char*)u8"[阶段蓝图] 食物储备(>=28) -> 钻石镐 -> 黑曜石 -> 下界 -> 远古残骸 -> 锻造");
        } else if (join_s.find("diamond") != std::string::npos) {
            out.push_back((const char*)u8"[阶段蓝图] 食物储备(>=28) -> 木/石/铁镐 -> 深层矿洞 -> 钻石");
        } else if (join_s.find("iron_pickaxe") != std::string::npos || join_s.find("iron_ingot") != std::string::npos) {
            out.push_back((const char*)u8"[阶段蓝图] 食物储备 -> 木/石镐 -> 铁矿 + 煤 -> 熔炉冶炼");
        }
        for (auto& ln : tree) out.push_back(std::move(ln));
        return out;
    };
    g_meteor.on_module_toggled = [](MeteorModule& m) {
        if (m.id == "freecam") {
            if (m.enabled && !g_freecam.active) {
                if (g_client.sync.has_spawned) {
                    g_settings.freecam_speed = m.get_float("speed", g_settings.freecam_speed);
                    g_freecam.enter(g_player);
                    g_client.add_chat((const char*)u8"[灵魂出窍] 已开启 (左键方块自动前往，右键前往并返回，滚轮调速)");
                } else {
                    m.enabled = false;
                }
            } else if (!m.enabled && g_freecam.active) {
                g_freecam.exit();
                g_client.add_chat((const char*)u8"[灵魂出窍] 已关闭，视角已返回本体");
            }
            g_settings.freecam_speed = m.get_float("speed", g_settings.freecam_speed);
            g_settings.save();
        } else if (m.id == "baritone") {
            g_meteor.sync_to_settings(g_settings);
            g_settings.save();
            if (g_altoclef.is_baritone_break_forced()) g_settings.baritone_break = true;
            if (g_altoclef.is_baritone_place_forced()) g_settings.baritone_place = true;
            if (!m.enabled && g_baritone.running) {
                g_baritone.clear_goal();
            } else if (m.enabled && g_baritone.running) {
                if (g_baritone.goal_mode == BaritonePathfinder::GOAL_BLOCK) {
                    plan_and_start_baritone(g_baritone.goal_x, g_baritone.goal_y, g_baritone.goal_z, true);
                } else if (g_baritone.goal_mode == BaritonePathfinder::GOAL_XZ) {
                    plan_and_start_baritone(g_baritone.goal_x, 64, g_baritone.goal_z, false);
                }
            }
        } else if (m.id == "xray") {
            sync_xray_from_meteor();
        } else if (m.id == "storageesp") {
            if (m.enabled) update_storage_esp_cache(m.get_int("radius", 32));
            else g_storage_esp_cache.clear();
        } else if (m.id == "flight") {
            g_player.flying = m.enabled;
            if (g_client.playing()) g_client.send_abilities(g_player.flying);
        } else if (m.id == "autocommand") {
            if (m.enabled && m.get_bool("home_on_toggle", true) && g_client.playing()) {
                g_client.send_chat("/spawn");
            }
        } else if (m.id == "step") {
            g_player.max_up_step = m.enabled ? m.get_float("height", 1.25f) : 0.6f;
        } else if (m.id == "fullbright") {
            g_meteor.sync_to_settings(g_settings);
            g_settings.save();
            if (g_altoclef.is_baritone_break_forced()) g_settings.baritone_break = true;
            if (g_altoclef.is_baritone_place_forced()) g_settings.baritone_place = true;
        } else if (m.id == "altoclef") {
            if (!m.enabled && g_altoclef.active) g_altoclef.stop();
        }
    };
}
