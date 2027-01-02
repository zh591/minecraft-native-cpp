#include "mob_predictor.hpp"
#include "client.hpp"
#include "blockdata.hpp"
#include "physics.hpp"
#include "pathfinder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>
#include <unordered_map>

namespace {

constexpr int kTypeBogged = 16;
constexpr int kTypeCreeper = 32;
constexpr int kTypeDrowned = 38;
constexpr int kTypeHusk = 67;
constexpr int kTypeParched = 97;
constexpr int kTypeSkeleton = 115;
constexpr int kTypeStray = 128;
constexpr int kTypeZombie = 151;
constexpr int kTypeZombieVillager = 154;
constexpr int kTypeZombifiedPiglin = 155;

constexpr uint8_t FLAG_SOLID  = 1;
constexpr uint8_t FLAG_HAZARD = 2;
constexpr uint8_t FLAG_WATER  = 4;

struct MobSnap {
    int eid = -1;
    MobPredKind kind = MobPredKind::ZOMBIE_MELEE;
    bool is_baby = false;
    double x = 0.0, y = 0.0, z = 0.0;
    double vx = 0.0, vy = 0.0, vz = 0.0;
    float bow_draw_time = 0.0f;
    int8_t creeper_swell = -1;
    float creeper_fuse = 0.0f;
    double dist_sq = 0.0;
};

static bool classify_mob_type(int et, MobPredKind& out) {
    if (et == kTypeZombie || et == kTypeHusk || et == kTypeDrowned ||
        et == kTypeZombieVillager || et == kTypeZombifiedPiglin) {
        out = MobPredKind::ZOMBIE_MELEE;
        return true;
    }
    if (et == kTypeSkeleton || et == kTypeStray || et == kTypeBogged || et == kTypeParched) {
        out = MobPredKind::SKELETON_RANGED;
        return true;
    }
    if (et == kTypeCreeper) {
        out = MobPredKind::CREEPER;
        return true;
    }
    return false;
}

static inline uint8_t get_flags(const std::vector<uint8_t>& flags, uint16_t st) {
    return (st < flags.size()) ? flags[st] : 0;
}

static inline bool is_walkable_space(World::ChunkCache& cc, const std::vector<uint8_t>& flags, int x, int y, int z) {
    uint8_t f0 = get_flags(flags, cc.get(x, y, z));
    if (f0 & (FLAG_SOLID | FLAG_HAZARD)) return false;
    uint8_t f1 = get_flags(flags, cc.get(x, y + 1, z));
    if (f1 & (FLAG_SOLID | FLAG_HAZARD)) return false;
    return true;
}

static inline bool has_solid_floor(World::ChunkCache& cc, const std::vector<uint8_t>& flags, int x, int y, int z) {
    uint8_t fb = get_flags(flags, cc.get(x, y - 1, z));
    if (fb & FLAG_HAZARD) return false;
    if (fb & FLAG_SOLID) return true;
    uint8_t ff = get_flags(flags, cc.get(x, y, z));
    return (ff & FLAG_WATER) != 0; // water swimming allowed
}

static bool has_line_of_sight(World::ChunkCache& cc, const std::vector<uint8_t>& flags,
                              double x0, double y0, double z0,
                              double x1, double y1, double z1) {
    double dx = x1 - x0, dy = y1 - y0, dz = z1 - z0;
    double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 0.25) return true;
    int steps = (int)std::ceil(len / 0.5);
    if (steps > 64) steps = 64;
    for (int i = 1; i < steps; i++) {
        double t = (double)i / (double)steps;
        int bx = (int)std::floor(x0 + dx * t);
        int by = (int)std::floor(y0 + dy * t);
        int bz = (int)std::floor(z0 + dz * t);
        if (get_flags(flags, cc.get(bx, by, bz)) & FLAG_SOLID) return false;
    }
    return true;
}

static inline int64_t pack_node(int x, int y, int z) {
    return ((int64_t)(x & 0x3FFFFFF) << 38) | ((int64_t)(z & 0x3FFFFFF) << 12) | (int64_t)(y & 0xFFF);
}

struct AStarNode {
    int x, y, z;
    float g;
    int parent;
};

struct PQItem {
    float f;
    int idx;
    bool operator>(const PQItem& o) const { return f > o.f; }
};

