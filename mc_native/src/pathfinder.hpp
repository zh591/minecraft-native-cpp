#pragma once
// Freecam ("灵魂出窍") + Baritone-style 3D A* Pathfinder & Movement Controller (including Parkour, Mining & Placing)
#include "physics.hpp"
#include "baritone_core.hpp"
#include "settings.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct FreecamState {
    bool active = false;
    double x = 0.0, y = 70.0, z = 0.0;
    double vx = 0.0, vy = 0.0, vz = 0.0;
    float yaw = 0.0f;
    float pitch = 0.0f;
    RaycastResult hover_hit{};

    void enter(const Player& p) {
        x = p.x;
        y = p.y + (double)p.eye_height;
        z = p.z;
        vx = vy = vz = 0.0;
        yaw = p.yaw;
        pitch = p.pitch;
        hover_hit = RaycastResult{};
        active = true;
    }

    void exit() {
        active = false;
        vx = vy = vz = 0.0;
        hover_hit = RaycastResult{};
    }

    void update(float dt, float base_speed, bool fw, bool bk, bool lf, bool rt, bool up, bool dn, bool boost) {
        if (!active || dt <= 0.0f) return;
        float speed = base_speed * (boost ? 2.0f : 1.0f);
        float cy = std::cos(yaw), sy = std::sin(yaw);
        float cp = std::cos(pitch), sp = std::sin(pitch);

        // Camera forward / horizontal-right / world-up vectors
        float fvx = -sy * cp, fvy = sp, fvz = -cy * cp;
        float rvx = cy, rvy = 0.0f, rvz = -sy;

        float fwd = (fw ? 1.0f : 0.0f) - (bk ? 1.0f : 0.0f);
        float str = (rt ? 1.0f : 0.0f) - (lf ? 1.0f : 0.0f);
        float vrt = (up ? 1.0f : 0.0f) - (dn ? 1.0f : 0.0f);

        float mx = fvx * fwd + rvx * str;
        float my = fvy * fwd + rvy * str + vrt;
        float mz = fvz * fwd + rvz * str;
        float len = std::sqrt(mx * mx + my * my + mz * mz);
        double tvx = 0.0, tvy = 0.0, tvz = 0.0;
        if (len > 1e-5f) {
            mx /= len; my /= len; mz /= len;
            tvx = (double)mx * (double)speed;
            tvy = (double)my * (double)speed;
            tvz = (double)mz * (double)speed;
        }
        double k = 1.0 - std::exp(-(double)dt * 12.0);
        vx += (tvx - vx) * k;
        vy += (tvy - vy) * k;
        vz += (tvz - vz) * k;
        x += vx * (double)dt;
        y += vy * (double)dt;
        z += vz * (double)dt;
    }
};

struct PathThreat {
    double x = 0.0, y = 0.0, z = 0.0;
    double radius = 5.5;
    double weight = 45.0;
};

struct BotInput {
    bool fw = false, bk = false, lf = false, rt = false;
    bool jump = false, sneak = false, sprint = false;
    bool set_look = false;
    float target_yaw = 0.0f;
    float target_pitch = 0.0f;
    bool want_mine = false;
    int mine_bx = 0, mine_by = 0, mine_bz = 0;
    bool want_place = false;
    int place_bx = 0, place_by = 0, place_bz = 0;
    int want_slot = -1;
};

class BaritonePathfinder {
public:
    enum MoveType {
        MOVE_START = 0,
        MOVE_TRAVERSE,
        MOVE_DIAGONAL,
        MOVE_ASCEND,
        MOVE_DESCEND,
        MOVE_PARKOUR,
        MOVE_PILLAR,
        MOVE_DOWNWARD,
        MOVE_SWIM
    };

    struct PathStep {
        int x = 0, y = 0, z = 0;
        MoveType move = MOVE_TRAVERSE;
        int parkour_gap = 0;
        std::vector<std::tuple<int, int, int>> to_break;
        bool has_place = false;
        int px = 0, py = 0, pz = 0;
    };

    enum GoalMode { GOAL_NONE = 0, GOAL_BLOCK, GOAL_XZ };

    bool running = false;
    bool paused = false;
    bool is_partial = false;
    bool goal_chunk_loaded = true;
    GoalMode goal_mode = GOAL_NONE;
    int goal_x = 0, goal_y = 0, goal_z = 0;
    std::vector<PathStep> path;
    size_t cur_idx = 0;
    std::string status_text;
    std::string last_error;
    std::atomic<bool> async_searching{false};
    int last_search_nodes = 0;
    double last_search_ms = 0.0;
    bool last_plan_spliced = false;
    mutable std::mutex live_mtx;
    mutable std::vector<std::tuple<int, int, int>> live_search_path;
    mutable std::atomic<int> live_search_nodes{0};
    int replan_cooldown = 0;

    void copy_live_search_path(std::vector<std::tuple<int, int, int>>& out) const {
        std::lock_guard<std::mutex> lk(live_mtx);
        out = live_search_path;
    }
    int live_nodes() const { return live_search_nodes.load(); }
    void clear_live_search_path() const {
        {
            std::lock_guard<std::mutex> lk(live_mtx);
            live_search_path.clear();
        }
        live_search_nodes.store(0);
    }
    double eta_avg_speed = 4.8;
    double eta_seconds = -1.0;
    double eta_prev_rem = -1.0;
    uint64_t fail_seq = 0;

    std::string format_eta_short() const {
        if (eta_seconds < 0.0) return "";
        int s = std::max(1, (int)std::ceil(eta_seconds));
        if (s < 60) return std::to_string(s) + "s";
        if (s < 3600) return std::to_string(s / 60) + "m" + std::to_string(s % 60) + "s";
        return std::to_string(s / 3600) + "h" + std::to_string((s % 3600) / 60) + "m";
    }

    std::string format_eta() const {
        if (eta_seconds < 0.0) return "";
        return std::string(u8"预计 ") + format_eta_short();
    }

