#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "automation_bridge.hpp"
#include "altoclef_tasks.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace {

constexpr double PI_D = 3.14159265358979323846;

bool ends_with(const std::string& s, const std::string& suf) {
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

bool is_raw_meat_name(const std::string& n) {
    return n == "beef" || n == "porkchop" || n == "mutton" || n == "chicken" || n == "rabbit" || n == "cod" || n == "salmon";
}

bool is_cooked_meat_name(const std::string& n) {
    return n == "cooked_beef" || n == "cooked_porkchop" || n == "cooked_mutton" ||
           n == "cooked_chicken" || n == "cooked_rabbit" || n == "cooked_cod" || n == "cooked_salmon";
}

bool is_fuel_name(const std::string& n) {
    return n == "coal" || n == "charcoal" || ends_with(n, "_planks") || ends_with(n, "_log") ||
           ends_with(n, "_stem") || ends_with(n, "_wood") || n == "stick" || n == "bamboo" || n == "blaze_rod";
}

bool is_shelter_block_name(const std::string& n) {
    if (n.empty() || n == "crafting_table" || n == "furnace" || n == "chest" || n == "torch" || n == "ladder") return false;
    if (ends_with(n, "_bed") || ends_with(n, "_door") || ends_with(n, "_sapling") || ends_with(n, "_leaves")) return false;
    int id = AltoContext::item_id_of(n);
    if (id <= 0 || id >= (int)g_item_to_state.size()) return false;
    uint16_t st = g_item_to_state[id];
    const Model* m = (st > 0) ? g_blockdata.model_of(st) : nullptr;
    return m && !(m->flags & 1) && st < g_blockdata.nStates && g_blockdata.states[st].fluid == 0;
}

bool is_block_passable_for_place(int bx, int by, int bz) {
    uint16_t st = g_world.get(bx, by, bz);
    if (st == 0 || g_blockdata.is_air(st)) return true;
    const Model* m = g_blockdata.model_of(st);
    return !m || (m->flags & 1);
}

bool is_block_solid_support(int bx, int by, int bz) {
    uint16_t st = g_world.get(bx, by, bz);
    if (st == 0 || g_blockdata.is_air(st)) return false;
    if (st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0) return false;
    const Model* m = g_blockdata.model_of(st);
    return m && !(m->flags & 1);
}

bool try_carve_place_alcove(AltoContext& ctx) {
    int bx = (int)std::floor(g_player.x);
    int by = (int)std::floor(g_player.y + 0.15);
    int bz = (int)std::floor(g_player.z);
    static const int kH4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
    static const int kO6[6][3] = {{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}};
    auto has_fluid = [](int x, int y, int z) -> bool {
        uint16_t st = g_world.get(x, y, z);
        return st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0;
    };
    for (int i = 0; i < 4; i++) {
        int cx = bx + kH4[i][0];
        int cz = bz + kH4[i][1];
        if (is_block_passable_for_place(cx, by, cz)) continue;
        if (!is_block_solid_support(cx, by - 1, cz)) continue;
        if (has_fluid(cx, by, cz)) continue;
        uint16_t st = g_world.get(cx, by, cz);
        const std::string* bn = g_blockdata.name_of(st);
        if (!bn || bn->empty() || *bn == "bedrock") continue;
        bool adj_fluid = false;
        for (int j = 0; j < 6; j++) {
            if (has_fluid(cx + kO6[j][0], by + kO6[j][1], cz + kO6[j][2])) {
                adj_fluid = true;
                break;
            }
        }
        if (adj_fluid) continue;
        const std::string* above_bn = g_blockdata.name_of(g_world.get(cx, by + 1, cz));
        if (above_bn && (*above_bn == "sand" || *above_bn == "red_sand" || *above_bn == "gravel")) continue;
        g_baritone.clear_goal();
        if (ctx.override_controls) *ctx.override_controls = true;
        ctx.clear_controls();
        ctx.equip_best_tool_for_block(*bn);
        if (ctx.aim_at(cx + 0.5, by + 0.5, cz + 0.5, 1.5f) && ctx.bot_mine) {
            *ctx.bot_mine = true;
        }
        return true;
    }
    return false;
}

bool is_horizontal_line_walkable(double x0, double y0, double z0, double x1, double y1, double z1) {
    double dx = x1 - x0, dz = z1 - z0;
    double hd = std::hypot(dx, dz);
    int by0 = (int)std::floor(y0 + 0.1);
    int by1 = (int)std::floor(y1 + 0.1);
    if (std::abs(by1 - by0) > 1) return false;

    double nx = (hd > 0.05) ? (-dz / hd) : 0.0;
    double nz = (hd > 0.05) ? (dx / hd) : 0.0;
    int steps = std::max(2, (int)std::ceil(hd / 0.25));
    const double lat_offs[3] = {0.0, -0.22, 0.22};
    for (int i = 1; i <= steps; i++) {
        double t = (double)i / (double)steps;
        double cx = x0 + dx * t;
        double cz = z0 + dz * t;
        for (int li = 0; li < (hd > 0.05 ? 3 : 1); li++) {
            double off = lat_offs[li];
            int bx = (int)std::floor(cx + nx * off);
            int bz = (int)std::floor(cz + nz * off);
            if (!is_block_passable_for_place(bx, by0, bz)) return false;
            if (!is_block_passable_for_place(bx, by0 + 1, bz)) return false;
            if (by1 > by0 && !is_block_passable_for_place(bx, by0 + 2, bz)) return false;
            if (li == 0) {
                if (!is_block_solid_support(bx, by0 - 1, bz) &&
                    !is_block_solid_support(bx, by0 - 2, bz)) {
                    return false;
                }
            }
        }
    }
    return true;
}

void cluster_skip_nearby_drops(std::unordered_map<int, int>& drop_skip, int primary_eid,
                               double x, double y, double z, int ticks) {
    if (primary_eid >= 0) drop_skip[primary_eid] = ticks;
    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
    for (const auto& kv : g_client.entities) {
        const Entity& e = kv.second;
        if (!e.is_item) continue;
        if (std::hypot(e.x - x, e.z - z) <= 2.5 && std::fabs(e.y - y) <= 1.5) {
            drop_skip[e.id] = ticks;
        }
    }
}

bool is_drop_deep_underwater(double x, double y, double z) {
    int bx = (int)std::floor(x);
    int by = (int)std::floor(y + 0.1);
    int bz = (int)std::floor(z);
    uint16_t st0 = g_world.get(bx, by, bz);
    if (st0 >= g_blockdata.nStates || g_blockdata.states[st0].fluid != 1) return false;
    uint16_t st1 = g_world.get(bx, by + 1, bz);
    uint16_t st2 = g_world.get(bx, by + 2, bz);
    bool f1 = (st1 < g_blockdata.nStates && g_blockdata.states[st1].fluid == 1);
    bool f2 = (st2 < g_blockdata.nStates && g_blockdata.states[st2].fluid == 1);
    return f1 || f2;
}

void pick_wander_waypoint(AltoContext& ctx, int& gx, int& gz, bool force_turn) {
    if (!ctx.wander_heading_init) {
        ctx.wander_heading = (double)((ctx.wander_angle_seed++ * 53) % 360) * PI_D / 180.0;
        ctx.wander_heading_init = true;
    }
    static const double kNormalOffs[7] = {0.0, 25.0, -25.0, 55.0, -55.0, 95.0, -95.0};
    static const double kTurnOffs[5] = {65.0, -65.0, 110.0, -110.0, 150.0};
    const double* offs = force_turn ? kTurnOffs : kNormalOffs;
    int noffs = force_turn ? 5 : 7;

    int py = (int)std::floor(g_player.y);
    int y_hi = std::min(200, py + 24);
    int y_lo = std::max(-60, py - 24);
    double best_score = 1e18;
    double best_ang = ctx.wander_heading;
    for (int i = 0; i < noffs; i++) {
        double off_deg = offs[i];
        double cand = ctx.wander_heading + off_deg * PI_D / 180.0;
        double score = std::fabs(off_deg) * 0.45;
        for (double dist : {16.0, 32.0, 48.0}) {
            int px = (int)std::floor(g_player.x + std::cos(cand) * dist);
            int pz = (int)std::floor(g_player.z + std::sin(cand) * dist);
            for (int y = y_hi; y >= y_lo; y--) {
                uint16_t st = g_world.get(px, y, pz);
                if (st == 0 || g_blockdata.is_air(st)) continue;
                if (st < g_blockdata.nStates) {
                    if (g_blockdata.states[st].fluid == 1) score += 180.0;
                    else if (g_blockdata.states[st].fluid == 2) score += 260.0;
                }
                if (const std::string* pn = g_blockdata.name_of(st)) {
                    if (*pn == "ice" || *pn == "packed_ice" || *pn == "blue_ice") score += 75.0;
                    else if (*pn == "grass_block" || *pn == "dirt" || *pn == "coarse_dirt" || *pn == "podzol") score -= 25.0;
                    else if (*pn == "sand" && dist > 20.0) score += 15.0;
                }
                break;
            }
        }
        if (score < best_score) {
            best_score = score;
            best_ang = cand;
        }
    }
    ctx.wander_heading = best_ang;
    gx = (int)std::floor(g_player.x + std::cos(best_ang) * 48.0);
    gz = (int)std::floor(g_player.z + std::sin(best_ang) * 48.0);
}

bool is_under_open_sky(int bx, int by, int bz) {
    int y_hi = std::min(220, by + 56);
    for (int y = by + 2; y <= y_hi; y++) {
        uint16_t st = g_world.get(bx, y, bz);
        if (!is_block_solid_support(bx, y, bz)) continue;
        if (const std::string* pn = g_blockdata.name_of(st)) {
            if (ends_with(*pn, "_leaves") || ends_with(*pn, "_log") ||
                *pn == "snow" || *pn == "snow_block" || *pn == "vine" || *pn == "glow_lichen") {
                continue;
            }
        }
        return false;
    }
    return true;
}

bool is_surface_wander_reason(const std::string& r) {
    return r == "log" || ends_with(r, "_log") || r == "planks" ||
           r == "apple" || r == "sapling" || ends_with(r, "_sapling") ||
           r == "leaves" || ends_with(r, "_leaves") ||
           r == "cow" || r == "pig" || r == "sheep" || r == "chicken" || r == "rabbit" ||
           r.find(u8"放置") != std::string::npos;
}

static inline void player_vanilla_rot(float& vyaw, float& vpitch) {
    vyaw = 180.0f - g_player.yaw * (180.0f / (float)PI_D);
    vpitch = -g_player.pitch * (180.0f / (float)PI_D);
}

bool find_surface_escape_goal(AltoContext& ctx, int& gx, int& gy, int& gz) {
    int px = (int)std::floor(g_player.x);
    int py = (int)std::floor(g_player.y);
    int pz = (int)std::floor(g_player.z);
    bool found = false;
    double best_sc = 1e18;
    for (int dy = 2; dy <= 32; dy++) {
        int y = py + dy;
        for (int dx = -26; dx <= 26; dx += 2) {
            for (int dz = -26; dz <= 26; dz += 2) {
                int x = px + dx, z = pz + dz;
                if (!is_block_passable_for_place(x, y, z) || !is_block_passable_for_place(x, y + 1, z) ||
                    !is_block_solid_support(x, y - 1, z)) {
                    continue;
                }
                if (!is_under_open_sky(x, y, z)) continue;
                double sc = std::hypot((double)dx, (double)dz) + std::fabs((double)dy) * 1.2;
                if (sc < best_sc) {
                    best_sc = sc;
                    gx = x; gy = y; gz = z;
                    found = true;
                }
            }
        }
    }
    if (found) return true;
    if (!ctx.wander_heading_init) {
        ctx.wander_heading = (double)((ctx.wander_angle_seed++ * 53) % 360) * PI_D / 180.0;
        ctx.wander_heading_init = true;
    }
    gx = px + (int)std::round(std::cos(ctx.wander_heading) * 18.0);
    gz = pz + (int)std::round(std::sin(ctx.wander_heading) * 18.0);
    gy = std::min(py + 18, 70);
    return true;
}

int pickaxe_tier(const std::string& n) {
    if (n == "wooden_pickaxe") return 1;
    if (n == "stone_pickaxe") return 2;
    if (n == "iron_pickaxe" || n == "golden_pickaxe") return 2 + (n == "iron_pickaxe" ? 1 : 0);
    if (n == "diamond_pickaxe" || n == "netherite_pickaxe") return 4;
    return 0;
}

int item_max_stack_size(int item_id) {
    if (item_id <= 0) return 64;
    std::string n = AltoContext::item_name_of(item_id);
    if (n.empty()) return 64;
    if (ends_with(n, "_pickaxe") || ends_with(n, "_axe") || ends_with(n, "_shovel") ||
        ends_with(n, "_hoe") || ends_with(n, "_sword") || ends_with(n, "_spear") ||
        n == "bow" || n == "crossbow" || n == "trident" || n == "mace" ||
        n == "shield" || n == "fishing_rod" || n == "flint_and_steel" ||
        n == "shears" || n == "brush" || n == "spyglass" || n == "elytra" ||
        n == "carrot_on_a_stick" || n == "warped_fungus_on_a_stick" ||
        ends_with(n, "_helmet") || ends_with(n, "_chestplate") ||
        ends_with(n, "_leggings") || ends_with(n, "_boots") ||
        ends_with(n, "_horse_armor") || n == "turtle_shell" || n == "wolf_armor" ||
        ends_with(n, "_bed") || ends_with(n, "_boat") || ends_with(n, "_raft") ||
        n == "minecart" || ends_with(n, "_minecart") || ends_with(n, "_bucket") ||
        n == "saddle" || n == "potion" || n == "splash_potion" || n == "lingering_potion" ||
        n == "enchanted_book" || n == "writable_book" || n == "totem_of_undying" ||
        n == "cake" || n == "mushroom_stew" || n == "rabbit_stew" ||
        n == "beetroot_soup" || n == "suspicious_stew" ||
        ends_with(n, "_shulker_box") || n == "shulker_box" ||
        n.rfind("music_disc_", 0) == 0 || n == "goat_horn" || n == "bundle") {
        return 1;
    }
    if (n == "bucket" || n == "egg" || n == "snowball" || n == "ender_pearl" ||
        n == "honey_bottle" || ends_with(n, "_sign") || ends_with(n, "_hanging_sign") ||
        n == "armor_stand" || n == "written_book" || ends_with(n, "_banner")) {
        return 16;
    }
    return 64;
}

double edible_points_for_name(const std::string& n) {
    if (n == "cooked_beef" || n == "cooked_porkchop") return 8.0;
    if (n == "cooked_mutton" || n == "cooked_chicken" || n == "cooked_salmon") return 6.0;
    if (n == "cooked_rabbit" || n == "cooked_cod" || n == "baked_potato" || n == "bread") return 5.0;
    if (n == "golden_carrot") return 6.0;
    if (n == "apple" || n == "golden_apple" || n == "enchanted_golden_apple" || n == "carrot") return 4.0;
    if (n == "beef" || n == "porkchop" || n == "rabbit") return 3.0;
    if (n == "mutton" || n == "chicken" || n == "cod" || n == "salmon" || n == "melon_slice" || n == "sweet_berries") return 2.0;
    return 0.0;
}

double cooked_potential_points_for_name(const std::string& n) {
    if (n == "beef" || n == "porkchop") return 8.0;
    if (n == "mutton" || n == "chicken" || n == "salmon") return 6.0;
    if (n == "rabbit" || n == "cod") return 5.0;
    return edible_points_for_name(n);
}

bool match_block_in_list(const std::string& bn, const std::vector<std::string>& list) {
    for (const auto& x : list) {
        if (bn == x) return true;
    }
    return false;
}

void active_inv_slice(const SlotItem*& slots, int& lo, int& hi) {
    int cid = g_client.open_container_id.load();
    int ctype = g_client.open_container_type.load();
    slots = g_client.player_slots.data();
    lo = 9; hi = 44;
    if (cid > 0 && ctype == 12 && g_client.open_container_slots.size() >= 46) {
        slots = g_client.open_container_slots.data(); lo = 10; hi = 45;
    } else if (cid > 0 && ctype == 14 && g_client.open_container_slots.size() >= 39) {
        slots = g_client.open_container_slots.data(); lo = 3; hi = 38;
    }
}

int choose_interact_face(int bx, int by, int bz, float& cx, float& cy, float& cz) {
    RaycastResult ray = g_player.raycast(g_world, g_blockdata, 4.5);
    if (ray.hit && ray.bx == bx && ray.by == by && ray.bz == bz) {
        cx = std::clamp(ray.hit_x - (float)bx, 0.05f, 0.95f);
        cy = std::clamp(ray.hit_y - (float)by, 0.05f, 0.95f);
        cz = std::clamp(ray.hit_z - (float)bz, 0.05f, 0.95f);
        return ray.face;
    }
    double ex = g_player.x - ((double)bx + 0.5);
    double ey = (g_player.y + g_player.eye_height) - ((double)by + 0.5);
    double ez = g_player.z - ((double)bz + 0.5);
    int best_face = -1;
    double best_dot = -1e18;
    for (int f = 0; f < 6; f++) {
        int dx = 0, dy = 0, dz = 0;
        ChunkMesher::get_dir_delta(f, dx, dy, dz);
        if (!is_block_passable_for_place(bx + dx, by + dy, bz + dz)) continue;
        double dot = ex * (double)dx + ey * (double)dy + ez * (double)dz;
        if (dot > best_dot) {
            best_dot = dot;
            best_face = f;
        }
    }
    if (best_face >= 0) {
        int dx = 0, dy = 0, dz = 0;
        ChunkMesher::get_dir_delta(best_face, dx, dy, dz);
        cx = std::clamp(0.5f + 0.5f * (float)dx, 0.0f, 1.0f);
        cy = std::clamp(0.5f + 0.5f * (float)dy, 0.0f, 1.0f);
        cz = std::clamp(0.5f + 0.5f * (float)dz, 0.0f, 1.0f);
        return best_face;
    }
    cx = 0.5f; cy = 1.0f; cz = 0.5f;
    return 1;
}

bool is_hotbar_keep_item(const std::string& n, int id) {
    if (n.empty()) return false;
    if (ends_with(n, "_pickaxe") || ends_with(n, "_sword") || ends_with(n, "_axe") ||
        ends_with(n, "_shovel") || ends_with(n, "_hoe") || n == "bow" || n == "crossbow" ||
        n == "shield" || n == "trident" || n == "mace" || n == "water_bucket") {
        return true;
    }
    if (id > 0 && is_food_item(id)) return true;
    return false;
}

} // namespace

// ============================================================================
// AltoContext
// ============================================================================

void AltoContext::reset_all() {
    restore_baritone_break();
    click_queue.clear();
    click_cd = 0;
    click_settle_ticks = 0;
    hotbar_swap_wait_ticks = 0;
    place_aim_ready = false;
    has_placed_table = false;
    has_placed_furnace = false;
    wander_heading_init = false;
    last_break_ticks = 0;
}

void AltoContext::set_baritone_break(bool enable_break) {
    if (enable_break) {
        if (!baritone_break_overridden) {
            baritone_break_overridden = true;
            baritone_break_saved = g_settings.baritone_break;
        }
        g_settings.baritone_break = true;
        if (!baritone_place_overridden) {
            baritone_place_overridden = true;
            baritone_place_saved = g_settings.baritone_place;
        }
        g_settings.baritone_place = true;
    } else {
        restore_baritone_break();
    }
}

void AltoContext::restore_baritone_break() {
    if (baritone_break_overridden) {
        g_settings.baritone_break = baritone_break_saved;
        baritone_break_overridden = false;
    }
    if (baritone_place_overridden) {
        g_settings.baritone_place = baritone_place_saved;
        baritone_place_overridden = false;
    }
}

void AltoContext::clear_controls() {
    if (kw) *kw = false;
    if (ks) *ks = false;
    if (ka) *ka = false;
    if (kd) *kd = false;
    if (ksp) *ksp = false;
    if (ksh) *ksh = false;
    if (kct) *kct = false;
    if (bot_mine) *bot_mine = false;
}

int AltoContext::item_id_of(const std::string& name) {
    for (int i = 1; i < (int)g_item_names.size(); i++) {
        if (g_item_names[i] == name) return i;
    }
    return 0;
}

std::string AltoContext::item_name_of(int id) {
    if (id > 0 && id < (int)g_item_names.size()) return g_item_names[id];
    return "";
}

bool AltoContext::matches_key(const std::string& item_name, const std::string& key) {
    if (item_name.empty() || key.empty()) return false;
    if (item_name == key) return true;
    if (const auto* e = altoclef_cat::find(key)) {
        for (const auto& m : e->item_matches) {
            if (item_name == m) return true;
        }
    }
    return false;
}

int AltoContext::count_item_key(const std::string& key) const {
    if (key.empty()) return 0;
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    const SlotItem* slots = nullptr; int lo = 9, hi = 44;
    active_inv_slice(slots, lo, hi);
    int total = 0;
    for (int s = lo; s <= hi; s++) {
        const SlotItem& it = slots[s];
        if (it.id <= 0 || it.count <= 0) continue;
        if (matches_key(item_name_of(it.id), key)) total += it.count;
    }
    return total;
}

int AltoContext::pull_to_hotbar(const std::function<bool(const std::string&, int)>& pred) {
    int inv_s = -1, dst_hb = -1;
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    int cur_s = g_player.selected_slot;
    if (cur_s >= 0 && cur_s < 9) {
        const SlotItem& cur = g_client.player_slots[36 + cur_s];
        if (cur.id > 0 && cur.count > 0 && pred(item_name_of(cur.id), cur.count)) return cur_s;
    }
    for (int s = 0; s < 9; s++) {
        const SlotItem& it = g_client.player_slots[36 + s];
        if (it.id > 0 && it.count > 0 && pred(item_name_of(it.id), it.count)) return s;
    }
    if (g_client.open_container_id.load() != 0) return -1;
    if (g_client.carried_item.id > 0 && g_client.carried_item.count > 0) return -1;
    for (int s = 9; s <= 35; s++) {
        const SlotItem& it = g_client.player_slots[s];
        if (it.id > 0 && it.count > 0 && pred(item_name_of(it.id), it.count)) {
            inv_s = s;
            break;
        }
    }
    if (inv_s < 9) return -1;
    for (int s = 0; s < 9; s++) {
        if (g_client.player_slots[36 + s].id <= 0 || g_client.player_slots[36 + s].count <= 0) {
            dst_hb = s;
            break;
        }
    }
    if (dst_hb < 0) {
        static const int kPreferOrder[9] = {7, 6, 5, 4, 3, 2, 1, 0, 8};
        for (int s : kPreferOrder) {
            const SlotItem& it = g_client.player_slots[36 + s];
            if (!is_hotbar_keep_item(item_name_of(it.id), it.id)) {
                dst_hb = s;
                break;
            }
        }
        if (dst_hb < 0) dst_hb = 7;
    }
    int to_slot = 36 + dst_hb;
    SlotItem src = g_client.player_slots[inv_s];
    SlotItem dst = g_client.player_slots[to_slot];
    int stateId = g_client.player_state_id.load();
    // Use 3 standard Pickup clicks (mode=0) instead of Swap (mode=2) so servers without full non-empty Swap work cleanly
    g_client.player_slots[inv_s] = {0, 0};
    g_client.carried_item = src;
    g_client.send_container_click(0, stateId, inv_s, 0, 0, src, {{(short)inv_s, {0, 0}}});

    g_client.player_slots[to_slot] = src;
    g_client.carried_item = dst;
    g_client.send_container_click(0, stateId, to_slot, 0, 0, dst, {{(short)to_slot, src}});

    if (dst.id > 0 && dst.count > 0) {
        g_client.player_slots[inv_s] = dst;
        g_client.carried_item = {0, 0};
        g_client.send_container_click(0, stateId, inv_s, 0, 0, {0, 0}, {{(short)inv_s, dst}});
    }
    g_client.carried_version++;
    g_client.flush_out();
    hotbar_swap_wait_ticks = 2;
    return dst_hb;
}

bool AltoContext::has_mining_req(altoclef_cat::MiningReq req) const {
    int need = (int)req;
    if (need <= 0) return true;
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    const SlotItem* slots = nullptr; int lo = 9, hi = 44;
    active_inv_slice(slots, lo, hi);
    int best = 0;
    for (int s = lo; s <= hi; s++) {
        const SlotItem& it = slots[s];
        if (it.id <= 0 || it.count <= 0) continue;
        best = std::max(best, pickaxe_tier(item_name_of(it.id)));
    }
    return best >= need;
}

int AltoContext::equip_best_tool_for_block(const std::string& block_name, bool avoid_shears) {
    if (g_client.gameMode == 1 || block_name.empty()) return g_player.selected_slot;
    int best_slot = -1;
    float best_inc = -1.0f;
    {
        std::lock_guard<std::mutex> l(g_client.slotsMtx);
        for (int s = 9; s <= 44; s++) {
            const SlotItem& it = g_client.player_slots[s];
            std::string iname = (it.id > 0 && it.count > 0) ? item_name_of(it.id) : "";
            if (avoid_shears && iname == "shears") continue;
            float inc = calc_break_progress_per_tick(block_name, iname, true, false);
            if (inc > best_inc || (std::fabs(inc - best_inc) < 1e-6f && s >= 36)) {
                best_inc = inc;
                best_slot = s;
            }
        }
    }
    int hb = -1;
    if (best_slot >= 36 && best_slot <= 44) {
        hb = best_slot - 36;
    } else if (best_slot >= 9 && best_slot <= 35) {
        int target_id = 0;
        {
            std::lock_guard<std::mutex> l(g_client.slotsMtx);
            target_id = g_client.player_slots[best_slot].id;
        }
        hb = pull_to_hotbar([target_id](const std::string& n, int) { return item_id_of(n) == target_id; });
    }
    if (hb >= 0 && hb < 9 && hb != g_player.selected_slot) {
        g_player.selected_slot = hb;
        g_client.send_held_slot(hb);
    }
    return hb >= 0 ? hb : g_player.selected_slot;
}

int AltoContext::count_fuel_units() const {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    const SlotItem* slots = nullptr; int lo = 9, hi = 44;
    active_inv_slice(slots, lo, hi);
    int units = 0;
    for (int s = lo; s <= hi; s++) {
        const SlotItem& it = slots[s];
        if (it.id <= 0 || it.count <= 0) continue;
        std::string n = item_name_of(it.id);
        if (n == "coal" || n == "charcoal") units += it.count * 16;
        else if (n == "blaze_rod") units += it.count * 24;
        else if (n == "stick" || n == "bamboo") units += it.count;
        else if (is_fuel_name(n)) units += it.count * 3;
    }
    return units;
}

double AltoContext::edible_food_points() {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    const SlotItem* slots = nullptr; int lo = 9, hi = 44;
    active_inv_slice(slots, lo, hi);
    double ed = 0.0;
    for (int s = lo; s <= hi; s++) {
        const SlotItem& it = slots[s];
        if (it.id <= 0 || it.count <= 0) continue;
        ed += edible_points_for_name(item_name_of(it.id)) * it.count;
    }
    return ed;
}

double AltoContext::potential_food_points() {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    const SlotItem* slots = nullptr; int lo = 9, hi = 44;
    active_inv_slice(slots, lo, hi);
    double pot = 0.0;
    for (int s = lo; s <= hi; s++) {
        const SlotItem& it = slots[s];
        if (it.id <= 0 || it.count <= 0) continue;
        pot += cooked_potential_points_for_name(item_name_of(it.id)) * it.count;
    }
    return pot;
}

int AltoContext::count_raw_meat() {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    const SlotItem* slots = nullptr; int lo = 9, hi = 44;
    active_inv_slice(slots, lo, hi);
    int c = 0;
    for (int s = lo; s <= hi; s++) {
        const SlotItem& it = slots[s];
        if (it.id > 0 && it.count > 0 && is_raw_meat_name(item_name_of(it.id))) c += it.count;
    }
    return c;
}

int AltoContext::count_cooked_meat() {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    const SlotItem* slots = nullptr; int lo = 9, hi = 44;
    active_inv_slice(slots, lo, hi);
    int c = 0;
    for (int s = lo; s <= hi; s++) {
        const SlotItem& it = slots[s];
        if (it.id > 0 && it.count > 0 && is_cooked_meat_name(item_name_of(it.id))) c += it.count;
    }
    return c;
}

int AltoContext::count_shelter_blocks() {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    const SlotItem* slots = nullptr; int lo = 9, hi = 44;
    active_inv_slice(slots, lo, hi);
    int c = 0;
    for (int s = lo; s <= hi; s++) {
        const SlotItem& it = slots[s];
        if (it.id > 0 && it.count > 0 && is_shelter_block_name(item_name_of(it.id))) c += it.count;
    }
    return c;
}

