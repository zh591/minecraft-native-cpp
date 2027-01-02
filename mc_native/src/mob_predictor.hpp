#pragma once
// Pure C++ deterministic long-horizon mob trajectory & action predictor (zero ML/AI).
// Uses Vanilla mob speeds, synced metadata (bow draw / creeper swell / baby zombie),
// local chunk collision, and lightweight coupled Ground A* rollout.

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

class World;
struct BlockData;
class Player;
class NetClient;
class BaritonePathfinder;

enum class MobPredKind : uint8_t {
    ZOMBIE_MELEE = 0,
    SKELETON_RANGED = 1,
    CREEPER = 2,
};

struct PredPoint {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float t_sec = 0.0f;
};

struct MobPrediction {
    int eid = -1;
    MobPredKind kind = MobPredKind::ZOMBIE_MELEE;
    bool is_baby = false;
    bool bow_drawing = false;
    float bow_draw_time = 0.0f;
    bool creeper_swelling = false;
    float creeper_fuse = 0.0f;
    double cur_x = 0.0, cur_y = 0.0, cur_z = 0.0;
    double aim_x = 0.0, aim_y = 0.0, aim_z = 0.0;
    bool has_intercept = false;
    float intercept_x = 0.0f, intercept_y = 0.0f, intercept_z = 0.0f;
    float intercept_t = 0.0f;
    std::vector<PredPoint> path;
};

struct MobDangerPoint {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float radius = 3.0f;
    float penalty = 20.0f;
};

struct ImminentSkeletonShot {
    bool active = false;
    int eid = -1;
    double sx = 0.0, sy = 0.0, sz = 0.0;
    double aim_x = 0.0, aim_y = 0.0, aim_z = 0.0;
    float eta_sec = 99.0f;
};

struct ImminentCreeper {
    bool active = false;
    int eid = -1;
    double cx = 0.0, cy = 0.0, cz = 0.0;
    double dist = 99.0;
    float eta_sec = 99.0f;
};

class MobPredictor {
public:
    ~MobPredictor() { stop(); }

    void clear();
    void stop();

    void update_tick(World& world, const BlockData& bd,
                     const Player& player, NetClient& client,
                     const BaritonePathfinder& baritone, float horizon_sec);

    void copy_predictions(std::vector<MobPrediction>& out) const;
    void copy_danger_points(std::vector<MobDangerPoint>& out) const;

    bool get_imminent_skeleton_shot(ImminentSkeletonShot& out) const;
    bool get_imminent_creeper(ImminentCreeper& out) const;
    bool get_predicted_mob_pos(int eid, float lead_sec, double& ox, double& oy, double& oz) const;

private:
    struct MobJobItem {
        int eid = -1;
        MobPredKind kind = MobPredKind::ZOMBIE_MELEE;
        bool is_baby = false;
        double x = 0.0, y = 0.0, z = 0.0;
        double vx = 0.0, vy = 0.0, vz = 0.0;
        float bow_draw_time = 0.0f;
        int8_t creeper_swell = -1;
        float creeper_fuse = 0.0f;
    };
    struct Pt3 { double x, y, z; };
    struct PendingJob {
        World* world = nullptr;
        const BlockData* bd = nullptr;
        double px = 0.0, py = 0.0, pz = 0.0;
        double pvx = 0.0, pvz = 0.0, p_eye_h = 1.62;
        float horizon_sec = 6.0f;
        std::vector<MobJobItem> mobs;
        std::vector<Pt3> player_plan;
    };

    void ensure_state_flags(const BlockData& bd);
    void ensure_worker();
    void worker_loop();
    void run_rollout_job(const PendingJob& job);

    mutable std::mutex mtx_;
    std::vector<MobPrediction> preds_;
    std::vector<MobDangerPoint> danger_;
    ImminentSkeletonShot imminent_shot_{};
    ImminentCreeper imminent_creeper_{};
    std::atomic<bool> has_data_{false};
    int rollout_tick_cd_ = 0;

    std::mutex flags_mtx_;
    std::vector<uint8_t> state_flags_;
    uint32_t state_flags_nstates_ = 0;

    std::thread worker_;
    std::mutex job_mtx_;
    std::condition_variable job_cv_;
    bool stop_ = false;
    bool has_job_ = false;
    PendingJob pending_job_;
};