    ~BaritonePathfinder() {
        {
            std::lock_guard<std::mutex> lk(async_mtx);
            stop_worker = true;
            active_seq.fetch_add(1);
        }
        async_cv.notify_all();
        if (worker.joinable()) worker.join();
    }

private:
    enum ParkourPhase { PK_NONE = 0, PK_ALIGN, PK_PREHOP, PK_RUN_JUMP, PK_AIR };
    ParkourPhase pk_phase = PK_NONE;
    int pk_step_idx = -1;
    int pk_run_ticks = 0;
    int pk_align_ticks = 0;
    int pk_pre_ticks = 0;
    bool pk_use_45 = false;
    int pk_bk_stall = 0;
    int pk_air_ticks = 0;
    int pk_retries = 0;
    int pk_hcoll_ticks = 0;
    int same_step_ticks = 0;
    int mine_step_budget = 95;
    int stuck_ticks = 0;
    int replan_fails = 0;
    int frontier_wait_ticks = 0;
    int ticks_since_replan = 0;
    int place_cooldown = 0;
    // Landing blocks of jumps that already failed in this goal (fell short / missed).
    // The planner skips them so the bot does not repeatedly attempt the same bad jump.
    std::unordered_set<int64_t> bad_landing;
    // Recently visited integer XZ cells (ring buffer, max 24) to break ties against ping-pong oscillation.
    std::vector<int64_t> recent_xz;
    int last_vis_x = INT_MIN, last_vis_z = INT_MIN;
    double last_prog_x = 0.0, last_prog_y = 0.0, last_prog_z = 0.0;
    size_t last_prog_idx = 0;

    struct ChunkBlocksSnap {
        int minY = -64, nsec = 0;
        std::shared_ptr<const std::vector<uint16_t>> blocks;
    };
    struct WorldCache {
        std::unordered_map<int64_t, ChunkBlocksSnap> chunks;
        int minY = -64, height = 384;

        void init_from(World& w) {
            std::shared_lock<std::shared_mutex> l(w.mtx);
            minY = w.minY;
            height = w.height;
            chunks.clear();
            chunks.reserve(w.chunks.size());
            for (const auto& kv : w.chunks) {
                if (!kv.second || !kv.second->blocks) continue;
                chunks.emplace(kv.first, ChunkBlocksSnap{kv.second->minY, kv.second->nsec, kv.second->blocks});
            }
        }

        bool is_loaded(int bx, int bz) const {
            return chunks.find(World::key(bx >> 4, bz >> 4)) != chunks.end();
        }

        uint16_t get(int bx, int by, int bz) const {
            auto it = chunks.find(World::key(bx >> 4, bz >> 4));
            if (it == chunks.end() || !it->second.blocks) return 0;
            const ChunkBlocksSnap& cs = it->second;
            int ry = by - cs.minY;
            if (ry < 0 || ry >= cs.nsec * 16) return 0;
            return (*cs.blocks)[((size_t)ry * 16 + (bz & 15)) * 16 + (bx & 15)];
        }
    };

    struct PathCfg {
        bool baritone_break = true;
        bool baritone_place = true;
        bool baritone_parkour = true;
        bool baritone_sprint = true;
        bool baritone_sprint_jump = true;
        bool baritone_avoid_hazards = true;
        bool baritone_avoid_mobs = true;
        float jump_mul = 1.0f;   // Jump Boost effect multiplier (1.0 = vanilla)
        float speed_mul = 1.0f;  // Speed/Slowness movement multiplier (1.0 = vanilla)
        static PathCfg from(const Settings& s) {
            return { s.baritone_break, s.baritone_place, s.baritone_parkour, s.baritone_sprint,
                     s.baritone_sprint_jump, s.baritone_avoid_hazards, s.baritone_avoid_mobs,
                     s.baritone_jump_mul, s.baritone_speed_mul };
        }
    };

    std::mutex async_mtx;
    std::condition_variable async_cv;
    std::thread worker;
    bool worker_started = false;
    bool stop_worker = false;
    std::atomic<uint64_t> active_seq{0};
    struct AsyncPlanReq {
        uint64_t seq = 0;
        bool valid = false;
        bool is_initial = false;
        bool is_splice = false;
        int anchor_x = 0, anchor_y = 0, anchor_z = 0;
        WorldCache wc;
        const BlockData* bd = nullptr;
        int sx = 0, sy = 0, sz = 0;
        GoalMode gmode = GOAL_NONE;
        int gx = 0, gy = 0, gz = 0;
        PathCfg cfg;
        bool has_place = false;
        std::function<float(const std::string&)> break_fn;
        std::vector<PathThreat> threats;
        std::unordered_set<int64_t> bad;
        std::unordered_set<int64_t> recent_xz;
    };
    struct AsyncPlanRes {
        uint64_t seq = 0;
        bool valid = false;
        bool ok = false;
        bool is_initial = false;
        bool is_splice = false;
        bool reached = false;
        bool goal_loaded = true;
        int anchor_x = 0, anchor_y = 0, anchor_z = 0;
        int sx = 0, sy = 0, sz = 0;
        int gx = 0, gy = 0, gz = 0;
        GoalMode gmode = GOAL_NONE;
        int nodes_expanded = 0;
        double search_ms = 0.0;
        std::vector<PathStep> path;
        std::string error;
    };
    AsyncPlanReq pending_req;
    AsyncPlanRes ready_res;

    static inline int64_t pack_xz(int x, int z) {
        return (((int64_t)(x & 0xFFFFFFFF)) << 32) | (uint32_t)z;
    }
    static inline int64_t pack_key(int x, int y, int z) {
        uint64_t ux = (uint64_t)(x & 0x3FFFFFF);
        uint64_t uz = (uint64_t)(z & 0x3FFFFFF);
        uint64_t uy = (uint64_t)(y & 0xFFF);
        return (int64_t)((ux << 38) | (uz << 12) | uy);
    }
    // Key for one parkour edge (takeoff block -> landing block). Keying only by the
    // landing block would also blacklist the goal itself, which must stay reachable
    // from a different takeoff block.
    static inline int64_t edge_key(int ax, int ay, int az, int bx, int by, int bz) {
        return (int64_t)(((uint64_t)pack_key(ax, ay, az) * 1099511628211ULL) ^ (uint64_t)pack_key(bx, by, bz));
    }

    static inline float wrap_rad(float a) {
        const float PI = 3.14159265f;
        while (a > PI) a -= 2.0f * PI;
        while (a < -PI) a += 2.0f * PI;
        return a;
    }

