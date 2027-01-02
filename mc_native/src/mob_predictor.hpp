#pragma once
// Pure C++ deterministic long-horizon mob trajectory & action predictor (zero ML/AI).
// Uses Vanilla mob speeds, synced metadata (bow draw / creeper swell / baby zombie),
// local chunk collision, and lightweight coupled Ground A* rollout.

#include <cstdint>
#include <mutex>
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
    void clear();

    void update_tick(World& world, const BlockData& bd,
                     const Player& player, NetClient& client,
                     const BaritonePathfinder& baritone, float horizon_sec);

    void copy_predictions(std::vector<MobPrediction>& out) const;
    void copy_danger_points(std::vector<MobDangerPoint>& out) const;

    bool get_imminent_skeleton_shot(ImminentSkeletonShot& out) const;
    bool get_imminent_creeper(ImminentCreeper& out) const;
    bool get_predicted_mob_pos(int eid, float lead_sec, double& ox, double& oy, double& oz) const;

private:
    mutable std::mutex mtx_;
    std::vector<MobPrediction> preds_;
    std::vector<MobDangerPoint> danger_;
    ImminentSkeletonShot imminent_shot_{};
    ImminentCreeper imminent_creeper_{};
    int rollout_tick_cd_ = 0;
};