// Fast local Ground A* using lock-cached ChunkCache & precomputed state flags
static bool run_local_ground_astar(World::ChunkCache& cc, const std::vector<uint8_t>& flags,
                                   int sx, int sy, int sz,
                                   int gx, int gy, int gz,
                                   int max_expansions,
                                   std::vector<std::array<float, 3>>& out_pts) {
    out_pts.clear();
    for (int dy = 0; dy >= -2; dy--) {
        if (has_solid_floor(cc, flags, sx, sy + dy, sz) && is_walkable_space(cc, flags, sx, sy + dy, sz)) {
            sy += dy;
            break;
        }
    }
    if (sx == gx && sz == gz && std::abs(sy - gy) <= 2) {
        out_pts.push_back({(float)gx + 0.5f, (float)gy, (float)gz + 0.5f});
        return true;
    }

    thread_local std::vector<AStarNode> nodes;
    thread_local std::priority_queue<PQItem, std::vector<PQItem>, std::greater<PQItem>> pq;
    thread_local std::unordered_map<int64_t, float> best_g;
    nodes.clear();
    while (!pq.empty()) pq.pop();
    best_g.clear();

    auto heur = [&](int x, int y, int z) -> float {
        return (float)(std::hypot((double)(gx - x), (double)(gz - z)) + std::abs(gy - y) * 0.65);
    };

    nodes.push_back({sx, sy, sz, 0.0f, -1});
    best_g[pack_node(sx, sy, sz)] = 0.0f;
    pq.push({heur(sx, sy, sz), 0});

    int best_idx = 0;
    float best_h = heur(sx, sy, sz);
    int expanded = 0;

    static const int kDirs[8][2] = {
        {1,0}, {-1,0}, {0,1}, {0,-1},
        {1,1}, {1,-1}, {-1,1}, {-1,-1}
    };

    while (!pq.empty() && expanded < max_expansions) {
        PQItem top = pq.top();
        pq.pop();
        int ci = top.idx;
        const AStarNode cur = nodes[ci];
        int64_t ck = pack_node(cur.x, cur.y, cur.z);
        auto git = best_g.find(ck);
        if (git == best_g.end() || cur.g > git->second + 1e-4f) continue;

        float ch = heur(cur.x, cur.y, cur.z);
        if (ch < best_h) { best_h = ch; best_idx = ci; }
        if (std::abs(cur.x - gx) <= 1 && std::abs(cur.z - gz) <= 1 && std::abs(cur.y - gy) <= 2) {
            best_idx = ci;
            break;
        }
        expanded++;

        for (int d = 0; d < 8; d++) {
            int dx = kDirs[d][0], dz = kDirs[d][1];
            bool diag = (dx != 0 && dz != 0);
            int nx = cur.x + dx, nz = cur.z + dz;
            if (diag) {
                if ((get_flags(flags, cc.get(cur.x + dx, cur.y, cur.z)) & FLAG_SOLID) &&
                    (get_flags(flags, cc.get(cur.x, cur.y, cur.z + dz)) & FLAG_SOLID)) {
                    continue;
                }
            }
            int found_y = -9999;
            if (has_solid_floor(cc, flags, nx, cur.y, nz) && is_walkable_space(cc, flags, nx, cur.y, nz)) {
                found_y = cur.y;
            } else if ((get_flags(flags, cc.get(cur.x, cur.y + 2, cur.z)) & FLAG_SOLID) == 0 &&
                       has_solid_floor(cc, flags, nx, cur.y + 1, nz) &&
                       is_walkable_space(cc, flags, nx, cur.y + 1, nz)) {
                found_y = cur.y + 1;
            } else {
                for (int drop = 1; drop <= 3; drop++) {
                    int ny = cur.y - drop;
                    if (!is_walkable_space(cc, flags, nx, cur.y - drop + 1, nz)) break;
                    if (has_solid_floor(cc, flags, nx, ny, nz) && is_walkable_space(cc, flags, nx, ny, nz)) {
                        found_y = ny;
                        break;
                    }
                }
            }
            if (found_y == -9999) continue;

            float sc = diag ? 1.414f : 1.0f;
            if (found_y > cur.y) sc += 0.45f;
            else if (found_y < cur.y) sc += 0.25f * (float)(cur.y - found_y);
            if (get_flags(flags, cc.get(nx, found_y, nz)) & FLAG_WATER) sc += 0.85f;

            int64_t nk = pack_node(nx, found_y, nz);
            float ng = cur.g + sc;
            auto it = best_g.find(nk);
            if (it == best_g.end() || ng < it->second - 1e-4f) {
                best_g[nk] = ng;
                int ni = (int)nodes.size();
                nodes.push_back({nx, found_y, nz, ng, ci});
                pq.push({ng + heur(nx, found_y, nz), ni});
            }
        }
    }

    if (best_idx == 0) return false;
    int cur = best_idx;
    while (cur >= 0) {
        out_pts.push_back({(float)nodes[cur].x + 0.5f, (float)nodes[cur].y, (float)nodes[cur].z + 0.5f});
        cur = nodes[cur].parent;
    }
    std::reverse(out_pts.begin(), out_pts.end());
    return out_pts.size() >= 2;
}

} // namespace

