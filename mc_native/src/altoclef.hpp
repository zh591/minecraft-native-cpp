#pragma once
// AltoClef-style TaskChain / TaskRunner brain for mc_native
// Ported from D:\mc启动器\单人\altoclef-original
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "altoclef_tasks.hpp"
#include "task_tree_types.hpp"

class AltoClefBrain {
public:
    enum RunMode {
        MODE_NONE = 0,
        MODE_EXPEDITION,
        MODE_FOOD_ONLY,
        MODE_GET_RESOURCE
    };

    bool active = false;
    bool food_only_mode = false;
    RunMode mode = MODE_NONE;
    int goal_x = 0, goal_y = 64, goal_z = 0;
    bool has_goal_y = false;
    int target_food_pts = 24;
    std::string status_text;

    void start_expedition(int gx, int gy, int gz, bool has_y);
    void start_food_only(int pts);
    void start_get_item(const std::string& item, int count);
    void start_get_items(const std::vector<std::pair<std::string, int>>& items);
    void trigger_shelter_now();
    void stop();
    bool is_sheltering() const;
    bool is_baritone_break_forced() const { return active && ctx_.baritone_break_overridden; }
    bool is_baritone_place_forced() const { return active && ctx_.baritone_place_overridden; }
    int compute_distance_food_budget(double rem_dist, int reserve_pct) const;
    void recompute_dynamic_budget();
    std::vector<std::string> get_dependency_tree_lines(const std::string& item, int count) const;
    std::vector<std::string> get_live_task_tree_lines() const;
    TaskTreeSnapshot get_live_task_tree_snapshot() const;

    void tick(bool& kw, bool& ks, bool& ka, bool& kd,
              bool& ksp, bool& ksh, bool& kct, bool& bot_mine,
              bool& override_controls);

    std::string get_hud_summary() const;

private:
    AltoContext ctx_;
    std::shared_ptr<AltoTaskChain> shelter_chain_;
    std::shared_ptr<AltoTaskChain> food_chain_;
    std::shared_ptr<AltoTaskChain> user_chain_;
    AltoTaskChain* active_chain_ = nullptr;
    std::vector<std::pair<std::string, int>> get_targets_;
    int budget_tick_cd_ = 0;
    int last_dim_kind_ = -1;
    int blocks_target_ = 16;
    int coal_target_ = 0;
    float est_total_eta_ = 0.0f;
    std::string budget_note_zh_;
    mutable uint64_t cached_tree_ms_ = 0;
    mutable int cached_tree_mode_ = -1;
    mutable TaskTreeSnapshot cached_tree_snap_;

    void ensure_chains();
};