    static bool name_is_hazard(const std::string& bn) {
        return (bn == "lava" || bn == "fire" || bn == "soul_fire" || bn == "cactus" ||
                bn == "magma_block" || bn == "campfire" || bn == "soul_campfire" ||
                bn == "sweet_berry_bush" || bn == "wither_rose" || bn == "powder_snow");
    }

    static bool name_is_unbreakable(const std::string& bn) {
        return (bn == "bedrock" || bn == "barrier" || bn == "end_portal_frame" ||
                bn == "end_portal" || bn == "end_gateway" || bn == "reinforced_deepslate" ||
                bn == "light" || bn.find("command_block") != std::string::npos);
    }

    static bool is_water_state(const BlockData& bd, uint16_t st) {
        if (st == 0 || st >= bd.nStates) return false;
        if (bd.states[st].fluid == 1) return true;
        if (const std::string* bn = bd.name_of(st)) {
            return (*bn == "water" || *bn == "bubble_column");
        }
        return false;
    }

    static bool is_water_surface(const WorldCache& wc, const BlockData& bd, int x, int y, int z) {
        uint16_t f = wc.get(x, y, z);
        uint16_t h = wc.get(x, y + 1, z);
        return is_water_state(bd, f) && !is_water_state(bd, h);
    }

    static bool is_climbable_state(const BlockData& bd, uint16_t st) {
        if (st == 0 || st >= bd.nStates) return false;
        if (const std::string* bn = bd.name_of(st)) {
            return (*bn == "ladder" || *bn == "vine" ||
                    *bn == "weeping_vines" || *bn == "weeping_vines_plant" ||
                    *bn == "twisting_vines" || *bn == "twisting_vines_plant" ||
                    *bn == "cave_vines" || *bn == "cave_vines_plant");
        }
        return false;
    }

    static bool is_lava_state(const BlockData& bd, uint16_t st) {
        if (st == 0 || st >= bd.nStates) return false;
        if (bd.states[st].fluid == 2) return true;
        if (const std::string* bn = bd.name_of(st)) {
            return (*bn == "lava");
        }
        return false;
    }

    static bool is_hazard_state(const BlockData& bd, uint16_t st) {
        if (st == 0 || st >= bd.nStates) return false;
        if (bd.states[st].fluid == 2) return true;
        if (const std::string* bn = bd.name_of(st)) {
            return name_is_hazard(*bn);
        }
        return false;
    }

    static bool is_passable_state(const BlockData& bd, uint16_t st, bool avoid_hazards) {
        if (st == 0 || bd.is_air(st)) return true;
        if (avoid_hazards && is_hazard_state(bd, st)) return false;
        if (is_water_state(bd, st)) return true;
        if (is_climbable_state(bd, st)) return true;
        if (const std::string* bn = bd.name_of(st)) {
            if (*bn == "cobweb") return false;
        }
        const Model* m = bd.model_of(st);
        if (!m) return true;
        return (m->flags & 1) != 0;
    }

    static bool is_solid_ground_state(const BlockData& bd, uint16_t st, bool avoid_hazards) {
        if (st == 0 || bd.is_air(st)) return false;
        if (st < bd.nStates && bd.states[st].fluid != 0) return false;
        if (avoid_hazards && is_hazard_state(bd, st)) return false;
        if (is_climbable_state(bd, st)) return false;
        if (const std::string* bn = bd.name_of(st)) {
            if (*bn == "lily_pad" || *bn == "carpet" || bn->find("_carpet") != std::string::npos) return false;
            if (bn->find("_fence") != std::string::npos || bn->find("_wall") != std::string::npos) return false;
            if (bn->find("door") != std::string::npos) return false;
        }
        const Model* m = bd.model_of(st);
        if (!m) return false;
        if (m->flags & 1) return false; // no collision
        // Exclude scaffolding / partial tall blocks if top < 0.45 or > 1.05
        if (m->bb[4] < 0.45f || m->bb[4] > 1.05f) return false;
        return true;
    }

    // ---- Exact Vanilla 26.2 Unified Parkour Geometry & Physics Solver ----
    struct ParkourGeom {
        double px = 0.5, pz = 0.5;          // optimal takeoff center P relative to takeoff block (0,0)
        double qx = 0.5, qz = 0.5;          // optimal landing contact center Q relative to (0,0)
        double ux = 0.0, uz = 0.0;          // unit flight direction P -> Q
        double air_req = 0.0;               // required air flight distance |Q - P|
        double run_1x1 = 0.0;               // available run-up inside takeoff block T along -u
        double target_x = 0.5, target_z = 0.5; // safe landing target center inside landing block
    };

    static ParkourGeom compute_parkour_geom(int ox, int oz, bool land_is_climb) {
        ParkourGeom g{};
        const double t0 = -0.285, t1 = 1.285;
        const double lx0 = (double)ox + (land_is_climb ? 0.04 : -0.295);
        const double lx1 = (double)ox + (land_is_climb ? 0.96 :  1.295);
        const double lz0 = (double)oz + (land_is_climb ? 0.04 : -0.295);
        const double lz1 = (double)oz + (land_is_climb ? 0.96 :  1.295);

        auto pair_axis = [](double a0, double a1, double b0, double b1, double& p, double& q) {
            double lo = std::max(a0, b0), hi = std::min(a1, b1);
            if (lo <= hi) {
                p = q = 0.5 * (lo + hi);
            } else if (b0 > a1) {
                p = a1; q = b0;
            } else {
                p = a0; q = b1;
            }
        };
        pair_axis(t0, t1, lx0, lx1, g.px, g.qx);
        pair_axis(t0, t1, lz0, lz1, g.pz, g.qz);

        double dx = g.qx - g.px, dz = g.qz - g.pz;
        g.air_req = std::hypot(dx, dz);
        if (g.air_req > 1e-6) {
            g.ux = dx / g.air_req;
            g.uz = dz / g.air_req;
        } else {
            double d = std::max(1.0, std::hypot((double)ox, (double)oz));
            g.ux = (double)ox / d;
            g.uz = (double)oz / d;
        }

        double tmax = 1e9;
        if (std::fabs(g.ux) > 1e-9) {
            tmax = std::min(tmax, (g.ux > 0.0) ? ((g.px - t0) / g.ux) : ((g.px - t1) / g.ux));
        }
        if (std::fabs(g.uz) > 1e-9) {
            tmax = std::min(tmax, (g.uz > 0.0) ? ((g.pz - t0) / g.uz) : ((g.pz - t1) / g.uz));
        }
        g.run_1x1 = (tmax < 1e8) ? std::max(0.0, tmax) : 1.57;

        if (land_is_climb) {
            g.target_x = (double)ox + 0.5;
            g.target_z = (double)oz + 0.5;
        } else {
            g.target_x = std::clamp(g.qx + g.ux * 0.24, (double)ox + 0.12, (double)ox + 0.88);
            g.target_z = std::clamp(g.qz + g.uz * 0.24, (double)oz + 0.12, (double)oz + 0.88);
        }
        return g;
    }