void MobPredictor::ensure_state_flags(const BlockData& bd) {
    if (bd.nStates == 0) return;
    std::lock_guard<std::mutex> l(flags_mtx_);
    if (state_flags_nstates_ == bd.nStates && !state_flags_.empty()) return;
    state_flags_.assign(bd.nStates, 0);
    for (uint32_t st = 1; st < bd.nStates; st++) {
        uint8_t fl = 0;
        if (bd.states[st].fluid == 1) fl |= FLAG_WATER;
        else if (bd.states[st].fluid == 2) fl |= FLAG_HAZARD;
        if (const std::string* bn = bd.name_of((uint16_t)st)) {
            if (*bn == "fire" || *bn == "soul_fire" || *bn == "magma_block" ||
                *bn == "cactus" || *bn == "sweet_berry_bush" || *bn == "wither_rose") {
                fl |= FLAG_HAZARD;
            }
        }
        if (!bd.is_air((uint16_t)st) && bd.states[st].fluid == 0) {
            const uint32_t mid = bd.states[st].model;
            if (mid < bd.models.size() && (bd.models[mid].flags & 1) == 0 && !bd.models[mid].boxes.empty()) {
                fl |= FLAG_SOLID;
            }
        }
        state_flags_[st] = fl;
    }
    state_flags_nstates_ = bd.nStates;
}

void MobPredictor::ensure_worker() {
    if (worker_.joinable()) return;
    std::lock_guard<std::mutex> l(job_mtx_);
    if (worker_.joinable()) return;
    stop_ = false;
    worker_ = std::thread([this]() { worker_loop(); });
}