bool AltoContext::aim_at(double tx, double ty, double tz, float max_step) {
    double dx = tx - g_player.x;
    double dy = ty - (g_player.y + g_player.eye_height);
    double dz = tz - g_player.z;
    double hd = std::hypot(dx, dz);
    float tyaw = (float)std::atan2(-dx, -dz);
    float tpitch = (float)std::atan2(dy, std::max(0.001, hd));
    float dyaw = tyaw - g_player.yaw;
    while (dyaw > (float)PI_D) dyaw -= (float)(2.0 * PI_D);
    while (dyaw < -(float)PI_D) dyaw += (float)(2.0 * PI_D);
    float dpitch = tpitch - g_player.pitch;
    g_player.yaw += std::clamp(dyaw, -max_step, max_step);
    g_player.pitch = std::clamp(g_player.pitch + std::clamp(dpitch, -max_step, max_step), -1.55f, 1.55f);
    return (std::fabs(dyaw) < 0.14f && std::fabs(dpitch) < 0.14f);
}

bool AltoContext::walk_toward(double tx, double tz, bool sprint, bool allow_jump) {
    double d = std::hypot(tx - g_player.x, tz - g_player.z);
    if (d < 0.16) return true;
    aim_at(tx, g_player.y + g_player.eye_height * 0.9, tz, 0.95f);
    if (kw) *kw = true;
    if (ks) *ks = false;
    if (ka) *ka = false;
    if (kd) *kd = false;
    if (kct) *kct = sprint && d > 1.8;
    if (ksp) *ksp = allow_jump && g_player.on_ground && g_player.h_collision;
    return false;
}

bool AltoContext::navigate_baritone_to(int bx, int by, int bz, bool has_y, bool allow_break) {
    set_baritone_break(allow_break || baritone_break_saved);
    bool need_start = !g_baritone.is_running() ||
                      g_baritone.goal_x != bx || g_baritone.goal_z != bz ||
                      (has_y && (g_baritone.goal_mode != BaritonePathfinder::GOAL_BLOCK || g_baritone.goal_y != by)) ||
                      (!has_y && g_baritone.goal_mode != BaritonePathfinder::GOAL_XZ);
    if (need_start) {
        plan_and_start_baritone(bx, by, bz, has_y);
        return true;
    }
    return false;
}

bool AltoContext::navigate_near_block(int bx, int by, int bz, bool allow_break_if_blocked) {
    // Hysteresis: keep current adjacent/under-canopy standing goal if it is still valid & within reach of (bx,by,bz)
    if (g_baritone.is_running() && g_baritone.goal_mode == BaritonePathfinder::GOAL_BLOCK) {
        int cgx = g_baritone.goal_x, cgy = g_baritone.goal_y, cgz = g_baritone.goal_z;
        if (std::abs(cgx - bx) <= 1 && std::abs(cgz - bz) <= 1 &&
            (cgx != bx || cgz != bz || cgy <= by - 2) &&
            cgy >= by - 4 && cgy <= by + 2 &&
            is_block_passable_for_place(cgx, cgy, cgz) &&
            is_block_passable_for_place(cgx, cgy + 1, cgz) &&
            is_block_solid_support(cgx, cgy - 1, cgz)) {
            double rdx = (double)bx - (double)cgx;
            double rdy = ((double)by + 0.5) - ((double)cgy + g_player.eye_height);
            double rdz = (double)bz - (double)cgz;
            if (rdx * rdx + rdy * rdy + rdz * rdz <= 4.15 * 4.15) {
                set_baritone_break(allow_break_if_blocked || baritone_break_saved);
                return false;
            }
        }
    }

    int cur_px = (int)std::floor(g_player.x);
    int cur_py = (int)std::floor(g_player.y + 0.15);
    int cur_pz = (int)std::floor(g_player.z);
    int gx = bx, gy = by, gz = bz;
    bool found_stand = false;
    double best_nd = 1e9;
    const int nd[9][2] = {{0,0}, {1,0}, {-1,0}, {0,1}, {0,-1}, {1,1}, {-1,-1}, {1,-1}, {-1,1}};
    for (int i = 0; i < 9; i++) {
        for (int dy = -4; dy <= 2; dy++) {
            if (i == 0 && dy > -2) continue; // may stand directly under a canopy leaf, never inside it
            int ax = bx + nd[i][0], ay = by + dy, az = bz + nd[i][1];
            if (ax == cur_px && ay == cur_py && az == cur_pz) continue;
            if (!is_block_passable_for_place(ax, ay, az) || !is_block_passable_for_place(ax, ay + 1, az) ||
                !is_block_solid_support(ax, ay - 1, az)) {
                continue;
            }
            double rdx = (double)bx - (double)ax;
            double rdy = ((double)by + 0.5) - ((double)ay + g_player.eye_height);
            double rdz = (double)bz - (double)az;
            if (rdx * rdx + rdy * rdy + rdz * rdz > 4.15 * 4.15) continue;
            double d = std::hypot((double)ax + 0.5 - g_player.x, (double)az + 0.5 - g_player.z) +
                       std::fabs((double)ay - g_player.y) * 1.5;
            if (d < best_nd) { best_nd = d; gx = ax; gy = ay; gz = az; found_stand = true; }
        }
    }
    if (found_stand) {
        return navigate_baritone_to(gx, gy, gz, true, allow_break_if_blocked);
    }
    return navigate_baritone_to(bx, by, bz, true, allow_break_if_blocked);
}

bool AltoContext::try_aimed_place(int px, int py, int pz, int slot_hint, bool optimistic_world_set) {
    if (slot_hint < 0 || slot_hint >= 9) return false;
    if (!is_block_passable_for_place(px, py, pz)) {
        place_aim_ready = false;
        return true;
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
    if (g_player.selected_slot != slot_hint) {
        g_player.selected_slot = slot_hint;
        g_client.send_held_slot(slot_hint);
    }
    const int face_order[6] = { 1, 2, 3, 4, 5, 0 };
    int best_nx = 0, best_ny = 0, best_nz = 0, best_face = -1;
    double best_cx = 0, best_cy = 0, best_cz = 0;
    for (int fi = 0; fi < 6; fi++) {
        int f = face_order[fi];
        int dx = 0, dy = 0, dz = 0;
        ChunkMesher::get_dir_delta(f, dx, dy, dz);
        int nx = px - dx, ny = py - dy, nz = pz - dz;
        if (!is_block_solid_support(nx, ny, nz)) continue;
        best_nx = nx; best_ny = ny; best_nz = nz; best_face = f;
        best_cx = (double)nx + 0.5 + 0.49 * (double)dx;
        best_cy = (double)ny + 0.5 + 0.49 * (double)dy;
        best_cz = (double)nz + 0.5 + 0.49 * (double)dz;
        break;
    }
    if (best_face < 0) return false;
    bool sup_interactable = Player::is_interactable_block(g_blockdata, g_world.get(best_nx, best_ny, best_nz));
    if (sup_interactable && ksh) {
        *ksh = true;
    }
    bool aimed = aim_at(best_cx, best_cy, best_cz, 1.5f);
    if (hotbar_swap_wait_ticks > 0) {
        hotbar_swap_wait_ticks--;
        if (aimed) {
            place_aim_ready = true;
            place_aim_x = px; place_aim_y = py; place_aim_z = pz;
        }
        return false;
    }
    if (!place_aim_ready || place_aim_x != px || place_aim_y != py || place_aim_z != pz) {
        if (aimed) {
            place_aim_ready = true;
            place_aim_x = px; place_aim_y = py; place_aim_z = pz;
        }
        return false;
    }
    uint16_t place_st = 0;
    {
        std::lock_guard<std::mutex> l(g_client.slotsMtx);
        const SlotItem& it = g_client.player_slots[36 + slot_hint];
        if (it.id > 0 && it.id < (int)g_item_to_state.size()) place_st = g_item_to_state[it.id];
    }
    if (place_st == 0) {
        place_aim_ready = false;
        return false;
    }
    int dx = 0, dy = 0, dz = 0;
    ChunkMesher::get_dir_delta(best_face, dx, dy, dz);
    float fcx = std::clamp(0.5f + 0.5f * (float)dx, 0.0f, 1.0f);
    float fcy = std::clamp(0.5f + 0.5f * (float)dy, 0.0f, 1.0f);
    float fcz = std::clamp(0.5f + 0.5f * (float)dz, 0.0f, 1.0f);
    if (sup_interactable && ksh) *ksh = true;
    g_client.send_place(best_nx, best_ny, best_nz, best_face, fcx, fcy, fcz);
    g_client.send_swing();
    g_hand_swing = 0.001f;
    if (optimistic_world_set && place_st > 0) g_world.set(px, py, pz, place_st);
    place_aim_ready = false;
    return true;
}

bool AltoContext::find_open_spot_near(int& ox, int& oy, int& oz, const std::set<std::tuple<int, int, int>>* skip) {
    int bx = (int)std::floor(g_player.x), by = (int)std::floor(g_player.y + 0.15), bz = (int)std::floor(g_player.z);
    int min_bx = (int)std::floor(g_player.x - g_player.width * 0.5 - 0.05);
    int max_bx = (int)std::floor(g_player.x + g_player.width * 0.5 + 0.05);
    int min_by = (int)std::floor(g_player.y);
    int max_by = (int)std::floor(g_player.y + g_player.height);
    int min_bz = (int)std::floor(g_player.z - g_player.width * 0.5 - 0.05);
    int max_bz = (int)std::floor(g_player.z + g_player.width * 0.5 + 0.05);
    const int offs[12][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}, {1,1}, {-1,-1}, {1,-1}, {-1,1}, {2,0}, {-2,0}, {0,2}, {0,-2}};
    const int dys[4] = {0, 1, -1, -2};
    for (int i = 0; i < 12; i++) {
        for (int dy : dys) {
            int tx = bx + offs[i][0], ty = by + dy, tz = bz + offs[i][1];
            if (skip && skip->count({tx, ty, tz})) continue;
            if (tx >= min_bx && tx <= max_bx && ty >= min_by && ty <= max_by && tz >= min_bz && tz <= max_bz) continue;
            double dx = (double)tx + 0.5 - g_player.x;
            double ddy = (double)ty + 0.5 - (g_player.y + g_player.eye_height);
            double dz = (double)tz + 0.5 - g_player.z;
            if (dx * dx + ddy * ddy + dz * dz > 4.2 * 4.2) continue;
            uint16_t tst = g_world.get(tx, ty, tz);
            if (tst < g_blockdata.nStates && g_blockdata.states[tst].fluid != 0) continue;
            if (is_block_passable_for_place(tx, ty, tz) && is_block_solid_support(tx, ty - 1, tz)) {
                ox = tx; oy = ty; oz = tz;
                return true;
            }
        }
    }
    return false;
}

bool AltoContext::find_nearby_block(const std::string& name, int r, int& ox, int& oy, int& oz, const std::set<std::tuple<int, int, int>>* skip, int dy_lo, int dy_hi) {
    if (name.empty() || g_blockdata.nNames == 0 || g_blockdata.nStates == 0) return false;
    uint32_t target_nid = UINT32_MAX;
    for (uint32_t i = 0; i < g_blockdata.nNames; i++) {
        if (g_blockdata.names[i] == name) { target_nid = i; break; }
    }
    if (target_nid == UINT32_MAX) return false;

    int bx = (int)std::floor(g_player.x), by = (int)std::floor(g_player.y + 0.15), bz = (int)std::floor(g_player.z);
    int x0 = bx - r, x1 = bx + r;
    int z0 = bz - r, z1 = bz + r;
    int y0 = by + dy_lo, y1 = by + dy_hi;
    int min_cx = x0 >> 4, max_cx = x1 >> 4;
    int min_cz = z0 >> 4, max_cz = z1 >> 4;

    struct ChunkSnap {
        int cx, cz, minY, nsec;
        std::shared_ptr<const std::vector<uint16_t>> blocks;
    };
    std::vector<ChunkSnap> snaps;
    snaps.reserve((size_t)((max_cx - min_cx + 1) * (max_cz - min_cz + 1)));
    {
        std::shared_lock<std::shared_mutex> l(g_world.mtx);
        for (int cx = min_cx; cx <= max_cx; cx++) {
            for (int cz = min_cz; cz <= max_cz; cz++) {
                auto it = g_world.chunks.find(World::key(cx, cz));
                if (it != g_world.chunks.end() && it->second && it->second->blocks) {
                    snaps.push_back({cx, cz, it->second->minY, it->second->nsec, it->second->blocks});
                }
            }
        }
    }

    double best_d = 1e9;
    bool found = false;
    for (const auto& cs : snaps) {
        const auto& blks = *cs.blocks;
        int cy_lo = std::max(y0, cs.minY);
        int cy_hi = std::min(y1, cs.minY + cs.nsec * 16 - 1);
        int lx_lo = std::max(0, x0 - cs.cx * 16);
        int lx_hi = std::min(15, x1 - cs.cx * 16);
        int lz_lo = std::max(0, z0 - cs.cz * 16);
        int lz_hi = std::min(15, z1 - cs.cz * 16);
        for (int ty = cy_lo; ty <= cy_hi; ty++) {
            int ry_off = (ty - cs.minY) * 256;
            int dy = ty - by;
            double dy_pen = std::abs(dy) * 0.5;
            for (int lz = lz_lo; lz <= lz_hi; lz++) {
                int tz = cs.cz * 16 + lz;
                int row_off = ry_off + lz * 16;
                int dz = tz - bz;
                for (int lx = lx_lo; lx <= lx_hi; lx++) {
                    uint16_t st = blks[(size_t)(row_off + lx)];
                    if (st == 0 || st >= g_blockdata.nStates) continue;
                    if (g_blockdata.states[st].name != target_nid) continue;
                    int tx = cs.cx * 16 + lx;
                    if (skip && skip->count({tx, ty, tz})) continue;
                    int dx = tx - bx;
                    double d = std::hypot((double)dx, (double)dz) + dy_pen;
                    if (d < best_d) {
                        best_d = d; ox = tx; oy = ty; oz = tz; found = true;
                    }
                }
            }
        }
    }
    return found;
}

bool AltoContext::step_click_queue() {
    if (click_queue.empty()) return false;
    if (click_cd > 0) { click_cd--; return true; }
    AltoClickOp op = click_queue.front();
    int cur_cid = g_client.open_container_id.load();
    if (op.cid == 0 && cur_cid > 0) {
        g_client.send_close_container(cur_cid);
        click_cd = 2;
        return true;
    }
    int cid = (op.cid < 0) ? cur_cid : op.cid;
    if (cid > 0 && cid != cur_cid) {
        click_queue.clear();
        return false;
    }

    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    SlotItem* slots = (cid == 0) ? g_client.player_slots.data() : g_client.open_container_slots.data();
    int slots_n = (cid == 0) ? (int)g_client.player_slots.size() : (int)g_client.open_container_slots.size();
    if (op.slot < 0 || op.slot >= slots_n) {
        click_queue.pop_front();
        click_cd = 2;
        return true;
    }
    if (op.take_output && (slots[op.slot].id <= 0 || slots[op.slot].count <= 0)) {
        if (++click_settle_ticks > 18) {
            click_queue.clear();
            click_settle_ticks = 0;
            return false;
        }
        click_cd = 1;
        return true;
    }
    click_settle_ticks = 0;
    click_queue.pop_front();

    int stateId = (cid == 0) ? g_client.player_state_id.load() : g_client.open_container_state_id.load();
    std::vector<std::pair<short, SlotItem>> changed;
    SlotItem& target = slots[op.slot];
    SlotItem& carried = g_client.carried_item;

    if (op.take_output && op.mode == 0 && op.button == 0) {
        if (target.id > 0 && target.count > 0) {
            int max_st = item_max_stack_size(target.id);
            bool took = false;
            if (carried.id == 0) {
                carried = target;
                target = {0, 0};
                took = true;
            } else if (max_st > 1 && carried.id == target.id && carried.count + target.count <= max_st) {
                carried.count += target.count;
                target = {0, 0};
                took = true;
            }
            if (took) {
                changed.push_back({(short)op.slot, target});
                if (op.slot == 0) {
                    int grid_max = (cid == 0) ? 4 : 9;
                    for (int cs = 1; cs <= grid_max && cs < slots_n; cs++) {
                        if (slots[cs].count > 0) {
                            slots[cs].count--;
                            if (slots[cs].count == 0) slots[cs].id = 0;
                            changed.push_back({(short)cs, slots[cs]});
                        }
                    }
                }
            }
        }
    } else if (op.mode == 0 && op.button == 1) {
        if (carried.id > 0 && carried.count > 0) {
            int max_st = item_max_stack_size(carried.id);
            if (target.id == 0 || target.count == 0) {
                target = {carried.id, 1};
                carried.count--;
                if (carried.count <= 0) carried = {0, 0};
                changed.push_back({(short)op.slot, target});
            } else if (target.id == carried.id && target.count < max_st) {
                target.count++;
                carried.count--;
                if (carried.count <= 0) carried = {0, 0};
                changed.push_back({(short)op.slot, target});
            }
        }
    } else if (op.mode == 0 && op.button == 0) {
        if (carried.id == 0 || carried.count == 0) {
            if (target.id > 0 && target.count > 0) {
                carried = target;
                target = {0, 0};
                changed.push_back({(short)op.slot, target});
            }
        } else if (target.id == 0 || target.count == 0) {
            target = carried;
            carried = {0, 0};
            changed.push_back({(short)op.slot, target});
        } else if (target.id == carried.id) {
            int max_st = item_max_stack_size(carried.id);
            if (max_st > 1 && target.count < max_st) {
                int add = std::min(max_st - target.count, carried.count);
                target.count += add;
                carried.count -= add;
                if (carried.count <= 0) carried = {0, 0};
            } else {
                SlotItem tmp = target;
                target = carried;
                carried = tmp;
            }
            changed.push_back({(short)op.slot, target});
        } else {
            SlotItem tmp = target;
            target = carried;
            carried = tmp;
            changed.push_back({(short)op.slot, target});
        }
    } else if (op.mode == 4) {
        if (target.id > 0 && target.count > 0) {
            if (op.button == 1) {
                target = {0, 0};
            } else {
                target.count--;
                if (target.count <= 0) target = {0, 0};
            }
            changed.push_back({(short)op.slot, target});
        }
    }
    if (cid > 0) g_client.sync_open_container_to_player_locked();
    g_client.send_container_click(cid, stateId, op.slot, op.button, op.mode, carried, changed);
    click_cd = 3;
    return true;
}

// ============================================================================
// AltoTask base lifecycle (port of Task.java)
// ============================================================================

void AltoTask::tick(AltoContext& ctx) {
    if (first_) {
        active_ = true;
        stopped_ = false;
        first_ = false;
        on_start(ctx);
    }
    if (stopped_) return;

    std::shared_ptr<AltoTask> next_sub = on_tick(ctx);
    if (next_sub) {
        if (!sub_ || !next_sub->is_equal(sub_.get())) {
            if (sub_) sub_->stop(ctx);
            sub_ = next_sub;
        }
        sub_->tick(ctx);
    } else if (sub_) {
        sub_->stop(ctx);
        sub_.reset();
    }
}

void AltoTask::stop(AltoContext& ctx) {
    if (!active_) return;
    if (!first_) on_stop(ctx);
    if (sub_ && sub_->is_active()) sub_->stop(ctx);
    sub_.reset();
    first_ = true;
    active_ = false;
    stopped_ = true;
}

void AltoTask::collect_stack(std::vector<std::string>& out) const {
    out.push_back(debug_state_.empty() ? debug_name() : debug_state_);
    if (sub_) sub_->collect_stack(out);
}

// ============================================================================
// Concrete Tasks
// ============================================================================

namespace {

template <typename SlotsContainer>
int find_empty_inv_slot(const SlotsContainer& slots, int inv_lo, int inv_hi, int match_id = 0, int needed_add = 1) {
    if (match_id > 0) {
        int max_st = item_max_stack_size(match_id);
        if (max_st > 1) {
            for (int s = inv_lo; s <= inv_hi && s < (int)slots.size(); s++) {
                if (slots[s].id == match_id && slots[s].count > 0 && slots[s].count + needed_add <= max_st) return s;
            }
        }
    }
    for (int s = inv_lo; s <= inv_hi && s < (int)slots.size(); s++) {
        if (slots[s].id == 0 || slots[s].count == 0) return s;
    }
    return -1;
}

template <typename SlotsContainer>
int find_junk_drop_slot(const SlotsContainer& slots, int inv_lo, int inv_hi, const altoclef_cat::Entry* entry) {
    auto needed_by_recipe = [&](const std::string& nm) -> bool {
        if (nm == entry->name || AltoContext::matches_key(nm, entry->name)) return true;
        for (int gi = 0; gi < 9; gi++) {
            const std::string& rk = entry->recipe_slots[gi];
            if (!rk.empty() && AltoContext::matches_key(nm, rk)) return true;
        }
        return false;
    };
    int cobble_total = 0;
    for (int s = inv_lo; s <= inv_hi && s < (int)slots.size(); s++) {
        if (slots[s].id > 0 && slots[s].count > 0 && AltoContext::item_name_of(slots[s].id) == "cobblestone") {
            cobble_total += slots[s].count;
        }
    }
    static const char* kJunk[] = {
        "wheat_seeds", "rotten_flesh", "poisonous_potato", "dirt", "gravel",
        "andesite", "diorite", "granite", "tuff", "netherrack"
    };
    for (const char* jn : kJunk) {
        if (needed_by_recipe(jn)) continue;
        for (int s = inv_lo; s <= inv_hi && s < (int)slots.size(); s++) {
            if (slots[s].id > 0 && slots[s].count > 0 && AltoContext::item_name_of(slots[s].id) == jn) {
                return s;
            }
        }
    }
    if (cobble_total > 24 && !needed_by_recipe("cobblestone")) {
        for (int s = inv_lo; s <= inv_hi && s < (int)slots.size(); s++) {
            if (slots[s].id > 0 && slots[s].count > 0 && AltoContext::item_name_of(slots[s].id) == "cobblestone") {
                return s;
            }
        }
    }
    return -1;
}

bool queue_grid_recipe(AltoContext& ctx, int cid, const altoclef_cat::Entry* entry) {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    int inv_lo = (cid == 0) ? 9 : 10;
    int inv_hi = (cid == 0) ? 44 : 45;
    int grid_count = (cid == 0) ? 4 : 9;
    SlotItem* slots = (cid == 0) ? g_client.player_slots.data() : g_client.open_container_slots.data();
    int slots_n = (cid == 0) ? (int)g_client.player_slots.size() : (int)g_client.open_container_slots.size();
    if (slots_n <= inv_hi) return false;

    if (g_client.carried_item.id > 0 && g_client.carried_item.count > 0) {
        int es = (cid == 0)
            ? find_empty_inv_slot(g_client.player_slots, inv_lo, inv_hi, g_client.carried_item.id, g_client.carried_item.count)
            : find_empty_inv_slot(g_client.open_container_slots, inv_lo, inv_hi, g_client.carried_item.id, g_client.carried_item.count);
        if (es < inv_lo) {
            int js = (cid == 0)
                ? find_junk_drop_slot(g_client.player_slots, inv_lo, inv_hi, entry)
                : find_junk_drop_slot(g_client.open_container_slots, inv_lo, inv_hi, entry);
            if (js >= inv_lo) {
                ctx.click_queue.clear();
                ctx.click_queue.push_back({cid, js, 1, 4, false});
                return true;
            }
            return false;
        }
        ctx.click_queue.clear();
        ctx.click_queue.push_back({cid, es, 0, 0, false});
        return true;
    }

    for (int gs = 1; gs <= grid_count; gs++) {
        if (slots[gs].id > 0 && slots[gs].count > 0) {
            int es = (cid == 0)
                ? find_empty_inv_slot(g_client.player_slots, inv_lo, inv_hi, slots[gs].id, slots[gs].count)
                : find_empty_inv_slot(g_client.open_container_slots, inv_lo, inv_hi, slots[gs].id, slots[gs].count);
            if (es < inv_lo) {
                int js = (cid == 0)
                    ? find_junk_drop_slot(g_client.player_slots, inv_lo, inv_hi, entry)
                    : find_junk_drop_slot(g_client.open_container_slots, inv_lo, inv_hi, entry);
                if (js >= inv_lo) {
                    ctx.click_queue.clear();
                    ctx.click_queue.push_back({cid, js, 1, 4, false});
                    return true;
                }
                return false;
            }
            ctx.click_queue.clear();
            ctx.click_queue.push_back({cid, gs, 0, 0, false});
            ctx.click_queue.push_back({cid, es, 0, 0, false});
            return true;
        }
    }

    std::vector<int> sim_cnt(slots_n, 0);
    for (int s = 0; s < slots_n; s++) sim_cnt[s] = slots[s].count;

    // Count how many slots each ingredient key needs so we prefer one consistent item ID per key if available
    std::unordered_map<std::string, int> key_freq;
    for (int gi = 0; gi < grid_count; gi++) {
        if (!entry->recipe_slots[gi].empty()) key_freq[entry->recipe_slots[gi]]++;
    }
    std::unordered_map<std::string, int> preferred_id;
    for (const auto& kv : key_freq) {
        std::unordered_map<int, int> id_totals;
        for (int s = inv_lo; s <= inv_hi; s++) {
            if (slots[s].id > 0 && slots[s].count > 0 && AltoContext::matches_key(AltoContext::item_name_of(slots[s].id), kv.first)) {
                id_totals[slots[s].id] += slots[s].count;
            }
        }
        for (const auto& it : id_totals) {
            if (it.second >= kv.second) { preferred_id[kv.first] = it.first; break; }
        }
    }

    ctx.click_queue.clear();
    for (int gi = 0; gi < grid_count; gi++) {
        const std::string& rkey = entry->recipe_slots[gi];
        if (rkey.empty()) continue;
        int pref_id = preferred_id.count(rkey) ? preferred_id[rkey] : 0;
        int src = -1;
        for (int s = inv_hi; s >= inv_lo; s--) {
            if (slots[s].id <= 0 || sim_cnt[s] <= 0) continue;
            if (pref_id > 0) {
                if (slots[s].id == pref_id) { src = s; break; }
            } else if (AltoContext::matches_key(AltoContext::item_name_of(slots[s].id), rkey)) {
                src = s; break;
            }
        }
        if (src < 0) {
            ctx.click_queue.clear();
            return false;
        }
        sim_cnt[src]--;
        int grid_slot = (cid == 0) ? (1 + gi) : (1 + gi);
        ctx.click_queue.push_back({cid, src, 0, 0, false});
        ctx.click_queue.push_back({cid, grid_slot, 1, 0, false});
        if (sim_cnt[src] > 0) ctx.click_queue.push_back({cid, src, 0, 0, false});
    }
    int out_id = AltoContext::item_id_of(entry->name);
    int needed_add = std::max(1, entry->output_count);
    int dst = -1;
    if (cid == 0) dst = find_empty_inv_slot(g_client.player_slots, inv_lo, inv_hi, out_id, needed_add);
    else dst = find_empty_inv_slot(g_client.open_container_slots, inv_lo, inv_hi, out_id, needed_add);
    if (dst < inv_lo) {
        for (int s = inv_lo; s <= inv_hi; s++) {
            if (sim_cnt[s] == 0) { dst = s; break; }
        }
    }
    if (dst < inv_lo) {
        int js = (cid == 0)
            ? find_junk_drop_slot(g_client.player_slots, inv_lo, inv_hi, entry)
            : find_junk_drop_slot(g_client.open_container_slots, inv_lo, inv_hi, entry);
        ctx.click_queue.clear();
        if (js >= inv_lo) {
            ctx.click_queue.push_back({cid, js, 1, 4, false});
            return true;
        }
        return false;
    }
    ctx.click_queue.push_back({cid, 0, 0, 0, true});
    ctx.click_queue.push_back({cid, dst, 0, 0, false});
    return true;
}

class PickupDroppedItemTask : public AltoTask {
public:
    explicit PickupDroppedItemTask(std::string label, double x, double y, double z, int eid = -1)
        : label_(std::move(label)), dx_(x), dy_(y), dz_(z), eid_(eid) {}

    bool is_finished(AltoContext&) const override {
        if (eid_ >= 0) {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            if (g_client.entities.find(eid_) == g_client.entities.end()) return true;
        }
        return std::hypot(dx_ - g_player.x, dz_ - g_player.z) <= 0.75 &&
               std::fabs(dy_ - g_player.y) <= 1.2;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const PickupDroppedItemTask*>(other);
        if (!o) return false;
        if (eid_ >= 0 && o->eid_ >= 0) return o->eid_ == eid_;
        return std::hypot(o->dx_ - dx_, o->dz_ - dz_) < 1.5 &&
               std::fabs(o->dy_ - dy_) < 1.5;
    }
    std::string debug_name() const override { return label_; }

protected:
    void on_start(AltoContext&) override {
        debug_state_ = u8"拾取掉落物";
        ticks_ = 0;
        stuck_walk_ticks_ = 0;
        last_px_ = g_player.x;
        last_pz_ = g_player.z;
    }
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        ticks_++;
        if (eid_ >= 0) {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            auto it = g_client.entities.find(eid_);
            if (it != g_client.entities.end()) {
                dx_ = it->second.x;
                dy_ = it->second.y;
                dz_ = it->second.z;
            }
        }
        double hd = std::hypot(dx_ - g_player.x, dz_ - g_player.z);
        double vdiff = std::fabs(dy_ - g_player.y);
        bool can_direct = (hd <= 3.2 && vdiff <= 1.2 && stuck_walk_ticks_ < 8 &&
                           is_horizontal_line_walkable(g_player.x, g_player.y, g_player.z, dx_, dy_, dz_));
        if (can_direct) {
            double moved = std::hypot(g_player.x - last_px_, g_player.z - last_pz_);
            if (ticks_ > 1 && (g_player.h_collision || moved < 0.025)) {
                stuck_walk_ticks_++;
            } else if (stuck_walk_ticks_ > 0) {
                stuck_walk_ticks_--;
            }
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.restore_baritone_break();
            ctx.walk_toward(dx_, dz_, false, true);
        } else {
            ctx.navigate_baritone_to((int)std::floor(dx_), (int)std::floor(dy_ + 0.1), (int)std::floor(dz_), true, true);
        }
        last_px_ = g_player.x;
        last_pz_ = g_player.z;
        return nullptr;
    }
    void on_stop(AltoContext& ctx) override { ctx.restore_baritone_break(); }

private:
    std::string label_;
    double dx_, dy_, dz_;
    int eid_ = -1;
    int ticks_ = 0;
    int stuck_walk_ticks_ = 0;
    double last_px_ = 0.0, last_pz_ = 0.0;
};