    enum ParkourMode { PKM_NONE = 0, PKM_PLAIN, PKM_SPRINT, PKM_1BM };
    struct ParkourEval {
        ParkourMode mode = PKM_NONE;
        int runway_blocks = 0;
        double extra_cost = 0.0;
    };

    static ParkourEval parkour_eval(const WorldCache& wc, const BlockData& bd, int cx, int cy, int cz,
                                    const ParkourGeom& g, int dy, bool sprint_enabled,
                                    double jm, double sm, bool avoid_haz) {
        ParkourEval ev{};
        const double sc = std::clamp(1.0 + 0.55 * (sm - 1.0), 1.0, 1.35);
        const bool b1 = jm >= 1.15;
        const bool b2 = jm >= 1.45;

        double plain_lim = (dy >= 1) ? (b1 ? 1.15 : 0.55)
                         : (dy == 0) ? (b1 ? 1.70 : 1.15)
                         : (dy == -1) ? (b1 ? 2.10 : 1.50)
                         : (b1 ? 2.40 : 1.80);
        plain_lim *= sc;
        if (g.air_req <= plain_lim) {
            ev.mode = PKM_PLAIN;
            return ev;
        }
        if (!sprint_enabled) return ev;

        double sp_lim = (dy >= 1) ? (b2 ? 3.85 : (b1 ? 3.15 : 2.28))
                      : (dy == 0) ? (b2 ? 4.15 : (b1 ? 3.65 : 3.24))
                      : (dy == -1) ? (b2 ? 4.75 : (b1 ? 4.25 : 3.82))
                      : (b2 ? 5.15 : (b1 ? 4.65 : 4.10));
        sp_lim *= sc;

        double onebm_lim = (dy >= 1) ? (b2 ? 4.00 : (b1 ? 3.30 : 2.54))
                         : (dy == 0) ? (b2 ? 4.25 : (b1 ? 3.78 : 3.455))
                         : (dy == -1) ? (b2 ? 4.90 : (b1 ? 4.40 : 4.02))
                         : (b2 ? 5.30 : (b1 ? 4.80 : 4.30));
        onebm_lim *= sc;

        auto has_solid_behind = [&](double dist_needed) -> bool {
            if (g.run_1x1 >= dist_needed - 1e-4) return true;
            for (double d = g.run_1x1 + 0.32; d <= dist_needed + 0.05; d += 0.35) {
                double rx = (double)cx + g.px - g.ux * d;
                double rz = (double)cz + g.pz - g.uz * d;
                int bx = (int)std::floor(rx);
                int bz = (int)std::floor(rz);
                if (!is_solid_ground_state(bd, wc.get(bx, cy - 1, bz), avoid_haz)) return false;
                for (double hx : { -0.26, 0.26 }) {
                    for (double hz : { -0.26, 0.26 }) {
                        int px_i = (int)std::floor(rx + hx);
                        int pz_i = (int)std::floor(rz + hz);
                        if (!is_passable_state(bd, wc.get(px_i, cy, pz_i), avoid_haz) ||
                            !is_passable_state(bd, wc.get(px_i, cy + 1, pz_i), avoid_haz)) {
                            return false;
                        }
                    }
                }
            }
            return true;
        };

        if (g.air_req <= sp_lim) {
            double req_run = (dy >= 1 && g.air_req > 2.20) ? 1.36
                           : ((dy == 0 && g.air_req > 3.10) ? 1.36
                           : ((dy == -1 && g.air_req > 3.70) ? 1.36 : 0.85));
            if (has_solid_behind(req_run)) {
                ev.mode = PKM_SPRINT;
                ev.runway_blocks = (req_run > 1.20) ? 1 : 0;
                ev.extra_cost = 1.5;
                return ev;
            }
        }
        if (g.air_req <= onebm_lim &&
            is_passable_state(bd, wc.get(cx, cy + 3, cz), avoid_haz) &&
            has_solid_behind(1.44)) {
            ev.mode = PKM_1BM;
            ev.runway_blocks = 1;
            ev.extra_cost = 4.0;
            return ev;
        }
        return ev;
    }

