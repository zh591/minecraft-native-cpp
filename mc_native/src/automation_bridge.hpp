#pragma once
// Baritone, Freecam, trajectory logging, and Meteor ClickGUI subsystem callbacks

// ---- Baritone & Freecam ("灵魂出窍") Helpers & Control Panel ----
int find_best_tool_slot(const std::string& bn);

float estimate_break_ticks_for_block(const std::string& bn);

int find_placeable_hotbar_slot(uint16_t& out_state);

bool try_place_block_at(int px, int py, int pz);


std::vector<PathThreat> collect_baritone_threats();

void baritone_log_line(const std::string& s);

// Human-readable block id for baritone.log (includes the numeric state so a wrong
// texture/name guess can never happen again).
std::string baritone_block_name(int x, int y, int z);

// Dump the top block of every column around the start and the goal so the actual
// parkour geometry can be inspected without screenshots. Overwrites each time a goal
// is set; bounded (17x17 columns per area, ~21 blocks tall).
void dump_baritone_area(int sx, int sy, int sz, int gx, int gy, int gz);

// ---- Nearby player trajectory recorder (#record) -------------------------------
// Samples every named player within 32 blocks at 10 Hz into trajectory.csv so their
// parkour jumps can be replayed offline and compared with the bot's planner.
inline bool g_traj_on = false;
inline int g_traj_counter = 0;
void traj_record_tick();

bool plan_and_start_baritone(int gx, int gy, int gz, bool has_y);

void toggle_freecam();

void toggle_util_ui();

void pick_freecam_goal(bool keep_freecam);

#include <deque>
#include <utility>
#include <vector>

inline std::deque<std::string> g_cmd_queue;
inline std::vector<std::pair<std::string, int>> g_cmd_steps_log; // 0=pending, 1=running, 2=done

void handle_baritone_command_single(const std::string& raw);
void handle_baritone_command(const std::string& raw);
void tick_command_queue();

void mark_all_loaded_chunks_dirty();


void sync_xray_from_meteor();

EntKind classify_entity(const Entity& e);

float get_weapon_dps_score(int item_id, bool prefer_axe);

int find_best_weapon_slot(bool prefer_axe);

bool is_always_edible_food(int item_id);

int score_food_item(int item_id, bool need_heal, int cur_food);

int find_best_food_slot(bool need_heal = false, int cur_food = 19);

bool move_inv_item_to_slot(int from_slot, int to_slot);


void update_storage_esp_cache(int radius);

void init_meteor_callbacks();