class TimeoutWanderTask : public AltoTask {
public:
    explicit TimeoutWanderTask(std::string reason) : reason_(std::move(reason)) {}
    bool is_finished(AltoContext&) const override { return false; }
    bool is_equal(const AltoTask* other) const override {
        return dynamic_cast<const TimeoutWanderTask*>(other) != nullptr;
    }
    std::string debug_name() const override { return u8"探索寻找 " + reason_; }

protected:
    void choose_next(AltoContext& ctx, bool force_turn) {
        int px = (int)std::floor(g_player.x);
        int py = (int)std::floor(g_player.y);
        int pz = (int)std::floor(g_player.z);
        if (g_client.dimension_kind.load() == 1 && reason_ == "ancient_debris" && py > 22) {
            pick_wander_waypoint(ctx, gx_, gz_, force_turn);
            gy_ = std::max(14, py - 12);
            has_y_ = true;
        } else if (is_surface_wander_reason(reason_) && !is_under_open_sky(px, py, pz)) {
            if (force_turn) {
                if (!ctx.wander_heading_init) {
                    ctx.wander_heading = (double)((ctx.wander_angle_seed++ * 53) % 360) * PI_D / 180.0;
                    ctx.wander_heading_init = true;
                }
                ctx.wander_heading += 75.0 * PI_D / 180.0;
            }
            find_surface_escape_goal(ctx, gx_, gy_, gz_);
            has_y_ = true;
        } else {
            pick_wander_waypoint(ctx, gx_, gz_, force_turn);
            gy_ = py;
            has_y_ = false;
        }
    }

    void on_start(AltoContext& ctx) override {
        ticks_ = 0;
        start_x_ = g_player.x;
        start_z_ = g_player.z;
        seen_fail_seq_ = g_baritone.fail_seq;
        choose_next(ctx, false);
        debug_state_ = u8"探索 " + reason_;
    }
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        ticks_++;
        bool failed = (g_baritone.fail_seq != seen_fail_seq_);
        double dist_goal = has_y_
            ? std::sqrt(std::pow((double)gx_ - g_player.x, 2) + std::pow((double)gy_ - g_player.y, 2) + std::pow((double)gz_ - g_player.z, 2))
            : std::hypot((double)gx_ - g_player.x, (double)gz_ - g_player.z);
        if (dist_goal < 5.0) {
            start_x_ = g_player.x;
            start_z_ = g_player.z;
            ticks_ = 0;
            seen_fail_seq_ = g_baritone.fail_seq;
            choose_next(ctx, false);
        } else if (failed || ticks_ > 220) {
            bool made_prog = (std::hypot(g_player.x - start_x_, g_player.z - start_z_) >= 8.0) ||
                             (has_y_ && g_player.y > (double)gy_ - 14.0);
            start_x_ = g_player.x;
            start_z_ = g_player.z;
            ticks_ = 0;
            seen_fail_seq_ = g_baritone.fail_seq;
            choose_next(ctx, !made_prog || failed);
        }
        ctx.navigate_baritone_to(gx_, gy_, gz_, has_y_, true);
        return nullptr;
    }
    void on_stop(AltoContext& ctx) override { ctx.restore_baritone_break(); }

private:
    std::string reason_;
    int gx_ = 0, gy_ = 64, gz_ = 0, ticks_ = 0;
    bool has_y_ = false;
    double start_x_ = 0.0, start_z_ = 0.0;
    uint64_t seen_fail_seq_ = 0;
};

class SatisfyMiningRequirementTask : public AltoTask {
public:
    explicit SatisfyMiningRequirementTask(altoclef_cat::MiningReq req) : req_(req) {}
    bool is_finished(AltoContext& ctx) const override { return ctx.has_mining_req(req_); }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const SatisfyMiningRequirementTask*>(other);
        return o && o->req_ == req_;
    }
    std::string debug_name() const override { return u8"升级镐等级"; }

protected:
    void on_start(AltoContext&) override {
        switch (req_) {
            case altoclef_cat::MiningReq::WOOD: debug_state_ = u8"合成木镐"; break;
            case altoclef_cat::MiningReq::STONE: debug_state_ = u8"升级石镐"; break;
            case altoclef_cat::MiningReq::IRON: debug_state_ = u8"升级铁镐"; break;
            case altoclef_cat::MiningReq::DIAMOND: debug_state_ = u8"升级钻石镐"; break;
            default: debug_state_ = u8"工具就绪"; break;
        }
    }
    std::shared_ptr<AltoTask> on_tick(AltoContext&) override {
        switch (req_) {
            case altoclef_cat::MiningReq::WOOD: return altoclef_get_item_task("wooden_pickaxe", 1);
            case altoclef_cat::MiningReq::STONE: return altoclef_get_item_task("stone_pickaxe", 1);
            case altoclef_cat::MiningReq::IRON: return altoclef_get_item_task("iron_pickaxe", 1);
            case altoclef_cat::MiningReq::DIAMOND: return altoclef_get_item_task("diamond_pickaxe", 1);
            default: return nullptr;
        }
    }
    void on_stop(AltoContext&) override {}

private:
    altoclef_cat::MiningReq req_;
};

class CollectWaterBucketTask : public AltoTask {
public:
    explicit CollectWaterBucketTask(int count) : count_(count) {}
    bool is_finished(AltoContext& ctx) const override {
        return ctx.count_item_key("water_bucket") >= count_;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const CollectWaterBucketTask*>(other);
        return o && o->count_ == count_;
    }
    std::string debug_name() const override { return u8"装水桶"; }

protected:
    void on_start(AltoContext&) override {
        has_src_ = false;
        aim_ticks_ = 0;
        scoop_cd_ = 0;
        scoop_tries_ = 0;
        rescan_cd_ = 0;
        bad_srcs_.clear();
    }
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (ctx.count_item_key("bucket") < 1) {
            debug_state_ = u8"合成铁桶";
            return altoclef_get_item_task("bucket", 1);
        }
        if (scoop_cd_ > 0) scoop_cd_--;
        int px = (int)std::floor(g_player.x), py = (int)std::floor(g_player.y), pz = (int)std::floor(g_player.z);

        auto is_water_source = [](int x, int y, int z) -> bool {
            uint16_t st = g_world.get(x, y, z);
            return st < g_blockdata.nStates && g_blockdata.states[st].fluid == 1 && g_blockdata.states[st].level == 0;
        };
        if (has_src_ && !is_water_source(wx_, wy_, wz_)) {
            has_src_ = false; aim_ticks_ = 0; scoop_tries_ = 0;
        }
        if (!has_src_ && rescan_cd_ > 0) {
            rescan_cd_--;
            debug_state_ = u8"搜寻水源";
            return std::make_shared<TimeoutWanderTask>("water_bucket");
        }
        if (!has_src_) {
            struct GridSlot {
                int minY = -64, nsec = 0;
                std::shared_ptr<const std::vector<uint16_t>> blocks;
            };
            int radius = 48;
            int x0 = px - radius, x1 = px + radius;
            int z0 = pz - radius, z1 = pz + radius;
            int y0 = std::max(g_world.minY + 4, py - 16);
            int y1 = py + 16;
            int min_cx = (x0 - 2) >> 4, max_cx = (x1 + 2) >> 4;
            int min_cz = (z0 - 2) >> 4, max_cz = (z1 + 2) >> 4;
            int nx = max_cx - min_cx + 1, nz = max_cz - min_cz + 1;
            std::vector<GridSlot> grid((size_t)(nx * nz));
            {
                std::shared_lock<std::shared_mutex> l(g_world.mtx);
                for (int cx = min_cx; cx <= max_cx; cx++) {
                    int oi = (cx - min_cx) * nz;
                    for (int cz = min_cz; cz <= max_cz; cz++) {
                        auto it = g_world.chunks.find(World::key(cx, cz));
                        if (it != g_world.chunks.end() && it->second && it->second->blocks) {
                            GridSlot& gs = grid[(size_t)(oi + (cz - min_cz))];
                            gs.minY = it->second->minY;
                            gs.nsec = it->second->nsec;
                            gs.blocks = it->second->blocks;
                        }
                    }
                }
            }
            auto fget = [&](int x, int y, int z) -> uint16_t {
                int cx = (x >> 4) - min_cx, cz = (z >> 4) - min_cz;
                if ((unsigned)cx >= (unsigned)nx || (unsigned)cz >= (unsigned)nz) return 0;
                const GridSlot& gs = grid[(size_t)(cx * nz + cz)];
                if (!gs.blocks) return 0;
                int ry = y - gs.minY;
                if ((unsigned)ry >= (unsigned)(gs.nsec * 16)) return 0;
                return (*gs.blocks)[(size_t)((ry * 16 + (z & 15)) * 16 + (x & 15))];
            };
            auto fpass = [&](int x, int y, int z) -> bool {
                uint16_t st = fget(x, y, z);
                if (st == 0 || g_blockdata.is_air(st)) return true;
                const Model* m = g_blockdata.model_of(st);
                return !m || (m->flags & 1);
            };
            auto fsolid = [&](int x, int y, int z) -> bool {
                uint16_t st = fget(x, y, z);
                if (st == 0 || g_blockdata.is_air(st)) return false;
                if (st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0) return false;
                const Model* m = g_blockdata.model_of(st);
                return m && !(m->flags & 1);
            };
            double best_sc = 1e18;
            for (int cx = (x0 >> 4); cx <= (x1 >> 4); cx++) {
                int gi_x = (cx - min_cx) * nz;
                int lx_lo = std::max(0, x0 - cx * 16), lx_hi = std::min(15, x1 - cx * 16);
                for (int cz = (z0 >> 4); cz <= (z1 >> 4); cz++) {
                    const GridSlot& gs = grid[(size_t)(gi_x + (cz - min_cz))];
                    if (!gs.blocks) continue;
                    const auto& blks = *gs.blocks;
                    int cy_lo = std::max(y0, gs.minY);
                    int cy_hi = std::min(y1, gs.minY + gs.nsec * 16 - 1);
                    int lz_lo = std::max(0, z0 - cz * 16), lz_hi = std::min(15, z1 - cz * 16);
                    for (int y = cy_lo; y <= cy_hi; y++) {
                        int ry_off = (y - gs.minY) * 256;
                        for (int lz = lz_lo; lz <= lz_hi; lz++) {
                            int z = cz * 16 + lz, row_off = ry_off + lz * 16;
                            for (int lx = lx_lo; lx <= lx_hi; lx++) {
                                uint16_t st = blks[(size_t)(row_off + lx)];
                                if (st == 0 || st >= g_blockdata.nStates) continue;
                                if (g_blockdata.states[st].fluid != 1 || g_blockdata.states[st].level != 0) continue;
                                int x = cx * 16 + lx;
                                if (bad_srcs_.count({x, y, z})) continue;
                                if (!fpass(x, y + 1, z)) continue;
                                uint16_t up_st = fget(x, y + 1, z);
                                if (up_st < g_blockdata.nStates && g_blockdata.states[up_st].fluid != 0) continue;
                                bool has_bank = false;
                                int bx_b = x, by_b = y + 1, bz_b = z;
                                double best_bd = 1e9;
                                for (int dx = -3; dx <= 3; dx++) {
                                    for (int dz = -3; dz <= 3; dz++) {
                                        if (dx == 0 && dz == 0) continue;
                                        if (std::abs(dx) + std::abs(dz) > 4) continue;
                                        for (int dy = -1; dy <= 2; dy++) {
                                            int tx = x + dx, ty = y + dy, tz = z + dz;
                                            if (!fsolid(tx, ty - 1, tz) || !fpass(tx, ty, tz) || !fpass(tx, ty + 1, tz)) continue;
                                            uint16_t fst = fget(tx, ty, tz);
                                            if (fst < g_blockdata.nStates && g_blockdata.states[fst].fluid != 0) continue;
                                            double dd = std::hypot((double)dx, (double)dz) + std::abs(dy) * 0.4;
                                            if (dd < best_bd) { best_bd = dd; bx_b = tx; by_b = ty; bz_b = tz; has_bank = true; }
                                        }
                                    }
                                }
                                if (!has_bank) continue;
                                double sc = std::hypot((double)(x - px), (double)(z - pz)) + std::abs(y - py) * 1.5;
                                if (sc < best_sc) {
                                    best_sc = sc; wx_ = x; wy_ = y; wz_ = z;
                                    sx_ = bx_b; sy_ = by_b; sz_ = bz_b; has_src_ = true;
                                }
                            }
                        }
                    }
                }
            }
            if (!has_src_) {
                rescan_cd_ = 45;
                debug_state_ = u8"搜寻水源";
                return std::make_shared<TimeoutWanderTask>("water_bucket");
            }
        }
        double dist_w = std::sqrt(std::pow(wx_ + 0.5 - g_player.x, 2) +
                                  std::pow(wy_ + 0.5 - (g_player.y + g_player.eye_height), 2) +
                                  std::pow(wz_ + 0.5 - g_player.z, 2));
        if (dist_w > 3.6) {
            aim_ticks_ = 0;
            ctx.navigate_baritone_to(sx_, sy_, sz_, true, true);
            debug_state_ = u8"前往水源装水";
            return nullptr;
        }
        if (ctx.override_controls) *ctx.override_controls = true;
        g_baritone.clear_goal();
        ctx.clear_controls();
        int bslot = ctx.pull_to_hotbar([](const std::string& n, int) { return n == "bucket"; });
        if (bslot < 0) return altoclef_get_item_task("bucket", 1);
        if (g_player.selected_slot != bslot) {
            g_player.selected_slot = bslot;
            g_client.send_held_slot(bslot);
            aim_ticks_ = 0;
            return nullptr;
        }
        if (ctx.hotbar_swap_wait_ticks > 0) {
            ctx.hotbar_swap_wait_ticks--;
            return nullptr;
        }
        bool aimed = ctx.aim_at(wx_ + 0.5, wy_ + 0.5, wz_ + 0.5, 1.5f);
        if (!aimed) { aim_ticks_ = 0; return nullptr; }
        if (++aim_ticks_ < 2 || scoop_cd_ > 0) return nullptr;
        float vyaw = 0.0f, vpitch = 0.0f;
        player_vanilla_rot(vyaw, vpitch);
        g_client.send_use_item(0, vyaw, vpitch);
        g_client.send_swing();
        g_hand_swing = 0.001f;
        scoop_cd_ = 12;
        if (++scoop_tries_ >= 3) {
            bad_srcs_.insert({wx_, wy_, wz_});
            has_src_ = false;
            scoop_tries_ = 0;
        }
        debug_state_ = u8"取水中";
        return nullptr;
    }
    void on_stop(AltoContext& ctx) override { ctx.restore_baritone_break(); }

private:
    int count_;
    bool has_src_ = false;
    int wx_ = 0, wy_ = 0, wz_ = 0;
    int sx_ = 0, sy_ = 0, sz_ = 0;
    int aim_ticks_ = 0, scoop_cd_ = 0, scoop_tries_ = 0, rescan_cd_ = 0;
    std::set<std::tuple<int, int, int>> bad_srcs_;
};

static std::shared_ptr<AltoTask> make_mine_obsidian_task(int count);

