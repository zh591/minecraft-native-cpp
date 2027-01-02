#pragma once
#include <deque>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include "altoclef_catalogue_gen.hpp"
#include "task_tree_types.hpp"

struct AltoClickOp {
    int cid = 0;         // 0 = player inventory, -1 = active open container
    int slot = 0;
    int button = 0;      // 0 = left, 1 = right
    int mode = 0;        // 0 = pickup, 2 = hotbar swap
    bool take_output = false;
};

struct AltoContext {
    // Per-tick output controls (bound at top of TaskRunner::tick)
    bool* kw = nullptr;
    bool* ks = nullptr;
    bool* ka = nullptr;
    bool* kd = nullptr;
    bool* ksp = nullptr;
    bool* ksh = nullptr;
    bool* kct = nullptr;
    bool* bot_mine = nullptr;
    bool* override_controls = nullptr;

    // Shared container click queue & placement timers
    std::deque<AltoClickOp> click_queue;
    int click_cd = 0;
    int click_settle_ticks = 0;
    int hotbar_swap_wait_ticks = 0;

    bool place_aim_ready = false;
    int place_aim_x = 0, place_aim_y = 0, place_aim_z = 0;

    // Placed utility blocks tracked so they can be recovered
    bool has_placed_table = false;
    int table_x = 0, table_y = 0, table_z = 0;
    bool has_placed_furnace = false;
    int furnace_x = 0, furnace_y = 0, furnace_z = 0;

    // Temporary Baritone allow_break / allow_place override when digging down or escaping caves
    bool baritone_break_overridden = false;
    bool baritone_break_saved = false;
    bool baritone_place_overridden = false;
    bool baritone_place_saved = false;

    int wander_angle_seed = 0;
    double wander_heading = 0.0;
    bool wander_heading_init = false;
    int last_break_ticks = 0;
    int last_break_x = 0, last_break_y = 0, last_break_z = 0;

    void reset_all();
    void set_baritone_break(bool enable_break);
    void restore_baritone_break();

    // Low-level actions
    bool step_click_queue();
    void clear_controls();
    bool aim_at(double tx, double ty, double tz, float max_step = 1.2f);
    bool walk_toward(double tx, double tz, bool sprint, bool allow_jump);
    bool navigate_baritone_to(int bx, int by, int bz, bool has_y, bool allow_break = false);
    bool navigate_near_block(int bx, int by, int bz, bool allow_break_if_blocked = true);
    bool try_aimed_place(int px, int py, int pz, int slot_hint, bool optimistic_world_set = true);
    bool find_open_spot_near(int& ox, int& oy, int& oz, const std::set<std::tuple<int, int, int>>* skip = nullptr);
    bool find_nearby_block(const std::string& name, int r, int& ox, int& oy, int& oz, const std::set<std::tuple<int, int, int>>* skip = nullptr, int dy_lo = -4, int dy_hi = 10);

    // Inventory & catalogue helpers
    static int item_id_of(const std::string& name);
    static std::string item_name_of(int id);
    static bool matches_key(const std::string& item_name, const std::string& key);
    int count_item_key(const std::string& key) const;
    int pull_to_hotbar(const std::function<bool(const std::string&, int)>& pred);
    bool has_mining_req(altoclef_cat::MiningReq req) const;
    int equip_best_tool_for_block(const std::string& block_name, bool avoid_shears = false);
    int count_fuel_units() const;
    static double edible_food_points();
    static double potential_food_points();
    static int count_raw_meat();
    static int count_cooked_meat();
    static int count_shelter_blocks();
};

class AltoTask {
public:
    virtual ~AltoTask() = default;

    void tick(AltoContext& ctx);
    void stop(AltoContext& ctx);

    virtual bool is_finished(AltoContext& ctx) const = 0;
    virtual bool is_equal(const AltoTask* other) const = 0;
    virtual std::string debug_name() const = 0;

    void collect_stack(std::vector<std::string>& out) const;
    bool is_active() const { return active_; }

protected:
    virtual void on_start(AltoContext& ctx) = 0;
    virtual std::shared_ptr<AltoTask> on_tick(AltoContext& ctx) = 0;
    virtual void on_stop(AltoContext& ctx) = 0;

    std::string debug_state_;

private:
    std::shared_ptr<AltoTask> sub_;
    bool first_ = true;
    bool active_ = false;
    bool stopped_ = false;
};

class AltoTaskChain {
public:
    virtual ~AltoTaskChain() = default;
    virtual std::string name() const = 0;
    virtual float get_priority(AltoContext& ctx) = 0;
    virtual void tick(AltoContext& ctx) = 0;
    virtual void on_interrupt(AltoContext& ctx) = 0;
    virtual void stop(AltoContext& ctx) = 0;
    virtual std::string status_summary(AltoContext& ctx) const = 0;
};

// Catalogue & factory helpers
struct AltoWorkloadMetrics {
    float total_eta_sec = 0.0f;
    int rem_smelt_items = 0;
    int rem_mine_blocks = 0;
    int rem_mob_kills = 0;
    bool needs_deep_mine = false;
    bool needs_nether = false;
};

std::string altoclef_zh_item_name(const std::string& raw_key);
std::string altoclef_zh_mob_name(const std::string& mob);
int altoclef_item_id_for_key(const std::string& raw_key);
bool altoclef_is_nether_only_resource(const std::string& raw_key);
bool altoclef_needs_nether_recursively(const std::string& raw_key, int depth = 0);
std::shared_ptr<AltoTask> altoclef_get_item_task(const std::string& key, int count);
altoclef_cat::MiningReq altoclef_infer_block_mining_req(const std::string& block_name);
std::vector<std::string> altoclef_format_dependency_tree(const std::string& key, int count, int max_depth = 6);
void altoclef_build_task_tree(const std::vector<std::pair<std::string, int>>& targets,
                              AltoContext& ctx,
                              const std::vector<std::string>& active_stack,
                              double live_baritone_eta,
                              std::vector<TaskTreeNode>& out_nodes,
                              AltoWorkloadMetrics& out_metrics);

// Concrete tasks exposed for UserTaskChain & FoodChain
std::shared_ptr<AltoTask> altoclef_make_smelt_task(const altoclef_cat::Entry* entry, int count);
std::shared_ptr<AltoTask> altoclef_make_kill_loot_task(const std::string& key, int count, const std::string& mob_name);
std::shared_ptr<AltoTask> altoclef_make_catalogued_list_task(const std::vector<std::pair<std::string, int>>& targets);
bool altoclef_is_food_pts_key(const std::string& raw_key);
std::string altoclef_food_strategy_label(int rem_pts, int& out_animals, int& out_cows, bool& out_fast_hunt);
