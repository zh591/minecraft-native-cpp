#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "automation_bridge.hpp"
#include "altoclef.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace {

bool is_food_block_passable(int bx, int by, int bz) {
    uint16_t st = g_world.get(bx, by, bz);
    if (st == 0 || g_blockdata.is_air(st)) return true;
    const Model* m = g_blockdata.model_of(st);
    return !m || (m->flags & 1);
}

bool is_food_block_solid(int bx, int by, int bz) {
    uint16_t st = g_world.get(bx, by, bz);
    if (st == 0 || g_blockdata.is_air(st)) return false;
    if (st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0) return false;
    const Model* m = g_blockdata.model_of(st);
    return m && !(m->flags & 1);
}

bool is_food_drop_line_walkable(double x0, double y0, double z0, double x1, double y1, double z1) {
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
        double cx = x0 + dx * t, cz = z0 + dz * t;
        for (int li = 0; li < (hd > 0.05 ? 3 : 1); li++) {
            double off = lat_offs[li];
            int bx = (int)std::floor(cx + nx * off);
            int bz = (int)std::floor(cz + nz * off);
            if (!is_food_block_passable(bx, by0, bz)) return false;
            if (!is_food_block_passable(bx, by0 + 1, bz)) return false;
            if (by1 > by0 && !is_food_block_passable(bx, by0 + 2, bz)) return false;
            if (li == 0 && !is_food_block_solid(bx, by0 - 1, bz) && !is_food_block_solid(bx, by0 - 2, bz)) {
                return false;
            }
        }
    }
    return true;
}