class CollectObsidianTask : public AltoTask {
public:
    explicit CollectObsidianTask(int count) : count_(count) {}
    bool is_finished(AltoContext& ctx) const override {
        return ctx.count_item_key("obsidian") >= count_;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const CollectObsidianTask*>(other);
        return o && o->count_ == count_;
    }
    std::string debug_name() const override { return u8"获取黑曜石"; }

protected:
    void on_start(AltoContext&) override {
        scoop_water_pending_ = false;
        cast_wait_ticks_ = 0;
        cast_tries_ = 0;
        has_lava_spot_ = false;
        aim_ticks_ = 0;
        bad_lava_.clear();
    }
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (!ctx.has_mining_req(altoclef_cat::MiningReq::DIAMOND)) {
            debug_state_ = u8"升级钻石镐";
            return std::make_shared<SatisfyMiningRequirementTask>(altoclef_cat::MiningReq::DIAMOND);
        }
        // Scoop back our cast water after adjacent lava turns to obsidian
        if (scoop_water_pending_) {
            if (cast_wait_ticks_ > 0) {
                cast_wait_ticks_--;
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.clear_controls();
                debug_state_ = u8"等待岩浆凝固成黑曜石";
                return nullptr;
            }
            uint16_t wst = g_world.get(pw_x_, pw_y_, pw_z_);
            bool water_still_there = (wst < g_blockdata.nStates && g_blockdata.states[wst].fluid == 1);
            if (!water_still_there || ctx.count_item_key("water_bucket") >= 1 || ++cast_tries_ > 50) {
                scoop_water_pending_ = false;
                cast_tries_ = 0;
                has_lava_spot_ = false;
                aim_ticks_ = 0;
            } else {
                int bslot = ctx.pull_to_hotbar([](const std::string& n, int) { return n == "bucket"; });
                if (bslot >= 0) {
                    if (ctx.override_controls) *ctx.override_controls = true;
                    g_baritone.clear_goal();
                    ctx.clear_controls();
                    if (g_player.selected_slot != bslot) {
                        g_player.selected_slot = bslot;
                        g_client.send_held_slot(bslot);
                        aim_ticks_ = 0;
                        return nullptr;
                    }
                    if (ctx.hotbar_swap_wait_ticks > 0) { ctx.hotbar_swap_wait_ticks--; return nullptr; }
                    if (ctx.aim_at(pw_x_ + 0.5, pw_y_ + 0.5, pw_z_ + 0.5, 1.5f) && ++aim_ticks_ >= 2 && (cast_tries_ % 8 == 1)) {
                        float vyaw = 0.0f, vpitch = 0.0f;
                        player_vanilla_rot(vyaw, vpitch);
                        g_client.send_use_item(0, vyaw, vpitch);
                        g_client.send_swing();
                    }
                }
                debug_state_ = u8"收回浇铸用水";
                return nullptr;
            }
        }
        // Check for natural obsidian or nearby dropped obsidian first
        bool has_obs_drop = false;
        {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            for (const auto& kv : g_client.entities) {
                const Entity& e = kv.second;
                if (e.is_item && e.item.id > 0 && AltoContext::item_name_of(e.item.id) == "obsidian" &&
                    std::hypot(e.x - g_player.x, e.z - g_player.z) <= 18.0) {
                    has_obs_drop = true;
                    break;
                }
            }
        }
        int ox = 0, oy = 0, oz = 0;
        if (has_obs_drop || ctx.find_nearby_block("obsidian", 56, ox, oy, oz, nullptr, g_world.minY + 4 - (int)std::floor(g_player.y), 24)) {
            debug_state_ = u8"挖掘黑曜石";
            return make_mine_obsidian_task(count_);
        }
        // Lava + Water Bucket casting fallback
        if (ctx.count_item_key("water_bucket") < 1) {
            debug_state_ = u8"获取水桶用于浇铸黑曜石";
            return std::make_shared<CollectWaterBucketTask>(1);
        }
        int px = (int)std::floor(g_player.x), py = (int)std::floor(g_player.y), pz = (int)std::floor(g_player.z);
        if (!has_lava_spot_) {
            struct GridSlot {
                int minY = -64, nsec = 0;
                std::shared_ptr<const std::vector<uint16_t>> blocks;
            };
            int radius = 56;
            int x0 = px - radius, x1 = px + radius;
            int z0 = pz - radius, z1 = pz + radius;
            int y0 = std::max(g_world.minY + 4, py - 48);
            int y1 = py + 20;
            int min_cx = (x0 - 2) >> 4, max_cx = (x1 + 2) >> 4;
            int min_cz = (z0 - 2) >> 4, max_cz = (z1 + 2) >> 4;
            int nx = max_cx - min_cx + 1, nz = max_cz - min_cz + 1;
            std::vector<GridSlot> grid((size_t)(nx * nz));
            {
                std::shared_lock<std::shared_mutex> l(g_world.mtx);
                for (int cx = min_cx; cx <= max_cx; cx++) {
                    int oi = (cx - min_cx) * nz;
                    for (int cz = min_cz; cz <= max_cz; cz++) {
                        auto it = g_world.chunks.find(World::key(cx, cz));
                        if (it != g_world.chunks.end() && it->second && it->second->blocks) {
                            GridSlot& gs = grid[(size_t)(oi + (cz - min_cz))];
                            gs.minY = it->second->minY;
                            gs.nsec = it->second->nsec;
                            gs.blocks = it->second->blocks;
                        }
                    }
                }
            }
            auto fget = [&](int x, int y, int z) -> uint16_t {
                int cx = (x >> 4) - min_cx, cz = (z >> 4) - min_cz;
                if ((unsigned)cx >= (unsigned)nx || (unsigned)cz >= (unsigned)nz) return 0;
                const GridSlot& gs = grid[(size_t)(cx * nz + cz)];
                if (!gs.blocks) return 0;
                int ry = y - gs.minY;
                if ((unsigned)ry >= (unsigned)(gs.nsec * 16)) return 0;
                return (*gs.blocks)[(size_t)((ry * 16 + (z & 15)) * 16 + (x & 15))];
            };
            auto fsolid = [&](int x, int y, int z) -> bool {
                uint16_t st = fget(x, y, z);
                if (st == 0 || g_blockdata.is_air(st)) return false;
                if (st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0) return false;
                const Model* m = g_blockdata.model_of(st);
                return m && !(m->flags & 1);
            };
            auto fair = [&](int x, int y, int z) -> bool {
                uint16_t st = fget(x, y, z);
                return st == 0 || g_blockdata.is_air(st);
            };
            double best_sc = 1e18;
            static const int kH4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
            for (int cx = (x0 >> 4); cx <= (x1 >> 4); cx++) {
                int gi_x = (cx - min_cx) * nz;
                int lx_lo = std::max(0, x0 - cx * 16), lx_hi = std::min(15, x1 - cx * 16);
                for (int cz = (z0 >> 4); cz <= (z1 >> 4); cz++) {
                    const GridSlot& gs = grid[(size_t)(gi_x + (cz - min_cz))];
                    if (!gs.blocks) continue;
                    const auto& blks = *gs.blocks;
                    int cy_lo = std::max(y0, gs.minY);
                    int cy_hi = std::min(y1, gs.minY + gs.nsec * 16 - 1);
                    int lz_lo = std::max(0, z0 - cz * 16), lz_hi = std::min(15, z1 - cz * 16);
                    for (int y = cy_lo; y <= cy_hi; y++) {
                        int ry_off = (y - gs.minY) * 256;
                        for (int lz = lz_lo; lz <= lz_hi; lz++) {
                            int z = cz * 16 + lz, row_off = ry_off + lz * 16;
                            for (int lx = lx_lo; lx <= lx_hi; lx++) {
                                uint16_t st = blks[(size_t)(row_off + lx)];
                                if (st == 0 || st >= g_blockdata.nStates) continue;
                                if (g_blockdata.states[st].fluid != 2 || g_blockdata.states[st].level != 0) continue;
                                int x = cx * 16 + lx;
                                if (bad_lava_.count({x, y, z})) continue;
                                if (!fair(x, y + 1, z)) continue;
                                for (int hi = 0; hi < 4; hi++) {
                                    int ax = x + kH4[hi][0], az = z + kH4[hi][1];
                                    if (fsolid(ax, y, az) && fair(ax, y + 1, az)) {
                                        double sc = std::hypot((double)(x - px), (double)(z - pz)) + std::abs(y - py) * 1.4;
                                        if (sc < best_sc) {
                                            best_sc = sc;
                                            lx_ = x; ly_ = y; lz_ = z;
                                            sx_ = ax; sy_ = y; sz_ = az;
                                            has_lava_spot_ = true;
                                        }
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if (!has_lava_spot_) {
                debug_state_ = u8"搜寻黑曜石/岩浆";
                return std::make_shared<TimeoutWanderTask>("obsidian");
            }
        }
        // Choose dry standing spot 2.0-3.8 blocks from (sx_, sy_, sz_)
        double d_spot = std::sqrt(std::pow(sx_ + 0.5 - g_player.x, 2) +
                                  std::pow(sy_ + 1.0 - (g_player.y + g_player.eye_height), 2) +
                                  std::pow(sz_ + 0.5 - g_player.z, 2));
        if (d_spot > 3.8 || std::hypot(lx_ + 0.5 - g_player.x, lz_ + 0.5 - g_player.z) < 1.3) {
            int gx = sx_, gy = sy_ + 1, gz = sz_;
            double best_gd = 1e9;
            for (int dx = -3; dx <= 3; dx++) {
                for (int dz = -3; dz <= 3; dz++) {
                    int tx = sx_ + dx, tz = sz_ + dz;
                    if (std::hypot((double)(tx - lx_), (double)(tz - lz_)) < 1.6) continue;
                    double hd = std::hypot((double)dx, (double)dz);
                    if (hd < 1.0 || hd > 3.2) continue;
                    for (int dy = 0; dy <= 2; dy++) {
                        int ty = sy_ + dy;
                        if (!is_block_solid_support(tx, ty - 1, tz) ||
                            !is_block_passable_for_place(tx, ty, tz) ||
                            !is_block_passable_for_place(tx, ty + 1, tz)) continue;
                        uint16_t tst = g_world.get(tx, ty, tz);
                        if (tst < g_blockdata.nStates && g_blockdata.states[tst].fluid != 0) continue;
                        double dd = std::hypot(tx + 0.5 - g_player.x, tz + 0.5 - g_player.z);
                        if (dd < best_gd) { best_gd = dd; gx = tx; gy = ty; gz = tz; }
                    }
                }
            }
            ctx.navigate_baritone_to(gx, gy, gz, true, true);
            debug_state_ = u8"前往岩浆旁浇铸黑曜石";
            return nullptr;
        }
        if (ctx.override_controls) *ctx.override_controls = true;
        g_baritone.clear_goal();
        ctx.clear_controls();
        int wslot = ctx.pull_to_hotbar([](const std::string& n, int) { return n == "water_bucket"; });
        if (wslot < 0) return std::make_shared<CollectWaterBucketTask>(1);
        if (g_player.selected_slot != wslot) {
            g_player.selected_slot = wslot;
            g_client.send_held_slot(wslot);
            aim_ticks_ = 0;
            return nullptr;
        }
        if (ctx.hotbar_swap_wait_ticks > 0) { ctx.hotbar_swap_wait_ticks--; return nullptr; }
        if (ctx.aim_at(sx_ + 0.5, sy_ + 1.0, sz_ + 0.5, 1.5f) && ++aim_ticks_ >= 2) {
            float vyaw = 0.0f, vpitch = 0.0f;
            player_vanilla_rot(vyaw, vpitch);
            g_client.send_use_item(0, vyaw, vpitch);
            g_client.send_swing();
            g_hand_swing = 0.001f;
            pw_x_ = sx_; pw_y_ = sy_ + 1; pw_z_ = sz_;
            scoop_water_pending_ = true;
            cast_wait_ticks_ = 14;
            cast_tries_ = 0;
            aim_ticks_ = 0;
            bad_lava_.insert({lx_, ly_, lz_});
        }
        debug_state_ = u8"浇水生成黑曜石";
        return nullptr;
    }
    void on_stop(AltoContext& ctx) override { ctx.restore_baritone_break(); }

private:
    int count_;
    bool scoop_water_pending_ = false;
    int cast_wait_ticks_ = 0, cast_tries_ = 0;
    int pw_x_ = 0, pw_y_ = 0, pw_z_ = 0;
    bool has_lava_spot_ = false;
    int lx_ = 0, ly_ = 0, lz_ = 0;
    int sx_ = 0, sy_ = 0, sz_ = 0;
    int aim_ticks_ = 0;
    std::set<std::tuple<int, int, int>> bad_lava_;
};

class EnterNetherTask : public AltoTask {
public:
    EnterNetherTask() = default;
    bool is_finished(AltoContext&) const override {
        return g_client.dimension_kind.load() == 1;
    }
    bool is_equal(const AltoTask* other) const override {
        return dynamic_cast<const EnterNetherTask*>(other) != nullptr;
    }
    std::string debug_name() const override { return u8"进入下界"; }

protected:
    void on_start(AltoContext&) override {
        site_valid_ = false;
        place_wait_ticks_ = 0;
        place_fails_ = 0;
        ignite_wait_ticks_ = 0;
        ignite_aim_ticks_ = 0;
        logged_stand_ = false;
        bad_sites_.clear();
    }

    static bool is_obsidian_at(int x, int y, int z) {
        const std::string* pn = g_blockdata.name_of(g_world.get(x, y, z));
        return pn && *pn == "obsidian";
    }
    static bool is_portal_at(int x, int y, int z) {
        const std::string* pn = g_blockdata.name_of(g_world.get(x, y, z));
        return pn && *pn == "nether_portal";
    }

    void frame_pos(int u, int v, int& ox, int& oy, int& oz) const {
        int ux = axis_x_ ? 1 : 0;
        int uz = axis_x_ ? 0 : 1;
        ox = bx_ + u * ux;
        oy = by_ + v;
        oz = bz_ + u * uz;
    }

    void stand_pos(int u_clamp, int& ox, int& oy, int& oz) const {
        int ux = axis_x_ ? 1 : 0;
        int uz = axis_x_ ? 0 : 1;
        int sx = axis_x_ ? 0 : side_;
        int sz = axis_x_ ? side_ : 0;
        ox = bx_ + u_clamp * ux + sx;
        oy = by_ + 1;
        oz = bz_ + u_clamp * uz + sz;
    }

    int count_missing_obsidian() const {
        static const int kObs[10][2] = {
            {1,0}, {2,0}, {0,1}, {0,2}, {0,3}, {3,1}, {3,2}, {3,3}, {1,4}, {2,4}
        };
        if (!site_valid_) return 10;
        int miss = 0;
        for (int i = 0; i < 10; i++) {
            int fx = 0, fy = 0, fz = 0;
            frame_pos(kObs[i][0], kObs[i][1], fx, fy, fz);
            if (!is_obsidian_at(fx, fy, fz)) miss++;
        }
        return miss;
    }

    bool find_flat_portal_site() {
        int px = (int)std::floor(g_player.x);
        int py = (int)std::floor(g_player.y + 0.15);
        int pz = (int)std::floor(g_player.z);
        bool found = false;
        double best_sc = 1e18;
        int b_bx = 0, b_by = 0, b_bz = 0, b_side = 1;
        bool b_ax = true;

        for (int dy = -3; dy <= 3; dy++) {
            int by = py - 1 + dy;
            for (int dx = -10; dx <= 10; dx++) {
                for (int dz = -10; dz <= 10; dz++) {
                    int bx = px + dx, bz = pz + dz;
                    if (bad_sites_.count({bx, by, bz})) continue;
                    for (int ax = 0; ax < 2; ax++) {
                        bool axis_x = (ax == 0);
                        int ux = axis_x ? 1 : 0;
                        int uz = axis_x ? 0 : 1;
                        // Support under bottom 2 obsidian and pillars (0,0) and (3,0)
                        if (!is_block_solid_support(bx + 0 * ux, by, bz + 0 * uz)) continue;
                        if (!is_block_solid_support(bx + 3 * ux, by, bz + 3 * uz)) continue;
                        if (!is_block_solid_support(bx + 1 * ux, by - 1, bz + 1 * uz)) continue;
                        if (!is_block_solid_support(bx + 2 * ux, by - 1, bz + 2 * uz)) continue;
                        bool bad = false;
                        int clear_cnt = 0;
                        for (int u = 0; u <= 3 && !bad; u++) {
                            for (int v = -1; v <= 5 && !bad; v++) {
                                int tx = bx + u * ux, ty = by + v, tz = bz + u * uz;
                                uint16_t st = g_world.get(tx, ty, tz);
                                if (st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0) { bad = true; break; }
                                const std::string* pn = g_blockdata.name_of(st);
                                if (pn && *pn == "bedrock") { bad = true; break; }
                                if (v >= 1 && v <= 3 && u >= 1 && u <= 2) {
                                    if (!is_block_passable_for_place(tx, ty, tz)) clear_cnt++;
                                }
                                if ((u == 0 || u == 3) && v >= 1 && v <= 3) {
                                    if (!is_block_passable_for_place(tx, ty, tz) && !(pn && *pn == "obsidian")) clear_cnt++;
                                }
                                if (v == 4 && (u == 1 || u == 2)) {
                                    if (!is_block_passable_for_place(tx, ty, tz) && !(pn && *pn == "obsidian")) clear_cnt++;
                                }
                            }
                        }
                        if (bad) continue;
                        for (int side : {1, -1}) {
                            int sx = axis_x ? 0 : side;
                            int sz = axis_x ? side : 0;
                            bool front_ok = true;
                            for (int u = 1; u <= 2; u++) {
                                int fx = bx + u * ux + sx, fz = bz + u * uz + sz;
                                if (!is_block_solid_support(fx, by, fz) ||
                                    !is_block_passable_for_place(fx, by + 1, fz) ||
                                    !is_block_passable_for_place(fx, by + 2, fz)) {
                                    front_ok = false; break;
                                }
                                uint16_t f1 = g_world.get(fx, by + 1, fz);
                                if (f1 < g_blockdata.nStates && g_blockdata.states[f1].fluid != 0) { front_ok = false; break; }
                            }
                            if (!front_ok) continue;
                            double sc = std::hypot((double)(bx + 1.5 * ux - px), (double)(bz + 1.5 * uz - pz)) +
                                        std::abs(dy) * 2.0 + clear_cnt * 4.0;
                            if (sc < best_sc) {
                                best_sc = sc;
                                b_bx = bx; b_by = by; b_bz = bz; b_ax = axis_x; b_side = side;
                                found = true;
                            }
                        }
                    }
                }
            }
        }
        if (found) {
            bx_ = b_bx; by_ = b_by; bz_ = b_bz; axis_x_ = b_ax; side_ = b_side;
            site_valid_ = true;
            log_debug("[ALTO_NETHER] portal_site=(" + std::to_string(bx_) + "," + std::to_string(by_) + "," +
                      std::to_string(bz_) + ") axis=" + (axis_x_ ? "X" : "Z") + " side=" + std::to_string(side_));
        }
        return found;
    }

    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (g_client.dimension_kind.load() == 1) return nullptr;

        // Phase A: Walk into an already-lit nether_portal nearby
        int ptx = 0, pty = 0, ptz = 0;
        if (ctx.find_nearby_block("nether_portal", 48, ptx, pty, ptz, nullptr, -16, 24)) {
            for (int step = 0; step < 24 && is_portal_at(ptx, pty - 1, ptz); step++) pty--;
            double hd = std::hypot(ptx + 0.5 - g_player.x, ptz + 0.5 - g_player.z);
            double vdy = std::fabs(g_player.y - (double)pty);
            if (hd <= 0.45 && vdy <= 1.0) {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                ctx.clear_controls();
                if (!logged_stand_) {
                    logged_stand_ = true;
                    log_debug("[ALTO_NETHER] standing_in_portal=(" + std::to_string(ptx) + "," +
                              std::to_string(pty) + "," + std::to_string(ptz) + ")");
                }
                debug_state_ = u8"正在穿越下界传送门...";
            } else if (hd <= 2.2 && vdy <= 1.0 && is_horizontal_line_walkable(g_player.x, g_player.y, g_player.z, ptx + 0.5, (double)pty, ptz + 0.5)) {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                ctx.walk_toward(ptx + 0.5, ptz + 0.5, false, true);
                debug_state_ = u8"步入下界传送门";
            } else {
                ctx.navigate_baritone_to(ptx, pty, ptz, true, true);
                debug_state_ = u8"前往下界传送门";
            }
            return nullptr;
        }
        logged_stand_ = false;

        if (ignite_wait_ticks_ > 0) {
            ignite_wait_ticks_--;
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            debug_state_ = u8"等待传送门激活...";
            return nullptr;
        }

        // Phase B: Gather required obsidian, flint_and_steel, and corner support block
        int miss_obs = count_missing_obsidian();
        int have_obs = ctx.count_item_key("obsidian");
        if (have_obs < miss_obs) {
            debug_state_ = u8"收集黑曜石 (" + std::to_string(have_obs) + "/" + std::to_string(miss_obs) + ")";
            return altoclef_get_item_task("obsidian", miss_obs);
        }
        if (ctx.count_item_key("flint_and_steel") < 1) {
            debug_state_ = u8"制作打火石";
            return altoclef_get_item_task("flint_and_steel", 1);
        }
        if (site_valid_) {
            int cx = 0, cy = 0, cz = 0;
            frame_pos(0, 4, cx, cy, cz);
            if (!is_block_solid_support(cx, cy, cz) && have_obs < miss_obs + 1 && AltoContext::count_shelter_blocks() < 1) {
                debug_state_ = u8"准备搭角垫块";
                return altoclef_get_item_task("dirt", 2);
            }
        } else if (AltoContext::count_shelter_blocks() < 1 && have_obs < 11) {
            debug_state_ = u8"准备搭角垫块";
            return altoclef_get_item_task("dirt", 2);
        }

        // Phase C: Choose flat dry portal site (bottom row sunk into ground -> zero pillaring!)
        if (!site_valid_) {
            if (!find_flat_portal_site()) {
                debug_state_ = u8"寻找平坦位置放置传送门";
                return std::make_shared<TimeoutWanderTask>(u8"放置传送门");
            }
        }

        // Wait for server confirmation on pending placement
        if (place_wait_ticks_ > 0) {
            bool ok = pending_is_support_
                ? is_block_solid_support(pending_x_, pending_y_, pending_z_)
                : is_obsidian_at(pending_x_, pending_y_, pending_z_);
            if (ok) {
                place_wait_ticks_ = 0;
                place_fails_ = 0;
            } else {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.clear_controls();
                if (--place_wait_ticks_ == 0) {
                    if (++place_fails_ >= 6) {
                        bad_sites_.insert({bx_, by_, bz_});
                        site_valid_ = false;
                        place_fails_ = 0;
                    }
                }
                debug_state_ = u8"等待传送门方块确认";
                return nullptr;
            }
        }

        // Phase D1: Clear obstructions inside frame & bottom obsidian slots
        static const int kObsOrder[10][2] = {
            {1,0}, {2,0}, {0,1}, {0,2}, {0,3}, {3,1}, {3,2}, {3,3}, {1,4}, {2,4}
        };
        auto clear_block = [&](int tx, int ty, int tz, int u_hint) -> bool {
            int stx = 0, sty = 0, stz = 0;
            stand_pos(std::clamp(u_hint, 1, 2), stx, sty, stz);
            double cur_d = std::sqrt(std::pow(tx + 0.5 - g_player.x, 2) +
                                     std::pow(ty + 0.5 - (g_player.y + g_player.eye_height), 2) +
                                     std::pow(tz + 0.5 - g_player.z, 2));
            if (cur_d > 3.8 || std::hypot(stx + 0.5 - g_player.x, stz + 0.5 - g_player.z) > 1.8) {
                ctx.navigate_baritone_to(stx, sty, stz, true, true);
            } else {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.clear_controls();
                const std::string* bn = g_blockdata.name_of(g_world.get(tx, ty, tz));
                if (bn) ctx.equip_best_tool_for_block(*bn);
                if (ctx.aim_at(tx + 0.5, ty + 0.5, tz + 0.5, 1.5f) && ctx.bot_mine) {
                    *ctx.bot_mine = true;
                }
            }
            debug_state_ = u8"清理传送门位置";
            return true;
        };
        for (int i = 0; i < 10; i++) {
            int u = kObsOrder[i][0], v = kObsOrder[i][1];
            int fx = 0, fy = 0, fz = 0;
            frame_pos(u, v, fx, fy, fz);
            if (!is_obsidian_at(fx, fy, fz) && !is_block_passable_for_place(fx, fy, fz)) {
                clear_block(fx, fy, fz, u);
                return nullptr;
            }
        }
        for (int v = 1; v <= 3; v++) {
            for (int u = 1; u <= 2; u++) {
                int ix = 0, iy = 0, iz = 0;
                frame_pos(u, v, ix, iy, iz);
                if (!is_portal_at(ix, iy, iz) && !is_block_passable_for_place(ix, iy, iz)) {
                    clear_block(ix, iy, iz, u);
                    return nullptr;
                }
            }
        }

        // Phase D2: Place missing obsidian blocks bottom-up (with corner support at (0,4))
        static const int kBuildOrder[11][3] = {
            {1,0,0}, {2,0,0}, {0,1,0}, {0,2,0}, {0,3,0}, {3,1,0}, {3,2,0}, {3,3,0},
            {0,4,1}, {1,4,0}, {2,4,0}
        };
        for (int i = 0; i < 11; i++) {
            int u = kBuildOrder[i][0], v = kBuildOrder[i][1];
            bool is_sup = (kBuildOrder[i][2] != 0);
            int tx = 0, ty = 0, tz = 0;
            frame_pos(u, v, tx, ty, tz);
            if (is_sup ? is_block_solid_support(tx, ty, tz) : is_obsidian_at(tx, ty, tz)) continue;

            int stx = 0, sty = 0, stz = 0;
            stand_pos(std::clamp(u, 1, 2), stx, sty, stz);
            if (std::hypot(stx + 0.5 - g_player.x, stz + 0.5 - g_player.z) > 0.65 || std::fabs(g_player.y - (double)sty) > 0.6) {
                ctx.navigate_baritone_to(stx, sty, stz, true, true);
                debug_state_ = u8"站位搭建传送门";
                return nullptr;
            }
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            int slot = -1;
            if (is_sup) {
                slot = ctx.pull_to_hotbar([](const std::string& n, int) {
                    return n != "obsidian" && is_shelter_block_name(n);
                });
                if (slot < 0) slot = ctx.pull_to_hotbar([](const std::string& n, int) { return n == "obsidian"; });
            } else {
                slot = ctx.pull_to_hotbar([](const std::string& n, int) { return n == "obsidian"; });
            }
            if (slot < 0) return nullptr;
            if (ctx.try_aimed_place(tx, ty, tz, slot, false)) {
                pending_x_ = tx; pending_y_ = ty; pending_z_ = tz;
                pending_is_support_ = is_sup;
                place_wait_ticks_ = 18;
            }
            debug_state_ = u8"搭建下界传送门 (" + std::to_string(10 - count_missing_obsidian()) + "/10)";
            return nullptr;
        }

        // Phase E: Frame complete -> ignite bottom inner obsidian top face with flint_and_steel
        int bot_x = 0, bot_y = 0, bot_z = 0;
        frame_pos(1, 0, bot_x, bot_y, bot_z);
        int stx = 0, sty = 0, stz = 0;
        stand_pos(1, stx, sty, stz);
        if (std::hypot(stx + 0.5 - g_player.x, stz + 0.5 - g_player.z) > 1.2 || std::fabs(g_player.y - (double)sty) > 0.6) {
            ignite_aim_ticks_ = 0;
            ctx.navigate_baritone_to(stx, sty, stz, true, true);
            debug_state_ = u8"靠近传送门点火";
            return nullptr;
        }
        if (ctx.override_controls) *ctx.override_controls = true;
        g_baritone.clear_goal();
        ctx.clear_controls();
        if (ctx.ksh) *ctx.ksh = false;
        int fslot = ctx.pull_to_hotbar([](const std::string& n, int) { return n == "flint_and_steel"; });
        if (fslot < 0) return altoclef_get_item_task("flint_and_steel", 1);
        if (g_player.selected_slot != fslot) {
            g_player.selected_slot = fslot;
            g_client.send_held_slot(fslot);
            ignite_aim_ticks_ = 0;
            return nullptr;
        }
        if (ctx.hotbar_swap_wait_ticks > 0) {
            ctx.hotbar_swap_wait_ticks--;
            return nullptr;
        }
        if (ctx.aim_at(bot_x + 0.5, bot_y + 1.0, bot_z + 0.5, 1.5f) && ++ignite_aim_ticks_ >= 2) {
            g_client.send_place(bot_x, bot_y, bot_z, 1, 0.5f, 1.0f, 0.5f);
            g_client.send_swing();
            g_hand_swing = 0.001f;
            ignite_wait_ticks_ = 24;
            ignite_aim_ticks_ = 0;
            log_debug("[ALTO_NETHER] ignited_portal=(" + std::to_string(bot_x) + "," +
                      std::to_string(bot_y) + "," + std::to_string(bot_z) + ")");
        }
        debug_state_ = u8"点燃下界传送门";
        return nullptr;
    }

    void on_stop(AltoContext& ctx) override { ctx.restore_baritone_break(); }

private:
    bool site_valid_ = false;
    int bx_ = 0, by_ = 64, bz_ = 0, side_ = 1;
    bool axis_x_ = true;
    int pending_x_ = 0, pending_y_ = 0, pending_z_ = 0;
    bool pending_is_support_ = false;
    int place_wait_ticks_ = 0, place_fails_ = 0;
    int ignite_wait_ticks_ = 0, ignite_aim_ticks_ = 0;
    bool logged_stand_ = false;
    std::set<std::tuple<int, int, int>> bad_sites_;
};

class MineAndCollectTask : public AltoTask {
public:
    MineAndCollectTask(std::string key, int count, std::vector<std::string> blocks, altoclef_cat::MiningReq req)
        : key_(std::move(key)), count_(count), blocks_(std::move(blocks)), req_(req) {}

    bool is_finished(AltoContext& ctx) const override {
        return ctx.count_item_key(key_) >= count_;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const MineAndCollectTask*>(other);
        return o && o->key_ == key_ && o->blocks_ == blocks_ && o->req_ == req_;
    }
    std::string debug_name() const override { return u8"采集 " + key_; }

protected:
    void on_start(AltoContext&) override {
        has_tgt_ = false;
        tgt_ticks_ = 0;
        seen_fail_seq_ = g_baritone.fail_seq;
        drop_fail_seq_ = g_baritone.fail_seq;
        consecutive_plan_fails_ = 0;
        wander_until_ticks_ = 0;
        rescan_cd_ = 0;
        air_miss_ticks_ = 0;
        drop_attempts_.clear();
        best_tgt_dist_ = 1e9;
        if (g_debug_log_enabled && key_ == "log") {
            log_debug("[ALTO_WOOD] start_collect_log");
        }
    }

    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (!ctx.has_mining_req(req_)) {
            debug_state_ = u8"工具不足";
            return std::make_shared<SatisfyMiningRequirementTask>(req_);
        }
        if (altoclef_is_nether_only_resource(key_) && g_client.dimension_kind.load() != 1) {
            debug_state_ = u8"前往下界";
            return std::make_shared<EnterNetherTask>();
        }

        // Check nearby matching dropped items (ignore ambient trash, deep underwater drops, and persist attempts)
        for (auto it = drop_skip_.begin(); it != drop_skip_.end(); ) {
            if (--(it->second) <= 0) {
                drop_attempts_.erase(it->first);
                it = drop_skip_.erase(it);
            } else ++it;
        }
        int drop_eid = -1;
        double drop_x = 0, drop_y = 0, drop_z = 0, best_dd = 1e9;
        {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            for (const auto& kv : g_client.entities) {
                const Entity& e = kv.second;
                if (!e.is_item) continue;
                if (drop_skip_.count(e.id)) continue;
                double max_vy = (e.id == last_drop_eid_) ? 6.0 : 4.5;
                if (std::fabs(e.y - g_player.y) > max_vy) continue;
                bool item_match = false;
                if (e.item.id > 0) {
                    item_match = AltoContext::matches_key(AltoContext::item_name_of(e.item.id), key_);
                } else if (ctx.last_break_ticks > 0) {
                    item_match = (std::hypot(e.x - (ctx.last_break_x + 0.5), e.z - (ctx.last_break_z + 0.5)) <= 3.5 &&
                                  std::fabs(e.y - (ctx.last_break_y + 0.5)) <= 3.5);
                }
                if (!item_match) continue;
                if (is_drop_deep_underwater(e.x, e.y, e.z)) continue;
                double max_d = (e.id == last_drop_eid_) ? 18.0 : 14.0;
                double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
                double eff_d = (e.id == last_drop_eid_) ? (d - 4.0) : d;
                if (d <= max_d && eff_d < best_dd && d > 0.4) {
                    best_dd = eff_d; drop_eid = e.id; drop_x = e.x; drop_y = e.y; drop_z = e.z;
                }
            }
        }
        if (drop_eid >= 0) {
            if (drop_eid != last_drop_eid_) {
                last_drop_eid_ = drop_eid;
                drop_fail_seq_ = g_baritone.fail_seq;
            }
            bool baritone_failed = (g_baritone.fail_seq != drop_fail_seq_);
            int attempts = ++drop_attempts_[drop_eid];
            if (!baritone_failed && attempts <= 160) {
                debug_state_ = u8"拾取掉落 " + key_;
                return std::make_shared<PickupDroppedItemTask>(key_, drop_x, drop_y, drop_z, drop_eid);
            } else {
                cluster_skip_nearby_drops(drop_skip_, drop_eid, drop_x, drop_y, drop_z, 1200);
                drop_attempts_.erase(drop_eid);
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                last_drop_eid_ = -1;
                drop_fail_seq_ = g_baritone.fail_seq;
            }
        } else {
            last_drop_eid_ = -1;
            drop_fail_seq_ = g_baritone.fail_seq;
        }

        if (wander_until_ticks_ > 0) {
            wander_until_ticks_--;
            debug_state_ = u8"搜寻 " + key_;
            return std::make_shared<TimeoutWanderTask>(key_);
        }

        int px = (int)std::floor(g_player.x), py = (int)std::floor(g_player.y), pz = (int)std::floor(g_player.z);
        auto valid_pos = [&](int x, int y, int z) {
            const std::string* pn = g_blockdata.name_of(g_world.get(x, y, z));
            return pn && match_block_in_list(*pn, blocks_) && blacklist_.find({x, y, z}) == blacklist_.end();
        };

        if (has_tgt_ && !valid_pos(tx_, ty_, tz_)) {
            ctx.last_break_ticks = 18;
            ctx.last_break_x = tx_;
            ctx.last_break_y = ty_;
            ctx.last_break_z = tz_;
            has_tgt_ = false;
            tgt_ticks_ = 0;
            air_miss_ticks_ = 0;
        }
        bool is_leaf_target = (key_ == "apple" || key_ == "sapling" || ends_with(key_, "_sapling") ||
                               key_ == "leaves" || ends_with(key_, "_leaves"));
        bool is_leaf_drop_target = (key_ == "apple" || key_ == "sapling" || ends_with(key_, "_sapling"));
        if (ctx.last_break_ticks > 0) {
            ctx.last_break_ticks--;
            // Brief settle for server drop spawn before jumping to next block far away
            if (ctx.last_break_ticks > (is_leaf_target ? 16 : 12)) {
                if (ctx.override_controls) *ctx.override_controls = true;
                ctx.clear_controls();
                debug_state_ = u8"等待掉落 " + key_;
                return nullptr;
            }
        }

        if (has_tgt_ && g_baritone.fail_seq != seen_fail_seq_) {
            seen_fail_seq_ = g_baritone.fail_seq;
            blacklist_.insert({tx_, ty_, tz_});
            has_tgt_ = false;
            tgt_ticks_ = 0;
            best_tgt_dist_ = 1e9;
            consecutive_plan_fails_++;
            if (consecutive_plan_fails_ >= 6) {
                wander_until_ticks_ = 120;
                consecutive_plan_fails_ = 0;
                blacklist_.clear();
                has_tgt_ = false;
                tgt_ticks_ = 0;
                best_tgt_dist_ = 1e9;
                debug_state_ = u8"搜寻 " + key_;
                return std::make_shared<TimeoutWanderTask>(key_);
            }
        }

        if (!has_tgt_ && rescan_cd_ > 0) {
            rescan_cd_--;
            debug_state_ = u8"搜寻 " + key_;
            return std::make_shared<TimeoutWanderTask>(key_);
        }

        bool is_log_target = (key_ == "log" || ends_with(key_, "_log"));
        bool is_nether_deep = (key_ == "ancient_debris");
        bool is_ore_target = (key_ == "raw_iron" || key_ == "coal" || key_ == "diamond" ||
                              key_ == "raw_gold" || key_ == "raw_copper" || key_ == "redstone" ||
                              key_ == "lapis_lazuli" || key_ == "emerald" ||
                              key_ == "ancient_debris" || key_ == "quartz");
        bool is_deep_ore = (key_ == "diamond" || key_ == "raw_gold" ||
                            key_ == "redstone" || key_ == "lapis_lazuli" || is_nether_deep);
        bool is_hard_block = (key_ == "obsidian" || key_ == "crying_obsidian" || key_ == "ancient_debris");
        int max_tgt_ticks = is_hard_block ? 600 : ((is_deep_ore || (has_tgt_ && ty_ < py - 10)) ? 480 : 180);
        if (!has_tgt_ || tgt_ticks_ > max_tgt_ticks) {
            if (has_tgt_ && tgt_ticks_ > max_tgt_ticks) blacklist_.insert({tx_, ty_, tz_});
            has_tgt_ = false;
            tgt_ticks_ = 0;
            air_miss_ticks_ = 0;
            best_tgt_dist_ = 1e9;
            ensure_target_masks();

            struct GridSlot {
                int minY = -64, nsec = 0;
                std::shared_ptr<const std::vector<uint16_t>> blocks;
            };
            auto scan_grid_radius = [&](int radius, int dy_lo, int dy_hi, bool allow_deep_unstraight, bool skip_floating_high, int y_step, double& best_sc) {
                int x0 = px - radius, x1 = px + radius;
                int z0 = pz - radius, z1 = pz + radius;
                int y0 = std::max(g_world.minY + 4, py + dy_lo);
                int y1 = py + dy_hi;
                if (y1 < y0) return;
                int min_cx = (x0 - 2) >> 4, max_cx = (x1 + 2) >> 4;
                int min_cz = (z0 - 2) >> 4, max_cz = (z1 + 2) >> 4;
                int nx = max_cx - min_cx + 1;
                int nz = max_cz - min_cz + 1;
                std::vector<GridSlot> grid((size_t)(nx * nz));
                {
                    std::shared_lock<std::shared_mutex> l(g_world.mtx);
                    for (int cx = min_cx; cx <= max_cx; cx++) {
                        int ox_i = (cx - min_cx) * nz;
                        for (int cz = min_cz; cz <= max_cz; cz++) {
                            auto it = g_world.chunks.find(World::key(cx, cz));
                            if (it != g_world.chunks.end() && it->second && it->second->blocks) {
                                GridSlot& gs = grid[(size_t)(ox_i + (cz - min_cz))];
                                gs.minY = it->second->minY;
                                gs.nsec = it->second->nsec;
                                gs.blocks = it->second->blocks;
                            }
                        }
                    }
                }
                auto fast_get = [&](int x, int y, int z) -> uint16_t {
                    int cx = (x >> 4) - min_cx;
                    int cz = (z >> 4) - min_cz;
                    if ((unsigned)cx >= (unsigned)nx || (unsigned)cz >= (unsigned)nz) return 0;
                    const GridSlot& gs = grid[(size_t)(cx * nz + cz)];
                    if (!gs.blocks) return 0;
                    int ry = y - gs.minY;
                    if ((unsigned)ry >= (unsigned)(gs.nsec * 16)) return 0;
                    return (*gs.blocks)[(size_t)((ry * 16 + (z & 15)) * 16 + (x & 15))];
                };
                auto fast_passable = [&](int ax, int ay, int az) -> bool {
                    uint16_t st = fast_get(ax, ay, az);
                    if (st == 0 || g_blockdata.is_air(st)) return true;
                    const Model* m = g_blockdata.model_of(st);
                    return !m || (m->flags & 1);
                };
                auto fast_solid = [&](int ax, int ay, int az) -> bool {
                    uint16_t st = fast_get(ax, ay, az);
                    if (st == 0 || g_blockdata.is_air(st)) return false;
                    if (st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0) return false;
                    const Model* m = g_blockdata.model_of(st);
                    return m && !(m->flags & 1);
                };
                auto is_soft_exposed = [&](int ax, int ay, int az) -> bool {
                    uint16_t st = fast_get(ax, ay, az);
                    if (st == 0 || g_blockdata.is_air(st)) return true;
                    const Model* m = g_blockdata.model_of(st);
                    if (!m || (m->flags & 1)) return true;
                    return is_log_target && st < leaves_mask_.size() && leaves_mask_[st];
                };
                auto is_water_at = [&](int wx, int wy, int wz) -> bool {
                    uint16_t wst = fast_get(wx, wy, wz);
                    return wst < g_blockdata.nStates && g_blockdata.states[wst].fluid == 1;
                };
                auto is_lava_at = [&](int wx, int wy, int wz) -> bool {
                    uint16_t wst = fast_get(wx, wy, wz);
                    return wst < g_blockdata.nStates && g_blockdata.states[wst].fluid == 2;
                };
                auto has_lava_hazard = [&](int ox, int oy, int oz) -> bool {
                    return is_lava_at(ox + 1, oy, oz) || is_lava_at(ox - 1, oy, oz) ||
                           is_lava_at(ox, oy + 1, oz) || is_lava_at(ox, oy - 1, oz) ||
                           is_lava_at(ox, oy, oz + 1) || is_lava_at(ox, oy, oz - 1) ||
                           is_lava_at(ox, oy - 2, oz);
                };
                auto fast_col_safe_down = [&](int col_x, int start_y, int target_y, int col_z) -> bool {
                    int min_y = std::max(target_y - 2, start_y - 18);
                    static const int adj[5][2] = {{0,0}, {1,0}, {-1,0}, {0,1}, {0,-1}};
                    for (int y = start_y - 1; y >= min_y; y--) {
                        for (int i = 0; i < 5; i++) {
                            uint16_t st = fast_get(col_x + adj[i][0], y, col_z + adj[i][1]);
                            if (st < g_blockdata.nStates && (g_blockdata.states[st].fluid == 2 || g_blockdata.states[st].fluid == 1)) return false;
                            if (i == 0 && st < bedrock_mask_.size() && bedrock_mask_[st]) return false;
                        }
                    }
                    int air_run = 0;
                    for (int y = start_y - 2; y >= min_y; y--) {
                        uint16_t st = fast_get(col_x, y, col_z);
                        bool water = (st < g_blockdata.nStates && g_blockdata.states[st].fluid == 1);
                        bool solid = fast_solid(col_x, y, col_z);
                        if (!solid && !water) {
                            if (++air_run >= 6) return false;
                        } else {
                            air_run = 0;
                        }
                    }
                    return true;
                };
                auto has_ground_support_near_log = [&](int ox, int oy, int oz) -> bool {
                    for (int dy2 = -4; dy2 <= -1; dy2++) {
                        int y2 = oy + dy2;
                        for (int dx2 = -2; dx2 <= 2; dx2++) {
                            for (int dz2 = -2; dz2 <= 2; dz2++) {
                                int x2 = ox + dx2, z2 = oz + dz2;
                                if (!fast_passable(x2, y2, z2) &&
                                    fast_passable(x2, y2 + 1, z2) &&
                                    fast_passable(x2, y2 + 2, z2)) {
                                    return true;
                                }
                            }
                        }
                    }
                    return false;
                };
                auto has_ground_support_near_leaf = [&](int ox, int oy, int oz) -> bool {
                    for (int dy2 = -4; dy2 <= 1; dy2++) {
                        int y2 = oy + dy2;
                        for (int dx2 = -2; dx2 <= 2; dx2++) {
                            for (int dz2 = -2; dz2 <= 2; dz2++) {
                                if (dx2 == 0 && dz2 == 0 && dy2 > -2) continue;
                                int x2 = ox + dx2, z2 = oz + dz2;
                                if (fast_solid(x2, y2 - 1, z2) &&
                                    fast_passable(x2, y2, z2) &&
                                    fast_passable(x2, y2 + 1, z2)) {
                                    double rdx = (double)ox - (double)x2;
                                    double rdy = ((double)oy + 0.5) - ((double)y2 + 1.62);
                                    double rdz = (double)oz - (double)z2;
                                    if (rdx * rdx + rdy * rdy + rdz * rdz <= 4.15 * 4.15) return true;
                                }
                            }
                        }
                    }
                    return false;
                };
                auto log_extra_penalty = [&](int ox, int oy, int oz) -> double {
                    if (!is_log_target) return 0.0;
                    double pen = 0.0;
                    uint16_t bst = fast_get(ox, oy - 1, oz);
                    if (bst < target_mask_.size() && target_mask_[bst] && blacklist_.find({ox, oy - 1, oz}) == blacklist_.end()) {
                        pen += 18.0; // always mine lower trunk logs first
                    }
                    if (!has_ground_support_near_log(ox, oy, oz)) {
                        if (skip_floating_high && oy > py + 3) return -1.0; // unreachable floating canopy log
                        pen += 80.0;
                    }
                    return pen;
                };

                for (int cx = (x0 >> 4); cx <= (x1 >> 4); cx++) {
                    int lx_lo = std::max(0, x0 - cx * 16);
                    int lx_hi = std::min(15, x1 - cx * 16);
                    int gi_x = (cx - min_cx) * nz;
                    for (int cz = (z0 >> 4); cz <= (z1 >> 4); cz++) {
                        const GridSlot& gs = grid[(size_t)(gi_x + (cz - min_cz))];
                        if (!gs.blocks) continue;
                        const auto& blks = *gs.blocks;
                        int cy_lo = std::max(y0, gs.minY);
                        int cy_hi = std::min(y1, gs.minY + gs.nsec * 16 - 1);
                        int lz_lo = std::max(0, z0 - cz * 16);
                        int lz_hi = std::min(15, z1 - cz * 16);
                        for (int y = cy_lo; y <= cy_hi; y += y_step) {
                            int ry_off = (y - gs.minY) * 256;
                            int dy = y - py;
                            for (int lz = lz_lo; lz <= lz_hi; lz++) {
                                int z = cz * 16 + lz;
                                int dz = z - pz;
                                int row_off = ry_off + lz * 16;
                                for (int lx = lx_lo; lx <= lx_hi; lx++) {
                                    uint16_t st = blks[(size_t)(row_off + lx)];
                                    if (st == 0 || st >= target_mask_.size() || !target_mask_[st]) continue;
                                    int x = cx * 16 + lx;
                                    if (blacklist_.find({x, y, z}) != blacklist_.end()) continue;
                                    bool exposed = is_soft_exposed(x + 1, y, z) || is_soft_exposed(x - 1, y, z) ||
                                                   is_soft_exposed(x, y + 1, z) || is_soft_exposed(x, y, z + 1) ||
                                                   is_soft_exposed(x, y, z - 1);
                                    if (y_step == 1 && y < py - 3 && !exposed &&
                                        !(allow_deep_unstraight && (py - y > 18)) &&
                                        !fast_col_safe_down(x, py, y, z)) continue;
                                    bool w_above = is_water_at(x, y + 1, z);
                                    if (w_above) continue;
                                    if (y_step == 1 && y < 58 && !is_log_target && !is_leaf_target) {
                                        if (is_water_at(x + 1, y, z) || is_water_at(x - 1, y, z) ||
                                            is_water_at(x, y, z + 1) || is_water_at(x, y, z - 1)) continue;
                                    }
                                    if (y_step == 1 && is_ore_target) {
                                        if (has_lava_hazard(x, y, z)) continue;
                                    }
                                    if (is_leaf_target && !has_ground_support_near_leaf(x, y, z)) continue;
                                    double log_pen = log_extra_penalty(x, y, z);
                                    if (log_pen < 0.0) continue;
                                    int dx = x - px;
                                    double sc;
                                    if (is_leaf_target) {
                                        sc = std::hypot((double)dx, (double)dz) +
                                             std::abs(dy) * 1.4 +
                                             (dy > 3 ? (dy - 3) * 8.0 : 0.0) +
                                             (exposed ? 0.0 : 4.0);
                                    } else if (is_deep_ore) {
                                        sc = std::hypot((double)dx, (double)dz) +
                                             std::abs(dy) * 1.15 +
                                             (exposed ? 0.0 : 8.0) +
                                             (y < -53 ? 35.0 : 0.0);
                                    } else {
                                        sc = std::hypot((double)dx, (double)dz) +
                                             std::abs(dy) * (is_ore_target ? 1.6 : 2.2) +
                                             (exposed ? 0.0 : 12.0) +
                                             (w_above ? 28.0 : 0.0) +
                                             log_pen;
                                    }
                                    if (sc < best_sc) {
                                        best_sc = sc; tx_ = x; ty_ = y; tz_ = z; tgt_exposed_ = exposed; has_tgt_ = true;
                                    }
                                }
                            }
                        }
                    }
                }
            };

            double best_sc = 1e9;
            if (is_nether_deep) {
                int dy_lo = 6 - py;
                int dy_hi = (py > 26) ? (24 - py) : 14;
                if (dy_hi < dy_lo) dy_hi = dy_lo;
                for (int radius : {32, 56, 76}) {
                    scan_grid_radius(radius, dy_lo, dy_hi, true, true, 1, best_sc);
                    if (has_tgt_) break;
                }
            } else if (is_deep_ore) {
                int dy_lo = -58 - py;
                int dy_hi = (py > 24) ? (32 - py) : 16;
                if (dy_hi < dy_lo) dy_hi = dy_lo;
                for (int radius : {32, 56}) {
                    scan_grid_radius(radius, dy_lo, dy_hi, true, true, 1, best_sc);
                    if (has_tgt_) break;
                }
                if (!has_tgt_) {
                    scan_grid_radius(76, dy_lo, std::max(dy_lo, (py > 24 ? 32 : py + 16) - py), true, true, 1, best_sc);
                }
            } else if (is_leaf_target) {
                for (int radius : {28, 48}) {
                    int dy_lo = (radius <= 28) ? -14 : -20;
                    int dy_hi = (radius <= 28) ? 14 : 24;
                    scan_grid_radius(radius, dy_lo, dy_hi, false, true, 1, best_sc);
                    if (has_tgt_) break;
                }
                if (!has_tgt_) {
                    scan_grid_radius(72, -16, 28, false, true, 1, best_sc);
                }
            } else {
                for (int radius : {28, 44}) {
                    int dy_lo = (radius <= 28) ? (is_ore_target ? -20 : -12)
                                               : (is_ore_target ? -48 : (is_log_target ? -16 : -22));
                    int dy_hi = (radius <= 28) ? (is_log_target ? 18 : 8)
                                               : (is_log_target ? 28 : 14);
                    scan_grid_radius(radius, dy_lo, dy_hi, false, true, 1, best_sc);
                    if (has_tgt_) break;
                }
            }
            if (!has_tgt_ && is_log_target) {
                scan_grid_radius(72, -12, 24, false, false, 2, best_sc);
            }
            if (has_tgt_ && g_debug_log_enabled && key_ == "apple") {
                log_debug("[ALTO_APPLE] target=(" + std::to_string(tx_) + "," + std::to_string(ty_) + "," + std::to_string(tz_) +
                          ") from=(" + std::to_string(px) + "," + std::to_string(py) + "," + std::to_string(pz) + ")");
            }
            if (has_tgt_ && g_debug_log_enabled && key_ == "diamond") {
                log_debug("[ALTO_DIA] target=(" + std::to_string(tx_) + "," + std::to_string(ty_) + "," + std::to_string(tz_) +
                          ") from=(" + std::to_string(px) + "," + std::to_string(py) + "," + std::to_string(pz) +
                          ") exposed=" + std::to_string(tgt_exposed_ ? 1 : 0));
            }
            if (!has_tgt_) rescan_cd_ = 45;
        }

        if (!has_tgt_) {
            debug_state_ = u8"搜寻 " + altoclef_zh_item_name(key_);
            return std::make_shared<TimeoutWanderTask>(key_);
        }

        if (g_client.open_container_id.load() > 0) {
            g_client.send_close_container(g_client.open_container_id.load());
        }
        tgt_ticks_++;
        double bd = std::hypot((double)tx_ + 0.5 - g_player.x, (double)tz_ + 0.5 - g_player.z);
        double vdy = std::fabs((double)ty_ + 0.5 - (g_player.y + g_player.eye_height));
        double cur_3d = std::sqrt(bd * bd + vdy * vdy);
        if (cur_3d < best_tgt_dist_ - 0.45) {
            best_tgt_dist_ = cur_3d;
            tgt_ticks_ = 0;
            air_miss_ticks_ = 0;
        }
        debug_state_ = u8"挖掘 " + altoclef_zh_item_name(key_) + " (" + std::to_string(ctx.count_item_key(key_)) + "/" + std::to_string(count_) + ")";

        if (g_player.in_water && tgt_ticks_ > 90) {
            blacklist_.insert({tx_, ty_, tz_});
            // Plug adjacent flowing water block if we have cobblestone/dirt handy
            int pslot = ctx.pull_to_hotbar([](const std::string& n, int) {
                return n == "cobblestone" || n == "dirt" || n == "cobbled_deepslate" || n == "netherrack";
            });
            if (pslot >= 0) {
                static const int kD6[6][3] = {{1,0,0},{-1,0,0},{0,0,1},{0,0,-1},{0,1,0},{0,-1,0}};
                for (int i = 0; i < 6; i++) {
                    int wx = px + kD6[i][0], wy = py + kD6[i][1], wz = pz + kD6[i][2];
                    uint16_t wst = g_world.get(wx, wy, wz);
                    if (wst < g_blockdata.nStates && g_blockdata.states[wst].fluid == 1 && g_blockdata.states[wst].level > 0) {
                        if (ctx.try_aimed_place(wx, wy, wz, pslot, false)) break;
                    }
                }
            }
            has_tgt_ = false;
            tgt_ticks_ = 0;
            air_miss_ticks_ = 0;
            best_tgt_dist_ = 1e9;
            return nullptr;
        }
        if (air_miss_ticks_ >= 5 ||
            (!is_leaf_target && ty_ > py + 3 && bd <= 2.8 && vdy > 2.85 && tgt_ticks_ > 50)) {
            blacklist_.insert({tx_, ty_, tz_});
            has_tgt_ = false;
            tgt_ticks_ = 0;
            air_miss_ticks_ = 0;
            best_tgt_dist_ = 1e9;
            return nullptr;
        }
        bool stable_for_mine = (g_player.on_ground || g_player.in_water);
        bool reach_ok = is_leaf_target
            ? (cur_3d <= 4.25 && bd <= 3.6 && ty_ <= py + 4)
            : (cur_3d <= 4.0 && bd <= 3.6 && (ty_ <= py + 2 || (bd <= 2.2 && vdy <= 3.0)));
        if (stable_for_mine && reach_ok && air_miss_ticks_ < 5) {
            consecutive_plan_fails_ = 0;
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.restore_baritone_break();
            ctx.clear_controls();
            bool aimed = ctx.aim_at(tx_ + 0.5, ty_ + 0.5, tz_ + 0.5, 1.5f);
            RaycastResult ray = g_player.raycast(g_world, g_blockdata, current_block_reach());
            if (aimed && !ray.hit) {
                air_miss_ticks_++;
            } else if (ray.hit) {
                bool hit_is_target = (ray.state < target_mask_.size() && target_mask_[ray.state]);
                if (ty_ > py + 2 && (ray.bx != tx_ || ray.by != ty_ || ray.bz != tz_) && !hit_is_target) {
                    air_miss_ticks_++;
                } else {
                    air_miss_ticks_ = 0;
                }
                std::string hit_bn;
                if (const std::string* pn = g_blockdata.name_of(ray.state)) hit_bn = *pn;
                if (hit_bn == "bedrock") {
                    blacklist_.insert({tx_, ty_, tz_});
                    has_tgt_ = false;
                    tgt_ticks_ = 0;
                    best_tgt_dist_ = 1e9;
                } else if (!hit_bn.empty() && air_miss_ticks_ < 5) {
                    ctx.equip_best_tool_for_block(hit_bn, is_leaf_drop_target);
                    if (aimed && ctx.bot_mine) *ctx.bot_mine = true;
                    if (g_debug_log_enabled && (key_ == "log" || ends_with(key_, "_log"))) {
                        log_debug("[ALTO_WOOD] mining=(" + std::to_string(tx_) + "," + std::to_string(ty_) + "," + std::to_string(tz_) + ")");
                    }
                    if (g_debug_log_enabled && key_ == "apple") {
                        log_debug("[ALTO_APPLE] mining=(" + std::to_string(ray.bx) + "," + std::to_string(ray.by) + "," + std::to_string(ray.bz) + ") bn=" + hit_bn);
                    }
                }
            }
        } else if (!g_player.in_water && ty_ < py - 2 && bd <= 2.5 && is_column_safe_to_dig_down(tx_, py, ty_, tz_)) {
            double cdx = (tx_ + 0.5) - g_player.x, cdz = (tz_ + 0.5) - g_player.z;
            bool off_center = (std::fabs(cdx) > 0.15 || std::fabs(cdz) > 0.15);
            if (bd > 0.90) {
                ctx.navigate_baritone_to(tx_, py, tz_, false, true);
            } else if (off_center) {
                // Strictly center onto shaft without sneaking or spinning yaw so hitbox never catches the edge
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                ctx.clear_controls();
                if (ctx.ksh) *ctx.ksh = false;
                if (ctx.bot_mine) *ctx.bot_mine = false;
                g_player.pitch = -1.45f;
                double wish_x = cdx * 0.90 - g_player.vx * 2.5;
                double wish_z = cdz * 0.90 - g_player.vz * 2.5;
                double sy_p = std::sin(g_player.yaw), cy_p = std::cos(g_player.yaw);
                double f_comp = wish_x * (-sy_p) + wish_z * (-cy_p);
                double r_comp = wish_x * cy_p + wish_z * (-sy_p);
                if (ctx.kw) *ctx.kw = (f_comp > 0.025);
                if (ctx.ks) *ctx.ks = (f_comp < -0.025);
                if (ctx.kd) *ctx.kd = (r_comp > 0.025);
                if (ctx.ka) *ctx.ka = (r_comp < -0.025);
            } else if (is_block_passable_for_place(tx_, py - 1, tz_)) {
                // Block beneath is already broken: release everything so gravity drops us cleanly!
                consecutive_plan_fails_ = 0;
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                ctx.clear_controls();
                if (ctx.ksh) *ctx.ksh = false;
                if (ctx.bot_mine) *ctx.bot_mine = false;
            } else {
                consecutive_plan_fails_ = 0;
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                ctx.clear_controls();
                if (ctx.ksh) *ctx.ksh = false;
                g_player.pitch = -1.52f; // keep yaw steady, look straight down
                RaycastResult ray = g_player.raycast(g_world, g_blockdata, current_block_reach());
                std::string hit_bn;
                if (ray.hit && ray.bx == tx_ && ray.bz == tz_) {
                    if (const std::string* pn = g_blockdata.name_of(ray.state)) hit_bn = *pn;
                    if (!hit_bn.empty() && hit_bn != "bedrock") {
                        ctx.equip_best_tool_for_block(hit_bn);
                        if (ctx.bot_mine) *ctx.bot_mine = true;
                    }
                }
            }
        } else if (ty_ < py - 2 && bd <= 2.5) {
            ctx.navigate_baritone_to(tx_, ty_, tz_, true, true);
        } else if (ty_ < py - 3) {
            if (py - ty_ <= 18 && is_column_safe_to_dig_down(tx_, py, ty_, tz_)) {
                ctx.navigate_baritone_to(tx_, ty_, tz_, false, true);
            } else {
                ctx.navigate_baritone_to(tx_, ty_, tz_, true, true);
            }
        } else {
            ctx.navigate_near_block(tx_, ty_, tz_, true);
        }
        return nullptr;
    }

    void on_stop(AltoContext& ctx) override { ctx.restore_baritone_break(); }

private:
    static bool is_column_safe_to_dig_down(int col_x, int start_y, int target_y, int col_z) {
        int min_y = std::max(target_y - 2, start_y - 18);
        const int adj[5][2] = {{0,0}, {1,0}, {-1,0}, {0,1}, {0,-1}};
        for (int y = start_y - 1; y >= min_y; y--) {
            for (int i = 0; i < 5; i++) {
                int ax = col_x + adj[i][0], az = col_z + adj[i][1];
                uint16_t st = g_world.get(ax, y, az);
                if (st < g_blockdata.nStates && (g_blockdata.states[st].fluid == 2 || g_blockdata.states[st].fluid == 1)) return false;
                if (i == 0) {
                    const std::string* pn = g_blockdata.name_of(st);
                    if (pn && *pn == "bedrock") return false;
                }
            }
        }
        int air_run = 0;
        int chk_lo = std::max(target_y - 2, start_y - 18);
        for (int y = start_y - 2; y >= chk_lo; y--) {
            uint16_t st = g_world.get(col_x, y, col_z);
            bool water = (st < g_blockdata.nStates && g_blockdata.states[st].fluid == 1);
            bool solid = is_block_solid_support(col_x, y, col_z);
            if (!solid && !water) {
                if (++air_run >= 6) return false;
            } else {
                air_run = 0;
            }
        }
        return true;
    }

    void ensure_target_masks() {
        if (masks_nstates_ == g_blockdata.nStates && !target_mask_.empty()) return;
        target_mask_.assign(g_blockdata.nStates, 0);
        leaves_mask_.assign(g_blockdata.nStates, 0);
        bedrock_mask_.assign(g_blockdata.nStates, 0);
        for (uint32_t st = 1; st < g_blockdata.nStates; st++) {
            const std::string* pn = g_blockdata.name_of((uint16_t)st);
            if (!pn) continue;
            if (match_block_in_list(*pn, blocks_)) target_mask_[st] = 1;
            if (ends_with(*pn, "_leaves")) leaves_mask_[st] = 1;
            if (*pn == "bedrock") bedrock_mask_[st] = 1;
        }
        masks_nstates_ = g_blockdata.nStates;
    }

    std::string key_;
    int count_;
    std::vector<std::string> blocks_;
    altoclef_cat::MiningReq req_;
    uint32_t masks_nstates_ = 0;
    std::vector<uint8_t> target_mask_;
    std::vector<uint8_t> leaves_mask_;
    std::vector<uint8_t> bedrock_mask_;
    bool has_tgt_ = false, tgt_exposed_ = true;
    int tx_ = 0, ty_ = 0, tz_ = 0, tgt_ticks_ = 0;
    uint64_t seen_fail_seq_ = 0;
    int consecutive_plan_fails_ = 0;
    int wander_until_ticks_ = 0;
    int rescan_cd_ = 0;
    int air_miss_ticks_ = 0;
    double best_tgt_dist_ = 1e9;
    int last_drop_eid_ = -1, last_drop_ticks_ = 0;
    uint64_t drop_fail_seq_ = 0;
    std::unordered_map<int, int> drop_skip_;
    std::unordered_map<int, int> drop_attempts_;
    std::set<std::tuple<int, int, int>> blacklist_;
};

static std::shared_ptr<AltoTask> make_mine_obsidian_task(int count) {
    return std::make_shared<MineAndCollectTask>("obsidian", count, std::vector<std::string>{"obsidian"}, altoclef_cat::MiningReq::DIAMOND);
}

class CollectRecipeResourcesTask : public AltoTask {
public:
    CollectRecipeResourcesTask(const altoclef_cat::Entry* entry, int target_count)
        : entry_(entry), target_count_(target_count) {}

    bool is_finished(AltoContext& ctx) const override {
        return first_missing(ctx).second <= 0;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const CollectRecipeResourcesTask*>(other);
        return o && o->entry_ == entry_ && o->target_count_ == target_count_;
    }
    std::string debug_name() const override { return u8"收集材料 " + entry_->name; }

protected:
    void on_start(AltoContext&) override {}
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        auto miss = first_missing(ctx);
        if (miss.second > 0) {
            debug_state_ = u8"筹集 " + miss.first + " x" + std::to_string(miss.second);
            return altoclef_get_item_task(miss.first, miss.second);
        }
        return nullptr;
    }
    void on_stop(AltoContext&) override {}

private:
    std::pair<std::string, int> first_missing(AltoContext& ctx) const {
        int have = ctx.count_item_key(entry_->name);
        int we_need = target_count_ - have;
        if (we_need <= 0) return {"", 0};
        int out_c = std::max(1, entry_->output_count);
        int crafts = (we_need + out_c - 1) / out_c;
        std::vector<std::string> order;
        std::unordered_map<std::string, int> totals;
        for (int i = 0; i < 9; i++) {
            const std::string& sk = entry_->recipe_slots[i];
            if (sk.empty()) continue;
            if (!totals.count(sk)) order.push_back(sk);
            totals[sk] += crafts;
        }
        if (g_client.dimension_kind.load() == 0) {
            for (const auto& k : order) {
                int req = totals[k];
                if (ctx.count_item_key(k) < req && !altoclef_needs_nether_recursively(k)) return {k, req};
            }
        }
        for (const auto& k : order) {
            int req = totals[k];
            if (ctx.count_item_key(k) < req) return {k, req};
        }
        return {"", 0};
    }

    const altoclef_cat::Entry* entry_;
    int target_count_;
};

class CraftInInventoryTask : public AltoTask {
public:
    CraftInInventoryTask(const altoclef_cat::Entry* entry, int target_count)
        : entry_(entry), target_count_(target_count) {}

    bool is_finished(AltoContext& ctx) const override {
        return ctx.count_item_key(entry_->name) >= target_count_ && ctx.click_queue.empty();
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const CraftInInventoryTask*>(other);
        return o && o->entry_ == entry_ && o->target_count_ == target_count_;
    }
    std::string debug_name() const override { return u8"2x2合成 " + entry_->name; }

protected:
    void on_start(AltoContext&) override { queued_ = false; }
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (!ctx.click_queue.empty()) {
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            debug_state_ = u8"背包合成 " + entry_->name;
            return nullptr;
        }
        if (ctx.count_item_key(entry_->name) >= target_count_) return nullptr;

        if (CollectRecipeResourcesTask(entry_, target_count_).is_finished(ctx) == false) {
            debug_state_ = u8"备料 " + entry_->name;
            return std::make_shared<CollectRecipeResourcesTask>(entry_, target_count_);
        }
        if (ctx.override_controls) *ctx.override_controls = true;
        g_baritone.clear_goal();
        ctx.clear_controls();
        if (g_client.open_container_id.load() > 0) {
            g_client.send_close_container(g_client.open_container_id.load());
            return nullptr;
        }
        if (queue_grid_recipe(ctx, 0, entry_)) {
            log_debug("[ALTO_CRAFT] 2x2 " + entry_->name);
            debug_state_ = u8"背包合成 " + entry_->name;
            queued_ = true;
        }
        return nullptr;
    }
    void on_stop(AltoContext&) override {}

private:
    const altoclef_cat::Entry* entry_;
    int target_count_;
    bool queued_ = false;
};

class CraftInTableTask : public AltoTask {
public:
    CraftInTableTask(const altoclef_cat::Entry* entry, int target_count)
        : entry_(entry), target_count_(target_count) {}

    bool is_finished(AltoContext& ctx) const override {
        if (recover_table_ || placed_here_) return false;
        return ctx.count_item_key(entry_->name) >= target_count_ && ctx.click_queue.empty();
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const CraftInTableTask*>(other);
        return o && o->entry_ == entry_ && o->target_count_ == target_count_;
    }
    std::string debug_name() const override { return u8"3x3合成 " + entry_->name; }

protected:
    void on_start(AltoContext&) override {
        placed_here_ = false;
        recover_table_ = false;
        wait_ticks_ = 0;
        break_ticks_ = 0;
        open_attempts_ = 0;
        place_wait_ticks_ = 0;
        place_fails_ = 0;
        bad_blocks_.clear();
        bad_place_spots_.clear();
        seen_fail_seq_ = g_baritone.fail_seq;
        ignore_existing_table_ = false;
    }

    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (!ctx.click_queue.empty()) {
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            debug_state_ = u8"工作台合成 " + entry_->name;
            return nullptr;
        }

        // Recover placed crafting table after crafting finishes
        if (recover_table_) {
            if (g_client.open_container_id.load() > 0) {
                g_client.send_close_container(g_client.open_container_id.load());
            }
            const std::string* pn = g_blockdata.name_of(g_world.get(tbl_x_, tbl_y_, tbl_z_));
            if (pn && *pn == "crafting_table" && break_ticks_++ < 140) {
                double bd = std::hypot(tbl_x_ + 0.5 - g_player.x, tbl_z_ + 0.5 - g_player.z);
                double vdy = std::fabs(tbl_y_ + 0.5 - (g_player.y + g_player.eye_height));
                if (bd > 3.6 || vdy > 3.6) {
                    ctx.navigate_near_block(tbl_x_, tbl_y_, tbl_z_, true);
                } else {
                    if (ctx.override_controls) *ctx.override_controls = true;
                    g_baritone.clear_goal();
                    ctx.clear_controls();
                    ctx.equip_best_tool_for_block("crafting_table");
                    if (ctx.aim_at(tbl_x_ + 0.5, tbl_y_ + 0.5, tbl_z_ + 0.5, 1.5f) && ctx.bot_mine) {
                        *ctx.bot_mine = true;
                    }
                }
                debug_state_ = u8"回收工作台";
                return nullptr;
            }
            if (post_break_wait_++ < 40) {
                bool found_drop = false;
                double dx_t = 0.0, dz_t = 0.0;
                {
                    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                    double best_d = 4.5;
                    for (const auto& kv : g_client.entities) {
                        const Entity& e = kv.second;
                        if (!e.is_item) continue;
                        if (std::fabs(e.y - g_player.y) > 2.5) continue;
                        bool match = (e.item.id > 0 && AltoContext::item_name_of(e.item.id) == "crafting_table");
                        if (!match && e.item.id == 0) {
                            match = (std::hypot(e.x - (tbl_x_ + 0.5), e.z - (tbl_z_ + 0.5)) <= 2.5);
                        }
                        if (!match) continue;
                        double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
                        if (d < best_d) { best_d = d; dx_t = e.x; dz_t = e.z; found_drop = true; }
                    }
                }
                if (found_drop) {
                    if (ctx.override_controls) *ctx.override_controls = true;
                    g_baritone.clear_goal();
                    ctx.clear_controls();
                    ctx.walk_toward(dx_t, dz_t, false, true);
                    debug_state_ = u8"拾取工作台";
                    return nullptr;
                }
                if (post_break_wait_ < 10) {
                    if (ctx.override_controls) *ctx.override_controls = true;
                    ctx.clear_controls();
                    return nullptr;
                }
            }
            recover_table_ = false;
            placed_here_ = false;
            ctx.has_placed_table = false;
            return nullptr;
        }

        // Crafted enough!
        if (ctx.count_item_key(entry_->name) >= target_count_) {
            if (placed_here_) {
                recover_table_ = true;
                break_ticks_ = 0;
                post_break_wait_ = 0;
                return on_tick(ctx);
            }
            return nullptr;
        }

        // Step 1: ensure all recipe ingredients are in inventory
        if (!CollectRecipeResourcesTask(entry_, target_count_).is_finished(ctx)) {
            debug_state_ = u8"备料 " + entry_->name;
            return std::make_shared<CollectRecipeResourcesTask>(entry_, target_count_);
        }

        // Step 2: ensure a crafting_table is placed nearby (or craft one)
        if (place_wait_ticks_ > 0) {
            const std::string* pn = g_blockdata.name_of(g_world.get(tbl_x_, tbl_y_, tbl_z_));
            if (pn && *pn == "crafting_table") {
                place_wait_ticks_ = 0;
                placed_here_ = true;
                place_fails_ = 0;
                ignore_existing_table_ = false;
                ctx.has_placed_table = true;
                ctx.table_x = tbl_x_; ctx.table_y = tbl_y_; ctx.table_z = tbl_z_;
            } else {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.clear_controls();
                place_wait_ticks_--;
                if (place_wait_ticks_ == 0) {
                    place_fails_++;
                    bad_place_spots_.insert({tbl_x_, tbl_y_, tbl_z_});
                    log_debug("[ALTO_CRAFT_RECOVERY] table place unconfirmed at (" +
                              std::to_string(tbl_x_) + "," + std::to_string(tbl_y_) + "," + std::to_string(tbl_z_) +
                              ") fails=" + std::to_string(place_fails_));
                    if (place_fails_ >= 3) {
                        bad_place_spots_.clear();
                        place_fails_ = 0;
                        if (try_carve_place_alcove(ctx)) {
                            debug_state_ = u8"挖掘放置空间";
                            return nullptr;
                        }
                        debug_state_ = u8"寻找放置位置";
                        return std::make_shared<TimeoutWanderTask>(u8"放置工作台");
                    }
                }
                debug_state_ = u8"等待工作台放置确认";
                return nullptr;
            }
        }
        int tx = 0, ty = 0, tz = 0;
        if (ignore_existing_table_ || !ctx.find_nearby_block("crafting_table", 10, tx, ty, tz, &bad_blocks_)) {
            if (ctx.count_item_key("crafting_table") < 1) {
                debug_state_ = u8"制作工作台";
                return altoclef_get_item_task("crafting_table", 1);
            }
            bool has_spot = ctx.find_open_spot_near(tbl_x_, tbl_y_, tbl_z_, &bad_place_spots_);
            if (!has_spot) {
                if (try_carve_place_alcove(ctx)) {
                    debug_state_ = u8"挖掘放置空间";
                    return nullptr;
                }
                debug_state_ = u8"寻找放置位置";
                return std::make_shared<TimeoutWanderTask>(u8"放置工作台");
            }
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            if (g_client.open_container_id.load() > 0) {
                g_client.send_close_container(g_client.open_container_id.load());
                return nullptr;
            }
            int tslot = ctx.pull_to_hotbar([](const std::string& n, int) { return n == "crafting_table"; });
            if (tslot >= 0) {
                if (ctx.try_aimed_place(tbl_x_, tbl_y_, tbl_z_, tslot, false)) {
                    placed_here_ = false;
                    place_wait_ticks_ = 16;
                }
            }
            debug_state_ = u8"放置工作台";
            return nullptr;
        }
        tbl_x_ = tx; tbl_y_ = ty; tbl_z_ = tz;

        // Step 3: walk up to crafting_table if far
        double bd = std::hypot(tbl_x_ + 0.5 - g_player.x, tbl_z_ + 0.5 - g_player.z);
        double vdy = std::fabs(tbl_y_ + 0.5 - (g_player.y + g_player.eye_height));
        if (std::sqrt(bd * bd + vdy * vdy) > 4.0) {
            if (g_baritone.fail_seq != seen_fail_seq_) {
                seen_fail_seq_ = g_baritone.fail_seq;
                if (!placed_here_) {
                    ignore_existing_table_ = true;
                    return nullptr;
                }
            }
            ctx.navigate_near_block(tbl_x_, tbl_y_, tbl_z_, true);
            debug_state_ = u8"靠近工作台";
            return nullptr;
        }

        // Step 4: open table & queue 3x3 craft clicks
        if (g_client.open_container_id.load() > 0 && g_client.open_container_type.load() == mc_proto::menu_type::CRAFTING &&
            g_client.open_container_slot_count.load() >= 46) {
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            open_attempts_ = 0;
            if (queue_grid_recipe(ctx, -1, entry_)) {
                log_debug("[ALTO_CRAFT] 3x3 " + entry_->name);
                debug_state_ = u8"工作台合成 " + entry_->name;
            }
            return nullptr;
        }

        open_attempts_++;
        if (open_attempts_ > 85) {
            log_debug("[ALTO_CRAFT_RECOVERY] abandoning unopenable crafting_table at (" +
                      std::to_string(tbl_x_) + "," + std::to_string(tbl_y_) + "," + std::to_string(tbl_z_) + ")");
            bad_blocks_.insert({tbl_x_, tbl_y_, tbl_z_});
            open_attempts_ = 0;
            wait_ticks_ = 0;
            placed_here_ = false;
            ctx.has_placed_table = false;
            return nullptr;
        }
        if (open_attempts_ > 35 && open_attempts_ <= 50) {
            ctx.navigate_near_block(tbl_x_, tbl_y_, tbl_z_, true);
            debug_state_ = u8"绕行靠近工作台";
            return nullptr;
        }

        if (ctx.override_controls) *ctx.override_controls = true;
        g_baritone.clear_goal();
        ctx.clear_controls();
        if (ctx.ksh) *ctx.ksh = false;

        wait_ticks_++;
        if (g_client.open_container_id.load() > 0 && g_client.open_container_type.load() != mc_proto::menu_type::CRAFTING) {
            g_client.send_close_container(g_client.open_container_id.load());
            return nullptr;
        }
        if (wait_ticks_ <= 3 || wait_ticks_ > 25) {
            if (ctx.aim_at(tbl_x_ + 0.5, tbl_y_ + 0.5, tbl_z_ + 0.5, 1.5f)) {
                float fcx = 0.5f, fcy = 1.0f, fcz = 0.5f;
                int face = choose_interact_face(tbl_x_, tbl_y_, tbl_z_, fcx, fcy, fcz);
                g_client.send_place(tbl_x_, tbl_y_, tbl_z_, face, fcx, fcy, fcz);
                g_client.send_swing();
                wait_ticks_ = 4;
            }
        }
        debug_state_ = u8"打开工作台";
        return nullptr;
    }

    void on_stop(AltoContext& ctx) override {
        ctx.restore_baritone_break();
        if (g_client.open_container_id.load() > 0) {
            g_client.send_close_container(g_client.open_container_id.load());
        }
    }

private:
    const altoclef_cat::Entry* entry_;
    int target_count_;
    int tbl_x_ = 0, tbl_y_ = 0, tbl_z_ = 0;
    bool placed_here_ = false, recover_table_ = false;
    int wait_ticks_ = 0, break_ticks_ = 0, post_break_wait_ = 0, open_attempts_ = 0;
    int place_wait_ticks_ = 0, place_fails_ = 0;
    std::set<std::tuple<int, int, int>> bad_blocks_;
    std::set<std::tuple<int, int, int>> bad_place_spots_;
    uint64_t seen_fail_seq_ = 0;
    bool ignore_existing_table_ = false;
};

class SmeltInFurnaceTask : public AltoTask {
public:
    SmeltInFurnaceTask(const altoclef_cat::Entry* entry, int target_count)
        : entry_(entry), target_count_(target_count) {}