void MobPredictor::stop() {
    {
        std::lock_guard<std::mutex> l(job_mtx_);
        stop_ = true;
        has_job_ = false;
    }
    job_cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void MobPredictor::worker_loop() {
    while (true) {
        PendingJob job;
        {
            std::unique_lock<std::mutex> l(job_mtx_);
            job_cv_.wait(l, [this]() { return stop_ || has_job_; });
            if (stop_) return;
            job = std::move(pending_job_);
            has_job_ = false;
        }
        if (job.world && job.bd && !job.mobs.empty()) {
            run_rollout_job(job);
        }
    }
}

void MobPredictor::clear() {
    if (!has_data_.load(std::memory_order_relaxed)) return;
    {
        std::lock_guard<std::mutex> l(job_mtx_);
        has_job_ = false;
    }
    {
        std::lock_guard<std::mutex> l(mtx_);
        preds_.clear();
        danger_.clear();
        imminent_shot_ = {};
        imminent_creeper_ = {};
        rollout_tick_cd_ = 0;
        has_data_.store(false, std::memory_order_relaxed);
    }
}

void MobPredictor::update_tick(World& world, const BlockData& bd,
                               const Player& player, NetClient& client,
                               const BaritonePathfinder& baritone, float horizon_sec) {
    horizon_sec = std::clamp(horizon_sec, 2.0f, 12.0f);
    ensure_state_flags(bd);

    // 1. Snapshot nearby hostile mobs under entitiesMtx, then release lock before touching world
    std::vector<MobSnap> snaps;
    {
        std::lock_guard<std::mutex> l(client.entitiesMtx);
        int self_id = client.entityId.load();
        snaps.reserve(16);
        for (const auto& kv : client.entities) {
            const Entity& e = kv.second;
            if (e.id == self_id || e.death_time > 0.0f) continue;
            MobPredKind kind;
            if (!classify_mob_type(e.type, kind)) continue;
            double dy = e.y - player.y;
            if (std::fabs(dy) > 12.0) continue;
            double dx = e.x - player.x, dz = e.z - player.z;
            double d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > 36.0 * 36.0) continue;
            snaps.push_back({
                e.id, kind, e.is_baby,
                e.x, e.y, e.z,
                e.mvx, e.mvy, e.mvz,
                e.bow_draw_time, e.creeper_swell, e.creeper_fuse,
                d2
            });
        }
    }

    if (snaps.empty()) {
        clear();
        return;
    }

    // 2. Fast 20 Hz imminent shot & creeper fuse pass (lock-cached ChunkCache, zero string ops)
    ImminentSkeletonShot best_shot{};
    ImminentCreeper best_creeper{};
    double p_eye_x = player.x;
    double p_eye_y = player.y + player.eye_height;
    double p_eye_z = player.z;
    World::ChunkCache cc(world);

    for (const auto& m : snaps) {
        if (m.dist_sq > 24.0 * 24.0) continue;
        if (m.kind == MobPredKind::SKELETON_RANGED && m.bow_draw_time >= 0.72f) {
            double eta = std::max(0.0, 1.0 - (double)m.bow_draw_time);
            if (eta < (double)best_shot.eta_sec &&
                has_line_of_sight(cc, state_flags_, m.x, m.y + 1.55, m.z, p_eye_x, p_eye_y, p_eye_z)) {
                best_shot.active = true;
                best_shot.eid = m.eid;
                best_shot.sx = m.x; best_shot.sy = m.y + 1.55; best_shot.sz = m.z;
                best_shot.aim_x = p_eye_x; best_shot.aim_y = p_eye_y - 0.15; best_shot.aim_z = p_eye_z;
                best_shot.eta_sec = (float)eta;
            }
        } else if (m.kind == MobPredKind::CREEPER && m.creeper_swell > 0) {
            double d = std::sqrt(m.dist_sq);
            double eta = std::max(0.0, 1.5 - (double)m.creeper_fuse);
            if (d < best_creeper.dist) {
                best_creeper.active = true;
                best_creeper.eid = m.eid;
                best_creeper.cx = m.x; best_creeper.cy = m.y; best_creeper.cz = m.z;
                best_creeper.dist = d;
                best_creeper.eta_sec = (float)eta;
            }
        }
    }

    {
        std::lock_guard<std::mutex> l(mtx_);
        imminent_shot_ = best_shot;
        imminent_creeper_ = best_creeper;
        has_data_.store(true, std::memory_order_relaxed);
    }

    if (--rollout_tick_cd_ > 0) return;
    rollout_tick_cd_ = 4; // 5 Hz async rollout

#ifdef __ANDROID__
    constexpr size_t kMaxMobs = 4;
#else
    constexpr size_t kMaxMobs = 6;
#endif
    if (snaps.size() > kMaxMobs) {
        std::partial_sort(snaps.begin(), snaps.begin() + (ptrdiff_t)kMaxMobs, snaps.end(),
                          [](const MobSnap& a, const MobSnap& b) { return a.dist_sq < b.dist_sq; });
        snaps.resize(kMaxMobs);
    } else {
        std::sort(snaps.begin(), snaps.end(), [](const MobSnap& a, const MobSnap& b) {
            return a.dist_sq < b.dist_sq;
        });
    }

    PendingJob job;
    job.world = &world;
    job.bd = &bd;
    job.px = player.x;
    job.py = player.y;
    job.pz = player.z;
    job.pvx = player.vx * 20.0;
    job.pvz = player.vz * 20.0;
    double p_hspd = std::hypot(job.pvx, job.pvz);
    if (p_hspd > 6.0) { job.pvx *= 6.0 / p_hspd; job.pvz *= 6.0 / p_hspd; }
    job.p_eye_h = player.eye_height;
    job.horizon_sec = horizon_sec;

    if (baritone.has_path() && baritone.cur_idx < baritone.path.size()) {
        job.player_plan.push_back({player.x, player.y, player.z});
        size_t lim = std::min(baritone.path.size(), baritone.cur_idx + 80);
        for (size_t i = baritone.cur_idx; i < lim; i++) {
            const auto& st = baritone.path[i];
            job.player_plan.push_back({(double)st.x + 0.5, (double)st.y, (double)st.z + 0.5});
        }
    }

    job.mobs.reserve(snaps.size());
    for (const auto& m : snaps) {
        job.mobs.push_back({
            m.eid, m.kind, m.is_baby,
            m.x, m.y, m.z,
            m.vx, m.vy, m.vz,
            m.bow_draw_time, m.creeper_swell, m.creeper_fuse
        });
    }

    ensure_worker();
    {
        std::lock_guard<std::mutex> l(job_mtx_);
        pending_job_ = std::move(job);
        has_job_ = true;
    }
    job_cv_.notify_one();
}