void food_cluster_skip_drops(std::unordered_map<int, int>& drop_skip, int primary_eid,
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

bool is_food_drop_deep_underwater(double x, double y, double z) {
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

bool is_food_drop_item(int item_id) {
    if (item_id <= 0) return false;
    if (is_food_item(item_id)) return true;
    std::string n = AltoContext::item_name_of(item_id);
    return n == "beef" || n == "porkchop" || n == "mutton" || n == "chicken" ||
           n == "rabbit" || n == "cod" || n == "salmon";
}

bool is_food_or_meat_key(const std::string& k) {
    return altoclef_is_food_pts_key(k) ||
           k == "beef" || k == "cooked_beef" || k == "porkchop" || k == "cooked_porkchop" ||
           k == "mutton" || k == "cooked_mutton" || k == "chicken" || k == "cooked_chicken" ||
           k == "rabbit" || k == "cooked_rabbit" || k == "cod" || k == "cooked_cod" ||
           k == "salmon" || k == "cooked_salmon" || k == "bread" || k == "apple" ||
           k == "golden_apple" || k == "enchanted_golden_apple" || k == "baked_potato" ||
           k == "potato" || k == "carrot" || k == "golden_carrot" || k == "melon_slice" ||
           k == "sweet_berries" || k == "glow_berries" || k == "pumpkin_pie" ||
           k == "cookie" || k == "mushroom_stew" || k == "rabbit_stew" ||
           k == "beetroot_soup" || k == "dried_kelp" || k == "honey_bottle";
}

bool is_huntable_animal(const std::string& en) {
    return en == "cow" || en == "pig" || en == "sheep" || en == "chicken" || en == "rabbit" || en == "mooshroom";
}

bool is_hostile_threat(const Entity& e) {
    if (e.is_item) return false;
    if (e.type < 0 || e.type >= (int)g_entity_renderer.entity_type_names.size()) return false;
    const std::string& n = g_entity_renderer.entity_type_names[e.type];
    return n == "zombie" || n == "husk" || n == "drowned" || n == "skeleton" || n == "stray" ||
           n == "bogged" || n == "creeper" || n == "spider" || n == "cave_spider" || n == "witch" ||
           n == "pillager" || n == "vindicator" || n == "slime" || n == "phantom" || n == "zombie_villager";
}

int count_nearby_hostiles(double radius, double& nearest_dist) {
    nearest_dist = 999.0;
    int cnt = 0;
    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
    int self_id = g_client.entityId.load();
    for (const auto& kv : g_client.entities) {
        const Entity& e = kv.second;
        if (e.id == self_id || !is_hostile_threat(e)) continue;
        double dy = std::fabs(e.y - g_player.y);
        if (dy > 10.0) continue;
        double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
        if (d < radius) {
            cnt++;
            if (d < nearest_dist) nearest_dist = d;
        }
    }
    return cnt;
}

bool is_night_time() {
    long long tod = g_client.dayTime.load();
    long long day_tick = ((tod % 24000LL) + 24000LL) % 24000LL;
    return (day_tick >= 12500LL && day_tick <= 23200LL);
}

bool ends_with(const std::string& s, const std::string& suf) {
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

bool is_shelter_block_inv(const std::string& n) {
    if (n.empty() || n == "crafting_table" || n == "furnace" || n == "chest" || n == "torch" || n == "ladder") return false;
    if (ends_with(n, "_bed") || ends_with(n, "_door") || ends_with(n, "_sapling") || ends_with(n, "_leaves")) return false;
    int id = AltoContext::item_id_of(n);
    if (id <= 0 || id >= (int)g_item_to_state.size()) return false;
    uint16_t st = g_item_to_state[id];
    const Model* m = (st > 0) ? g_blockdata.model_of(st) : nullptr;
    return m && !(m->flags & 1) && st < g_blockdata.nStates && g_blockdata.states[st].fluid == 0;
}

bool is_passable_place(int bx, int by, int bz) {
    uint16_t st = g_world.get(bx, by, bz);
    if (st == 0 || g_blockdata.is_air(st)) return true;
    const Model* m = g_blockdata.model_of(st);
    return !m || (m->flags & 1);
}

bool is_solid_sup(int bx, int by, int bz) {
    uint16_t st = g_world.get(bx, by, bz);
    if (st == 0 || g_blockdata.is_air(st)) return false;
    if (st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0) return false;
    const Model* m = g_blockdata.model_of(st);
    return m && !(m->flags & 1);
}

bool is_ranged_threat(const Entity& e) {
    if (e.is_item) return false;
    if (e.type < 0 || e.type >= (int)g_entity_renderer.entity_type_names.size()) return false;
    const std::string& n = g_entity_renderer.entity_type_names[e.type];
    return n == "skeleton" || n == "stray" || n == "bogged" || n == "pillager" ||
           n == "blaze" || n == "ghast" || n == "witch";
}

bool has_block_los(double x0, double y0, double z0, double x1, double y1, double z1) {
    double dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (dist < 0.6) return true;
    int steps = std::max(1, (int)std::ceil(dist / 0.5));
    for (int i = 1; i < steps; i++) {
        double t = (double)i / (double)steps;
        int bx = (int)std::floor(x0 + dx * t);
        int by = (int)std::floor(y0 + dy * t);
        int bz = (int)std::floor(z0 + dz * t);
        if (is_solid_sup(bx, by, bz)) return false;
    }
    return true;
}

bool find_nearest_ranged_threat(double max_dist, int& out_eid, double& out_x, double& out_y,
                                double& out_z, double& out_dist, int& out_count) {
    out_eid = -1;
    out_x = out_y = out_z = 0.0;
    out_dist = 999.0;
    out_count = 0;
    double eye_x = g_player.x;
    double eye_y = g_player.y + g_player.eye_height;
    double eye_z = g_player.z;
    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
    int self_id = g_client.entityId.load();
    for (const auto& kv : g_client.entities) {
        const Entity& e = kv.second;
        if (e.id == self_id || e.death_time > 0.0f || !is_ranged_threat(e)) continue;
        if (std::fabs(e.y - g_player.y) > 6.0) continue;
        double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
        if (d > max_dist) continue;
        double mob_eye_y = e.y + std::max(0.8, (double)e.height * 0.8);
        if (!has_block_los(eye_x, eye_y, eye_z, e.x, mob_eye_y, e.z)) continue;
        out_count++;
        if (d < out_dist) {
            out_eid = e.id;
            out_x = e.x;
            out_y = e.y;
            out_z = e.z;
            out_dist = d;
        }
    }
    return out_eid >= 0;
}

bool is_melee_weapon_key(const std::string& n) {
    return ends_with(n, "_sword") || ends_with(n, "_axe");
}

bool has_melee_weapon_in_inv() {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    for (int s = 9; s <= 44 && s < (int)g_client.player_slots.size(); s++) {
        const SlotItem& it = g_client.player_slots[s];
        if (it.id > 0 && it.count > 0 && is_melee_weapon_key(AltoContext::item_name_of(it.id))) {
            return true;
        }
    }
    return false;
}

// ============================================================================
// Chain 1: WorldSurvivalShelterChain (Priority 90 - Emergency Box & Dig Bunker)
// ============================================================================

class WorldSurvivalShelterChain : public AltoTaskChain {
public:
    enum Sub {
        SH_NONE = 0,
        SH_BOX_WALLS,
        SH_BOX_PILLAR_TOP,
        SH_BOX_ROOF,
        SH_DIG_DOWN,
        SH_DIG_LOOT_WAIT,
        SH_DIG_CAP_ROOF,
        SH_WAIT_SAFE,
        SH_EXIT_CLEAR,
        SH_EXIT_CLIMB
    };

    bool sheltering = false;
    bool manual = false;
    Sub sub = SH_NONE;
    int retry_cd = 0;

    void trigger_manual() {
        sheltering = true;
        manual = true;
        sub = SH_NONE;
        retry_cd = 0;
    }

    std::string name() const override { return "WorldSurvivalShelter"; }

    bool is_emergency_active() const { return sheltering || rescuing_air_; }

    float get_priority(AltoContext&) override {
        if (retry_cd > 0) retry_cd--;
        double cur_hp = g_client.health.load();
        if (cur_hp > 0.0 && cur_hp < last_hp_ - 0.1) {
            recent_hits_ = (damage_alert_ticks_ > 0) ? (recent_hits_ + 1) : 1;
            damage_alert_ticks_ = 160;
        } else if (damage_alert_ticks_ > 0) {
            damage_alert_ticks_--;
            if (damage_alert_ticks_ == 0) recent_hits_ = 0;
        }
        last_hp_ = cur_hp;

        bool eye_wet = g_player.is_eye_in_water(g_world, g_blockdata);
        if (air_rescue_cd_ > 0) air_rescue_cd_--;
        int air_t = g_client.air_ticks.load();
        if (eye_wet) {
            submerged_ticks_++;
            bool low_air = (air_t <= 160 || submerged_ticks_ >= 90);
            bool allow_trig = (air_rescue_cd_ == 0 || air_t <= 80);
            if (!rescuing_air_ && low_air && allow_trig) {
                log_debug("[ALTO_AIR] rescue at (" + std::to_string((int)std::floor(g_player.x)) + "," +
                          std::to_string((int)std::floor(g_player.y)) + "," +
                          std::to_string((int)std::floor(g_player.z)) + ") air=" + std::to_string(air_t));
                rescuing_air_ = true;
                air_hold_ticks_ = 25;
                air_stuck_ticks_ = 0;
            }
            if (rescuing_air_) {
                air_hold_ticks_ = 25;
            }
        } else {
            submerged_ticks_ = std::max(0, submerged_ticks_ - 2);
            if (rescuing_air_) {
                air_hold_ticks_--;
                // Stay afloat briefly to refill oxygen & hop onto dry land (cap bank hop so open oceans don't stall)
                if ((air_hold_ticks_ <= 0 && !g_player.in_water) || air_hold_ticks_ <= -25) {
                    rescuing_air_ = false;
                    air_hold_ticks_ = 0;
                    air_stuck_ticks_ = 0;
                    air_rescue_cd_ = 45;
                }
            }
        }
        if (rescuing_air_) {
            return 95.0f;
        }
        if (sheltering) return 90.0f;
        bool bypass_cd = (damage_alert_ticks_ > 0 && cur_hp <= 10.0);
        if ((retry_cd > 0 && !bypass_cd) || g_client.gameMode == 1) return -1.0f;

        const auto* am = g_meteor.find("altoclef");
        bool opt_box = am ? am->get_bool("emergency_box", true) : true;
        bool opt_night = am ? am->get_bool("night_shelter", false) : false;

        bool can_regen = (g_client.food.load() >= 18 || AltoContext::edible_food_points() >= 1.0);
        double nearest_h = 999.0;
        int near_h = count_nearby_hostiles(20.0, nearest_h);
        int r_eid = -1, ranged_cnt = 0;
        double r_x = 0.0, r_y = 0.0, r_z = 0.0, r_d = 999.0;
        find_nearest_ranged_threat(18.0, r_eid, r_x, r_y, r_z, r_d, ranged_cnt);
        bool night = is_night_time();

        bool trig = false;
        if (opt_box && ((damage_alert_ticks_ > 0 && cur_hp <= 13.0 && (near_h > 0 || recent_hits_ >= 2)) ||
                        (cur_hp <= 11.0 && nearest_h < 6.5) ||
                        (cur_hp <= 8.0 && near_h > 0 && (can_regen || damage_alert_ticks_ > 0 || nearest_h < 9.0)))) trig = true;
        else if ((ranged_cnt > 0 && cur_hp <= 14.0 && damage_alert_ticks_ > 0) ||
                 (ranged_cnt >= 2 && cur_hp <= 16.0)) trig = true;
        else if (opt_night && night && (cur_hp <= 15.0 || near_h >= 2)) trig = true;

        if (trig) {
            sheltering = true;
            manual = false;
            sub = SH_NONE;
            return 90.0f;
        }
        return -1.0f;
    }

    void tick(AltoContext& ctx) override {
        if (rescuing_air_) {
            if (g_client.open_container_id.load() > 0) g_client.send_close_container(g_client.open_container_id.load());
            if (ctx.override_controls) *ctx.override_controls = true;
            g_baritone.clear_goal();
            ctx.restore_baritone_break();
            ctx.clear_controls();
            bool eye_wet = g_player.is_eye_in_water(g_world, g_blockdata);
            int px = (int)std::floor(g_player.x);
            int head_y = (int)std::floor(g_player.y + g_player.eye_height);
            int pz = (int)std::floor(g_player.z);

            if (!eye_wet) {
                int feet_y = (int)std::floor(g_player.y);
                bool found_bank = false;
                int bx_best = px, bz_best = pz;
                double best_d = 1e9;
                for (int dx = -4; dx <= 4; dx++) {
                    for (int dz = -4; dz <= 4; dz++) {
                        int bx = px + dx, bz = pz + dz;
                        for (int dy = -1; dy <= 2; dy++) {
                            int by = feet_y + dy;
                            if (!is_solid_sup(bx, by - 1, bz)) continue;
                            if (!is_passable_place(bx, by, bz) || !is_passable_place(bx, by + 1, bz)) continue;
                            uint16_t st0 = g_world.get(bx, by, bz);
                            uint16_t st1 = g_world.get(bx, by + 1, bz);
                            if (st0 < g_blockdata.nStates && g_blockdata.states[st0].fluid != 0) continue;
                            if (st1 < g_blockdata.nStates && g_blockdata.states[st1].fluid != 0) continue;
                            double d = std::hypot(bx + 0.5 - g_player.x, bz + 0.5 - g_player.z) + std::abs(dy) * 0.5;
                            if (d < best_d) {
                                best_d = d;
                                bx_best = bx;
                                bz_best = bz;
                                found_bank = true;
                            }
                        }
                    }
                }
                if (found_bank && std::hypot(bx_best + 0.5 - g_player.x, bz_best + 0.5 - g_player.z) > 0.35) {
                    ctx.walk_toward(bx_best + 0.5, bz_best + 0.5, false, false);
                }
                if (g_player.in_water && ctx.ksp) *ctx.ksp = true;
                status_ = u8"水面换气上岸中...";
                return;
            }

            auto is_dry_pocket = [&](int ax, int ay, int az) -> bool {
                uint16_t s0 = g_world.get(ax, ay, az);
                uint16_t s1 = g_world.get(ax, ay + 1, az);
                if (!is_passable_place(ax, ay, az) || !is_passable_place(ax, ay + 1, az)) return false;
                if (s0 < g_blockdata.nStates && g_blockdata.states[s0].fluid != 0) return false;
                if (s1 < g_blockdata.nStates && g_blockdata.states[s1].fluid != 0) return false;
                return true;
            };
            auto has_open_air = [&](int ax, int ay, int az) -> bool {
                uint16_t st0 = g_world.get(ax, ay, az);
                if (st0 == 0 || g_blockdata.is_air(st0)) return true;
                for (int yy = ay + 1; yy <= ay + 20; yy++) {
                    uint16_t st = g_world.get(ax, yy, az);
                    if (st == 0 || g_blockdata.is_air(st)) return true;
                    if (!is_passable_place(ax, yy, az)) return false;
                }
                return false;
            };

            if (has_open_air(px, head_y, pz)) {
                if (std::hypot(g_player.x - (px + 0.5), g_player.z - (pz + 0.5)) > 0.14) {
                    ctx.walk_toward(px + 0.5, pz + 0.5, false, false);
                }
                if (ctx.ksp) *ctx.ksp = true;
                status_ = u8"水下紧急上浮换气!";
                return;
            }

            // Track stuck progress during underwater air rescue
            if (air_stuck_ticks_ == 0 ||
                std::hypot(g_player.x - air_anchor_x_, g_player.z - air_anchor_z_) > 0.20 ||
                std::fabs(g_player.y - air_anchor_y_) > 0.25) {
                air_anchor_x_ = g_player.x;
                air_anchor_y_ = g_player.y;
                air_anchor_z_ = g_player.z;
                air_stuck_ticks_ = 1;
            } else {
                air_stuck_ticks_++;
            }

            int feet_y = (int)std::floor(g_player.y);
            // Bounded 3D BFS tracking feet_y with full 2-block vertical clearance (never steps down into floor)
            static const int kDirs[6][3] = {
                {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}
            };
            int8_t first_dir[15][8][15];
            for (int ix = 0; ix < 15; ix++)
                for (int iy = 0; iy < 8; iy++)
                    for (int iz = 0; iz < 15; iz++)
                        first_dir[ix][iy][iz] = -1;
            struct QNode { int8_t dx, dy, dz; };
            QNode q[15 * 8 * 15];
            int qh = 0, qt = 0;
            first_dir[7][2][7] = 6; // visited root marker
            q[qt++] = {0, 0, 0};
            int best_dir = -1;
            while (qh < qt && best_dir < 0) {
                QNode cur = q[qh++];
                int8_t fdir = first_dir[cur.dx + 7][cur.dy + 2][cur.dz + 7];
                for (int di = 0; di < 6; di++) {
                    int ndx = cur.dx + kDirs[di][0];
                    int ndy = cur.dy + kDirs[di][1];
                    int ndz = cur.dz + kDirs[di][2];
                    if (ndx < -7 || ndx > 7 || ndy < -2 || ndy > 5 || ndz < -7 || ndz > 7) continue;
                    int8_t& slot = first_dir[ndx + 7][ndy + 2][ndz + 7];
                    if (slot != -1) continue;
                    int nx = px + ndx, ny = feet_y + ndy, nz = pz + ndz;
                    if (!is_passable_place(nx, ny, nz) || !is_passable_place(nx, ny + 1, nz)) continue;
                    int8_t init_d = (fdir == 6) ? (int8_t)di : fdir;
                    slot = init_d;
                    if (is_dry_pocket(nx, ny, nz) || has_open_air(nx, ny + 1, nz)) {
                        best_dir = init_d;
                        break;
                    }
                    q[qt++] = {(int8_t)ndx, (int8_t)ndy, (int8_t)ndz};
                }
            }

            if (best_dir >= 0 && air_stuck_ticks_ < 30) {
                int ddx = kDirs[best_dir][0];
                int ddy = kDirs[best_dir][1];
                int ddz = kDirs[best_dir][2];
                if (ddx != 0 || ddz != 0) {
                    ctx.walk_toward(px + ddx + 0.5, pz + ddz + 0.5, false, false);
                }
                if (ddy < 0) {
                    if (ctx.ksh) *ctx.ksh = true;
                    if (std::hypot(g_player.x - (px + 0.5), g_player.z - (pz + 0.5)) > 0.14) {
                        ctx.walk_toward(px + 0.5, pz + 0.5, false, false);
                    }
                } else {
                    bool ahead_head_clear = (ddx == 0 && ddz == 0) || is_passable_place(px + ddx, head_y + 1, pz + ddz);
                    bool step_ledge_ahead = (ddx != 0 || ddz != 0) &&
                                            !is_passable_place(px + ddx, feet_y, pz + ddz) &&
                                            is_passable_place(px + ddx, feet_y + 1, pz + ddz);
                    if (ctx.ksp && ((ddy > 0 && is_passable_place(px, head_y + 1, pz)) ||
                                    (ddy == 0 && is_passable_place(px, head_y + 1, pz) && ahead_head_clear) ||
                                    step_ledge_ahead)) {
                        *ctx.ksp = true;
                    }
                }
            } else {
                // Stuck under underwater cave ceiling: carve a horizontal 1x2 dry wall alcove instead of mining straight up into water/stone
                static const int kH4[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
                int mine_x = px, mine_y = -9999, mine_z = pz;
                int best_hi = -1;
                bool alcove_walk = false;
                int walk_tx = px, walk_tz = pz;
                for (int hi = 0; hi < 4; hi++) {
                    int hx = px + kH4[hi][0], hz = pz + kH4[hi][1];
                    int hx2 = px + kH4[hi][0] * 2, hz2 = pz + kH4[hi][1] * 2;
                    uint16_t s1h = g_world.get(hx, feet_y + 1, hz);
                    uint16_t s2h = g_world.get(hx2, feet_y + 1, hz2);
                    bool w1 = (s1h < g_blockdata.nStates && g_blockdata.states[s1h].fluid != 0);
                    bool w2 = (s2h < g_blockdata.nStates && g_blockdata.states[s2h].fluid != 0);
                    if (w1 || w2) continue;
                    bool b1h = !is_passable_place(hx, feet_y + 1, hz);
                    bool b1f = !is_passable_place(hx, feet_y, hz);
                    bool b2h = !is_passable_place(hx2, feet_y + 1, hz2);
                    bool b2f = !is_passable_place(hx2, feet_y, hz2);
                    if (b1h || b1f) {
                        mine_x = hx; mine_z = hz; mine_y = b1h ? (feet_y + 1) : feet_y;
                        best_hi = hi;
                        break;
                    } else if (b2h || b2f) {
                        mine_x = hx2; mine_z = hz2; mine_y = b2h ? (feet_y + 1) : feet_y;
                        best_hi = hi;
                        alcove_walk = true;
                        walk_tx = hx; walk_tz = hz;
                        break;
                    }
                }
                if (best_hi >= 0) {
                    if (alcove_walk) {
                        ctx.walk_toward(walk_tx + 0.5, walk_tz + 0.5, false, false);
                    }
                    if (mine_y != -9999) {
                        if (const std::string* hn = g_blockdata.name_of(g_world.get(mine_x, mine_y, mine_z))) {
                            ctx.equip_best_tool_for_block(*hn);
                        }
                        if (ctx.aim_at(mine_x + 0.5, mine_y + 0.5, mine_z + 0.5, 1.5f) && ctx.bot_mine) {
                            *ctx.bot_mine = true;
                        }
                    }
                    status_ = u8"水下凿壁开辟换气腔...";
                    return;
                }
                if (ctx.ksp) *ctx.ksp = true;
                if (!is_passable_place(px, head_y + 1, pz)) {
                    mine_y = head_y + 1;
                } else if (!is_passable_place(px, head_y + 2, pz)) {
                    mine_y = head_y + 2;
                }
                if (mine_y != -9999) {
                    if (const std::string* hn = g_blockdata.name_of(g_world.get(mine_x, mine_y, mine_z))) {
                        ctx.equip_best_tool_for_block(*hn);
                    }
                    if (ctx.aim_at(mine_x + 0.5, mine_y + 0.5, mine_z + 0.5, 1.5f) && ctx.bot_mine) {
                        *ctx.bot_mine = true;
                    }
                }
            }
            status_ = u8"水下紧急上浮换气!";
            return;
        }
        if (g_client.open_container_id.load() > 0) g_client.send_close_container(g_client.open_container_id.load());
        g_baritone.clear_goal();
        ctx.restore_baritone_break();
        if (ctx.override_controls) *ctx.override_controls = true;
        ctx.clear_controls();

        if (sub != SH_NONE && std::hypot(g_player.x - (anchor_x_ + 0.5), g_player.z - (anchor_z_ + 0.5)) > 6.0) {
            sub = SH_NONE;
        }

        double cur_hp = g_client.health.load();
        int cur_food = g_client.food.load();
        int blocks = AltoContext::count_shelter_blocks();

        if (sub == SH_NONE) {
            anchor_x_ = (int)std::floor(g_player.x);
            anchor_y_ = (int)std::floor(g_player.y + 0.15);
            anchor_z_ = (int)std::floor(g_player.z);
            wait_ticks_ = 0;
            is_dig_ = (blocks < 4);
            sub = is_dig_ ? SH_DIG_DOWN : SH_BOX_WALLS;
            log_debug("[ALTO_SHELTER] start mode=" + std::string(is_dig_ ? "dig" : "box") +
                      " hp=" + std::to_string(cur_hp) + " blocks=" + std::to_string(blocks));
        }

        double cx = anchor_x_ + 0.5, cz = anchor_z_ + 0.5;
        if (sub == SH_BOX_WALLS || sub == SH_BOX_PILLAR_TOP || sub == SH_BOX_ROOF) {
            if (std::hypot(g_player.x - cx, g_player.z - cz) > 0.16 && g_player.on_ground) {
                ctx.walk_toward(cx, cz, false, false);
                if (ctx.ksh) *ctx.ksh = true;
                status_ = u8"掩体定位中...";
                return;
            }
            int pslot = ctx.pull_to_hotbar([](const std::string& n, int) { return is_shelter_block_inv(n); });
            if (pslot < 0) {
                is_dig_ = true;
                sub = SH_DIG_DOWN;
                return;
            }
            auto has_solid_adj = [](int x, int y, int z) -> bool {
                return is_solid_sup(x + 1, y, z) || is_solid_sup(x - 1, y, z) ||
                       is_solid_sup(x, y + 1, z) || is_solid_sup(x, y - 1, z) ||
                       is_solid_sup(x, y, z + 1) || is_solid_sup(x, y, z - 1);
            };
            if (sub == SH_BOX_WALLS) {
                wait_ticks_++;
                const int offs[8][3] = {
                    {1,0,0}, {-1,0,0}, {0,0,1}, {0,0,-1},
                    {1,1,0}, {-1,1,0}, {0,1,1}, {0,1,-1}
                };
                bool placed_any = false, all_done = true;
                for (int i = 0; i < 8; i++) {
                    int px = anchor_x_ + offs[i][0], py = anchor_y_ + offs[i][1], pz = anchor_z_ + offs[i][2];
                    if (is_passable_place(px, py, pz)) {
                        all_done = false;
                        if (has_solid_adj(px, py, pz)) {
                            ctx.try_aimed_place(px, py, pz, pslot);
                            placed_any = true;
                            break;
                        }
                    }
                }
                if (all_done) {
                    sub = SH_BOX_PILLAR_TOP;
                    wait_ticks_ = 0;
                } else if (!placed_any || wait_ticks_ > 60) {
                    is_dig_ = true;
                    sub = SH_DIG_DOWN;
                    wait_ticks_ = 0;
                }
                status_ = u8"快速围挡方块保护中...";
                return;
            }
            if (sub == SH_BOX_PILLAR_TOP) {
                int px = anchor_x_ + 1, py = anchor_y_ + 2, pz = anchor_z_;
                if (!is_passable_place(px, py, pz)) {
                    sub = SH_BOX_ROOF;
                    wait_ticks_ = 0;
                    return;
                }
                if (++wait_ticks_ > 50) {
                    is_dig_ = true;
                    sub = SH_DIG_DOWN;
                    wait_ticks_ = 0;
                    return;
                }
                ctx.aim_at(px + 0.5, py, pz + 0.5, 1.5f);
                if (g_player.on_ground && ctx.ksp) *ctx.ksp = true;
                if (g_player.y > (double)anchor_y_ + 0.48) {
                    ctx.try_aimed_place(px, py, pz, pslot);
                }
                status_ = u8"封顶支架搭建中...";
                return;
            }
            if (sub == SH_BOX_ROOF) {
                int rx = anchor_x_, ry = anchor_y_ + 2, rz = anchor_z_;
                if (!is_passable_place(rx, ry, rz)) {
                    sub = SH_WAIT_SAFE;
                    wait_ticks_ = 0;
                    log_debug("[ALTO_SHELTER] sealed=1 mode=box");
                    return;
                }
                if (++wait_ticks_ > 40) {
                    is_dig_ = true;
                    sub = SH_DIG_DOWN;
                    wait_ticks_ = 0;
                    return;
                }
                if (g_player.on_ground) ctx.try_aimed_place(rx, ry, rz, pslot);
                status_ = u8"封顶掩体...";
                return;
            }
        } else if (sub == SH_DIG_DOWN) {
            if (std::hypot(g_player.x - cx, g_player.z - cz) > 0.16 && g_player.on_ground) {
                ctx.walk_toward(cx, cz, false, false);
                if (ctx.ksh) *ctx.ksh = true;
                status_ = u8"空手对位准备下挖...";
                return;
            }
            int cur_feet_y = (int)std::floor(g_player.y + 0.15);
            if (cur_feet_y <= anchor_y_ - 3 && g_player.on_ground) {
                sub = SH_DIG_LOOT_WAIT;
                wait_ticks_ = 0;
                return;
            }
            int mine_y = cur_feet_y - 1;
            uint16_t mst = g_world.get(anchor_x_, mine_y, anchor_z_);
            const std::string* mbn = g_blockdata.name_of(mst);
            if ((mst < g_blockdata.nStates && g_blockdata.states[mst].fluid != 0) || (mbn && *mbn == "bedrock")) {
                sub = SH_DIG_LOOT_WAIT;
                wait_ticks_ = 0;
                return;
            }
            if (!is_passable_place(anchor_x_, mine_y, anchor_z_)) {
                if (mbn) ctx.equip_best_tool_for_block(*mbn);
                if (ctx.aim_at(cx, (double)mine_y + 0.5, cz, 1.5f) && ctx.bot_mine) {
                    *ctx.bot_mine = true;
                }
            }
            status_ = u8"空手下挖躲避地堡...";
            return;
        } else if (sub == SH_DIG_LOOT_WAIT) {
            wait_ticks_++;
            ctx.aim_at(cx, (double)anchor_y_, cz, 1.5f);
            if (wait_ticks_ >= 10) {
                cur_y_ = (int)std::floor(g_player.y + 0.15);
                sub = SH_DIG_CAP_ROOF;
                ctx.place_aim_ready = false;
            }
            status_ = u8"收集泥土准备封顶...";
            return;
        } else if (sub == SH_DIG_CAP_ROOF) {
            int cap_y = cur_y_ + 2;
            if (!is_passable_place(anchor_x_, cap_y, anchor_z_)) {
                sub = SH_WAIT_SAFE;
                wait_ticks_ = 0;
                log_debug("[ALTO_SHELTER] sealed=1 mode=dig");
                return;
            }
            int pslot = ctx.pull_to_hotbar([](const std::string& n, int) { return is_shelter_block_inv(n); });
            if (pslot < 0) {
                sub = SH_WAIT_SAFE;
                wait_ticks_ = 0;
                return;
            }
            const int ndirs[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
            bool has_nb = false;
            for (int d = 0; d < 4; d++) {
                if (is_solid_sup(anchor_x_ + ndirs[d][0], cap_y, anchor_z_ + ndirs[d][1])) { has_nb = true; break; }
            }
            if (!has_nb) { sub = SH_WAIT_SAFE; wait_ticks_ = 0; }
            else ctx.try_aimed_place(anchor_x_, cap_y, anchor_z_, pslot);
            status_ = u8"头顶封口...";
            return;
        } else if (sub == SH_WAIT_SAFE) {
            wait_ticks_++;
            ctx.aim_at(cx + 0.4, g_player.y + 1.5, cz, 0.4f);
            const auto* am = g_meteor.find("altoclef");
            bool opt_night = am ? am->get_bool("night_shelter", false) : false;
            bool can_regen = (cur_food >= 18 || AltoContext::edible_food_points() >= 1.0);
            bool hp_ok = (cur_hp >= 17.5 || (!can_regen && wait_ticks_ > 100 && damage_alert_ticks_ == 0));
            bool night_ok = (!opt_night || !is_night_time() || !manual);
            if ((manual && wait_ticks_ >= 50 && hp_ok) || (!manual && hp_ok && night_ok && wait_ticks_ >= 50) || wait_ticks_ >= 900) {
                sub = is_dig_ ? SH_EXIT_CLIMB : SH_EXIT_CLEAR;
                if (sub == SH_EXIT_CLIMB) climb_base_y_ = (int)std::floor(g_player.y + 0.15);
                wait_ticks_ = 0;
            }
            status_ = std::string(u8"掩体躲避回血中 (HP ") + std::to_string((int)std::round(cur_hp)) + u8")";
            return;
        } else if (sub == SH_EXIT_CLEAR) {
            wait_ticks_++;
            int door_y = anchor_y_ + 1, feet_y = anchor_y_;
            if (!is_passable_place(anchor_x_ + 1, door_y, anchor_z_)) {
                if (const std::string* dn = g_blockdata.name_of(g_world.get(anchor_x_ + 1, door_y, anchor_z_))) ctx.equip_best_tool_for_block(*dn);
                if (ctx.aim_at(anchor_x_ + 1.5, door_y + 0.5, anchor_z_ + 0.5, 1.5f) && ctx.bot_mine) *ctx.bot_mine = true;
            } else if (!is_passable_place(anchor_x_ + 1, feet_y, anchor_z_)) {
                if (const std::string* dn = g_blockdata.name_of(g_world.get(anchor_x_ + 1, feet_y, anchor_z_))) ctx.equip_best_tool_for_block(*dn);
                if (ctx.aim_at(anchor_x_ + 1.5, feet_y + 0.5, anchor_z_ + 0.5, 1.5f) && ctx.bot_mine) *ctx.bot_mine = true;
            } else {
                sheltering = false;
                sub = SH_NONE;
                retry_cd = 180;
                log_debug("[ALTO_SHELTER] exit mode=box");
                return;
            }
            if (wait_ticks_ > 160) { sheltering = false; sub = SH_NONE; retry_cd = 180; }
            status_ = u8"安全恢复，拆开掩体...";
            return;
        } else if (sub == SH_EXIT_CLIMB) {
            wait_ticks_++;
            int cur_feet_y = (int)std::floor(g_player.y + 0.15);
            if (g_player.on_ground) {
                climb_base_y_ = cur_feet_y;
            }
            if ((g_player.on_ground && cur_feet_y >= anchor_y_) || wait_ticks_ > 220) {
                sheltering = false;
                sub = SH_NONE;
                retry_cd = 180;
                log_debug("[ALTO_SHELTER] exit mode=dig");
                return;
            }
            if (g_player.on_ground && std::hypot(g_player.x - cx, g_player.z - cz) > 0.25) {
                ctx.walk_toward(cx, cz, false, false);
                status_ = u8"对位准备垫脚挖出地堡...";
                return;
            }
            int head_blk = climb_base_y_ + 2;
            if (!is_passable_place(anchor_x_, head_blk, anchor_z_)) {
                if (const std::string* hn = g_blockdata.name_of(g_world.get(anchor_x_, head_blk, anchor_z_))) ctx.equip_best_tool_for_block(*hn);
                if (ctx.aim_at(cx, head_blk + 0.5, cz, 1.5f) && ctx.bot_mine) *ctx.bot_mine = true;
            } else {
                int pslot = ctx.pull_to_hotbar([](const std::string& n, int) { return is_shelter_block_inv(n); });
                if (pslot >= 0) {
                    // Aim straight down before jumping so try_aimed_place succeeds cleanly at jump apex (y >= climb_base_y_ + 1.02)
                    ctx.aim_at(cx, (double)climb_base_y_ - 0.01, cz, 1.5f);
                    if (g_player.on_ground && ctx.ksp) *ctx.ksp = true;
                    if (g_player.y >= (double)climb_base_y_ + 1.02) {
                        ctx.try_aimed_place(anchor_x_, climb_base_y_, anchor_z_, pslot);
                    }
                } else {
                    sheltering = false; sub = SH_NONE; retry_cd = 180;
                    log_debug("[ALTO_SHELTER] exit mode=dig_noblocks");
                }
            }
            status_ = u8"垫脚挖出地堡...";
        }
    }

    void on_interrupt(AltoContext& ctx) override { ctx.restore_baritone_break(); }
    void stop(AltoContext&) override {
        sheltering = false;
        manual = false;
        sub = SH_NONE;
        retry_cd = 0;
        submerged_ticks_ = 0;
        rescuing_air_ = false;
        air_hold_ticks_ = 0;
        air_stuck_ticks_ = 0;
        air_rescue_cd_ = 0;
        last_hp_ = 20.0;
        damage_alert_ticks_ = 0;
        recent_hits_ = 0;
        climb_base_y_ = 64;
    }
    std::string status_summary(AltoContext&) const override { return status_; }

private:
    bool is_dig_ = false;
    int anchor_x_ = 0, anchor_y_ = 64, anchor_z_ = 0, cur_y_ = 64, wait_ticks_ = 0;
    int submerged_ticks_ = 0;
    int air_hold_ticks_ = 0;
    int air_stuck_ticks_ = 0;
    int air_rescue_cd_ = 0;
    double air_anchor_x_ = 0.0, air_anchor_y_ = 0.0, air_anchor_z_ = 0.0;
    bool rescuing_air_ = false;
    double last_hp_ = 20.0;
    int damage_alert_ticks_ = 0;
    int recent_hits_ = 0;
    int climb_base_y_ = 64;
    std::string status_;
};

// ============================================================================
// Chain 1.5: SkeletonDefenseChain (Priority 86 - Anti-Ranged Cover & Zigzag Rush)
// ============================================================================

class SkeletonDefenseChain : public AltoTaskChain {
public:
    std::string name() const override { return "SkeletonDefense"; }

    float get_priority(AltoContext&) override {
        double cur_hp = g_client.health.load();
        if (cur_hp > 0.0 && cur_hp < last_hp_ - 0.1) {
            damage_alert_ticks_ = 50;
        } else if (damage_alert_ticks_ > 0) {
            damage_alert_ticks_--;
        }
        last_hp_ = cur_hp;

        if (g_client.gameMode == 1) {
            reset_state();
            return -1.0f;
        }

        double max_r = (damage_alert_ticks_ > 0) ? 18.0 : 15.0;
        int eid = -1, cnt = 0;
        double tx = 0.0, ty = 0.0, tz = 0.0, dist = 999.0;
        bool found = find_nearest_ranged_threat(max_r, eid, tx, ty, tz, dist, cnt);
        if (!found) {
            if (flee_hold_ticks_ > 0) {
                flee_hold_ticks_--;
                return 86.0f;
            }
            reset_state();
            return -1.0f;
        }
        tgt_eid_ = eid;
        tgt_x_ = tx; tgt_y_ = ty; tgt_z_ = tz;
        tgt_dist_ = dist;
        tgt_cnt_ = cnt;
        flee_hold_ticks_ = 0;
        return 86.0f;
    }

    void tick(AltoContext& ctx) override {
        if (g_client.open_container_id.load() > 0) {
            g_client.send_close_container(g_client.open_container_id.load());
        }
        g_baritone.clear_goal();
        ctx.restore_baritone_break();
        if (ctx.override_controls) *ctx.override_controls = true;
        ctx.clear_controls();

        double cur_hp = g_client.health.load();
        bool has_weapon = has_melee_weapon_in_inv();
        if (tgt_eid_ != engage_eid_) {
            engage_eid_ = tgt_eid_;
            engage_ticks_ = 0;
        }
        engage_ticks_++;
        zigzag_tick_++;

        // Cover & flee when low HP, outnumbered, unarmed, or melee rush timed out
        bool want_cover_flee = (cur_hp <= 12.0 || tgt_cnt_ >= 2 || !has_weapon || engage_ticks_ > 160);
        if (want_cover_flee) {
            double dx = tgt_x_ - g_player.x;
            double dz = tgt_z_ - g_player.z;
            double hd = std::max(1e-4, std::hypot(dx, dz));
            double ux = dx / hd, uz = dz / hd;
            int step_x = (std::fabs(ux) >= std::fabs(uz)) ? (ux >= 0.0 ? 1 : -1) : 0;
            int step_z = (std::fabs(ux) < std::fabs(uz)) ? (uz >= 0.0 ? 1 : -1) : 0;
            int px = (int)std::floor(g_player.x);
            int feet_y = (int)std::floor(g_player.y + 0.15);
            int pz = (int)std::floor(g_player.z);

            // Try to immediately place 1-2 solid blocks toward the shooter to break LOS
            int pslot = ctx.pull_to_hotbar([](const std::string& n, int) { return is_shelter_block_inv(n); });
            if (pslot >= 0) {
                auto has_adj = [](int x, int y, int z) -> bool {
                    return is_solid_sup(x + 1, y, z) || is_solid_sup(x - 1, y, z) ||
                           is_solid_sup(x, y + 1, z) || is_solid_sup(x, y - 1, z) ||
                           is_solid_sup(x, y, z + 1) || is_solid_sup(x, y, z - 1);
                };
                for (int dy = 0; dy <= 1; dy++) {
                    int bx = px + step_x, by = feet_y + dy, bz = pz + step_z;
                    if (is_passable_place(bx, by, bz) && has_adj(bx, by, bz)) {
                        ctx.try_aimed_place(bx, by, bz, pslot);
                        status_ = u8"放置掩体挡箭中...";
                        if (cur_hp <= 13.0) return; // let shelter take over next tick
                        return;
                    }
                }
            }
            if (cur_hp <= 13.0) {
                status_ = u8"低血躲避远程火力...";
                return;
            }
            // Sprint perpendicularly out of 18-block range
            double px_perp = -uz, pz_perp = ux;
            double side = (perp_side_ == 0) ? 1.0 : (double)perp_side_;
            if (!is_passable_place((int)std::floor(g_player.x + px_perp * side * 1.2), feet_y + 1,
                                   (int)std::floor(g_player.z + pz_perp * side * 1.2))) {
                perp_side_ = (perp_side_ == 0 ? -1 : -perp_side_);
                side = (double)perp_side_;
            }
            double fx = px_perp * side * 0.82 - ux * 0.57;
            double fz = pz_perp * side * 0.82 - uz * 0.57;
            double fl = std::max(1e-4, std::hypot(fx, fz));
            fx /= fl; fz /= fl;
            g_player.yaw = (float)std::atan2(-fx, -fz);
            if (ctx.kw) *ctx.kw = true;
            if (ctx.kct) *ctx.kct = !g_is_eating;
            if (ctx.ksp && g_player.h_collision && g_player.on_ground) *ctx.ksp = true;
            status_ = u8"横向拉扯脱离射程...";
            return;
        }

        // Single ranged mob within 13.5 blocks with melee weapon and cur_hp > 11.0
        if (tgt_dist_ <= 13.5 && has_weapon && cur_hp > 11.0) {
            int wslot = ctx.pull_to_hotbar([](const std::string& n, int) { return is_melee_weapon_key(n); });
            if (wslot < 0) wslot = find_best_weapon_slot(false);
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

            if (tgt_dist_ <= 2.9) {
                ctx.aim_at(tgt_x_, tgt_y_ + 1.0, tgt_z_, 1.5f);
                if (ctx.kw) *ctx.kw = (tgt_dist_ > 1.7);
                if (ctx.ksp) *ctx.ksp = g_player.on_ground && g_player.h_collision;
                if (g_attack_cd_elapsed >= get_attack_cooldown_sec(wiid) * 0.85f) {
                    bool alive = false;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        auto it = g_client.entities.find(tgt_eid_);
                        alive = (it != g_client.entities.end() && it->second.death_time <= 0.0f);
                    }
                    if (!alive) {
                        reset_state();
                        return;
                    }
                    g_client.send_attack(tgt_eid_);
                    g_hand_swing = 0.001f;
                    g_attack_cd_elapsed = 0.0f;
                    log_debug("[ALTO_SKEL] melee hit eid=" + std::to_string(tgt_eid_) +
                              " d=" + std::to_string(tgt_dist_));
                }
                status_ = u8"近身击杀远程怪物...";
                return;
            }

            // Zigzag-sprint toward shooter's predicted intercept pos (±35 deg alternating every 12 ticks)
            double aim_tx = tgt_x_, aim_ty = tgt_y_, aim_tz = tgt_z_;
            (void)aim_ty;
            g_mob_predictor.get_predicted_mob_pos(tgt_eid_, 0.45f, aim_tx, aim_ty, aim_tz);
            double dx = aim_tx - g_player.x;
            double dz = aim_tz - g_player.z;
            double base_yaw = std::atan2(-dx, -dz);
            double zig_sign = ((zigzag_tick_ / 12) & 1) ? -1.0 : 1.0;
            double weave_ang = zig_sign * 0.610865; // 35 degrees
            {
                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                int self_id = g_client.entityId.load();
                for (const auto& kv : g_client.entities) {
                    const Entity& e = kv.second;
                    if (e.id == self_id || !e.is_projectile || e.in_ground) continue;
                    double d0 = std::hypot(e.x - g_player.x, e.z - g_player.z);
                    if (d0 > 14.0 || std::hypot(e.mvx, e.mvz) < 0.12) continue;
                    double hspd = std::hypot(e.mvx, e.mvz);
                    double rx = -e.mvz / hspd, rz = e.mvx / hspd;
                    double side = ((g_player.x - e.x) * rx + (g_player.z - e.z) * rz >= 0.0) ? 1.0 : -1.0;
                    double arr_ang = std::atan2(-(rx * side), -(rz * side));
                    double diff = arr_ang - base_yaw;
                    while (diff > PI_F) diff -= 2.0 * PI_F;
                    while (diff < -PI_F) diff += 2.0 * PI_F;
                    weave_ang = std::clamp(diff, -1.15, 1.15);
                    break;
                }
            }
            double move_yaw = base_yaw + weave_ang;
            g_player.yaw = (float)move_yaw;
            g_player.pitch = 0.0f;
            if (ctx.kw) *ctx.kw = true;
            if (ctx.kct) *ctx.kct = !g_is_eating;
            if (ctx.ksp && g_player.h_collision && g_player.on_ground) *ctx.ksp = true;
            status_ = u8"Z字走位近身反击...";
            return;
        }

        // Fallback when threat is between 13.5 and 18 blocks without melee rush conditions
        double dx = tgt_x_ - g_player.x;
        double dz = tgt_z_ - g_player.z;
        double hd = std::max(1e-4, std::hypot(dx, dz));
        double fx = -dx / hd, fz = -dz / hd;
        g_player.yaw = (float)std::atan2(-fx, -fz);
        if (ctx.kw) *ctx.kw = true;
        if (ctx.kct) *ctx.kct = !g_is_eating;
        if (ctx.ksp && g_player.h_collision && g_player.on_ground) *ctx.ksp = true;
        status_ = u8"脱离远程怪物射程...";
    }

    void on_interrupt(AltoContext& ctx) override { ctx.restore_baritone_break(); }
    void stop(AltoContext& ctx) override {
        reset_state();
        ctx.restore_baritone_break();
    }
    std::string status_summary(AltoContext&) const override { return status_; }

private:
    double last_hp_ = 20.0;
    int damage_alert_ticks_ = 0;
    int tgt_eid_ = -1;
    double tgt_x_ = 0.0, tgt_y_ = 0.0, tgt_z_ = 0.0, tgt_dist_ = 999.0;
    int tgt_cnt_ = 0;
    int engage_eid_ = -1;
    int engage_ticks_ = 0;
    int zigzag_tick_ = 0;
    int perp_side_ = 1;
    int flee_hold_ticks_ = 0;
    std::string status_;

    void reset_state() {
        tgt_eid_ = -1;
        engage_eid_ = -1;
        engage_ticks_ = 0;
        tgt_cnt_ = 0;
        flee_hold_ticks_ = 0;
    }
};

// File-local SkeletonDefenseChain instance (avoids modifying altoclef.hpp)
static std::shared_ptr<AltoTaskChain> g_skeleton_defense_chain;

// ============================================================================
// Chain 2: FoodChain (Priority 70 - Distance +50% Budget, En-Route Hunting, & Smelt)
// ============================================================================

class FoodChain : public AltoTaskChain {
public:
    AltoClefBrain::RunMode mode = AltoClefBrain::MODE_NONE;
    int target_food_pts = 24;
    int no_start_animal_ticks = 0;
    int hunt_cooldown = 0;
    bool user_target_is_food = false;

    void reset_for_new_run() {
        no_start_animal_ticks = 0;
        hunt_cooldown = 0;
        user_target_is_food = false;
        tgt_eid_ = -1;
        tgt_ticks_ = 0;
        hunt_fail_seq_ = g_baritone.fail_seq;
        animal_skip_.clear();
        drop_eid_ = -1;
        last_drop_eid_ = -1;
        last_drop_ticks_ = 0;
        drop_stuck_walk_ticks_ = 0;
        drop_fail_seq_ = g_baritone.fail_seq;
        drop_skip_.clear();
        drop_attempts_.clear();
        smelt_task_.reset();
        active_kind_ = ACT_NONE;
    }

    std::string name() const override { return "FoodChain"; }

    float get_priority(AltoContext& ctx) override {
        if (hunt_cooldown > 0) hunt_cooldown--;
        for (auto it = drop_skip_.begin(); it != drop_skip_.end(); ) {
            if (--(it->second) <= 0) {
                drop_attempts_.erase(it->first);
                it = drop_skip_.erase(it);
            } else ++it;
        }
        for (auto it = animal_skip_.begin(); it != animal_skip_.end(); ) {
            if (--(it->second) <= 0) it = animal_skip_.erase(it);
            else ++it;
        }
        const auto* am = g_meteor.find("altoclef");
        bool opt_food = am ? am->get_bool("auto_food", true) : true;
        bool opt_hunt = am ? am->get_bool("hunt_on_way", true) : true;
        bool opt_smelt = am ? am->get_bool("auto_smelt", true) : true;
        if (!opt_food && mode != AltoClefBrain::MODE_FOOD_ONLY) { active_kind_ = ACT_NONE; return -1.0f; }

        double cur_hp = g_client.health.load();
        int cur_food = g_client.food.load();
        double ed_pts = AltoContext::edible_food_points();
        int pot_pts = (int)std::round(AltoContext::potential_food_points());
        int raw_cnt = AltoContext::count_raw_meat();
        bool desperate = (active_kind_ != ACT_NONE && mode == AltoClefBrain::MODE_GET_RESOURCE)
            ? (cur_food <= 11 || (cur_hp <= 13.0 && ed_pts < 6.0))
            : (cur_food <= 8 || (cur_hp <= 10.0 && ed_pts < 4.0));

        // When user explicitly asked `#get <item>`, interrupt if desperately hungry/hurt OR
        // proactively keep food stocked on surface during dynamically detected long-term goals!
        // Skip proactive refill when the user's goal itself is already food/meat so we never steal control.
        bool long_term_refill = (mode == AltoClefBrain::MODE_GET_RESOURCE &&
                                 !user_target_is_food &&
                                 target_food_pts >= 24 &&
                                 g_player.y >= 52.0 &&
                                 (active_kind_ == ACT_HUNT || active_kind_ == ACT_SMELT || active_kind_ == ACT_PICKUP
                                      ? (pot_pts < target_food_pts)
                                      : (pot_pts < (int)(target_food_pts * 0.6f) && hunt_cooldown == 0)));
        if (mode == AltoClefBrain::MODE_GET_RESOURCE && !desperate && !long_term_refill) {
            active_kind_ = ACT_NONE;
            return -1.0f;
        }

        double nearest_h = 999.0;
        count_nearby_hostiles(18.0, nearest_h);

        // Active cooking subtask continues cleanly until furnace recovered
        if (smelt_task_) {
            if (smelt_task_->is_finished(ctx) || nearest_h < 7.5) {
                smelt_task_->stop(ctx);
                smelt_task_.reset();
            } else {
                active_kind_ = ACT_SMELT;
                return 70.0f;
            }
        }

        // Start cooking raw meat when safe & worth it
        bool want_smelt = opt_smelt && (raw_cnt > 0) &&
                          (raw_cnt >= 2 || desperate || cur_food <= 12 || cur_hp <= 15.0 ||
                           mode == AltoClefBrain::MODE_FOOD_ONLY || pot_pts >= target_food_pts) &&
                          (nearest_h > 9.0);
        if (want_smelt) {
            std::string cooked_key = find_dominant_cooked_key();
            if (!cooked_key.empty()) {
                if (const auto* e = altoclef_cat::find(cooked_key)) {
                    int need_total = ctx.count_item_key(e->name) + ctx.count_item_key(e->smelt_input);
                    smelt_task_ = altoclef_make_smelt_task(e, need_total);
                    active_kind_ = ACT_SMELT;
                    return 70.0f;
                }
            }
        }

        // Check nearby dropped items (meat drops / logs / etc.)
        if (find_nearby_drop(drop_eid_, drop_x_, drop_y_, drop_z_)) {
            active_kind_ = ACT_PICKUP;
            return 70.0f;
        }

        // Hunt animals: initial 48m spawn scan -> en-route 26m -> desperate 96m (skip in Nether)
        bool need_more_food = (pot_pts < target_food_pts) || desperate;
        if (need_more_food && hunt_cooldown == 0 && g_client.dimension_kind.load() != 1) {
            double scan_r = desperate ? 96.0 : ((pot_pts < 12 && no_start_animal_ticks < 40) ? 48.0 : (opt_hunt ? 26.0 : 0.0));
            if (scan_r > 0.0 && find_closest_animal(scan_r, hunt_eid_, hunt_x_, hunt_y_, hunt_z_, hunt_d_, hunt_name_)) {
                no_start_animal_ticks = 0;
                active_kind_ = ACT_HUNT;
                return 70.0f;
            }
            if (no_start_animal_ticks < 40) no_start_animal_ticks++;
        }
        active_kind_ = ACT_NONE;
        return -1.0f;
    }

    void tick(AltoContext& ctx) override {
        if (active_kind_ == ACT_SMELT && smelt_task_) {
            if (!ctx.click_queue.empty()) {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.clear_controls();
            } else {
                smelt_task_->tick(ctx);
            }
            std::vector<std::string> st;
            smelt_task_->collect_stack(st);
            status_.clear();
            for (size_t i = 0; i < st.size() && i < 3; i++) {
                if (i) status_ += " > ";
                status_ += st[i];
            }
            return;
        }
        if (active_kind_ == ACT_PICKUP) {
            if (drop_eid_ != last_drop_eid_) {
                last_drop_eid_ = drop_eid_;
                last_drop_ticks_ = 0;
                drop_stuck_walk_ticks_ = 0;
                drop_fail_seq_ = g_baritone.fail_seq;
                last_drop_px_ = g_player.x;
                last_drop_pz_ = g_player.z;
            }
            if (drop_eid_ >= 0) {
                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                auto it = g_client.entities.find(drop_eid_);
                if (it == g_client.entities.end()) {
                    last_drop_eid_ = -1;
                    return;
                }
                drop_x_ = it->second.x;
                drop_y_ = it->second.y;
                drop_z_ = it->second.z;
            }
            int attempts = ++drop_attempts_[drop_eid_];
            last_drop_ticks_++;
            if (g_baritone.fail_seq != drop_fail_seq_ || attempts > 140) {
                food_cluster_skip_drops(drop_skip_, drop_eid_, drop_x_, drop_y_, drop_z_, 1200);
                drop_attempts_.erase(drop_eid_);
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                last_drop_eid_ = -1;
                last_drop_ticks_ = 0;
                drop_fail_seq_ = g_baritone.fail_seq;
                return;
            }
            double hd = std::hypot(drop_x_ - g_player.x, drop_z_ - g_player.z);
            double vdiff = std::fabs(drop_y_ - g_player.y);
            bool can_direct = (hd <= 3.2 && vdiff <= 1.2 && drop_stuck_walk_ticks_ < 8 &&
                               is_food_drop_line_walkable(g_player.x, g_player.y, g_player.z, drop_x_, drop_y_, drop_z_));
            if (can_direct) {
                double moved = std::hypot(g_player.x - last_drop_px_, g_player.z - last_drop_pz_);
                if (last_drop_ticks_ > 1 && (g_player.h_collision || moved < 0.025)) {
                    drop_stuck_walk_ticks_++;
                } else if (drop_stuck_walk_ticks_ > 0) {
                    drop_stuck_walk_ticks_--;
                }
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.restore_baritone_break();
                ctx.walk_toward(drop_x_, drop_z_, false, true);
            } else {
                ctx.navigate_baritone_to((int)std::floor(drop_x_), (int)std::floor(drop_y_ + 0.1), (int)std::floor(drop_z_), true, true);
            }
            last_drop_px_ = g_player.x;
            last_drop_pz_ = g_player.z;
            status_ = u8"拾取地面掉落物...";
            return;
        }
        if (active_kind_ == ACT_HUNT) {
            if (hunt_eid_ != tgt_eid_) {
                tgt_eid_ = hunt_eid_;
                tgt_ticks_ = 0;
                hunt_fail_seq_ = g_baritone.fail_seq;
            }
            tgt_ticks_++;
            if (g_baritone.fail_seq != hunt_fail_seq_) {
                if (hunt_eid_ >= 0) animal_skip_[hunt_eid_] = 400;
                tgt_eid_ = -1;
                tgt_ticks_ = 0;
                g_baritone.clear_goal();
                hunt_fail_seq_ = g_baritone.fail_seq;
                return;
            }
            if (tgt_ticks_ > 280) {
                if (hunt_eid_ >= 0) animal_skip_[hunt_eid_] = 300;
                hunt_cooldown = 80;
                tgt_eid_ = -1;
                tgt_ticks_ = 0;
                return;
            }
            if (hunt_d_ <= 3.1) {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.clear_controls();
                ctx.aim_at(hunt_x_, hunt_y_ + 0.7, hunt_z_, 1.5f);
                if (ctx.kw) *ctx.kw = (hunt_d_ > 1.8);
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
                        auto it = g_client.entities.find(hunt_eid_);
                        alive = (it != g_client.entities.end() && it->second.death_time <= 0.0f);
                    }
                    if (!alive) {
                        tgt_eid_ = -1;
                        tgt_ticks_ = 0;
                        return;
                    }
                    g_client.send_attack(hunt_eid_);
                    g_hand_swing = 0.001f;
                    g_attack_cd_elapsed = 0.0f;
                    log_debug("[ALTO_HUNT] attack=" + hunt_name_ + " eid=" + std::to_string(hunt_eid_) +
                              " d=" + std::to_string(hunt_d_));
                }
            } else {
                int mx = (int)std::floor(hunt_x_), my = (int)std::floor(hunt_y_), mz = (int)std::floor(hunt_z_);
                if (!(g_baritone.is_running() &&
                      std::abs(g_baritone.goal_x - mx) <= 2 &&
                      std::abs(g_baritone.goal_z - mz) <= 2)) {
                    ctx.navigate_baritone_to(mx, my, mz, false, true);
                }
            }
            status_ = std::string(u8"狩猎 ") + altoclef_zh_mob_name(hunt_name_) + u8" 补充肉类";
        }
    }

    void on_interrupt(AltoContext& ctx) override {
        if (smelt_task_) smelt_task_->stop(ctx);
        ctx.restore_baritone_break();
    }
    void stop(AltoContext& ctx) override {
        if (smelt_task_) { smelt_task_->stop(ctx); smelt_task_.reset(); }
        user_target_is_food = false;
        tgt_eid_ = -1;
        tgt_ticks_ = 0;
        hunt_fail_seq_ = g_baritone.fail_seq;
        animal_skip_.clear();
        drop_eid_ = -1;
        last_drop_eid_ = -1;
        last_drop_ticks_ = 0;
        drop_stuck_walk_ticks_ = 0;
        active_kind_ = ACT_NONE;
        ctx.restore_baritone_break();
    }
    std::string status_summary(AltoContext&) const override { return status_; }

private:
    enum ActKind { ACT_NONE = 0, ACT_PICKUP, ACT_HUNT, ACT_SMELT };
    ActKind active_kind_ = ACT_NONE;
    std::shared_ptr<AltoTask> smelt_task_;
    double drop_x_ = 0, drop_y_ = 0, drop_z_ = 0;
    int drop_eid_ = -1, last_drop_eid_ = -1, last_drop_ticks_ = 0, drop_stuck_walk_ticks_ = 0;
    uint64_t drop_fail_seq_ = 0;
    double last_drop_px_ = 0, last_drop_pz_ = 0;
    std::unordered_map<int, int> drop_skip_;
    std::unordered_map<int, int> drop_attempts_;
    std::unordered_map<int, int> animal_skip_;
    uint64_t hunt_fail_seq_ = 0;
    int hunt_eid_ = -1, tgt_eid_ = -1, tgt_ticks_ = 0;
    double hunt_x_ = 0, hunt_y_ = 0, hunt_z_ = 0, hunt_d_ = 0;
    std::string hunt_name_, status_;

    std::string find_dominant_cooked_key() const {
        std::lock_guard<std::mutex> l(g_client.slotsMtx);
        for (int s = 9; s <= 44; s++) {
            const SlotItem& it = g_client.player_slots[s];
            if (it.id <= 0 || it.count <= 0) continue;
            std::string n = AltoContext::item_name_of(it.id);
            if (n == "beef" || n == "porkchop" || n == "mutton" || n == "chicken" || n == "rabbit" || n == "cod" || n == "salmon") {
                return "cooked_" + n;
            }
        }
        return "";
    }

    bool find_nearby_drop(int& oeid, double& ox, double& oy, double& oz) const {
        oeid = -1;
        double best_dd = 1e9;
        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
        for (const auto& kv : g_client.entities) {
            const Entity& e = kv.second;
            if (!e.is_item) continue;
            if (drop_skip_.count(e.id)) continue;
            double max_vy = (e.id == last_drop_eid_) ? 6.0 : 4.0;
            if (std::fabs(e.y - g_player.y) > max_vy) continue;
            if (!is_food_drop_item(e.item.id)) continue;
            if (is_food_drop_deep_underwater(e.x, e.y, e.z)) continue;
            double max_d = (e.id == last_drop_eid_) ? 16.5 : 12.0;
            double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
            double eff_d = (e.id == last_drop_eid_) ? (d - 4.0) : d;
            if (d <= max_d && eff_d < best_dd && d > 0.35) { best_dd = eff_d; oeid = e.id; ox = e.x; oy = e.y; oz = e.z; }
        }
        return oeid >= 0;
    }

    bool find_closest_animal(double scan_r, int& oeid, double& ox, double& oy, double& oz, double& od, std::string& oname) const {
        oeid = -1;
        od = 1e9;
        double best_eff = 1e9;
        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
        int self_id = g_client.entityId.load();
        for (const auto& kv : g_client.entities) {
            const Entity& e = kv.second;
            if (e.death_time > 0.0f) continue;
            if (animal_skip_.count(e.id)) continue;
            double max_vy = (e.id == tgt_eid_) ? 16.0 : 12.0;
            if (e.id == self_id || e.is_item || std::fabs(e.y - g_player.y) > max_vy) continue;
            std::string en;
            if (e.type >= 0 && e.type < (int)g_entity_renderer.entity_type_names.size()) {
                en = g_entity_renderer.entity_type_names[e.type];
            }
            if (!is_huntable_animal(en)) continue;
            double max_d = (e.id == tgt_eid_) ? (scan_r + 12.0) : scan_r;
            double d = std::hypot(e.x - g_player.x, e.z - g_player.z);
            double eff = (e.id == tgt_eid_) ? (d - 6.0) : d;
            if (d <= max_d && eff < best_eff) { best_eff = eff; od = d; oeid = e.id; ox = e.x; oy = e.y; oz = e.z; oname = en; }
        }
        return oeid >= 0;
    }
};

// ============================================================================
// Chain 3: UserTaskChain (Priority 50 - Travel Goal, Food Only, & #get Resource Tree)
// ============================================================================

class UserTaskChain : public AltoTaskChain {
public:
    AltoClefBrain* brain = nullptr;
    std::shared_ptr<AltoTask> resource_task;
    std::vector<std::pair<std::string, int>> resource_targets;
    bool completed_flag = false;

    std::string name() const override { return "UserTaskChain"; }

    float get_priority(AltoContext&) override {
        return (brain && brain->active && !completed_flag) ? 50.0f : -1.0f;
    }

    void tick(AltoContext& ctx) override {
        if (!brain || !brain->active) return;

        if (brain->mode == AltoClefBrain::MODE_GET_RESOURCE) {
            if (!resource_task) {
                completed_flag = true;
                return;
            }
            if (!ctx.click_queue.empty()) {
                if (ctx.override_controls) *ctx.override_controls = true;
                g_baritone.clear_goal();
                ctx.clear_controls();
            } else if (resource_task->is_finished(ctx)) {
                std::string label = resource_targets.empty() ? resource_task->debug_name() : resource_targets[0].first;
                int cnt = resource_targets.empty() ? 1 : resource_targets[0].second;
                log_debug("[ALTO_GET_DONE] item=" + label + " count=" + std::to_string(cnt));
                g_client.add_chat(std::string((const char*)u8"[AltoClef] 已成功获取 ") + label + " x" + std::to_string(cnt) + "!");
                completed_flag = true;
                brain->stop();
                return;
            } else {
                resource_task->tick(ctx);
            }
            std::vector<std::string> st;
            resource_task->collect_stack(st);
            status_.clear();
            for (size_t i = 0; i < st.size() && i < 4; i++) {
                if (i) status_ += " > ";
                status_ += st[i];
            }
            return;
        }

        if (brain->mode == AltoClefBrain::MODE_FOOD_ONLY) {
            g_baritone.clear_goal();
            int pot = (int)std::round(AltoContext::potential_food_points());
            if (pot >= brain->target_food_pts && AltoContext::count_raw_meat() == 0) {
                log_debug("[ALTO_FOOD_DONE] pts=" + std::to_string(pot));
                g_client.add_chat((const char*)u8"[AltoClef] 食物已筹备充足!");
                completed_flag = true;
                brain->stop();
            } else {
                status_ = u8"正在巡视周围寻找动物/食物...";
            }
            return;
        }

        if (brain->mode == AltoClefBrain::MODE_EXPEDITION) {
            ctx.navigate_baritone_to(brain->goal_x, brain->goal_y, brain->goal_z, brain->has_goal_y, false);
            status_ = u8"生存赶路前进中";
        }
    }

    void on_interrupt(AltoContext& ctx) override {
        if (resource_task) resource_task->stop(ctx);
        ctx.restore_baritone_break();
    }
    void stop(AltoContext& ctx) override {
        if (resource_task) { resource_task->stop(ctx); resource_task.reset(); }
        resource_targets.clear();
        completed_flag = false;
        ctx.restore_baritone_break();
    }
    std::string status_summary(AltoContext&) const override { return status_; }

private:
    std::string status_;
};

} // namespace

// ============================================================================
// AltoClefBrain Public API (TaskRunner coordinator)
// ============================================================================

void AltoClefBrain::ensure_chains() {
    if (!shelter_chain_) shelter_chain_ = std::make_shared<WorldSurvivalShelterChain>();
    if (!g_skeleton_defense_chain) g_skeleton_defense_chain = std::make_shared<SkeletonDefenseChain>();
    if (!food_chain_) food_chain_ = std::make_shared<FoodChain>();
    if (!user_chain_) {
        auto uc = std::make_shared<UserTaskChain>();
        uc->brain = this;
        user_chain_ = uc;
    }
}

int AltoClefBrain::compute_distance_food_budget(double rem_dist, int reserve_pct) const {
    double base_food = std::max(12.0, rem_dist * 0.008);
    double total = base_food * (1.0 + std::max(0, reserve_pct) / 100.0);
    return std::clamp((int)std::ceil(total), 18, 240);
}

void AltoClefBrain::recompute_dynamic_budget() {
    if (!active) return;
    const auto* am = g_meteor.find("altoclef");
    int res_pct = am ? am->get_int("food_reserve_pct", 50) : 50;
    double hp = g_client.health.load();
    int cur_food = g_client.food.load();
    std::string note;

    if (mode == MODE_GET_RESOURCE && !get_targets_.empty()) {
        std::vector<TaskTreeNode> tmp_nodes;
        AltoWorkloadMetrics metrics{};
        double bar_eta = (g_baritone.is_running() && g_baritone.eta_seconds > 0.0) ? g_baritone.eta_seconds : 0.0;
        altoclef_build_task_tree(get_targets_, ctx_, {}, bar_eta, tmp_nodes, metrics);
        est_total_eta_ = metrics.total_eta_sec;

        double base_food = std::ceil(std::max(15.0f, metrics.total_eta_sec) / 22.0f);
        if (metrics.needs_deep_mine) base_food += 8.0;
        if (metrics.needs_nether) base_food += 14.0;
        if (metrics.rem_mob_kills > 0) base_food += 4.0;
        if (hp < 14.0) base_food += 6.0;
        if (cur_food < 14) base_food += 4.0;

        target_food_pts = std::clamp((int)std::ceil(base_food * (1.0 + std::max(0, res_pct) / 100.0)), 12, 180);
        blocks_target_ = metrics.needs_nether ? 32 : (metrics.needs_deep_mine ? 24 : 12);
        coal_target_ = (metrics.rem_smelt_items > 0) ? ((metrics.rem_smelt_items + 7) / 8) : 0;

        if (metrics.needs_nether) note = u8"下界长目标";
        else if (metrics.needs_deep_mine) note = u8"深层采矿";
        else if (metrics.rem_smelt_items > 0) note = u8"含冶炼燃料";
        else if (metrics.rem_mob_kills > 0) note = u8"含狩猎战斗";
        else note = u8"常规采集";
        if (hp < 14.0 || cur_food < 14) note += u8"·低血加备";
    } else if (mode == MODE_EXPEDITION) {
        double rem_d = std::hypot((double)goal_x + 0.5 - g_player.x, (double)goal_z + 0.5 - g_player.z);
        double base = std::max(12.0, rem_d * 0.008);
        if (hp < 14.0) base += 6.0;
        if (cur_food < 14) base += 4.0;
        target_food_pts = std::clamp((int)std::ceil(base * (1.0 + std::max(0, res_pct) / 100.0)), 18, 240);
        blocks_target_ = 24;
        coal_target_ = 0;
        est_total_eta_ = (g_baritone.is_running() && g_baritone.eta_seconds > 0.0)
            ? (float)g_baritone.eta_seconds
            : (float)(rem_d / 4.8);
        note = (hp < 14.0) ? u8"远征·低血加备" : u8"按距离动态计算";
    } else if (mode == MODE_FOOD_ONLY) {
        blocks_target_ = 0;
        coal_target_ = 0;
        est_total_eta_ = std::max(0.0f, (float)(target_food_pts - (int)std::round(AltoContext::potential_food_points())) * 5.0f);
        note = u8"食物筹备";
    }
    budget_note_zh_ = note;
    if (food_chain_) {
        static_cast<FoodChain*>(food_chain_.get())->target_food_pts = target_food_pts;
    }
}

void AltoClefBrain::start_expedition(int gx, int gy, int gz, bool has_y) {
    ensure_chains();
    stop();
    active = true;
    food_only_mode = false;
    mode = MODE_EXPEDITION;
    goal_x = gx;
    goal_y = gy;
    goal_z = gz;
    has_goal_y = has_y;

    const auto* am = g_meteor.find("altoclef");
    int res_pct = am ? am->get_int("food_reserve_pct", 50) : 50;
    double rem_d = std::hypot((double)gx + 0.5 - g_player.x, (double)gz + 0.5 - g_player.z);
    target_food_pts = compute_distance_food_budget(rem_d, res_pct);

    auto* fc = static_cast<FoodChain*>(food_chain_.get());
    fc->reset_for_new_run();
    fc->mode = MODE_EXPEDITION;
    recompute_dynamic_budget();
    budget_tick_cd_ = 20;
    cached_tree_ms_ = 0;

    status_text = u8"初始化生存远征...";
    g_client.add_chat(std::string((const char*)u8"[AltoClef] 已启动生存远征 -> (") +
                      std::to_string(gx) + ", " + (has_y ? std::to_string(gy) : "~") + ", " + std::to_string(gz) +
                      ") | 距目标 " + std::to_string((int)std::round(rem_d)) + u8" 格 | 食物目标 " +
                      std::to_string(target_food_pts) + u8" 饱食度 (含+" + std::to_string(res_pct) + u8"%备用)");
    log_debug("[ALTO_BUDGET] dist=" + std::to_string(rem_d) + " reserve_pct=" + std::to_string(res_pct) +
              " target_food_pts=" + std::to_string(target_food_pts));
}

void AltoClefBrain::start_food_only(int pts) {
    ensure_chains();
    stop();
    active = true;
    food_only_mode = true;
    mode = MODE_FOOD_ONLY;
    target_food_pts = std::max(8, pts);

    auto* fc = static_cast<FoodChain*>(food_chain_.get());
    fc->reset_for_new_run();
    fc->mode = MODE_FOOD_ONLY;
    fc->target_food_pts = target_food_pts;

    status_text = u8"正在筹备食物与烤肉...";
    g_client.add_chat(std::string((const char*)u8"[AltoClef] 开始自动筹备食物 (目标 ") +
                      std::to_string(target_food_pts) + u8" 饱食度)");
}

void AltoClefBrain::start_get_item(const std::string& item, int count) {
    start_get_items({{item, std::max(1, count)}});
}

void AltoClefBrain::start_get_items(const std::vector<std::pair<std::string, int>>& items) {
    if (items.empty()) return;
    ensure_chains();
    stop();
    active = true;
    food_only_mode = false;
    mode = MODE_GET_RESOURCE;
    get_targets_ = items;

    auto* fc = static_cast<FoodChain*>(food_chain_.get());
    fc->reset_for_new_run();
    fc->mode = MODE_GET_RESOURCE;
    for (const auto& kv : items) {
        if (is_food_or_meat_key(kv.first)) {
            fc->user_target_is_food = true;
            break;
        }
    }
    recompute_dynamic_budget();
    budget_tick_cd_ = 20;
    cached_tree_ms_ = 0;

    auto* uc = static_cast<UserTaskChain*>(user_chain_.get());
    uc->resource_targets = items;
    uc->completed_flag = false;
    uc->resource_task = (items.size() == 1)
        ? altoclef_get_item_task(items[0].first, items[0].second)
        : altoclef_make_catalogued_list_task(items);

    std::string desc;
    for (size_t i = 0; i < items.size(); i++) {
        if (i) desc += ", ";
        desc += altoclef_zh_item_name(items[i].first) + " ×" + std::to_string(items[i].second);
    }
    status_text = u8"获取 " + desc;
    g_client.add_chat(std::string((const char*)u8"[AltoClef] 按原始任务树拆解获取: ") + desc +
                      u8" | 自动食物预算: " + std::to_string(target_food_pts) +
                      u8" | 预计 " + format_eta_zh(est_total_eta_));
    log_debug("[ALTO_GET] start targets=" + desc + " budget_food=" + std::to_string(target_food_pts) +
              " est_eta=" + std::to_string(est_total_eta_));
}

void AltoClefBrain::trigger_shelter_now() {
    ensure_chains();
    if (!active) {
        active = true;
        food_only_mode = true;
        mode = MODE_FOOD_ONLY;
        target_food_pts = 20;
    }
    auto* sc = static_cast<WorldSurvivalShelterChain*>(shelter_chain_.get());
    sc->trigger_manual();
    g_client.add_chat((const char*)u8"[AltoClef] 紧急启动掩体防护！");
}

void AltoClefBrain::stop() {
    if (active_chain_) {
        active_chain_->stop(ctx_);
        active_chain_ = nullptr;
    }
    if (shelter_chain_) shelter_chain_->stop(ctx_);
    if (g_skeleton_defense_chain) g_skeleton_defense_chain->stop(ctx_);
    if (food_chain_) food_chain_->stop(ctx_);
    if (user_chain_) user_chain_->stop(ctx_);
    ctx_.reset_all();
    active = false;
    food_only_mode = false;
    mode = MODE_NONE;
    status_text.clear();
    get_targets_.clear();
    budget_tick_cd_ = 0;
    last_dim_kind_ = -1;
    coal_target_ = 0;
    est_total_eta_ = 0.0f;
    budget_note_zh_.clear();
    cached_tree_ms_ = 0;
}

bool AltoClefBrain::is_sheltering() const {
    if (!active || !shelter_chain_) return false;
    return static_cast<const WorldSurvivalShelterChain*>(shelter_chain_.get())->is_emergency_active();
}

std::vector<std::string> AltoClefBrain::get_dependency_tree_lines(const std::string& item, int count) const {
    return altoclef_format_dependency_tree(item, count, 6);
}

TaskTreeSnapshot AltoClefBrain::get_live_task_tree_snapshot() const {
    uint64_t now_ms = mc_plat::ticks_ms();
    int cur_m = active ? (int)mode : (g_baritone.is_running() ? -2 : -1);
    if (cached_tree_ms_ != 0 && cached_tree_mode_ == cur_m && now_ms - cached_tree_ms_ < 200) {
        return cached_tree_snap_;
    }

    TaskTreeSnapshot snap;
    snap.food_have = (int)std::round(AltoContext::potential_food_points());
    snap.blocks_have = AltoContext::count_shelter_blocks();
    snap.coal_have = ctx_.count_fuel_units();

    if (!active) {
        if (g_baritone.is_running()) {
            snap.active = true;
            snap.root_title_zh = u8"自动寻路";
            snap.active_chain_zh = u8"寻路";
            snap.live_action_zh = g_baritone.status_text;
            double rem_d = std::hypot((double)g_baritone.goal_x + 0.5 - g_player.x,
                                      (double)g_baritone.goal_z + 0.5 - g_player.z);
            float bar_eta = (g_baritone.eta_seconds > 0.0) ? (float)g_baritone.eta_seconds : (float)(rem_d / 4.8);
            snap.total_eta_sec = bar_eta;
            snap.food_target = 0;
            snap.blocks_target = 0;
            snap.budget_note_zh = u8"纯寻路模式";
            TaskTreeNode n;
            n.depth = 0;
            n.is_last_child = true;
            n.title_zh = std::string(u8"前往 (") + std::to_string(g_baritone.goal_x) + ", " +
                         std::to_string(g_baritone.goal_y) + ", " + std::to_string(g_baritone.goal_z) + ")";
            n.action_zh = g_baritone.status_text.empty() ? std::string(u8"正在寻路") : g_baritone.status_text;
            n.progress_zh = std::string(u8"剩 ") + std::to_string((int)std::round(rem_d)) + u8" 格";
            n.status = TaskNodeStatus::ACTIVE;
            n.progress = 0.0f;
            n.eta_sec = bar_eta;
            snap.nodes.push_back(std::move(n));
        } else {
            snap.active = false;
            snap.root_title_zh = u8"任务树与预计耗时";
            snap.active_chain_zh = u8"空闲";
        }
        cached_tree_ms_ = now_ms;
        cached_tree_mode_ = cur_m;
        cached_tree_snap_ = snap;
        return snap;
    }

    snap.active = true;
    snap.food_target = target_food_pts;
    snap.blocks_target = blocks_target_;
    snap.coal_target = coal_target_;
    snap.budget_note_zh = budget_note_zh_;
    snap.live_action_zh = status_text;
    if (active_chain_) {
        std::string cn = active_chain_->name();
        if (cn == "FoodChain") snap.active_chain_zh = u8"食物补给";
        else if (cn == "WorldSurvivalShelterChain" || cn == "WorldSurvivalShelter") snap.active_chain_zh = u8"掩体避险";
        else if (cn == "SkeletonDefense") snap.active_chain_zh = u8"反远程防御";
        else snap.active_chain_zh = u8"主任务";
    } else {
        snap.active_chain_zh = u8"主任务";
    }

    double bar_eta = (g_baritone.is_running() && g_baritone.eta_seconds > 0.0) ? g_baritone.eta_seconds : 0.0;
    if (mode == MODE_GET_RESOURCE && !get_targets_.empty()) {
        snap.root_title_zh = altoclef_zh_item_name(get_targets_[0].first) + u8" ×" + std::to_string(get_targets_[0].second);
        if (get_targets_.size() > 1) snap.root_title_zh += u8" 等" + std::to_string(get_targets_.size()) + u8"项";
        AltoContext ro_ctx;
        ro_ctx.has_placed_table = ctx_.has_placed_table;
        ro_ctx.has_placed_furnace = ctx_.has_placed_furnace;
        AltoWorkloadMetrics metrics{};
        altoclef_build_task_tree(get_targets_, ro_ctx, {}, bar_eta, snap.nodes, metrics);
        snap.total_eta_sec = metrics.total_eta_sec;
    } else if (mode == MODE_EXPEDITION) {
        double rem_d = std::hypot((double)goal_x + 0.5 - g_player.x, (double)goal_z + 0.5 - g_player.z);
        snap.root_title_zh = u8"生存远征";
        snap.total_eta_sec = (bar_eta > 0.0) ? (float)bar_eta : (float)(rem_d / 4.8);
        TaskTreeNode root;
        root.depth = 0; root.is_last_child = false;
        root.title_zh = std::string(u8"抵达 (") + std::to_string(goal_x) + ", " +
                        (has_goal_y ? std::to_string(goal_y) : std::string("~")) + ", " + std::to_string(goal_z) + ")";
        root.action_zh = status_text.empty() ? std::string(u8"赶路前进") : status_text;
        root.progress_zh = std::string(u8"剩 ") + std::to_string((int)std::round(rem_d)) + u8" 格";
        root.status = TaskNodeStatus::ACTIVE;
        root.eta_sec = snap.total_eta_sec;
        snap.nodes.push_back(std::move(root));

        TaskTreeNode fnode;
        fnode.depth = 1; fnode.is_last_child = true;
        fnode.title_zh = u8"动态食物补给";
        fnode.action_zh = (snap.food_have >= target_food_pts) ? std::string(u8"储备充足") : std::string(u8"沿途狩猎/烧肉");
        fnode.progress_zh = std::to_string(snap.food_have) + "/" + std::to_string(target_food_pts);
        fnode.progress = std::clamp((float)snap.food_have / std::max(1.0f, (float)target_food_pts), 0.0f, 1.0f);
        fnode.status = (snap.food_have >= target_food_pts) ? TaskNodeStatus::DONE : TaskNodeStatus::PENDING;
        fnode.eta_sec = (snap.food_have >= target_food_pts) ? 0.0f : (float)(target_food_pts - snap.food_have) * 4.5f;
        fnode.item_id = altoclef_item_id_for_key("cooked_beef");
        snap.nodes.push_back(std::move(fnode));
    } else if (mode == MODE_FOOD_ONLY) {
        snap.root_title_zh = u8"食物筹备";
        snap.total_eta_sec = std::max(0.0f, (float)(target_food_pts - snap.food_have) * 5.0f);
        TaskTreeNode fnode;
        fnode.depth = 0; fnode.is_last_child = true;
        fnode.title_zh = u8"食物储备";
        fnode.action_zh = status_text.empty() ? std::string(u8"寻找动物与烤肉") : status_text;
        fnode.progress_zh = std::to_string(snap.food_have) + "/" + std::to_string(target_food_pts);
        fnode.progress = std::clamp((float)snap.food_have / std::max(1.0f, (float)target_food_pts), 0.0f, 1.0f);
        fnode.status = (snap.food_have >= target_food_pts) ? TaskNodeStatus::DONE : TaskNodeStatus::ACTIVE;
        fnode.eta_sec = snap.total_eta_sec;
        fnode.item_id = altoclef_item_id_for_key("cooked_beef");
        snap.nodes.push_back(std::move(fnode));
    }

    cached_tree_ms_ = now_ms;
    cached_tree_mode_ = cur_m;
    cached_tree_snap_ = snap;
    return snap;
}

std::vector<std::string> AltoClefBrain::get_live_task_tree_lines() const {
    std::vector<std::string> out;
    if (!active) {
        if (g_baritone.is_running()) {
            out.push_back(std::string((const char*)u8"[Baritone 寻路中] ") + g_baritone.status_text);
            out.push_back(std::string((const char*)u8"  目标: (") + std::to_string(g_baritone.goal_x) + ", " +
                          std::to_string(g_baritone.goal_y) + ", " + std::to_string(g_baritone.goal_z) + ")");
        } else {
            out.push_back((const char*)u8"当前空闲");
            out.push_back((const char*)u8"输入命令后点击执行，支持分号 ; 串联：");
            out.push_back((const char*)u8"  get oak_log 16; get iron_ingot 8");
            out.push_back((const char*)u8"  get diamond_pickaxe; goto 100 64 200");
        }
        return out;
    }

    if (active_chain_) {
        out.push_back(std::string((const char*)u8"[运行链] ") + active_chain_->name());
    }
    if (!status_text.empty()) {
        out.push_back(std::string((const char*)u8"  >> ") + status_text);
    }

    if (mode == MODE_GET_RESOURCE && !get_targets_.empty()) {
        AltoContext ctx;
        out.push_back((const char*)u8"[目标清单]");
        for (const auto& kv : get_targets_) {
            int have = ctx.count_item_key(kv.first);
            const char* st = (have >= kv.second) ? "[OK] " : "[>>] ";
            out.push_back(std::string("  ") + st + altoclef_zh_item_name(kv.first) + "  (" +
                          std::to_string(have) + "/" + std::to_string(kv.second) + ")");
            auto sub = altoclef_format_dependency_tree(kv.first, kv.second, 5);
            for (const auto& ln : sub) {
                out.push_back("    " + ln);
            }
        }
    } else if (mode == MODE_EXPEDITION) {
        int pot = (int)std::round(AltoContext::potential_food_points());
        double rem_d = std::hypot((double)goal_x + 0.5 - g_player.x, (double)goal_z + 0.5 - g_player.z);
        out.push_back(std::string((const char*)u8"  远征目标: (") + std::to_string(goal_x) + ", " +
                      std::to_string(goal_y) + ", " + std::to_string(goal_z) + ")");
        out.push_back(std::string((const char*)u8"  剩余距离: ") + std::to_string((int)std::round(rem_d)) + (const char*)u8" 格");
        out.push_back(std::string((const char*)u8"  食物储备: ") + std::to_string(pot) + "/" + std::to_string(target_food_pts));
    } else if (mode == MODE_FOOD_ONLY) {
        int pot = (int)std::round(AltoContext::potential_food_points());
        out.push_back(std::string((const char*)u8"  食物目标: ") + std::to_string(pot) + "/" + std::to_string(target_food_pts));
    }
    if (g_baritone.is_running()) {
        out.push_back(std::string((const char*)u8"[寻路] ") + g_baritone.status_text);
    }
    return out;
}

std::string AltoClefBrain::get_hud_summary() const {
    if (!active) return "";
    if (mode == MODE_GET_RESOURCE) {
        return status_text.empty() ? std::string(u8"任务拆解执行中") : status_text;
    }
    int pot = (int)std::round(AltoContext::potential_food_points());
    double rem_d = std::hypot((double)goal_x + 0.5 - g_player.x, (double)goal_z + 0.5 - g_player.z);
    std::string sum = status_text.empty() ? std::string(u8"运行中") : status_text;
    sum += " | " + std::string(u8"食物 ") + std::to_string(pot) + "/" + std::to_string(target_food_pts);
    if (mode == MODE_EXPEDITION) {
        sum += " | " + std::string(u8"距目标 ") + std::to_string((int)std::round(rem_d)) + u8" 格";
    }
    return sum;
}

void AltoClefBrain::tick(bool& kw, bool& ks, bool& ka, bool& kd,
                         bool& ksp, bool& ksh, bool& kct, bool& bot_mine,
                         bool& override_controls) {
    override_controls = false;
    if (!active) return;

    ensure_chains();
    ctx_.kw = &kw;
    ctx_.ks = &ks;
    ctx_.ka = &ka;
    ctx_.kd = &kd;
    ctx_.ksp = &ksp;
    ctx_.ksh = &ksh;
    ctx_.kct = &kct;
    ctx_.bot_mine = &bot_mine;
    ctx_.override_controls = &override_controls;

    int cur_dim = g_client.dimension_kind.load();
    if (last_dim_kind_ != -1 && cur_dim != last_dim_kind_) {
        g_baritone.clear_goal();
        ctx_.click_queue.clear();
        ctx_.restore_baritone_break();
        ctx_.has_placed_table = false;
        ctx_.has_placed_furnace = false;
        cached_tree_ms_ = 0;
        log_debug("[ALTO_DIM] switched from=" + std::to_string(last_dim_kind_) +
                  " to=" + std::to_string(cur_dim));
    }
    last_dim_kind_ = cur_dim;

    if (!g_client.sync.has_spawned || g_client.chunksLoaded.load() == 0) {
        override_controls = true;
        ctx_.clear_controls();
        return;
    }

    if (ctx_.click_cd > 0) ctx_.click_cd--;
    if (--budget_tick_cd_ <= 0) {
        budget_tick_cd_ = 20;
        recompute_dynamic_budget();
    }

    // Check arrival first during expedition
    if (mode == MODE_EXPEDITION) {
        double rem_d = std::hypot((double)goal_x + 0.5 - g_player.x, (double)goal_z + 0.5 - g_player.z);
        if (rem_d < 2.2 && (!has_goal_y || std::fabs(g_player.y - (double)goal_y) < 1.5)) {
            log_debug("[ALTO_ARRIVED] pos=(" + std::to_string(g_player.x) + "," +
                      std::to_string(g_player.y) + "," + std::to_string(g_player.z) + ")");
            g_client.add_chat((const char*)u8"[AltoClef] 已安全抵达目标位置!");
            stop();
            return;
        }
    }

    // Step pending container clicks first
    if (!ctx_.click_queue.empty()) {
        ctx_.step_click_queue();
        override_controls = true;
        g_baritone.clear_goal();
        ctx_.clear_controls();
        return;
    }

    // Priority arbitration across TaskChains (port of TaskRunner.java)
    AltoTaskChain* candidates[4] = { shelter_chain_.get(), g_skeleton_defense_chain.get(), food_chain_.get(), user_chain_.get() };
    AltoTaskChain* best_chain = nullptr;
    float best_p = -1e9f;
    for (AltoTaskChain* ch : candidates) {
        if (!ch) continue;
        float p = ch->get_priority(ctx_);
        if (p > 0.0f && p > best_p) {
            best_p = p;
            best_chain = ch;
        }
    }

    if (active_chain_ && active_chain_ != best_chain) {
        active_chain_->on_interrupt(ctx_);
    }
    active_chain_ = best_chain;
    if (!active) return;

    if (active_chain_) {
        active_chain_->tick(ctx_);
        if (active) {
            std::string cs = active_chain_->status_summary(ctx_);
            if (!cs.empty()) status_text = cs;
        }
    }
}