    static bool check_parkour_corridor(const WorldCache& wc, const BlockData& bd,
                                       int cx, int cy, int cz, int tx, int ty, int tz,
                                       int dy, const ParkourGeom& g, bool avoid_haz) {
        (void)ty;
        int samples = std::max(5, (int)std::ceil(g.air_req * 4.0) + 2);
        bool has_real_gap = false;

        // Always check overhead clearance directly above takeoff and landing cells
        if (!is_passable_state(bd, wc.get(cx, cy + 2, cz), avoid_haz) ||
            !is_passable_state(bd, wc.get(tx, ty + 2, tz), avoid_haz)) {
            return false;
        }

        // Check lateral neighbor cells flanking the takeoff edge so side walls reject the jump cleanly
        double perp_x = -g.uz, perp_z = g.ux;
        for (double side : { -0.36, 0.36 }) {
            int fx = (int)std::floor((double)cx + g.px + perp_x * side);
            int fz = (int)std::floor((double)cz + g.pz + perp_z * side);
            if (!(fx == cx && fz == cz) && !(fx == tx && fz == tz)) {
                if (!wc.is_loaded(fx, fz)) return false;
                if (!is_passable_state(bd, wc.get(fx, cy, fz), avoid_haz) ||
                    !is_passable_state(bd, wc.get(fx, cy + 1, fz), avoid_haz)) {
                    return false;
                }
            }
        }

        // Check run-up corridor behind takeoff edge (0.25, 0.55, 0.85) with +-0.34 lateral clearance
        for (double d : { 0.25, 0.55, 0.85 }) {
            double rx = (double)cx + g.px - g.ux * d;
            double rz = (double)cz + g.pz - g.uz * d;
            for (double side : { -0.34, 0.0, 0.34 }) {
                int ix = (int)std::floor(rx + perp_x * side);
                int iz = (int)std::floor(rz + perp_z * side);
                if (!wc.is_loaded(ix, iz)) return false;
                // Only reject solid side walls in adjacent cells; don't reject standing takeoff block at feet
                if (!is_passable_state(bd, wc.get(ix, cy + 2, iz), avoid_haz)) return false;
                if (ix == cx && iz == cz) continue;
                if (!is_passable_state(bd, wc.get(ix, cy, iz), avoid_haz) ||
                    !is_passable_state(bd, wc.get(ix, cy + 1, iz), avoid_haz)) {
                    // Only block run-up if this cell is strictly beside the takeoff edge (d <= 0.35) or directly behind
                    if (std::fabs(side) < 0.01 || d <= 0.56) {
                        return false;
                    }
                }
            }
        }

        for (int s = 0; s <= samples; s++) {
            double t = (double)s / (double)samples;
            double wx = (double)cx + g.px + (g.qx - g.px) * t;
            double wz = (double)cz + g.pz + (g.qz - g.pz) * t;
            int mxc = (int)std::floor(wx);
            int mzc = (int)std::floor(wz);
            if (!(mxc == cx && mzc == cz) && !(mxc == tx && mzc == tz)) {
                if (!wc.is_loaded(mxc, mzc)) return false;
                if (!is_solid_ground_state(bd, wc.get(mxc, cy - 1, mzc), avoid_haz)) {
                    has_real_gap = true;
                }
            }
            for (double hx : { -0.36, 0.0, 0.36 }) {
                for (double hz : { -0.36, 0.0, 0.36 }) {
                    int ix = (int)std::floor(wx + hx);
                    int iz = (int)std::floor(wz + hz);
                    if ((ix == cx && iz == cz) || (ix == tx && iz == tz)) continue;
                    if (!wc.is_loaded(ix, iz)) return false;
                    if (!is_passable_state(bd, wc.get(ix, cy + 1, iz), avoid_haz) ||
                        !is_passable_state(bd, wc.get(ix, cy + 2, iz), avoid_haz) ||
                        is_climbable_state(bd, wc.get(ix, cy + 1, iz)) ||
                        is_climbable_state(bd, wc.get(ix, cy + 2, iz))) {
                        return false;
                    }
                    if ((dy <= 0 || t <= 0.45) &&
                        (!is_passable_state(bd, wc.get(ix, cy, iz), avoid_haz) ||
                         is_climbable_state(bd, wc.get(ix, cy, iz)))) {
                        return false;
                    }
                    if (dy > 0 && !is_passable_state(bd, wc.get(ix, cy + 3, iz), avoid_haz)) {
                        return false;
                    }
                }
            }
        }
        return has_real_gap;
    }

    static double climb_launch_max_dist(int dy, double sm) {
        // Measured exact vanilla physics.hpp vine/ladder launch envelope from block center (0.5, 0.5),
        // holding fw+sprint+jump until exiting the climbable cell (exits at y ~= +0.71 with vx ~= 0.15).
        double base = 0.0;
        if (dy == 0) base = 1.30;
        else if (dy == -1) base = 1.85;
        else if (dy == -2) base = 2.25;
        else if (dy == -3) base = 2.60;
        else if (dy == -4) base = 2.90;
        else if (dy == -5) base = 3.20;
        else return 0.0;
        const double speed_scale = std::clamp(1.0 + 0.55 * (sm - 1.0), 1.0, 1.35);
        return base * speed_scale;
    }
    static std::string block_label(const WorldCache& wc, const BlockData& bd, int bx, int by, int bz) {
        uint16_t st = wc.get(bx, by, bz);
        if (st == 0 || bd.is_air(st)) return std::string(u8"空气");
        if (const std::string* n = bd.name_of(st)) return *n;
        return std::string(u8"未知方块");
    }

    template <typename WorldLike>
    static bool is_safe_to_break(const WorldLike& w, const BlockData& bd, int bx, int by, int bz,
                                 bool avoid_hazards, float& out_break_cost,
                                 const std::function<float(const std::string&)>& break_ticks_fn) {
        uint16_t st = w.get(bx, by, bz);
        if (st == 0 || bd.is_air(st)) { out_break_cost = 0.0f; return true; }
        if (st < bd.nStates && bd.states[st].fluid != 0) return false;
        const Model* m = bd.model_of(st);
        if (m && (m->flags & 1)) { out_break_cost = 0.0f; return true; }
        std::string bn;
        if (const std::string* pbn = bd.name_of(st)) bn = *pbn;
        if (name_is_unbreakable(bn)) return false;
        if (avoid_hazards) {
            if (is_lava_state(bd, w.get(bx + 1, by, bz)) || is_lava_state(bd, w.get(bx - 1, by, bz)) ||
                is_lava_state(bd, w.get(bx, by, bz + 1)) || is_lava_state(bd, w.get(bx, by, bz - 1)) ||
                is_lava_state(bd, w.get(bx, by + 1, bz))) {
                return false;
            }
            if (const std::string* above_bn = bd.name_of(w.get(bx, by + 1, bz))) {
                if (*above_bn == "sand" || *above_bn == "red_sand" || *above_bn == "gravel" ||
                    above_bn->find("concrete_powder") != std::string::npos || *above_bn == "anvil") {
                    return false;
                }
            }
        }
        float ticks = break_ticks_fn ? break_ticks_fn(bn) : 40.0f;
        if (ticks <= 0.0f || ticks > 600.0f) return false;
        out_break_cost = 4.0f + ticks * 0.45f;
        return true;
    }

    struct NodeRec {
        double g = 1e18;
        double f = 1e18;
        int64_t parent = 0;
        int x = 0, y = 0, z = 0;
        MoveType move = MOVE_START;
        int parkour_gap = 0;
        std::vector<std::tuple<int, int, int>> to_break;
        bool has_place = false;
        int px = 0, py = 0, pz = 0;
        bool closed = false;
    };