void MobPredictor::run_rollout_job(const PendingJob& job) {
#ifdef __ANDROID__
    constexpr int kMaxExpansions = 100;
#else
    constexpr int kMaxExpansions = 160;
#endif
    World::ChunkCache cc(*job.world);
    const std::vector<uint8_t>& flags = state_flags_;
    double p_eye_x = job.px;
    double p_eye_y = job.py + job.p_eye_h;
    double p_eye_z = job.pz;

    auto player_pos_at = [&](float t_sec) -> Pt3 {
        if (job.player_plan.size() >= 2) {
            double travel = (double)t_sec * 5.5;
            double acc = 0.0;
            for (size_t i = 1; i < job.player_plan.size(); i++) {
                double dx = job.player_plan[i].x - job.player_plan[i - 1].x;
                double dy = job.player_plan[i].y - job.player_plan[i - 1].y;
                double dz = job.player_plan[i].z - job.player_plan[i - 1].z;
                double seg = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (acc + seg >= travel && seg > 1e-4) {
                    double f = (travel - acc) / seg;
                    return {
                        job.player_plan[i - 1].x + dx * f,
                        job.player_plan[i - 1].y + dy * f,
                        job.player_plan[i - 1].z + dz * f
                    };
                }
                acc += seg;
            }
            return job.player_plan.back();
        }
        double eff_t = (1.0 - std::exp(-(double)t_sec * 0.9)) / 0.9;
        return {job.px + job.pvx * eff_t, job.py, job.pz + job.pvz * eff_t};
    };

    std::vector<MobPrediction> new_preds;
    std::vector<MobDangerPoint> new_danger;
    new_preds.reserve(job.mobs.size());
    new_danger.reserve(48);

    std::vector<std::array<float, 3>> seg_pts;
    for (const auto& m : job.mobs) {
        MobPrediction mp;
        mp.eid = m.eid;
        mp.kind = m.kind;
        mp.is_baby = m.is_baby;
        mp.bow_drawing = (m.bow_draw_time > 0.05f);
        mp.bow_draw_time = m.bow_draw_time;
        mp.creeper_swelling = (m.creeper_swell > 0);
        mp.creeper_fuse = m.creeper_fuse;
        mp.cur_x = m.x; mp.cur_y = m.y; mp.cur_z = m.z;
        mp.aim_x = p_eye_x; mp.aim_y = p_eye_y - 0.15; mp.aim_z = p_eye_z;
        mp.path.push_back({(float)m.x, (float)m.y, (float)m.z, 0.0f});

        if (m.kind == MobPredKind::ZOMBIE_MELEE || m.kind == MobPredKind::CREEPER) {
            float speed = (m.kind == MobPredKind::CREEPER)
                ? 3.9f
                : (m.is_baby ? 6.5f : 4.35f);
            float intercept_r = (m.kind == MobPredKind::CREEPER) ? 3.2f : 2.2f;

            float cur_mx = (float)m.x, cur_my = (float)m.y, cur_mz = (float)m.z;
            float t_base = 0.0f;
            float next_emit_t = 0.4f;
            int seg_count = (job.horizon_sec > 3.0f) ? 2 : 1;
            float seg_len = (seg_count == 2) ? 3.0f : job.horizon_sec;

            for (int seg = 0; seg < seg_count && !mp.has_intercept; seg++) {
                float t_goal = (seg == 0) ? std::min(2.5f, job.horizon_sec) : job.horizon_sec;
                Pt3 pg = player_pos_at(t_goal);
                bool ok = run_local_ground_astar(
                    cc, flags,
                    (int)std::floor(cur_mx), (int)std::floor(cur_my + 0.1f), (int)std::floor(cur_mz),
                    (int)std::floor(pg.x), (int)std::floor(pg.y + 0.1f), (int)std::floor(pg.z),
                    kMaxExpansions, seg_pts
                );
                if (!ok) {
                    double dx = pg.x - cur_mx, dz = pg.z - cur_mz;
                    double hd = std::max(1e-4, std::hypot(dx, dz));
                    double step = std::min(hd, (double)speed * (double)seg_len);
                    seg_pts.clear();
                    seg_pts.push_back({cur_mx, cur_my, cur_mz});
                    seg_pts.push_back({cur_mx + (float)(dx / hd * step), cur_my, cur_mz + (float)(dz / hd * step)});
                }

                float seg_t_end = (seg == seg_count - 1) ? job.horizon_sec : (t_base + seg_len);
                float seg_elapsed = 0.0f;
                for (size_t i = 1; i < seg_pts.size(); i++) {
                    float ax = seg_pts[i - 1][0], ay = seg_pts[i - 1][1], az = seg_pts[i - 1][2];
                    float bx = seg_pts[i][0], by = seg_pts[i][1], bz = seg_pts[i][2];
                    float dx = bx - ax, dy = by - ay, dz = bz - az;
                    float dlen = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (dlen < 1e-4f) continue;
                    float eff_spd = (get_flags(flags, cc.get((int)std::floor(bx), (int)std::floor(by), (int)std::floor(bz))) & FLAG_WATER)
                        ? (speed * 0.55f) : speed;
                    float dt_seg = dlen / eff_spd;
                    float s_start = seg_elapsed;
                    float s_end = seg_elapsed + dt_seg;

                    while (next_emit_t <= t_base + s_end && next_emit_t <= seg_t_end + 1e-3f) {
                        float f = std::clamp((next_emit_t - t_base - s_start) / dt_seg, 0.0f, 1.0f);
                        float px = ax + dx * f, py = ay + dy * f, pz = az + dz * f;
                        mp.path.push_back({px, py, pz, next_emit_t});
                        Pt3 pp = player_pos_at(next_emit_t);
                        double pd = std::sqrt((px - pp.x) * (px - pp.x) +
                                              (py - pp.y) * (py - pp.y) +
                                              (pz - pp.z) * (pz - pp.z));
                        if (!mp.has_intercept && pd <= (double)intercept_r) {
                            mp.has_intercept = true;
                            mp.intercept_x = px; mp.intercept_y = py; mp.intercept_z = pz;
                            mp.intercept_t = next_emit_t;
                            break;
                        }
                        next_emit_t += 0.4f;
                    }
                    cur_mx = bx; cur_my = by; cur_mz = bz;
                    seg_elapsed = s_end;
                    if (mp.has_intercept || t_base + seg_elapsed >= seg_t_end) break;
                }
                t_base = seg_t_end;
                if (next_emit_t < t_base) next_emit_t = t_base + 0.4f;
            }
        } else if (m.kind == MobPredKind::SKELETON_RANGED) {
            float sk_hor = std::min(5.0f, job.horizon_sec);
            float sx = (float)m.x, sy = (float)m.y, sz = (float)m.z;
            double v_len = std::hypot(m.vx, m.vz);
            double strafe_sign = ((m.eid & 1) ? 1.0 : -1.0);
            for (float t = 0.4f; t <= sk_hor + 1e-3f; t += 0.4f) {
                Pt3 pp = player_pos_at(t);
                double dx = pp.x - sx, dz = pp.z - sz;
                double d = std::max(1e-4, std::hypot(dx, dz));
                double ux = dx / d, uz = dz / d;
                double rx = -uz, rz = ux;
                double mx_d = 0.0, mz_d = 0.0;
                double spd = 3.2;
                if (d > 12.0) {
                    mx_d = ux * spd * 0.4; mz_d = uz * spd * 0.4;
                } else if (d < 5.0) {
                    mx_d = -ux * spd * 0.4; mz_d = -uz * spd * 0.4;
                } else if (v_len > 0.04 && t <= 1.2f) {
                    mx_d = (m.vx / v_len) * spd * 0.4; mz_d = (m.vz / v_len) * spd * 0.4;
                } else {
                    mx_d = rx * strafe_sign * spd * 0.4; mz_d = rz * strafe_sign * spd * 0.4;
                }
                float nx = sx + (float)mx_d, nz = sz + (float)mz_d;
                int bx = (int)std::floor(nx), by = (int)std::floor(sy + 0.1f), bz = (int)std::floor(nz);
                if (is_walkable_space(cc, flags, bx, by, bz) && has_solid_floor(cc, flags, bx, by, bz)) {
                    sx = nx; sz = nz;
                } else if (is_walkable_space(cc, flags, bx, by + 1, bz) && has_solid_floor(cc, flags, bx, by + 1, bz)) {
                    sx = nx; sy += 1.0f; sz = nz;
                } else {
                    strafe_sign = -strafe_sign;
                }
                mp.path.push_back({sx, sy, sz, t});
            }
        }

        if (new_danger.size() < 64 && mp.path.size() >= 2) {
            if (mp.has_intercept) {
                new_danger.push_back({
                    mp.intercept_x, mp.intercept_y, mp.intercept_z,
                    (mp.kind == MobPredKind::CREEPER) ? 6.5f : 5.0f,
                    (mp.kind == MobPredKind::CREEPER) ? 85.0f : 42.0f
                });
            }
            for (size_t i = 1; i < mp.path.size() && new_danger.size() < 64; i += 2) {
                const auto& pt = mp.path[i];
                if (pt.t_sec > 6.0f) break;
                float decay = std::max(0.35f, 1.0f - pt.t_sec / 8.0f);
                new_danger.push_back({
                    pt.x, pt.y, pt.z,
                    (mp.kind == MobPredKind::CREEPER) ? 5.0f : 3.5f,
                    ((mp.kind == MobPredKind::CREEPER) ? 45.0f : 22.0f) * decay
                });
            }
        }

        new_preds.push_back(std::move(mp));
    }

    {
        std::lock_guard<std::mutex> l(mtx_);
        preds_ = std::move(new_preds);
        danger_ = std::move(new_danger);
        has_data_.store(true, std::memory_order_relaxed);
    }
}