    bool is_finished(AltoContext& ctx) const override {
        if (recover_furnace_ || placed_here_) return false;
        return ctx.count_item_key(entry_->name) >= target_count_ && ctx.click_queue.empty();
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const SmeltInFurnaceTask*>(other);
        return o && o->entry_ == entry_ && o->target_count_ == target_count_;
    }
    std::string debug_name() const override { return u8"熔炼 " + entry_->name; }

protected:
    static int fuel_units_of_slot(const SlotItem& it) {
        if (it.id <= 0 || it.count <= 0) return 0;
        std::string n = AltoContext::item_name_of(it.id);
        if (n == "coal" || n == "charcoal") return it.count * 16;
        if (n == "blaze_rod") return it.count * 24;
        if (n == "stick" || n == "bamboo") return it.count;
        if (is_fuel_name(n)) return it.count * 3;
        return 0;
    }

    static bool is_furnace_block_at(int x, int y, int z) {
        const std::string* pn = g_blockdata.name_of(g_world.get(x, y, z));
        return pn && *pn == "furnace";
    }

    void on_start(AltoContext&) override {
        placed_here_ = false;
        recover_furnace_ = false;
        loaded_once_ = false;
        known_furnace_valid_ = false;
        known_fin_in_ = 0;
        known_fin_out_ = 0;
        need_refuel_ = false;
        idle_no_burn_ticks_ = 0;
        fuel_load_grace_ = 0;
        wait_ticks_ = 0;
        smelt_ticks_ = 0;
        break_ticks_ = 0;
        post_break_wait_ = 0;
        open_attempts_ = 0;
        place_wait_ticks_ = 0;
        place_fails_ = 0;
        bad_blocks_.clear();
        bad_place_spots_.clear();
        seen_fail_seq_ = g_baritone.fail_seq;
        ignore_existing_furnace_ = false;
    }

    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (!ctx.click_queue.empty()) {
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            debug_state_ = u8"操作熔炉 " + entry_->name;
            return nullptr;
        }