    double heuristic(int x, int y, int z) const {
        return static_heuristic(x, y, z, goal_mode, goal_x, goal_y, goal_z);
    }

    bool at_goal(const WorldCache& wc, const BlockData& bd, int x, int y, int z, bool avoid_hazards) const {
        if (goal_mode == GOAL_BLOCK) {
            return (x == goal_x && y == goal_y && z == goal_z);
        }
        if (goal_mode == GOAL_XZ) {
            if (x == goal_x && z == goal_z) {
                uint16_t below = wc.get(x, y - 1, z);
                return is_solid_ground_state(bd, below, avoid_hazards) ||
                       is_water_state(bd, wc.get(x, y, z)) ||
                       is_climbable_state(bd, wc.get(x, y, z));
            }
        }
        return false;
    }

public:
    void clear_goal() {
        running = false;
        paused = false;
        is_partial = false;
        goal_chunk_loaded = true;
        goal_mode = GOAL_NONE;
        path.clear();
        cur_idx = 0;
        pk_phase = PK_NONE;
        pk_step_idx = -1;
        pk_align_ticks = 0;
        pk_pre_ticks = 0;
        pk_use_45 = false;
        pk_bk_stall = 0;
        pk_hcoll_ticks = 0;
        stuck_ticks = 0;
        replan_fails = 0;
        frontier_wait_ticks = 0;
        bad_landing.clear();
        recent_xz.clear();
        last_vis_x = INT_MIN; last_vis_z = INT_MIN;
        status_text.clear();
        eta_avg_speed = 4.8;
        eta_seconds = -1.0;
        eta_prev_rem = -1.0;
        replan_cooldown = 0;
        clear_live_search_path();
    }

    void on_server_teleport(double fx, double fy, double fz) {
        if (!running) return;
        pk_phase = PK_NONE;
        pk_step_idx = -1;
        pk_use_45 = false;
        pk_bk_stall = 0;
        pk_air_ticks = 0;
        pk_hcoll_ticks = 0;
        stuck_ticks = 0;
        same_step_ticks = 0;
        mine_step_budget = 95;
        replan_cooldown = 0;

        size_t best_i = path.size();
        double best_d2 = 1e9;
        for (size_t i = 0; i < path.size(); i++) {
            double dx = (path[i].x + 0.5) - fx;
            double dy = (double)path[i].y - fy;
            double dz = (path[i].z + 0.5) - fz;
            if (std::fabs(dy) > 1.5) continue;
            double d2 = dx * dx + dz * dz;
            if (d2 <= 3.5 * 3.5 && d2 < best_d2) {
                best_d2 = d2;
                best_i = i;
            }
        }
        if (best_i < path.size()) {
            cur_idx = (best_d2 < 0.40 * 0.40 && best_i + 1 < path.size()) ? (best_i + 1) : best_i;
            last_prog_x = fx; last_prog_y = fy; last_prog_z = fz;
            last_prog_idx = cur_idx;
        } else {
            path.clear();
            cur_idx = 0;
            is_partial = false;
            ticks_since_replan = 999;
            active_seq.fetch_add(1);
            clear_live_search_path();
            status_text = u8"检测到拉回，重新规划路线...";
        }
    }

    void set_goal_block(int gx, int gy, int gz) {
        goal_mode = GOAL_BLOCK;
        goal_x = gx; goal_y = gy; goal_z = gz;
        running = true;
        paused = false;
        is_partial = false;
        goal_chunk_loaded = true;
        path.clear();
        cur_idx = 0;
        pk_phase = PK_NONE;
        pk_step_idx = -1;
        pk_align_ticks = 0;
        pk_pre_ticks = 0;
        pk_use_45 = false;
        pk_bk_stall = 0;
        pk_hcoll_ticks = 0;
        stuck_ticks = 0;
        replan_fails = 0;
        frontier_wait_ticks = 0;
        bad_landing.clear();
        recent_xz.clear();
        last_vis_x = INT_MIN; last_vis_z = INT_MIN;
        last_error.clear();
        eta_avg_speed = 4.8;
        eta_seconds = -1.0;
        eta_prev_rem = -1.0;
        replan_cooldown = 0;
        clear_live_search_path();
        status_text = u8"后台线程寻路中...";
        active_seq.fetch_add(1);
    }

    void set_goal_xz(int gx, int gz) {
        goal_mode = GOAL_XZ;
        goal_x = gx; goal_y = 64; goal_z = gz;
        running = true;
        paused = false;
        is_partial = false;
        goal_chunk_loaded = true;
        path.clear();
        cur_idx = 0;
        pk_phase = PK_NONE;
        pk_step_idx = -1;
        pk_align_ticks = 0;
        pk_pre_ticks = 0;
        pk_use_45 = false;
        pk_bk_stall = 0;
        pk_hcoll_ticks = 0;
        stuck_ticks = 0;
        replan_fails = 0;
        frontier_wait_ticks = 0;
        bad_landing.clear();
        recent_xz.clear();
        last_vis_x = INT_MIN; last_vis_z = INT_MIN;
        last_error.clear();
        eta_avg_speed = 4.8;
        eta_seconds = -1.0;
        eta_prev_rem = -1.0;
        replan_cooldown = 0;
        clear_live_search_path();
        status_text = u8"后台线程寻路中...";
        active_seq.fetch_add(1);
    }

    bool is_running() const { return running; }
    bool has_path() const { return running && path.size() >= 2; }
    bool is_searching() const { return async_searching.load(); }
    // True while a parkour jump is being lined up / executed. Replanning in this
    // window replaces the path with one starting mid-air, which makes the bot turn
    // around and jump back toward where it took off.
    bool in_parkour() const { return pk_phase != PK_NONE; }