void MobPredictor::copy_predictions(std::vector<MobPrediction>& out) const {
    std::lock_guard<std::mutex> l(mtx_);
    out = preds_;
}

void MobPredictor::copy_danger_points(std::vector<MobDangerPoint>& out) const {
    std::lock_guard<std::mutex> l(mtx_);
    out = danger_;
}

bool MobPredictor::get_imminent_skeleton_shot(ImminentSkeletonShot& out) const {
    std::lock_guard<std::mutex> l(mtx_);
    if (!imminent_shot_.active) return false;
    out = imminent_shot_;
    return true;
}

bool MobPredictor::get_imminent_creeper(ImminentCreeper& out) const {
    std::lock_guard<std::mutex> l(mtx_);
    if (!imminent_creeper_.active) return false;
    out = imminent_creeper_;
    return true;
}

bool MobPredictor::get_predicted_mob_pos(int eid, float lead_sec, double& ox, double& oy, double& oz) const {
    std::lock_guard<std::mutex> l(mtx_);
    for (const auto& mp : preds_) {
        if (mp.eid != eid || mp.path.empty()) continue;
        for (size_t i = 1; i < mp.path.size(); i++) {
            if (mp.path[i].t_sec >= lead_sec) {
                float t0 = mp.path[i - 1].t_sec, t1 = mp.path[i].t_sec;
                float f = (t1 > t0 + 1e-4f) ? std::clamp((lead_sec - t0) / (t1 - t0), 0.0f, 1.0f) : 1.0f;
                ox = mp.path[i - 1].x + (mp.path[i].x - mp.path[i - 1].x) * f;
                oy = mp.path[i - 1].y + (mp.path[i].y - mp.path[i - 1].y) * f;
                oz = mp.path[i - 1].z + (mp.path[i].z - mp.path[i - 1].z) * f;
                return true;
            }
        }
        const auto& last = mp.path.back();
        ox = last.x; oy = last.y; oz = last.z;
        return true;
    }
    return false;
}