        if (recover_furnace_) {
            if (g_client.open_container_id.load() > 0) {
                g_client.send_close_container(g_client.open_container_id.load());
            }
            const std::string* pn = g_blockdata.name_of(g_world.get(fx_, fy_, fz_));
            if (pn && *pn == "furnace" && break_ticks_++ < 140) {
                double bd = std::hypot(fx_ + 0.5 - g_player.x, fz_ + 0.5 - g_player.z);
                double vdy = std::fabs(fy_ + 0.5 - (g_player.y + g_player.eye_height));
                if (bd > 3.6 || vdy > 3.6) {
                    ctx.navigate_near_block(fx_, fy_, fz_, true);
                } else {
                    if (ctx.override_controls) *ctx.override_controls = true;
                    g_baritone.clear_goal();
                    ctx.clear_controls();
                    ctx.equip_best_tool_for_block("furnace");
                    if (ctx.aim_at(fx_ + 0.5, fy_ + 0.5, fz_ + 0.5, 1.5f) && ctx.bot_mine) {
                        *ctx.bot_mine = true;
                    }
                }
                debug_state_ = u8"回收熔炉";
                return nullptr;
            }
            if (post_break_wait_++ < 40) {
                bool found_drop = false;
                double dx_t = 0.0, dz_t = 0.0;
                {
                    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                    double best_d = 4.5;
                    for (const auto& kv : g_client.entities) {
                        const Entity& e = kv.second;
                        if (!e.is_item) continue;
                        if (std::fabs(e.y - g_player.y) > 2.5) continue;
                        bool match = (e.item.id > 0 && AltoContext::item_name_of(e.item.id) == "furnace");
                        if (!match && e.item.id == 0) {
                            match = (std::hypot(e.x - (fx_ + 0.5), e.z - (fz_ + 0.5)) <= 2.5);
                        }
                        if (!match) continue;
                        double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
                        if (d < best_d) { best_d = d; dx_t = e.x; dz_t = e.z; found_drop = true; }
                    }
                }
                if (found_drop) {
                    if (ctx.override_controls) *ctx.override_controls = true;
                    g_baritone.clear_goal();
                    ctx.clear_controls();
                    ctx.walk_toward(dx_t, dz_t, false, true);
                    debug_state_ = u8"拾取熔炉";
                    return nullptr;
                }
                if (post_break_wait_ < 10) {
                    if (ctx.override_controls) *ctx.override_controls = true;
                    ctx.clear_controls();
                    return nullptr;
                }
            }
            recover_furnace_ = false;
            placed_here_ = false;
            known_furnace_valid_ = false;
            known_fin_in_ = 0;
            known_fin_out_ = 0;
            need_refuel_ = false;
            ctx.has_placed_furnace = false;
            return nullptr;
        }

        if (fuel_load_grace_ > 0) fuel_load_grace_--;

        // Verify remembered furnace still exists in world
        if (known_furnace_valid_ && !is_furnace_block_at(fx_, fy_, fz_)) {
            known_furnace_valid_ = false;
            known_fin_in_ = 0;
            known_fin_out_ = 0;
            need_refuel_ = false;
        }

        int have = ctx.count_item_key(entry_->name);
        int rem = target_count_ - have;

        // Check active furnace contents first if already open
        bool furnace_open = (g_client.open_container_id.load() > 0 &&
                             g_client.open_container_type.load() == mc_proto::menu_type::FURNACE &&
                             g_client.open_container_slot_count.load() >= 39);
        int fin_in = 0, fin_fuel = 0, fin_out = 0, fin_fuel_units = 0;
        int lit_time = furnace_open ? g_client.container_prop_lit_time.load() : 0;
        if (furnace_open) {
            std::lock_guard<std::mutex> l(g_client.slotsMtx);
            if ((int)g_client.open_container_slots.size() >= 39) {
                fin_in = g_client.open_container_slots[0].count;
                fin_fuel = g_client.open_container_slots[1].count;
                fin_fuel_units = fuel_units_of_slot(g_client.open_container_slots[1]);
                fin_out = g_client.open_container_slots[2].count;
                known_furnace_valid_ = true;
                known_fin_in_ = fin_in;
                known_fin_out_ = fin_out;
                ctx.has_placed_furnace = true;
                ctx.furnace_x = fx_; ctx.furnace_y = fy_; ctx.furnace_z = fz_;
            } else {
                furnace_open = false;
            }
        }

        if (furnace_open) {
            if (lit_time > 0 || fin_fuel > 0 || fuel_load_grace_ > 0) idle_no_burn_ticks_ = 0;
            else idle_no_burn_ticks_++;
        }

        if (rem <= 0) {
            // Take finished output AND any leftover raw input / fuel back before closing furnace
            if (furnace_open) {
                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                if ((int)g_client.open_container_slots.size() >= 39) {
                    int take_slot = (fin_out > 0) ? 2 : ((fin_in > 0) ? 0 : ((fin_fuel > 0) ? 1 : -1));
                    if (take_slot >= 0) {
                        int dst = find_empty_inv_slot(g_client.open_container_slots, 3, 38,
                                                      g_client.open_container_slots[take_slot].id,
                                                      g_client.open_container_slots[take_slot].count);
                        if (dst >= 3) {
                            ctx.click_queue.push_back({-1, take_slot, 0, 0, false});
                            ctx.click_queue.push_back({-1, dst, 0, 0, false});
                            return nullptr;
                        }
                    }
                }
            }
            if (g_client.open_container_id.load() > 0) {
                g_client.send_close_container(g_client.open_container_id.load());
            }
            if (placed_here_) {
                recover_furnace_ = true;
                break_ticks_ = 0;
                post_break_wait_ = 0;
                return on_tick(ctx);
            }
            return nullptr;
        }

        int accounted_in = furnace_open ? fin_in : (known_furnace_valid_ ? known_fin_in_ : 0);
        int accounted_out = furnace_open ? fin_out : (known_furnace_valid_ ? known_fin_out_ : 0);
        int inv_fuel_units = ctx.count_fuel_units();
        int burning_units = (lit_time > 0) ? std::max(2, (lit_time + 99) / 100) : 0;
        int need_fuel_half = std::max(2, (rem - accounted_out) * 2 + 2);

        // If we explicitly left to gather fuel for our active furnace, collect enough before returning
        if (!furnace_open && need_refuel_) {
            int need_rem_fuel = std::max(2, std::max(known_fin_in_, rem - known_fin_out_) * 2 + 2);
            if (inv_fuel_units < need_rem_fuel) {
                int deficit = need_rem_fuel - inv_fuel_units;
                int target_planks = ctx.count_item_key("planks") + std::max(4, (deficit + 2) / 3);
                debug_state_ = u8"补充熔炉燃料";
                return altoclef_get_item_task("planks", target_planks);
            }
            need_refuel_ = false;
        }

        // Pre-collect fuel on surface ONLY before we have loaded a known furnace (1 smelted item = 2 units; 1 plank = 3 units, 1 coal = 16 units)
        if (!furnace_open && !known_furnace_valid_ && inv_fuel_units < need_fuel_half) {
            int deficit = need_fuel_half - inv_fuel_units;
            int target_planks = ctx.count_item_key("planks") + std::max(4, (deficit + 2) / 3);
            debug_state_ = u8"采集木头燃料";
            return altoclef_get_item_task("planks", target_planks);
        }

        // Step 1: check raw smelt_input unless enough is already inside our known/open furnace
        int have_raw = ctx.count_item_key(entry_->smelt_input);
        if (have_raw + accounted_in + accounted_out < rem) {
            // If we have an open furnace that is actively burning or still has items/output, finish handling it first
            if (furnace_open && (lit_time > 0 || fin_fuel > 0 || fin_out > 0 || (fin_in > 0 && idle_no_burn_ticks_ < 30))) {
                // Fall through to Step 5 so we never abandon items mid-smelt
            } else {
                debug_state_ = u8"采集待烧 " + entry_->smelt_input;
                return altoclef_get_item_task(entry_->smelt_input, rem - accounted_in - accounted_out);
            }
        }

        // Step 2: refuel check — NEVER leave an actively burning furnace or abandon output/in-flight items while holding fuel
        if (furnace_open) {
            if (fin_in > 0 && fin_out == 0 && fin_fuel == 0 && lit_time == 0 &&
                inv_fuel_units == 0 && fin_fuel_units == 0 && burning_units == 0 &&
                idle_no_burn_ticks_ >= 30) {
                need_refuel_ = true;
                known_furnace_valid_ = true;
                known_fin_in_ = fin_in;
                known_fin_out_ = fin_out;
                log_debug("[ALTO_SMELT] pausing to refuel furnace at (" + std::to_string(fx_) + "," +
                          std::to_string(fy_) + "," + std::to_string(fz_) + ") with in=" + std::to_string(fin_in));
                g_client.send_close_container(g_client.open_container_id.load());
                return nullptr;
            }
        } else if (!known_furnace_valid_ && inv_fuel_units < need_fuel_half) {
            int deficit = need_fuel_half - inv_fuel_units;
            int target_planks = ctx.count_item_key("planks") + std::max(4, (deficit + 2) / 3);
            debug_state_ = u8"采集木头燃料";
            return altoclef_get_item_task("planks", target_planks);
        }

        // Step 3: ensure furnace placed nearby (always return to our known active furnace first!)
        if (place_wait_ticks_ > 0) {
            if (is_furnace_block_at(fx_, fy_, fz_)) {
                place_wait_ticks_ = 0;
                placed_here_ = true;
                place_fails_ = 0;
                known_furnace_valid_ = true;
                known_fin_in_ = 0;
                known_fin_out_ = 0;
                ignore_existing_furnace_ = false;
                ctx.has_placed_furnace = true;
                ctx.furnace_x = fx_; ctx.furnace_y = fy_; ctx.furnace_z = fz_;
            } else {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.clear_controls();
                place_wait_ticks_--;
                if (place_wait_ticks_ == 0) {
                    place_fails_++;
                    bad_place_spots_.insert({fx_, fy_, fz_});
                    log_debug("[ALTO_SMELT_RECOVERY] furnace place unconfirmed at (" +
                              std::to_string(fx_) + "," + std::to_string(fy_) + "," + std::to_string(fz_) +
                              ") fails=" + std::to_string(place_fails_));
                    if (place_fails_ >= 3) {
                        bad_place_spots_.clear();
                        place_fails_ = 0;
                        if (try_carve_place_alcove(ctx)) {
                            debug_state_ = u8"挖掘放置空间";
                            return nullptr;
                        }
                        debug_state_ = u8"寻找放置位置";
                        return std::make_shared<TimeoutWanderTask>(u8"放置熔炉");
                    }
                }
                debug_state_ = u8"等待熔炉放置确认";
                return nullptr;
            }
        }
        int nx = fx_, ny = fy_, nz = fz_;
        bool use_known = (known_furnace_valid_ && is_furnace_block_at(fx_, fy_, fz_) && !bad_blocks_.count({fx_, fy_, fz_}));
        if (!use_known && (ignore_existing_furnace_ || !ctx.find_nearby_block("furnace", 10, nx, ny, nz, &bad_blocks_))) {
            if (ctx.count_item_key("furnace") < 1) {
                debug_state_ = u8"制作熔炉";
                return altoclef_get_item_task("furnace", 1);
            }
            bool has_spot = ctx.find_open_spot_near(fx_, fy_, fz_, &bad_place_spots_);
            if (!has_spot) {
                if (try_carve_place_alcove(ctx)) {
                    debug_state_ = u8"挖掘放置空间";
                    return nullptr;
                }
                debug_state_ = u8"寻找放置位置";
                return std::make_shared<TimeoutWanderTask>(u8"放置熔炉");
            }
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            if (g_client.open_container_id.load() > 0) {
                g_client.send_close_container(g_client.open_container_id.load());
                return nullptr;
            }
            int fslot = ctx.pull_to_hotbar([](const std::string& n, int) { return n == "furnace"; });
            if (fslot >= 0) {
                if (ctx.try_aimed_place(fx_, fy_, fz_, fslot, false)) {
                    placed_here_ = false;
                    place_wait_ticks_ = 16;
                }
            }
            debug_state_ = u8"放置熔炉";
            return nullptr;
        }
        fx_ = nx; fy_ = ny; fz_ = nz;

        // Step 4: walk to furnace
        double bd = std::hypot(fx_ + 0.5 - g_player.x, fz_ + 0.5 - g_player.z);
        double vdy = std::fabs(fy_ + 0.5 - (g_player.y + g_player.eye_height));
        if (std::sqrt(bd * bd + vdy * vdy) > 4.0) {
            if (g_baritone.fail_seq != seen_fail_seq_) {
                seen_fail_seq_ = g_baritone.fail_seq;
                if (!placed_here_ && !loaded_once_ && !known_furnace_valid_) {
                    ignore_existing_furnace_ = true;
                    return nullptr;
                }
            }
            ctx.navigate_near_block(fx_, fy_, fz_, true);
            debug_state_ = known_furnace_valid_ ? u8"返回熔炉" : u8"靠近熔炉";
            return nullptr;
        }

        // Step 5: interact / load / collect output
        if (!furnace_open) {
            open_attempts_++;
            if (open_attempts_ > 85) {
                if (!loaded_once_) {
                    log_debug("[ALTO_SMELT_RECOVERY] abandoning unopenable furnace at (" +
                              std::to_string(fx_) + "," + std::to_string(fy_) + "," + std::to_string(fz_) + ")");
                    bad_blocks_.insert({fx_, fy_, fz_});
                    open_attempts_ = 0;
                    wait_ticks_ = 0;
                    placed_here_ = false;
                    known_furnace_valid_ = false;
                    ctx.has_placed_furnace = false;
                    return nullptr;
                } else {
                    open_attempts_ = 36;
                    log_debug("[ALTO_SMELT_RECOVERY] retrying navigation to loaded furnace at (" +
                              std::to_string(fx_) + "," + std::to_string(fy_) + "," + std::to_string(fz_) + ")");
                }
            }
            if (open_attempts_ > 35 && open_attempts_ <= 50) {
                ctx.navigate_near_block(fx_, fy_, fz_, true);
                debug_state_ = u8"绕行靠近熔炉";
                return nullptr;
            }
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            if (ctx.ksh) *ctx.ksh = false;
            if (g_client.open_container_id.load() > 0 && g_client.open_container_type.load() != mc_proto::menu_type::FURNACE) {
                g_client.send_close_container(g_client.open_container_id.load());
                return nullptr;
            }
            wait_ticks_++;
            if (wait_ticks_ <= 3 || wait_ticks_ > 25) {
                if (ctx.aim_at(fx_ + 0.5, fy_ + 0.5, fz_ + 0.5, 1.5f)) {
                    float fcx = 0.5f, fcy = 1.0f, fcz = 0.5f;
                    int face = choose_interact_face(fx_, fy_, fz_, fcx, fcy, fcz);
                    g_client.send_place(fx_, fy_, fz_, face, fcx, fcy, fcz);
                    g_client.send_swing();
                    wait_ticks_ = 4;
                }
            }
            debug_state_ = u8"打开熔炉";
            return nullptr;
        }
        open_attempts_ = 0;
        if (ctx.override_controls) *ctx.override_controls = true;
        g_baritone.clear_goal();
        ctx.clear_controls();

        smelt_ticks_++;
        std::lock_guard<std::mutex> l(g_client.slotsMtx);
        if ((int)g_client.open_container_slots.size() < 39) return nullptr;
        // Take output when ready
        if (fin_out > 0 && (fin_out >= rem || fin_in == 0 || fin_out >= 16 ||
                            (fin_fuel == 0 && lit_time == 0 && idle_no_burn_ticks_ > 20))) {
            int dst = find_empty_inv_slot(g_client.open_container_slots, 3, 38,
                                          g_client.open_container_slots[2].id,
                                          g_client.open_container_slots[2].count);
            if (dst >= 3) {
                ctx.click_queue.push_back({-1, 2, 0, 0, false});
                ctx.click_queue.push_back({-1, dst, 0, 0, false});
                return nullptr;
            }
        }
        // Load exact raw input quantity needed (never dump whole stack for a 1-item smelt!)
        int need_load = std::max(0, rem - fin_in - fin_out);
        if (need_load > 0 && fin_in < 64 && have_raw > 0) {
            int in_s = -1;
            for (int s = 38; s >= 3; s--) {
                const auto& it = g_client.open_container_slots[s];
                if (it.id > 0 && it.count > 0 && AltoContext::matches_key(AltoContext::item_name_of(it.id), entry_->smelt_input)) {
                    in_s = s; break;
                }
            }
            if (in_s >= 3) {
                int stack_cnt = g_client.open_container_slots[in_s].count;
                int place_cnt = std::min({need_load, stack_cnt, 64 - fin_in});
                if (stack_cnt <= place_cnt) {
                    ctx.click_queue.push_back({-1, in_s, 0, 0, false});
                    ctx.click_queue.push_back({-1, 0, 0, 0, false});
                    ctx.click_queue.push_back({-1, in_s, 0, 0, false});
                } else {
                    ctx.click_queue.push_back({-1, in_s, 0, 0, false});
                    for (int k = 0; k < place_cnt; k++) {
                        ctx.click_queue.push_back({-1, 0, 1, 0, false}); // right-click places 1 item
                    }
                    ctx.click_queue.push_back({-1, in_s, 0, 0, false});
                }
                loaded_once_ = true;
                known_furnace_valid_ = true;
                known_fin_in_ = std::min(64, fin_in + place_cnt);
                log_debug("[ALTO_SMELT] loaded " + entry_->name + " +" + std::to_string(place_cnt) + "/" + std::to_string(need_load));
                return nullptr;
            }
        }
        // Load exact fuel count needed (prefer coal/charcoal first, then planks/logs/sticks)
        if (fin_fuel == 0 && fin_out < rem && (fin_in > 0 || have_raw > 0)) {
            int f_s = -1, best_prio = -1;
            std::string best_fn;
            for (int s = 38; s >= 3; s--) {
                const auto& it = g_client.open_container_slots[s];
                if (it.id <= 0 || it.count <= 0) continue;
                std::string fn = AltoContext::item_name_of(it.id);
                if (!is_fuel_name(fn)) continue;
                int prio = (fn == "coal" || fn == "charcoal") ? 3 : ((fn == "blaze_rod") ? 4 : ((fn == "stick") ? 1 : 2));
                if (prio > best_prio || (prio == best_prio && f_s >= 0 && it.count > g_client.open_container_slots[f_s].count)) {
                    best_prio = prio;
                    f_s = s;
                    best_fn = fn;
                }
            }
            if (f_s >= 3) {
                int need_smelt = std::max(1, std::min(fin_in > 0 ? fin_in : rem, std::max(1, rem - fin_out)));
                int fuel_need = (best_fn == "coal" || best_fn == "charcoal") ? ((need_smelt + 7) / 8)
                              : (best_fn == "blaze_rod") ? ((need_smelt + 11) / 12)
                              : (best_fn == "stick") ? (need_smelt * 2)
                              : ((need_smelt * 2 + 2) / 3);
                int f_cnt = g_client.open_container_slots[f_s].count;
                if (f_cnt > fuel_need && fuel_need <= 16) {
                    ctx.click_queue.push_back({-1, f_s, 0, 0, false});
                    for (int k = 0; k < fuel_need; k++) {
                        ctx.click_queue.push_back({-1, 1, 1, 0, false});
                    }
                    ctx.click_queue.push_back({-1, f_s, 0, 0, false});
                } else {
                    ctx.click_queue.push_back({-1, f_s, 0, 0, false});
                    ctx.click_queue.push_back({-1, 1, 0, 0, false});
                    ctx.click_queue.push_back({-1, f_s, 0, 0, false});
                }
                fuel_load_grace_ = 40;
                idle_no_burn_ticks_ = 0;
                if (!loaded_once_) {
                    loaded_once_ = true;
                    known_furnace_valid_ = true;
                    log_debug("[ALTO_SMELT] loaded fuel x" + std::to_string(std::min(f_cnt, fuel_need)) + " for " + entry_->name);
                }
                return nullptr;
            }
        }
        debug_state_ = u8"熔炼 " + altoclef_zh_item_name(entry_->name) + " (" + std::to_string(have + fin_out) + "/" + std::to_string(target_count_) + ")";
        return nullptr;
    }