    void ensure_worker() {
        if (worker_started) return;
        worker_started = true;
        worker = std::thread([this]() {
            while (true) {
                AsyncPlanReq req;
                {
                    std::unique_lock<std::mutex> lk(async_mtx);
                    async_cv.wait(lk, [this]() { return stop_worker || pending_req.valid; });
                    if (stop_worker) return;
                    req = std::move(pending_req);
                    pending_req.valid = false;
                }
                AsyncPlanRes res;
                res.seq = req.seq;
                res.valid = true;
                res.is_initial = req.is_initial;
                res.is_splice = req.is_splice;
                res.anchor_x = req.anchor_x; res.anchor_y = req.anchor_y; res.anchor_z = req.anchor_z;
                res.sx = req.sx; res.sy = req.sy; res.sz = req.sz;
                res.gx = req.gx; res.gy = req.gy; res.gz = req.gz;
                res.gmode = req.gmode;
                res.ok = compute_path_on_cache(req.wc, *req.bd, req.sx, req.sy, req.sz,
                                               req.gmode, req.gx, req.gy, req.gz,
                                               req.cfg, req.has_place, req.break_fn, req.threats,
                                               &req.bad, req.seq, res.path, res.reached, res.goal_loaded, res.error,
                                               &res.nodes_expanded, &res.search_ms, &req.recent_xz);
                clear_live_search_path();
                {
                    std::lock_guard<std::mutex> lk(async_mtx);
                    if (req.seq == active_seq.load()) {
                        ready_res = std::move(res);
                    }
                    if (!pending_req.valid) async_searching.store(false);
                }
            }
        });
    }

    void start_async_plan(World& world, const BlockData& bd, int sx, int sy, int sz,
                          const Settings& cfg, bool has_placeable_block,
                          const std::function<float(const std::string&)>& break_ticks_fn,
                          const std::vector<PathThreat>& threats, bool is_initial,
                          bool is_splice = false) {
        ensure_worker();
        WorldCache wc;
        wc.init_from(world);
        uint64_t seq = active_seq.fetch_add(1) + 1;
        {
            std::lock_guard<std::mutex> lk(async_mtx);
            pending_req.seq = seq;
            pending_req.valid = true;
            pending_req.is_initial = is_initial;
            pending_req.is_splice = is_splice;
            pending_req.anchor_x = sx; pending_req.anchor_y = sy; pending_req.anchor_z = sz;
            pending_req.wc = std::move(wc);
            pending_req.bd = &bd;
            pending_req.sx = sx; pending_req.sy = sy; pending_req.sz = sz;
            pending_req.gmode = goal_mode;
            pending_req.gx = goal_x; pending_req.gy = goal_y; pending_req.gz = goal_z;
            pending_req.cfg = PathCfg::from(cfg);
            pending_req.has_place = has_placeable_block;
            pending_req.break_fn = break_ticks_fn;
            pending_req.threats = threats;
            pending_req.bad = bad_landing;
            pending_req.recent_xz.clear();
            for (int64_t k : recent_xz) pending_req.recent_xz.insert(k);
            ready_res.valid = false;
            async_searching.store(true);
        }
        if (path.empty()) status_text = u8"后台线程寻路中...";
        async_cv.notify_one();
    }

    bool poll_async_plan(bool& out_is_initial, bool& out_ok, std::string& out_error, size_t& out_steps) {
        AsyncPlanRes res;
        {
            std::lock_guard<std::mutex> lk(async_mtx);
            if (!ready_res.valid) return false;
            res = std::move(ready_res);
            ready_res.valid = false;
        }
        if (!running || res.seq != active_seq.load()) return false;
        if (pk_phase == PK_AIR) {
            // A plan computed while the bot was mid-jump starts from an airborne
            // position; applying it makes the bot turn around in the air. Drop it and
            // plan again once the jump has finished.
            return false;
        }
        out_is_initial = res.is_initial;
        out_ok = res.ok;
        out_error = res.error;
        goal_chunk_loaded = res.goal_loaded;
        last_search_nodes = res.nodes_expanded;
        last_search_ms = res.search_ms;
        last_plan_spliced = false;
        if (res.ok) {
            if (res.is_splice && !path.empty() && cur_idx < path.size()) {
                // Baritone SplicedPath::trySplice: join current executing path seamlessly with newly planned continuation
                std::unordered_map<int64_t, size_t> next_head;
                size_t scan_lim = std::min<size_t>(res.path.size(), 16);
                next_head.reserve(scan_lim * 2);
                for (size_t j = 0; j < scan_lim; j++) {
                    int64_t pk = pack_key(res.path[j].x, res.path[j].y, res.path[j].z);
                    if (next_head.find(pk) == next_head.end()) next_head[pk] = j;
                }
                bool spliced = false;
                for (size_t i = cur_idx; i < path.size(); i++) {
                    int64_t pk = pack_key(path[i].x, path[i].y, path[i].z);
                    auto it = next_head.find(pk);
                    if (it != next_head.end()) {
                        size_t j = it->second;
                        // Reject splicing directly onto a mid-parkour takeoff/landing transition
                        if (path[i].move == MOVE_PARKOUR && j == 0 && res.path.size() > 1 && res.path[1].move == MOVE_PARKOUR) {
                            continue;
                        }
                        path.resize(i + 1);
                        for (size_t k = j + 1; k < res.path.size(); k++) {
                            path.push_back(std::move(res.path[k]));
                        }
                        spliced = true;
                        break;
                    }
                }
                if (spliced) {
                    // Baritone PathExecutor::cutIfTooLong
                    if (cur_idx > 100) {
                        const size_t cut = 50;
                        path.erase(path.begin(), path.begin() + (ptrdiff_t)cut);
                        cur_idx = (cur_idx > cut) ? (cur_idx - cut) : 0;
                        last_prog_idx = (last_prog_idx > cut) ? (last_prog_idx - cut) : 0;
                        if (pk_step_idx >= 0) {
                            pk_step_idx = (pk_step_idx >= (int)cut) ? (pk_step_idx - (int)cut) : -1;
                        }
                    }
                    is_partial = !res.reached;
                    last_plan_spliced = true;
                    frontier_wait_ticks = 0;
                    replan_fails = 0;
                    ticks_since_replan = 0;
                    replan_cooldown = 0;
                    out_steps = path.size();
                    return true;
                }
                // No overlap (player drifted away from splice anchor): only replace if nearly at end of current path
                if (cur_idx + 2 < path.size()) {
                    ticks_since_replan = 0;
                    replan_cooldown = 10;
                    out_steps = path.size();
                    return false;
                }
            }

            // Continuity hysteresis: reject heading reversals on non-initial, non-splice replans
            // when current route is still advancing and new route is not clearly shorter/complete.
            if (!res.is_initial && !res.is_splice && !path.empty() &&
                cur_idx + 3 < path.size() && res.path.size() >= 2 &&
                stuck_ticks < 40 && same_step_ticks < mine_step_budget) {
                size_t oi = std::min(path.size() - 1, cur_idx + 4);
                size_t ni = std::min(res.path.size() - 1, (size_t)4);
                double odx = (double)(path[oi].x - path[cur_idx].x);
                double odz = (double)(path[oi].z - path[cur_idx].z);
                double ndx = (double)(res.path[ni].x - res.path[0].x);
                double ndz = (double)(res.path[ni].z - res.path[0].z);
                double ol = std::hypot(odx, odz), nl = std::hypot(ndx, ndz);
                if (ol > 0.5 && nl > 0.5) {
                    double dot = (odx * ndx + odz * ndz) / (ol * nl);
                    if (dot < -0.15 && !(res.reached && is_partial) &&
                        res.path.size() + 10 >= (path.size() - cur_idx)) {
                        replan_cooldown = 15;
                        ticks_since_replan = 0;
                        out_steps = path.size();
                        return false;
                    }
                }
            }

            path = std::move(res.path);
            cur_idx = (path.size() > 1) ? 1 : 0;
            is_partial = !res.reached;
            pk_phase = PK_NONE;
            pk_step_idx = -1;
            pk_align_ticks = 0;
            pk_bk_stall = 0;
            pk_air_ticks = 0;
            same_step_ticks = 0;
            mine_step_budget = 95;
            stuck_ticks = 0;
            frontier_wait_ticks = 0;
            replan_fails = 0;
            ticks_since_replan = 0;
            last_prog_x = res.sx + 0.5; last_prog_y = res.sy; last_prog_z = res.sz + 0.5;
            last_prog_idx = cur_idx;
            replan_cooldown = 0;
            out_steps = path.size();
        } else {
            last_error = res.error;
            out_steps = 0;
            if (res.is_initial) {
                running = false;
                fail_seq++;
            } else {
                stuck_ticks = 0;
                same_step_ticks = 0;
                mine_step_budget = 95;
                ticks_since_replan = 0;
                replan_cooldown = 15;
                if (!goal_chunk_loaded && frontier_wait_ticks < 25) {
                    frontier_wait_ticks++;
                    status_text = u8"超视距赶路 | 等待前方区块加载...";
                } else {
                    replan_fails++;
                    if (replan_fails >= ((goal_chunk_loaded && cur_idx >= path.size()) ? 2 : 4)) {
                        status_text = u8"无法规划到达目标的路径";
                        running = false;
                        fail_seq++;
                    }
                }
            }
        }
        return true;
    }