    void on_stop(AltoContext& ctx) override {
        ctx.restore_baritone_break();
        if (g_client.open_container_id.load() > 0) {
            g_client.send_close_container(g_client.open_container_id.load());
        }
    }

private:
    const altoclef_cat::Entry* entry_;
    int target_count_;
    int fx_ = 0, fy_ = 0, fz_ = 0;
    bool placed_here_ = false, recover_furnace_ = false, loaded_once_ = false;
    bool known_furnace_valid_ = false, need_refuel_ = false;
    int known_fin_in_ = 0, known_fin_out_ = 0;
    int idle_no_burn_ticks_ = 0, fuel_load_grace_ = 0;
    int wait_ticks_ = 0, smelt_ticks_ = 0, break_ticks_ = 0, post_break_wait_ = 0, open_attempts_ = 0;
    int place_wait_ticks_ = 0, place_fails_ = 0;
    std::set<std::tuple<int, int, int>> bad_blocks_;
    std::set<std::tuple<int, int, int>> bad_place_spots_;
    uint64_t seen_fail_seq_ = 0;
    bool ignore_existing_furnace_ = false;
};

class KillAndLootTask : public AltoTask {
public:
    KillAndLootTask(std::string key, int count, std::string mob_name)
        : key_(std::move(key)), count_(count), mob_(std::move(mob_name)) {}

    bool is_finished(AltoContext& ctx) const override {
        return ctx.count_item_key(key_) >= count_;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const KillAndLootTask*>(other);
        return o && o->key_ == key_ && o->mob_ == mob_;
    }
    std::string debug_name() const override { return u8"狩猎 " + mob_; }

protected:
    void on_start(AltoContext&) override {
        tgt_eid_ = -1;
        tgt_ticks_ = 0;
        last_drop_eid_ = -1;
        last_drop_ticks_ = 0;
        drop_fail_seq_ = g_baritone.fail_seq;
        drop_skip_.clear();
        drop_attempts_.clear();
        mob_skip_.clear();
    }
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (altoclef_is_nether_only_resource(key_) && g_client.dimension_kind.load() != 1) {
            debug_state_ = u8"前往下界";
            return std::make_shared<EnterNetherTask>();
        }
        // Pickup nearby matching ground drops (ignore ambient trash, deep underwater drops, and persist attempts)
        for (auto it = drop_skip_.begin(); it != drop_skip_.end(); ) {
            if (--(it->second) <= 0) {
                drop_attempts_.erase(it->first);
                it = drop_skip_.erase(it);
            } else ++it;
        }
        for (auto it = mob_skip_.begin(); it != mob_skip_.end(); ) {
            if (--(it->second) <= 0) it = mob_skip_.erase(it);
            else ++it;
        }
        int drop_eid = -1;
        double dx = 0, dy = 0, dz = 0, best_dd = 14.0;
        {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            for (const auto& kv : g_client.entities) {
                const Entity& e = kv.second;
                if (!e.is_item) continue;
                if (drop_skip_.count(e.id)) continue;
                double max_vy = (e.id == last_drop_eid_) ? 6.0 : 4.5;
                if (std::fabs(e.y - g_player.y) > max_vy) continue;
                if (e.item.id <= 0 || !AltoContext::matches_key(AltoContext::item_name_of(e.item.id), key_)) continue;
                if (is_drop_deep_underwater(e.x, e.y, e.z)) continue;
                double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
                if (d < best_dd && d > 0.4) { best_dd = d; drop_eid = e.id; dx = e.x; dy = e.y; dz = e.z; }
            }
        }
        if (drop_eid >= 0) {
            if (drop_eid != last_drop_eid_) {
                last_drop_eid_ = drop_eid;
                drop_fail_seq_ = g_baritone.fail_seq;
            }
            bool baritone_failed = (g_baritone.fail_seq != drop_fail_seq_);
            int attempts = ++drop_attempts_[drop_eid];
            if (!baritone_failed && attempts <= 160) {
                debug_state_ = u8"拾取战利品";
                return std::make_shared<PickupDroppedItemTask>(key_, dx, dy, dz, drop_eid);
            } else {
                cluster_skip_nearby_drops(drop_skip_, drop_eid, dx, dy, dz, 1200);
                drop_attempts_.erase(drop_eid);
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                last_drop_eid_ = -1;
                drop_fail_seq_ = g_baritone.fail_seq;
            }
        } else {
            last_drop_eid_ = -1;
            drop_fail_seq_ = g_baritone.fail_seq;
        }

        int best_eid = -1;
        double best_d = 64.0, best_eff = 1e9, ax = 0, ay = 0, az = 0;
        {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            int self_id = g_client.entityId.load();
            for (const auto& kv : g_client.entities) {
                const Entity& e = kv.second;
                if (e.id == self_id || e.is_item || e.death_time > 0.0f || std::fabs(e.y - g_player.y) > 14.0) continue;
                if (mob_skip_.count(e.id)) continue;
                if (e.type < 0 || e.type >= (int)g_entity_renderer.entity_type_names.size()) continue;
                if (g_entity_renderer.entity_type_names[e.type] != mob_) continue;
                double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
                double max_d = (e.id == tgt_eid_) ? 74.0 : 64.0;
                double eff = (e.id == tgt_eid_) ? (d - 6.0) : d;
                if (d <= max_d && eff < best_eff) { best_eff = eff; best_d = d; best_eid = e.id; ax = e.x; ay = e.y; az = e.z; }
            }
        }
        if (best_eid < 0) {
            debug_state_ = u8"搜寻 " + altoclef_zh_mob_name(mob_);
            return std::make_shared<TimeoutWanderTask>(mob_);
        }
        if (best_eid != tgt_eid_) { tgt_eid_ = best_eid; tgt_ticks_ = 0; }
        if (g_client.open_container_id.load() > 0) {
            g_client.send_close_container(g_client.open_container_id.load());
        }
        tgt_ticks_++;
        if (tgt_ticks_ > 300) {
            mob_skip_[tgt_eid_] = 200;
            tgt_eid_ = -1; tgt_ticks_ = 0;
            return std::make_shared<TimeoutWanderTask>(mob_);
        }
        debug_state_ = u8"攻击 " + altoclef_zh_mob_name(mob_);
        if (best_d <= 3.1) {
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.clear_controls();
            ctx.aim_at(ax, ay + 0.7, az, 1.5f);
            if (ctx.kw) *ctx.kw = (best_d > 1.8);
            if (ctx.ksp) *ctx.ksp = g_player.on_ground && g_player.h_collision;
            int wslot = find_best_weapon_slot(false);
            if (wslot >= 0 && wslot < 9 && wslot != g_player.selected_slot) {
                g_player.selected_slot = wslot;
                g_client.send_held_slot(wslot);
                g_attack_cd_elapsed = 0.0f;
            }
            int wiid = 0;
            {
                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                wiid = g_client.player_slots[36 + g_player.selected_slot].id;
            }
            if (g_attack_cd_elapsed >= get_attack_cooldown_sec(wiid)) {
                bool alive = false;
                {
                    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                    auto it = g_client.entities.find(best_eid);
                    alive = (it != g_client.entities.end() && it->second.death_time <= 0.0f);
                }
                if (!alive) {
                    tgt_eid_ = -1;
                    tgt_ticks_ = 0;
                    return nullptr;
                }
                g_client.send_attack(best_eid);
                g_hand_swing = 0.001f;
                g_attack_cd_elapsed = 0.0f;
                log_debug("[ALTO_HUNT] attack=" + mob_ + " eid=" + std::to_string(best_eid) + " d=" + std::to_string(best_d));
            }
        } else {
            int mx = (int)std::floor(ax), my = (int)std::floor(ay), mz = (int)std::floor(az);
            if (!(g_baritone.is_running() &&
                  std::abs(g_baritone.goal_x - mx) <= 2 &&
                  std::abs(g_baritone.goal_z - mz) <= 2)) {
                ctx.navigate_baritone_to(mx, my, mz, false, true);
            }
        }
        return nullptr;
    }
    void on_stop(AltoContext& ctx) override { ctx.restore_baritone_break(); }

private:
    std::string key_, mob_;
    int count_, tgt_eid_ = -1, tgt_ticks_ = 0;
    int last_drop_eid_ = -1, last_drop_ticks_ = 0;
    uint64_t drop_fail_seq_ = 0;
    std::unordered_map<int, int> drop_skip_;
    std::unordered_map<int, int> drop_attempts_;
    std::unordered_map<int, int> mob_skip_;
};

class CataloguedResourceTask : public AltoTask {
public:
    CataloguedResourceTask(const altoclef_cat::Entry* entry, int target_count)
        : entry_(entry), target_count_(target_count) {}

    bool is_finished(AltoContext& ctx) const override {
        if (work_ && !work_->is_finished(ctx)) return false;
        return ctx.count_item_key(entry_->name) >= target_count_;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const CataloguedResourceTask*>(other);
        return o && o->entry_ == entry_ && o->target_count_ == target_count_;
    }
    std::string debug_name() const override { return entry_->name + " x" + std::to_string(target_count_); }

protected:
    void on_start(AltoContext&) override { work_.reset(); }
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (work_ && work_->is_active() && !work_->is_finished(ctx)) {
            debug_state_ = entry_->name + " x" + std::to_string(target_count_);
            return work_;
        }
        if (ctx.count_item_key(entry_->name) >= target_count_) {
            if (work_ && !work_->is_finished(ctx)) return work_;
            return nullptr;
        }
        // Mine if present in nearby loaded world (except when marked dontMineIfPresent!)
        if (entry_->mine_if_present) {
            int ox = 0, oy = 0, oz = 0;
            for (const auto& m : entry_->item_matches) {
                if (ctx.find_nearby_block(m, 16, ox, oy, oz)) {
                    work_ = std::make_shared<MineAndCollectTask>(entry_->name, target_count_, std::vector<std::string>{m}, altoclef_infer_block_mining_req(m));
                    debug_state_ = entry_->name + " x" + std::to_string(target_count_);
                    return work_;
                }
            }
        }
        switch (entry_->kind) {
            case altoclef_cat::ResourceKind::MINE:
            case altoclef_cat::ResourceKind::CROP:
            case altoclef_cat::ResourceKind::SHEAR:
                work_ = std::make_shared<MineAndCollectTask>(entry_->name, target_count_, entry_->mine_blocks, entry_->req);
                break;
            case altoclef_cat::ResourceKind::CRAFT_2X2:
                work_ = std::make_shared<CraftInInventoryTask>(entry_, target_count_);
                break;
            case altoclef_cat::ResourceKind::CRAFT_3X3:
                work_ = std::make_shared<CraftInTableTask>(entry_, target_count_);
                break;
            case altoclef_cat::ResourceKind::SMELT:
                work_ = std::make_shared<SmeltInFurnaceTask>(entry_, target_count_);
                break;
            case altoclef_cat::ResourceKind::MOB_DROP:
                work_ = std::make_shared<KillAndLootTask>(entry_->name, target_count_, entry_->mob_entity);
                break;
        }
        debug_state_ = entry_->name + " x" + std::to_string(target_count_);
        return work_;
    }
    void on_stop(AltoContext&) override { work_.reset(); }

private:
    const altoclef_cat::Entry* entry_;
    int target_count_;
    std::shared_ptr<AltoTask> work_;
};

static bool is_food_pts_key_local(const std::string& raw_key) {
    std::string k = raw_key;
    if (k.rfind("minecraft:", 0) == 0) k = k.substr(10);
    for (char& c : k) c = (char)std::tolower((unsigned char)c);
    return k == "food_pts" || k == "saturation" || k == "food_sat" ||
           raw_key == (const char*)u8"饱和度" || raw_key == (const char*)u8"饱食度";
}

static std::string smart_food_dominant_cooked_key() {
    static const std::pair<const char*, const char*> kMap[7] = {
        {"beef", "cooked_beef"},
        {"porkchop", "cooked_porkchop"},
        {"mutton", "cooked_mutton"},
        {"chicken", "cooked_chicken"},
        {"rabbit", "cooked_rabbit"},
        {"cod", "cooked_cod"},
        {"salmon", "cooked_salmon"},
    };
    int best_val = 0;
    std::string best_cooked;
    static const int kGain[7] = {5, 5, 4, 4, 3, 3, 4}; // cooked - raw delta per item
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    std::unordered_map<std::string, int> counts;
    for (int s = 9; s <= 44 && s < (int)g_client.player_slots.size(); s++) {
        const SlotItem& it = g_client.player_slots[s];
        if (it.id <= 0 || it.count <= 0) continue;
        std::string nm = AltoContext::item_name_of(it.id);
        if (is_raw_meat_name(nm)) counts[nm] += it.count;
    }
    for (int i = 0; i < 7; i++) {
        auto it = counts.find(kMap[i].first);
        if (it != counts.end()) {
            int val = it->second * kGain[i];
            if (val > best_val) { best_val = val; best_cooked = kMap[i].second; }
        }
    }
    return best_cooked;
}

static bool smart_food_animal_info(const std::string& en, double& out_prio, double& out_raw_pts, double& out_cooked_pts) {
    if (en == "cow" || en == "mooshroom") { out_prio = 1.00; out_raw_pts = 6.0; out_cooked_pts = 16.0; return true; }
    if (en == "pig")                      { out_prio = 0.85; out_raw_pts = 6.0; out_cooked_pts = 16.0; return true; }
    if (en == "sheep")                    { out_prio = 0.70; out_raw_pts = 3.0; out_cooked_pts = 9.0;  return true; }
    if (en == "chicken")                  { out_prio = 0.50; out_raw_pts = 2.0; out_cooked_pts = 6.0;  return true; }
    if (en == "rabbit")                   { out_prio = 0.45; out_raw_pts = 2.1; out_cooked_pts = 3.5;  return true; }
    return false;
}

static bool is_edible_drop_name(const std::string& nm) {
    return is_raw_meat_name(nm) || is_cooked_meat_name(nm) ||
           nm == "bread" || nm == "apple" || nm == "carrot" || nm == "potato" ||
           nm == "baked_potato" || nm == "sweet_berries" || nm == "melon_slice" ||
           nm == "pumpkin_pie" || nm == "dried_kelp" || nm == "hay_block";
}

class SmartFoodGainTask : public AltoTask {
public:
    explicit SmartFoodGainTask(int delta_pts) : delta_pts_(std::max(1, delta_pts)) {}

    bool is_finished(AltoContext&) const override {
        return started_ && AltoContext::edible_food_points() >= goal_edible_ - 0.01;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const SmartFoodGainTask*>(other);
        return o && o->delta_pts_ == delta_pts_;
    }
    std::string debug_name() const override {
        return std::string("food_pts +") + std::to_string(delta_pts_);
    }

protected:
    void on_start(AltoContext&) override {
        started_ = true;
        start_edible_ = AltoContext::edible_food_points();
        goal_edible_ = start_edible_ + (double)delta_pts_;
        smelt_sub_.reset();
        hay_sub_.reset();
        tgt_eid_ = -1;
        tgt_ticks_ = 0;
        drop_eid_ = -1;
        drop_ticks_ = 0;
        animal_skip_.clear();
        drop_skip_.clear();
        fail_seq_ = g_baritone.fail_seq;
        log_debug("[SMART_FOOD] start delta=" + std::to_string(delta_pts_) +
                  " start_edible=" + std::to_string(start_edible_) +
                  " goal_edible=" + std::to_string(goal_edible_));
    }

    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (!started_) on_start(ctx);
        if (AltoContext::edible_food_points() >= goal_edible_ - 0.01) {
            smelt_sub_.reset();
            hay_sub_.reset();
            return nullptr;
        }
        for (auto it = animal_skip_.begin(); it != animal_skip_.end(); ) {
            if (--(it->second) <= 0) it = animal_skip_.erase(it); else ++it;
        }
        for (auto it = drop_skip_.begin(); it != drop_skip_.end(); ) {
            if (--(it->second) <= 0) it = drop_skip_.erase(it); else ++it;
        }

        // Continue active furnace smelting subtask cleanly until finished
        if (smelt_sub_) {
            if (smelt_sub_->is_finished(ctx)) {
                smelt_sub_->stop(ctx);
                smelt_sub_.reset();
            } else {
                debug_state_ = u8"烧烤增效中";
                return smelt_sub_;
            }
        }
        if (hay_sub_) {
            if (hay_sub_->is_finished(ctx)) {
                hay_sub_->stop(ctx);
                hay_sub_.reset();
            } else {
                debug_state_ = u8"收集干草块做面包";
                return hay_sub_;
            }
        }

        // Pick up nearby edible meat/food drops first
        int found_drop = -1;
        double dx = 0, dy = 0, dz = 0, best_dd = 18.0;
        {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            for (const auto& kv : g_client.entities) {
                const Entity& e = kv.second;
                if (!e.is_item || e.item.id <= 0) continue;
                if (drop_skip_.count(e.id)) continue;
                std::string nm = AltoContext::item_name_of(e.item.id);
                if (!is_edible_drop_name(nm)) continue;
                double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
                if (std::fabs(e.y - g_player.y) > 4.5) continue;
                if (d < best_dd) { best_dd = d; found_drop = e.id; dx = e.x; dy = e.y; dz = e.z; }
            }
        }
        if (found_drop >= 0) {
            if (found_drop != drop_eid_) { drop_eid_ = found_drop; drop_ticks_ = 0; fail_seq_ = g_baritone.fail_seq; }
            drop_ticks_++;
            if (g_baritone.fail_seq != fail_seq_ || drop_ticks_ > 120) {
                cluster_skip_nearby_drops(drop_skip_, found_drop, dx, dy, dz, 800);
                drop_eid_ = -1; drop_ticks_ = 0;
            } else {
                double hd = std::hypot(dx - g_player.x, dz - g_player.z);
                if (hd <= 3.0 && std::fabs(dy - g_player.y) <= 1.2 &&
                    is_horizontal_line_walkable(g_player.x, g_player.y, g_player.z, dx, dy, dz)) {
                    if (ctx.override_controls) *ctx.override_controls = true;
                    g_baritone.clear_goal();
                    ctx.restore_baritone_break();
                    ctx.clear_controls();
                    ctx.walk_toward(dx, dz, false, true);
                } else {
                    ctx.navigate_baritone_to((int)std::floor(dx), (int)std::floor(dy + 0.1), (int)std::floor(dz), true, true);
                }
                debug_state_ = u8"拾取掉落食物";
                return nullptr;
            }
        }

        double cur_ed = AltoContext::edible_food_points();
        double pot_ed = AltoContext::potential_food_points();
        double rem_pts = std::max(0.0, goal_edible_ - cur_ed);
        int raw_cnt = AltoContext::count_raw_meat();

        // Scan loaded huntable animals within 64m FIRST so abundant herds choose fast_hunt over smelting
        int total_animals = 0, near32_animals = 0;
        double nearby_raw_pts = 0.0;
        int best_eid = -1;
        double best_score = -1.0;
        double bx = 0, by = 0, bz = 0, bd = 999.0;
        std::string best_name;
        {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            for (const auto& kv : g_client.entities) {
                const Entity& e = kv.second;
                if (e.is_item || e.death_time > 0.0f || e.type < 0 || e.type >= (int)g_entity_renderer.entity_type_names.size()) continue;
                if (animal_skip_.count(e.id)) continue;
                const std::string& en = g_entity_renderer.entity_type_names[e.type];
                double prio = 0.0, rp = 0.0, cp = 0.0;
                if (!smart_food_animal_info(en, prio, rp, cp)) continue;
                double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
                if (d > 64.0 || std::fabs(e.y - g_player.y) > 22.0) continue;
                total_animals++;
                if (d <= 32.0) near32_animals++;
                nearby_raw_pts += rp;
                double sc = prio / (d + 4.0);
                if (sc > best_score) {
                    best_score = sc; best_eid = e.id; bx = e.x; by = e.y; bz = e.z; bd = d; best_name = en;
                }
            }
        }

        bool fast_hunt = (total_animals >= 4 && nearby_raw_pts >= rem_pts * 1.10 && rem_pts <= 36.0);

        // Case A: When NOT in fast_hunt mode (animals are scarce / large target), smelt existing raw meat if enough
        if (!fast_hunt && raw_cnt > 0 && pot_ed >= goal_edible_ - 0.01) {
            std::string ck = smart_food_dominant_cooked_key();
            if (const auto* e = altoclef_cat::find(ck)) {
                int need_tot = ctx.count_item_key(e->name) + ctx.count_item_key(e->smelt_input);
                smelt_sub_ = altoclef_make_smelt_task(e, std::max(1, need_tot));
                log_debug("[SMART_FOOD] strategy=smelt_existing cooked=" + ck + " target=" + std::to_string(need_tot));
                return smelt_sub_;
            }
        }

        // Case C early smelt: scarce animals and no animal within 32m, cook what we have now!
        if (!fast_hunt && raw_cnt > 0 && near32_animals == 0) {
            std::string ck = smart_food_dominant_cooked_key();
            if (const auto* e = altoclef_cat::find(ck)) {
                int need_tot = ctx.count_item_key(e->name) + ctx.count_item_key(e->smelt_input);
                smelt_sub_ = altoclef_make_smelt_task(e, std::max(1, need_tot));
                log_debug("[SMART_FOOD] strategy=hunt_and_smelt cooked=" + ck + " target=" + std::to_string(need_tot));
                return smelt_sub_;
            }
        }

        // Hunt best prioritized animal (cows first!)
        if (best_eid >= 0) {
            if (best_eid != tgt_eid_) {
                tgt_eid_ = best_eid;
                tgt_ticks_ = 0;
                fail_seq_ = g_baritone.fail_seq;
                last_hp_seen_ = -1.0f;
            }
            tgt_ticks_++;
            if (g_baritone.fail_seq != fail_seq_ || tgt_ticks_ > 260) {
                animal_skip_[best_eid] = 360;
                tgt_eid_ = -1; tgt_ticks_ = 0;
                g_baritone.clear_goal();
                return nullptr;
            }
            if (g_client.open_container_id.load() > 0) g_client.send_close_container(g_client.open_container_id.load());
            int cur_done = (int)std::max(0.0, std::round(cur_ed - start_edible_));
            debug_state_ = (fast_hunt ? std::string(u8"快速打猎 ") : std::string(u8"狩猎+烧烤 ")) +
                           altoclef_zh_mob_name(best_name) + " (+" + std::to_string(cur_done) + "/+" + std::to_string(delta_pts_) + ")";
            if (bd <= 3.1 && std::fabs(by - g_player.y) <= 2.4) {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                ctx.clear_controls();
                ctx.aim_at(bx, by + 0.6, bz, 1.5f);
                int wslot = ctx.pull_to_hotbar([](const std::string& n, int) {
                    return ends_with(n, "_sword") || ends_with(n, "_axe");
                });
                if (wslot >= 0 && wslot != g_player.selected_slot) {
                    g_player.selected_slot = wslot;
                    g_client.send_held_slot(wslot);
                }
                if (bd > 1.8) ctx.walk_toward(bx, bz, false, true);
                int wiid = 0;
                {
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    wiid = g_client.player_slots[36 + g_player.selected_slot].id;
                }
                if (g_attack_cd_elapsed >= get_attack_cooldown_sec(wiid)) {
                    bool alive = false;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        auto it = g_client.entities.find(best_eid);
                        alive = (it != g_client.entities.end() && it->second.death_time <= 0.0f);
                    }
                    if (!alive) { tgt_eid_ = -1; tgt_ticks_ = 0; return nullptr; }
                    g_client.send_attack(best_eid);
                    g_hand_swing = 0.001f;
                    g_attack_cd_elapsed = 0.0f;
                }
            } else {
                ctx.navigate_baritone_to((int)std::floor(bx), (int)std::floor(by + 0.1), (int)std::floor(bz), true, true);
            }
            return nullptr;
        }

        // Case D: zero animals within 64m -> smelt any meat, or grab nearby hay_block, or wander on surface
        if (raw_cnt > 0) {
            std::string ck = smart_food_dominant_cooked_key();
            if (const auto* e = altoclef_cat::find(ck)) {
                int need_tot = ctx.count_item_key(e->name) + ctx.count_item_key(e->smelt_input);
                smelt_sub_ = altoclef_make_smelt_task(e, std::max(1, need_tot));
                return smelt_sub_;
            }
        }
        int hx = 0, hy = 0, hz = 0;
        if (ctx.find_nearby_block("hay_block", 28, hx, hy, hz, nullptr, -4, 8)) {
            hay_sub_ = altoclef_get_item_task("bread", std::max(1, (int)std::ceil(rem_pts / 5.0)));
            return hay_sub_;
        }
        debug_state_ = u8"搜寻牛/猪等动物补充饱和度";
        return std::make_shared<TimeoutWanderTask>("food_pts");
    }

    void on_stop(AltoContext& ctx) override {
        if (smelt_sub_) { smelt_sub_->stop(ctx); smelt_sub_.reset(); }
        if (hay_sub_) { hay_sub_->stop(ctx); hay_sub_.reset(); }
        ctx.restore_baritone_break();
    }

private:
    int delta_pts_;
    bool started_ = false;
    double start_edible_ = 0.0;
    double goal_edible_ = 0.0;
    int tgt_eid_ = -1;
    int tgt_ticks_ = 0;
    int drop_eid_ = -1;
    int drop_ticks_ = 0;
    float last_hp_seen_ = -1.0f;
    int fail_seq_ = 0;
    std::unordered_map<int, int> animal_skip_;
    std::unordered_map<int, int> drop_skip_;
    std::shared_ptr<AltoTask> smelt_sub_;
    std::shared_ptr<AltoTask> hay_sub_;
};

class ResourceListTask : public AltoTask {
public:
    explicit ResourceListTask(std::vector<std::pair<std::string, int>> targets)
        : targets_(std::move(targets)), done_flags_(targets_.size(), false) {}

    bool is_finished(AltoContext& ctx) const override {
        if (cur_ && !cur_->is_finished(ctx)) return false;
        for (size_t i = 0; i < targets_.size(); i++) {
            if (is_food_pts_key_local(targets_[i].first)) {
                if (!done_flags_[i]) return false;
            } else {
                if (ctx.count_item_key(targets_[i].first) < targets_[i].second) return false;
            }
        }
        return true;
    }
    bool is_equal(const AltoTask* other) const override {
        auto* o = dynamic_cast<const ResourceListTask*>(other);
        return o && o->targets_ == targets_;
    }
    std::string debug_name() const override {
        if (targets_.empty()) return "ResourceList";
        return targets_[idx_ < targets_.size() ? idx_ : 0].first + " x" + std::to_string(targets_[idx_ < targets_.size() ? idx_ : 0].second);
    }

protected:
    void on_start(AltoContext&) override {
        idx_ = 0;
        cur_.reset();
        done_flags_.assign(targets_.size(), false);
    }
    std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) override {
        if (cur_) {
            if (!cur_->is_finished(ctx)) return cur_;
            if (idx_ < done_flags_.size()) done_flags_[idx_] = true;
            cur_.reset();
        }
        for (size_t i = 0; i < targets_.size(); i++) {
            if (is_food_pts_key_local(targets_[i].first)) {
                if (!done_flags_[i]) {
                    idx_ = i;
                    cur_ = altoclef_get_item_task(targets_[i].first, targets_[i].second);
                    debug_state_ = std::string(u8"饱和度 +") + std::to_string(targets_[i].second);
                    return cur_;
                }
            } else if (ctx.count_item_key(targets_[i].first) < targets_[i].second) {
                idx_ = i;
                cur_ = altoclef_get_item_task(targets_[i].first, targets_[i].second);
                debug_state_ = targets_[i].first + " x" + std::to_string(targets_[i].second);
                return cur_;
            }
        }
        cur_.reset();
        return nullptr;
    }
    void on_stop(AltoContext&) override { cur_.reset(); }

private:
    std::vector<std::pair<std::string, int>> targets_;
    std::vector<bool> done_flags_;
    size_t idx_ = 0;
    std::shared_ptr<AltoTask> cur_;
};

} // namespace

// ============================================================================
// Public Factories & Dependency Tree Formatter
// ============================================================================

altoclef_cat::MiningReq altoclef_infer_block_mining_req(const std::string& bn) {
    if (bn == "obsidian" || bn == "crying_obsidian" || bn == "ancient_debris" || bn == "netherite_block") {
        return altoclef_cat::MiningReq::DIAMOND;
    }
    if (bn.find("diamond_ore") != std::string::npos || bn.find("gold_ore") != std::string::npos ||
        bn.find("emerald_ore") != std::string::npos || bn.find("redstone_ore") != std::string::npos ||
        bn == "diamond_block" || bn == "gold_block" || bn == "emerald_block") {
        return altoclef_cat::MiningReq::IRON;
    }
    if (bn.find("iron_ore") != std::string::npos || bn.find("copper_ore") != std::string::npos ||
        bn.find("lapis_ore") != std::string::npos || bn == "iron_block" || bn == "copper_block") {
        return altoclef_cat::MiningReq::STONE;
    }
    if (bn == "stone" || bn == "cobblestone" || bn == "deepslate" || bn == "cobbled_deepslate" ||
        bn == "andesite" || bn == "granite" || bn == "diorite" || bn == "tuff" || bn == "calcite" ||
        bn == "coal_ore" || bn == "deepslate_coal_ore" || bn == "furnace" || bn.find("brick") != std::string::npos) {
        return altoclef_cat::MiningReq::WOOD;
    }
    return altoclef_cat::MiningReq::HAND;
}