    static double static_heuristic(int x, int y, int z, GoalMode gmode, int gx, int gy, int gz) {
        if (gmode == GOAL_BLOCK) {
            return BaritoneActionCosts::goal_block_heuristic(x, y, z, gx, gy, gz);
        }
        return BaritoneActionCosts::goal_xz_heuristic(x - gx, z - gz);
    }

    static bool static_at_goal(const WorldCache& wc, const BlockData& bd, int x, int y, int z,
                               GoalMode gmode, int gx, int gy, int gz, bool avoid_hazards) {
        if (gmode == GOAL_BLOCK) {
            return (x == gx && y == gy && z == gz);
        }
        if (gmode == GOAL_XZ) {
            if (x == gx && z == gz) {
                uint16_t below = wc.get(x, y - 1, z);
                return is_solid_ground_state(bd, below, avoid_hazards) ||
                       is_water_state(bd, wc.get(x, y, z)) ||
                       is_climbable_state(bd, wc.get(x, y, z));
            }
        }
        return false;
    }

    bool compute_path(World& world, const BlockData& bd, int sx, int sy, int sz,
                      const Settings& cfg, bool has_placeable_block,
                      const std::function<float(const std::string&)>& break_ticks_fn,
                      const std::vector<PathThreat>& threats = {}) {
        WorldCache wc;
        wc.init_from(world);
        std::vector<PathStep> new_path;
        bool reached = false, goal_loaded = true;
        std::string err;
        uint64_t seq = active_seq.load();
        bool ok = compute_path_on_cache(wc, bd, sx, sy, sz, goal_mode, goal_x, goal_y, goal_z,
                                        PathCfg::from(cfg), has_placeable_block, break_ticks_fn, threats,
                                        &bad_landing, seq, new_path, reached, goal_loaded, err,
                                        &last_search_nodes, &last_search_ms);
        last_plan_spliced = false;
        goal_chunk_loaded = goal_loaded;
        if (!ok) { last_error = err; return false; }
        path = std::move(new_path);
        cur_idx = (path.size() > 1) ? 1 : 0;
        is_partial = !reached;
        pk_phase = PK_NONE;
        pk_step_idx = -1;
        pk_align_ticks = 0;
        pk_bk_stall = 0;
        pk_air_ticks = 0;
        same_step_ticks = 0;
        mine_step_budget = 95;
        stuck_ticks = 0;
        last_prog_x = sx + 0.5; last_prog_y = sy; last_prog_z = sz + 0.5;
        last_prog_idx = cur_idx;
        return path.size() >= 2;
    }

    bool compute_path_on_cache(const WorldCache& wc, const BlockData& bd, int sx, int sy, int sz,
                               GoalMode gmode, int gx, int gy, int gz,
                               const PathCfg& cfg, bool has_placeable_block,
                               const std::function<float(const std::string&)>& break_ticks_fn,
                               const std::vector<PathThreat>& threats,
                               const std::unordered_set<int64_t>* bad,
                               uint64_t req_seq,
                               std::vector<PathStep>& out_path, bool& out_reached,
                               bool& out_goal_loaded, std::string& out_error,
                               int* out_nodes = nullptr, double* out_ms = nullptr,
                               const std::unordered_set<int64_t>* recent_xz_set = nullptr) const;

    bool should_replan(World& world, const BlockData& bd, const Settings& cfg) const;

    BotInput tick_execute(const Player& player, World& world, const BlockData& bd, const Settings& cfg,
                          bool has_placeable_block, int placeable_slot,
                          const std::function<int(const std::string&)>& best_tool_slot_fn,
                          const std::function<float(const std::string&)>& break_ticks_fn,
                          bool& out_arrived,
                          const std::vector<PathThreat>& threats = {});
};