bool altoclef_is_nether_only_resource(const std::string& raw_key) {
    std::string key = raw_key;
    if (key.rfind("minecraft:", 0) == 0) key = key.substr(10);
    static const std::set<std::string> kNetherOnly = {
        "ancient_debris", "netherite_scrap", "netherrack", "nether_brick", "nether_bricks",
        "quartz", "nether_quartz_ore", "nether_gold_ore", "soul_sand", "soul_soil",
        "glowstone_dust", "glowstone", "magma_block", "blackstone", "basalt",
        "gilded_blackstone", "crying_obsidian", "nether_wart", "nether_wart_block",
        "warped_wart_block", "shroomlight", "crimson_stem", "warped_stem",
        "crimson_hyphae", "warped_hyphae", "crimson_fungus", "warped_fungus",
        "crimson_roots", "warped_roots", "weeping_vines", "twisting_vines",
        "crimson_leaves", "warped_leaves", "blaze_rod", "blaze_powder",
        "magma_cream", "ghast_tear", "wither_skeleton_skull", "quartz_block",
        "smooth_quartz", "polished_blackstone", "polished_basalt",
        "crimson_planks", "warped_planks"
    };
    return kNetherOnly.count(key) > 0;
}

bool altoclef_needs_nether_recursively(const std::string& raw_key, int depth) {
    if (depth > 6) return false;
    std::string key = raw_key;
    if (key.rfind("minecraft:", 0) == 0) key = key.substr(10);
    if (altoclef_is_nether_only_resource(key)) return true;
    const auto* e = altoclef_cat::find(key);
    if (!e) return false;
    if (!e->smelt_input.empty() && altoclef_needs_nether_recursively(e->smelt_input, depth + 1)) return true;
    for (int i = 0; i < 9; i++) {
        const std::string& sk = e->recipe_slots[i];
        if (!sk.empty() && altoclef_needs_nether_recursively(sk, depth + 1)) return true;
    }
    return false;
}

bool altoclef_is_food_pts_key(const std::string& raw_key) {
    return is_food_pts_key_local(raw_key);
}

std::string altoclef_food_strategy_label(int rem_pts, int& out_animals, int& out_cows, bool& out_fast_hunt) {
    out_animals = 0;
    out_cows = 0;
    out_fast_hunt = false;
    double raw_pts = 0.0;
    {
        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
        for (const auto& kv : g_client.entities) {
            const Entity& e = kv.second;
            if (e.is_item || e.death_time > 0.0f || e.type < 0 || e.type >= (int)g_entity_renderer.entity_type_names.size()) continue;
            const std::string& en = g_entity_renderer.entity_type_names[e.type];
            double prio = 0.0, rp = 0.0, cp = 0.0;
            if (!smart_food_animal_info(en, prio, rp, cp)) continue;
            double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
            if (d > 64.0 || std::fabs(e.y - g_player.y) > 22.0) continue;
            out_animals++;
            if (en == "cow" || en == "mooshroom") out_cows++;
            raw_pts += rp;
        }
    }
    if (out_animals >= 4 && raw_pts >= (double)rem_pts * 1.10 && rem_pts <= 36) {
        out_fast_hunt = true;
        return std::string((const char*)u8"快速打猎 (动物") + std::to_string(out_animals) + (const char*)u8"只，优先牛)";
    }
    if (out_animals >= 1) {
        out_fast_hunt = false;
        return std::string((const char*)u8"狩猎+烧烤增效 (动物较少:") + std::to_string(out_animals) + (const char*)u8"只)";
    }
    return (const char*)u8"搜寻动物/干草块补充";
}

std::shared_ptr<AltoTask> altoclef_get_item_task(const std::string& raw_key, int count) {
    std::string key = raw_key;
    if (key.rfind("minecraft:", 0) == 0) key = key.substr(10);
    if (is_food_pts_key_local(key)) return std::make_shared<SmartFoodGainTask>(count);
    if (key == "water_bucket") return std::make_shared<CollectWaterBucketTask>(count);
    if (key == "obsidian") return std::make_shared<CollectObsidianTask>(count);
    if (const auto* entry = altoclef_cat::find(key)) {
        return std::make_shared<CataloguedResourceTask>(entry, count);
    }
    // Generic fallback for any valid world block/item name not in TaskCatalogue
    return std::make_shared<MineAndCollectTask>(key, count, std::vector<std::string>{key}, altoclef_infer_block_mining_req(key));
}

std::shared_ptr<AltoTask> altoclef_make_smelt_task(const altoclef_cat::Entry* entry, int count) {
    return std::make_shared<SmeltInFurnaceTask>(entry, count);
}

std::shared_ptr<AltoTask> altoclef_make_kill_loot_task(const std::string& key, int count, const std::string& mob_name) {
    return std::make_shared<KillAndLootTask>(key, count, mob_name);
}

std::shared_ptr<AltoTask> altoclef_make_catalogued_list_task(const std::vector<std::pair<std::string, int>>& targets) {
    return std::make_shared<ResourceListTask>(targets);
}

std::string altoclef_zh_item_name(const std::string& raw_key) {
    std::string key = raw_key;
    if (key.rfind("minecraft:", 0) == 0) key = key.substr(10);
    if (key.empty()) return "";
    if (key == "log" || key == "logs") return u8"原木";
    if (key == "planks") return u8"木板";
    if (key == "wool") return u8"羊毛";
    if (key == "bed") return u8"床";
    if (key == "food") return u8"食物";
    if (is_food_pts_key_local(key)) return u8"饱和度选项";
    if (key == "fuel") return u8"燃料";
    if (key == "coal_or_charcoal") return u8"煤炭/木炭";
    if (key == "stone_or_cobblestone") return u8"圆石/石头";

    std::string ik = "item.minecraft." + key;
    std::string t = translate_key(ik, {}, "");
    if (!t.empty() && t != ik) return t;
    std::string bk = "block.minecraft." + key;
    t = translate_key(bk, {}, "");
    if (!t.empty() && t != bk) return t;
    std::string ek = "entity.minecraft." + key;
    t = translate_key(ek, {}, "");
    if (!t.empty() && t != ek) return t;
    return key;
}

std::string altoclef_zh_mob_name(const std::string& raw_mob) {
    std::string mob = raw_mob;
    if (mob.rfind("minecraft:", 0) == 0) mob = mob.substr(10);
    if (mob.empty()) return u8"生物";
    std::string ek = "entity.minecraft." + mob;
    std::string t = translate_key(ek, {}, "");
    if (!t.empty() && t != ek) return t;
    if (mob == "cow") return u8"牛";
    if (mob == "pig") return u8"猪";
    if (mob == "sheep") return u8"绵羊";
    if (mob == "chicken") return u8"鸡";
    if (mob == "rabbit") return u8"兔子";
    if (mob == "cod") return u8"鳕鱼";
    if (mob == "salmon") return u8"鲑鱼";
    if (mob == "zombie") return u8"僵尸";
    if (mob == "skeleton") return u8"骷髅";
    if (mob == "creeper") return u8"苦力怕";
    if (mob == "spider") return u8"蜘蛛";
    if (mob == "enderman") return u8"末影人";
    if (mob == "blaze") return u8"烈焰人";
    return mob;
}

int altoclef_item_id_for_key(const std::string& raw_key) {
    std::string key = raw_key;
    if (key.rfind("minecraft:", 0) == 0) key = key.substr(10);
    if (key == "log" || key == "logs") key = "oak_log";
    else if (key == "planks") key = "oak_planks";
    else if (key == "wool") key = "white_wool";
    else if (key == "bed") key = "white_bed";
    else if (key == "food" || is_food_pts_key_local(key)) key = "cooked_beef";
    else if (key == "fuel" || key == "coal_or_charcoal") key = "coal";
    else if (key == "stone_or_cobblestone") key = "cobblestone";

    static std::unordered_map<std::string, int> s_id_map;
    if (s_id_map.empty() && !g_item_names.empty()) {
        s_id_map.reserve(g_item_names.size() * 2);
        for (int i = 1; i < (int)g_item_names.size(); i++) {
            if (!g_item_names[i].empty()) s_id_map.emplace(g_item_names[i], i);
        }
    }
    auto it = s_id_map.find(key);
    if (it != s_id_map.end()) return it->second;
    if (const auto* e = altoclef_cat::find(key)) {
        for (const auto& m : e->item_matches) {
            auto it2 = s_id_map.find(m);
            if (it2 != s_id_map.end()) return it2->second;
        }
    }
    return 0;
}

static float estimate_mine_unit_sec(const std::string& key, bool& out_deep, bool& out_nether) {
    if (key == "ancient_debris" || key == "netherite_scrap" || key == "netherite_ingot" ||
        key == "blaze_rod" || key == "quartz" || key == "netherrack" || key == "soul_sand") {
        out_nether = true;
        return 65.0f;
    }
    if (key == "diamond" || key == "emerald") {
        out_deep = true;
        return 32.0f;
    }
    if (key == "obsidian" || key == "crying_obsidian") {
        out_deep = true;
        return 12.0f;
    }
    if (key == "raw_gold" || key == "redstone" || key == "lapis_lazuli" || key == "gold_ore") {
        out_deep = true;
        return 14.0f;
    }
    if (key == "raw_iron" || key == "coal" || key == "raw_copper" || key == "iron_ore" || key == "coal_ore") {
        return 7.5f;
    }
    if (key == "log" || ends_with(key, "_log") || key == "cobblestone" || key == "stone" ||
        key == "dirt" || key == "sand" || key == "gravel" || key == "oak_log") {
        return 3.5f;
    }
    return 6.0f;
}

static float estimate_mine_base_sec(const std::string& key) {
    if (key == "ancient_debris" || key == "netherite_scrap" || key == "blaze_rod") return 90.0f;
    if (key == "diamond" || key == "emerald") return 45.0f;
    if (key == "obsidian") return 15.0f;
    if (key == "raw_gold" || key == "redstone" || key == "lapis_lazuli") return 22.0f;
    if (key == "raw_iron" || key == "coal" || key == "raw_copper") return 12.0f;
    if (key == "log" || ends_with(key, "_log") || key == "cobblestone" || key == "stone" || key == "dirt") return 4.0f;
    return 8.0f;
}

struct BuildTreeNodeTmp {
    std::string key;
    TaskTreeNode data;
    std::vector<BuildTreeNodeTmp> children;
};

struct TreeBlockCheckCache {
    bool furn_done = false, has_furn = false;
    bool tbl_done = false, has_tbl = false;
    bool portal_done = false, has_portal = false;
};

static BuildTreeNodeTmp make_enter_nether_tree_node(int depth, int max_depth, AltoContext& ctx,
                                                    std::set<std::string>& visiting,
                                                    AltoWorkloadMetrics& metrics,
                                                    TreeBlockCheckCache& bcache);

static BuildTreeNodeTmp build_tree_node_rec(const std::string& raw_key, int count, int depth, int max_depth,
                                            AltoContext& ctx, std::set<std::string>& visiting,
                                            AltoWorkloadMetrics& metrics, TreeBlockCheckCache& bcache) {
    std::string key = raw_key;
    if (key.rfind("minecraft:", 0) == 0) key = key.substr(10);
    BuildTreeNodeTmp res;
    res.key = key;
    res.data.depth = depth;
    res.data.item_id = altoclef_item_id_for_key(key);

    if (is_food_pts_key_local(key)) {
        int animals = 0, cows = 0;
        bool fast_h = false;
        std::string strat = altoclef_food_strategy_label(count, animals, cows, fast_h);
        res.data.title_zh = std::string((const char*)u8"饱和度选项 (+") + std::to_string(count) + ")";
        res.data.action_zh = strat;
        int cur_ed = (int)std::round(AltoContext::edible_food_points());
        res.data.progress_zh = std::string((const char*)u8"当前食物 ") + std::to_string(cur_ed);
        res.data.progress = 0.0f;
        res.data.status = TaskNodeStatus::ACTIVE;
        res.data.eta_sec = fast_h ? (float)std::max(10, count * 2) : (float)std::max(25, count * 4);
        return res;
    }

    int have = ctx.count_item_key(key);
    int clamped_have = std::min(have, count);
    int need_rem = std::max(0, count - have);
    res.data.title_zh = altoclef_zh_item_name(key) + u8" ×" + std::to_string(count);
    res.data.progress_zh = std::to_string(clamped_have) + "/" + std::to_string(count);
    res.data.progress = (count > 0) ? std::clamp((float)have / (float)count, 0.0f, 1.0f) : 1.0f;

    const auto* e = altoclef_cat::find(key);
    if (need_rem == 0) {
        res.data.status = TaskNodeStatus::DONE;
        res.data.eta_sec = 0.0f;
        res.data.action_zh = u8"已就绪";
        return res;
    }

    if (!e) {
        res.data.action_zh = u8"直接采集";
        float unit = estimate_mine_unit_sec(key, metrics.needs_deep_mine, metrics.needs_nether);
        res.data.eta_sec = estimate_mine_base_sec(key) + unit * (float)need_rem;
        metrics.rem_mine_blocks += need_rem;
        if (altoclef_is_nether_only_resource(key) && g_client.dimension_kind.load() != 1 && depth < max_depth && !visiting.count("__enter_nether__")) {
            metrics.needs_nether = true;
            visiting.insert("__enter_nether__");
            res.children.push_back(make_enter_nether_tree_node(depth + 1, max_depth, ctx, visiting, metrics, bcache));
            visiting.erase("__enter_nether__");
            res.data.eta_sec += res.children.back().data.eta_sec;
        }
        return res;
    }

    if (depth >= max_depth || visiting.count(e->name)) {
        res.data.action_zh = u8"子任务省略";
        res.data.eta_sec = 6.0f;
        return res;
    }

    visiting.insert(e->name);
    float self_eta = 0.0f;
    if (e->kind == altoclef_cat::ResourceKind::MINE || e->kind == altoclef_cat::ResourceKind::CROP ||
        e->kind == altoclef_cat::ResourceKind::SHEAR) {
        const char* req_s = (e->req == altoclef_cat::MiningReq::HAND) ? u8"空手" :
                            (e->req == altoclef_cat::MiningReq::WOOD) ? u8"需木镐+" :
                            (e->req == altoclef_cat::MiningReq::STONE) ? u8"需石镐+" :
                            (e->req == altoclef_cat::MiningReq::IRON) ? u8"需铁镐+" : u8"需钻石镐";
        res.data.action_zh = std::string(u8"挖掘(") + req_s + ")";
        float unit = estimate_mine_unit_sec(e->name, metrics.needs_deep_mine, metrics.needs_nether);
        self_eta = estimate_mine_base_sec(e->name) + unit * (float)need_rem;
        metrics.rem_mine_blocks += need_rem;
        if (e->req == altoclef_cat::MiningReq::WOOD && !ctx.has_mining_req(e->req)) {
            res.children.push_back(build_tree_node_rec("wooden_pickaxe", 1, depth + 1, max_depth, ctx, visiting, metrics, bcache));
        } else if (e->req == altoclef_cat::MiningReq::STONE && !ctx.has_mining_req(e->req)) {
            res.children.push_back(build_tree_node_rec("stone_pickaxe", 1, depth + 1, max_depth, ctx, visiting, metrics, bcache));
        } else if (e->req == altoclef_cat::MiningReq::IRON && !ctx.has_mining_req(e->req)) {
            res.children.push_back(build_tree_node_rec("iron_pickaxe", 1, depth + 1, max_depth, ctx, visiting, metrics, bcache));
        } else if (e->req == altoclef_cat::MiningReq::DIAMOND && !ctx.has_mining_req(e->req)) {
            res.children.push_back(build_tree_node_rec("diamond_pickaxe", 1, depth + 1, max_depth, ctx, visiting, metrics, bcache));
        }
        if (altoclef_is_nether_only_resource(e->name) && g_client.dimension_kind.load() != 1 && !visiting.count("__enter_nether__")) {
            metrics.needs_nether = true;
            visiting.insert("__enter_nether__");
            res.children.push_back(make_enter_nether_tree_node(depth + 1, max_depth, ctx, visiting, metrics, bcache));
            visiting.erase("__enter_nether__");
        }
    } else if (e->kind == altoclef_cat::ResourceKind::MOB_DROP) {
        res.data.action_zh = std::string(u8"狩猎 ") + altoclef_zh_mob_name(e->mob_entity);
        self_eta = 28.0f * (float)need_rem;
        metrics.rem_mob_kills += need_rem;
        if (altoclef_is_nether_only_resource(e->name) || e->name == "blaze_rod" || e->mob_entity == "blaze") {
            metrics.needs_nether = true;
            if (g_client.dimension_kind.load() != 1 && !visiting.count("__enter_nether__")) {
                visiting.insert("__enter_nether__");
                res.children.push_back(make_enter_nether_tree_node(depth + 1, max_depth, ctx, visiting, metrics, bcache));
                visiting.erase("__enter_nether__");
            }
        }
    } else if (e->kind == altoclef_cat::ResourceKind::SMELT) {
        res.data.action_zh = u8"熔炉熔炼";
        self_eta = 8.0f + 10.0f * (float)need_rem;
        metrics.rem_smelt_items += need_rem;
        if (!e->smelt_input.empty()) {
            res.children.push_back(build_tree_node_rec(e->smelt_input, need_rem, depth + 1, max_depth, ctx, visiting, metrics, bcache));
        }
        int fuel_coal = (need_rem + 7) / 8;
        if (fuel_coal > 0 && ctx.count_fuel_units() < need_rem) {
            res.children.push_back(build_tree_node_rec("coal", fuel_coal, depth + 1, max_depth, ctx, visiting, metrics, bcache));
        }
        if (!bcache.furn_done) {
            int dummy_x, dummy_y, dummy_z;
            bcache.has_furn = ctx.count_item_key("furnace") > 0 || ctx.has_placed_furnace ||
                              ctx.find_nearby_block("furnace", 16, dummy_x, dummy_y, dummy_z);
            bcache.furn_done = true;
        }
        if (!bcache.has_furn) {
            res.children.push_back(build_tree_node_rec("furnace", 1, depth + 1, max_depth, ctx, visiting, metrics, bcache));
        }
    } else {
        int out_c = std::max(1, e->output_count);
        int crafts = (need_rem + out_c - 1) / out_c;
        bool is_2x2 = (e->kind == altoclef_cat::ResourceKind::CRAFT_2X2);
        res.data.action_zh = is_2x2 ? u8"2×2合成" : u8"工作台合成";
        self_eta = (is_2x2 ? 2.5f : 5.0f) + (float)crafts * (is_2x2 ? 0.6f : 0.8f);
        std::vector<std::string> order;
        std::unordered_map<std::string, int> need;
        for (int i = 0; i < 9; i++) {
            const std::string& sk = e->recipe_slots[i];
            if (sk.empty()) continue;
            if (!need.count(sk)) order.push_back(sk);
            need[sk] += crafts;
        }
        for (const auto& ik : order) {
            res.children.push_back(build_tree_node_rec(ik, need[ik], depth + 1, max_depth, ctx, visiting, metrics, bcache));
        }
        if (!is_2x2) {
            if (!bcache.tbl_done) {
                int dummy_x, dummy_y, dummy_z;
                bcache.has_tbl = ctx.count_item_key("crafting_table") > 0 || ctx.has_placed_table ||
                                 ctx.find_nearby_block("crafting_table", 16, dummy_x, dummy_y, dummy_z);
                bcache.tbl_done = true;
            }
            if (!bcache.has_tbl) {
                res.children.push_back(build_tree_node_rec("crafting_table", 1, depth + 1, max_depth, ctx, visiting, metrics, bcache));
            }
        }
    }
    visiting.erase(e->name);

    float child_sum = 0.0f;
    for (const auto& ch : res.children) {
        if (ch.data.status != TaskNodeStatus::DONE) child_sum += ch.data.eta_sec;
    }
    res.data.eta_sec = self_eta + child_sum;
    return res;
}

static BuildTreeNodeTmp make_enter_nether_tree_node(int depth, int max_depth, AltoContext& ctx,
                                                    std::set<std::string>& visiting,
                                                    AltoWorkloadMetrics& metrics,
                                                    TreeBlockCheckCache& bcache) {
    BuildTreeNodeTmp n;
    n.key = "__enter_nether__";
    n.data.depth = depth;
    n.data.item_id = altoclef_item_id_for_key("obsidian");
    n.data.title_zh = u8"进入下界 (下界传送门)";
    if (!bcache.portal_done) {
        int px = 0, py = 0, pz = 0;
        bcache.has_portal = ctx.find_nearby_block("nether_portal", 48, px, py, pz, nullptr, -16, 24);
        bcache.portal_done = true;
    }
    if (bcache.has_portal) {
        n.data.action_zh = u8"穿越已有传送门";
        n.data.progress_zh = u8"传送门就绪";
        n.data.eta_sec = 15.0f;
    } else {
        n.data.action_zh = u8"搭建下界传送门";
        n.data.progress_zh = u8"未进入下界";
        n.data.eta_sec = 30.0f;
        if (depth < max_depth) {
            n.children.push_back(build_tree_node_rec("obsidian", 10, depth + 1, max_depth, ctx, visiting, metrics, bcache));
            n.children.push_back(build_tree_node_rec("flint_and_steel", 1, depth + 1, max_depth, ctx, visiting, metrics, bcache));
            for (const auto& ch : n.children) {
                if (ch.data.status != TaskNodeStatus::DONE) n.data.eta_sec += ch.data.eta_sec;
            }
        }
    }
    return n;
}

static bool mark_active_branch(BuildTreeNodeTmp& node, double live_baritone_eta) {
    if (node.data.status == TaskNodeStatus::DONE) return false;
    bool child_active = false;
    for (auto& ch : node.children) {
        if (mark_active_branch(ch, live_baritone_eta)) {
            child_active = true;
            break;
        }
    }
    node.data.status = TaskNodeStatus::ACTIVE;
    if (!child_active && live_baritone_eta > 0.5) {
        node.data.eta_sec = std::max(node.data.eta_sec, (float)live_baritone_eta);
    }
    return true;
}

static void flatten_tree_tmp(const BuildTreeNodeTmp& node, bool is_last, uint32_t branch_mask,
                             std::vector<TaskTreeNode>& out) {
    TaskTreeNode dn = node.data;
    dn.is_last_child = is_last;
    dn.branch_mask = branch_mask;
    out.push_back(std::move(dn));
    uint32_t child_mask = branch_mask;
    if (node.data.depth >= 0 && node.data.depth < 31 && !is_last) {
        child_mask |= (1u << node.data.depth);
    }
    for (size_t i = 0; i < node.children.size(); i++) {
        flatten_tree_tmp(node.children[i], i + 1 == node.children.size(), child_mask, out);
    }
}

void altoclef_build_task_tree(const std::vector<std::pair<std::string, int>>& targets,
                              AltoContext& ctx,
                              const std::vector<std::string>& active_stack,
                              double live_baritone_eta,
                              std::vector<TaskTreeNode>& out_nodes,
                              AltoWorkloadMetrics& out_metrics) {
    (void)active_stack;
    out_nodes.clear();
    out_metrics = AltoWorkloadMetrics{};
    std::vector<BuildTreeNodeTmp> roots;
    roots.reserve(targets.size());
    TreeBlockCheckCache bcache;
    for (const auto& kv : targets) {
        std::set<std::string> visiting;
        BuildTreeNodeTmp r = build_tree_node_rec(kv.first, std::max(1, kv.second), 0, 6, ctx, visiting, out_metrics, bcache);
        if (r.data.status != TaskNodeStatus::DONE) out_metrics.total_eta_sec += r.data.eta_sec;
        roots.push_back(std::move(r));
    }
    for (auto& r : roots) {
        if (mark_active_branch(r, live_baritone_eta)) break;
    }
    for (size_t i = 0; i < roots.size(); i++) {
        flatten_tree_tmp(roots[i], i + 1 == roots.size(), 0u, out_nodes);
    }
}

static void append_tree_rec(const std::string& key, int count, int depth, int max_depth,
                            std::set<std::string>& visiting, std::vector<std::string>& out) {
    std::string indent(depth * 2, ' ');
    std::string zh = altoclef_zh_item_name(key);
    const auto* e = altoclef_cat::find(key);
    if (!e) {
        out.push_back(indent + "- " + zh + " x" + std::to_string(count) + u8" [直接挖掘]");
        return;
    }
    if (depth >= max_depth || visiting.count(e->name)) {
        out.push_back(indent + "- " + zh + " x" + std::to_string(count) + " (...)");
        return;
    }
    visiting.insert(e->name);
    if (e->kind == altoclef_cat::ResourceKind::MINE || e->kind == altoclef_cat::ResourceKind::CROP || e->kind == altoclef_cat::ResourceKind::SHEAR) {
        std::string req_s = (e->req == altoclef_cat::MiningReq::HAND) ? u8"空手" :
                            (e->req == altoclef_cat::MiningReq::WOOD) ? u8"木镐+" :
                            (e->req == altoclef_cat::MiningReq::STONE) ? u8"石镐+" :
                            (e->req == altoclef_cat::MiningReq::IRON) ? u8"铁镐+" : u8"钻石镐";
        out.push_back(indent + "- " + zh + " x" + std::to_string(count) + u8" [挖掘(" + req_s + ")]");
        if (e->req == altoclef_cat::MiningReq::WOOD) append_tree_rec("wooden_pickaxe", 1, depth + 1, max_depth, visiting, out);
        else if (e->req == altoclef_cat::MiningReq::STONE) append_tree_rec("stone_pickaxe", 1, depth + 1, max_depth, visiting, out);
        else if (e->req == altoclef_cat::MiningReq::IRON) append_tree_rec("iron_pickaxe", 1, depth + 1, max_depth, visiting, out);
        else if (e->req == altoclef_cat::MiningReq::DIAMOND) append_tree_rec("diamond_pickaxe", 1, depth + 1, max_depth, visiting, out);
        if (altoclef_is_nether_only_resource(e->name) && g_client.dimension_kind.load() != 1 && !visiting.count("__enter_nether__")) {
            visiting.insert("__enter_nether__");
            out.push_back(indent + u8"  - 进入下界 [下界传送门]");
            append_tree_rec("obsidian", 10, depth + 2, max_depth, visiting, out);
            append_tree_rec("flint_and_steel", 1, depth + 2, max_depth, visiting, out);
            visiting.erase("__enter_nether__");
        }
    } else if (e->kind == altoclef_cat::ResourceKind::MOB_DROP) {
        out.push_back(indent + "- " + zh + " x" + std::to_string(count) + u8" [击杀 " + altoclef_zh_mob_name(e->mob_entity) + "]");
        if (altoclef_is_nether_only_resource(e->name) && g_client.dimension_kind.load() != 1 && !visiting.count("__enter_nether__")) {
            visiting.insert("__enter_nether__");
            out.push_back(indent + u8"  - 进入下界 [下界传送门]");
            append_tree_rec("obsidian", 10, depth + 2, max_depth, visiting, out);
            append_tree_rec("flint_and_steel", 1, depth + 2, max_depth, visiting, out);
            visiting.erase("__enter_nether__");
        }
    } else if (e->kind == altoclef_cat::ResourceKind::SMELT) {
        out.push_back(indent + "- " + zh + " x" + std::to_string(count) + u8" [熔炉熔炼]");
        append_tree_rec(e->smelt_input, count, depth + 1, max_depth, visiting, out);
        append_tree_rec("furnace", 1, depth + 1, max_depth, visiting, out);
    } else {
        int out_c = std::max(1, e->output_count);
        int crafts = (count + out_c - 1) / out_c;
        std::string kind_s = (e->kind == altoclef_cat::ResourceKind::CRAFT_2X2) ? u8"2x2合成" : u8"工作台3x3";
        out.push_back(indent + "- " + zh + " x" + std::to_string(count) + " [" + kind_s + "]");
        std::vector<std::string> order;
        std::unordered_map<std::string, int> need;
        for (int i = 0; i < 9; i++) {
            const std::string& sk = e->recipe_slots[i];
            if (sk.empty()) continue;
            if (!need.count(sk)) order.push_back(sk);
            need[sk] += crafts;
        }
        for (const auto& ik : order) {
            append_tree_rec(ik, need[ik], depth + 1, max_depth, visiting, out);
        }
        if (e->kind == altoclef_cat::ResourceKind::CRAFT_3X3) {
            append_tree_rec("crafting_table", 1, depth + 1, max_depth, visiting, out);
        }
    }
    visiting.erase(e->name);
}

std::vector<std::string> altoclef_format_dependency_tree(const std::string& raw_key, int count, int max_depth) {
    std::string key = raw_key;
    if (key.rfind("minecraft:", 0) == 0) key = key.substr(10);
    std::vector<std::string> out;
    std::set<std::string> visiting;
    append_tree_rec(key, std::max(1, count), 0, max_depth, visiting, out);
    return out;
}
