#pragma once
// Global client state, layout helpers, texture handles, and headless virtual-screen FBO state
#include "platform.hpp"
#include "gl.hpp"
#include "font.hpp"
#include "blockdata.hpp"
#include "assets_vfs.hpp"
#include "client.hpp"
#include "mesher.hpp"
#include "physics.hpp"
#include "pathfinder.hpp"
#include "mob_predictor.hpp"
#include "skin_manager.hpp"
#include "entity_renderer.hpp"
#include "particles.hpp"
#include "sign_renderer.hpp"
#include "settings.hpp"
#include "server_config.hpp"
#include "server_pinger.hpp"
#include "meteor.hpp"
#include "altoclef.hpp"
#include "recipe_book.hpp"
#include "creative_inventory.hpp"
#include "embedded_server.hpp"
#include "panorama.hpp"

#include <iostream>
#include <fstream>
#include <chrono>
#include <sstream>
#include <iomanip>
#include <unordered_set>

inline constexpr float PI_F = 3.14159265f;

// Global window & input state
#ifdef _WIN32
inline HWND g_hwnd = NULL;
inline HDC g_hdc = NULL;
inline HGLRC g_hglrc = NULL;
#endif
inline bool g_win_focused = true;
inline bool g_app_quit_requested = false;

inline int g_win_w = 1280;
inline int g_win_h = 720;
inline bool g_mouse_locked = false;
inline bool g_touch_mode = false;
inline std::atomic<int> g_android_ime_inset{0};
inline float g_android_ime_scroll_y = 0.0f;
inline int g_focused_field = 0; // 0 none, 1..4 active input box on current page
inline bool g_keys[256] = {false};

inline bool g_chat_open = false;
inline std::string g_chat_input = "";
inline size_t g_chat_cursor = 0;                  // UTF-8 byte offset inside g_chat_input
inline bool g_chat_swallow_char = false;          // swallow the WM_CHAR that follows the key that opened chat
inline std::vector<std::string> g_chat_tab_list;   // legacy Tab-completion list
inline int g_chat_tab_idx = -1;
inline std::string g_chat_tab_origin;              // input text the cycle started from
inline std::vector<std::string> g_chat_history;
inline int g_chat_hist_idx = -1;

// Live Vanilla 26.2 command auto-completion state (Protocol 776 + local # Baritone/AltoClef)
inline std::vector<NetClient::CommandSuggestion> g_chat_sug_items;
inline int g_chat_sug_start = 0;                   // byte offset in g_chat_input
inline int g_chat_sug_len = 0;                     // byte length in g_chat_input
inline int g_chat_sug_sel = -1;                    // selected index in g_chat_sug_items
inline int g_chat_sug_scroll = 0;                  // top visible index
inline std::string g_chat_sug_usage;               // usage hint above popup
inline uint32_t g_chat_sug_seen_ver = 0;
inline int g_chat_sug_req_id = -1;
inline uint64_t g_chat_sug_last_req_ms = 0;
inline bool g_chat_sug_need_fetch = false;
inline bool g_chat_sug_popup_open = false;
inline bool g_chat_sug_root_prefetched = false;
inline float g_chat_sug_box_x = 0.0f, g_chat_sug_box_y = 0.0f, g_chat_sug_box_w = 0.0f, g_chat_sug_box_h = 0.0f;
inline float g_chat_sug_row_h = 18.0f;
inline int g_chat_sug_vis_count = 0;
inline bool g_show_f3 = false; // Vanilla: debug overlay hidden by default (toggle with F3)
enum class MenuPage { TITLE, PAUSE, OPTIONS, SERVER_LIST, VIDEO, CONFIG, DIRECT_CONNECT, ADD_EDIT_SERVER, SINGLEPLAYER, CREATE_WORLD };
inline bool g_menu_open = false;
inline MenuPage g_menu_page = MenuPage::TITLE;
inline MenuPage g_options_return_page = MenuPage::TITLE;
inline MenuPage g_server_return_page = MenuPage::TITLE;
inline MenuPage g_config_return_page = MenuPage::OPTIONS;
inline MenuPage g_sp_return_page = MenuPage::TITLE;
inline int g_dragging_slider = 0; // 0: none, 1: Max FPS, 2: Render Distance, 3: FOV
inline bool g_fullscreen = false;
#ifdef _WIN32
inline WINDOWPLACEMENT g_wp_prev = { sizeof(g_wp_prev) };
#endif
inline bool g_inventory_open = false;
inline MeteorSystem g_meteor;
inline bool g_test_util_ui_flag = false;
inline bool g_test_meteor_gui_flag = false;
inline bool g_test_meteor_tabs_flag = false;
inline bool g_test_open_pos_flag = false;
inline int g_test_open_x = 0, g_test_open_y = 0, g_test_open_z = 0;
inline std::string g_test_meteor_settings_id;
inline bool g_test_meteor_esp_flag = false;
inline bool g_test_meteor_xray_flag = false;
inline bool g_test_manual_mine_flag = false;
inline bool g_test_pause_flag = false;
inline bool g_test_options_flag = false;
inline bool g_test_recipe_book_flag = false;
inline bool g_test_recipe_open_inv_flag = false;
inline bool g_test_recipe_search_flag = false;
inline std::string g_test_recipe_search_text;
inline std::string g_test_recipe_craft_name;
inline bool g_test_recipe_craft_flag = false;
inline std::string g_test_recipe_out_prefix = "rb_test";
inline bool g_test_creative_flag = false;
inline bool g_test_f5_f3_flag = false;
inline bool g_test_gm_switcher_flag = false;
inline bool g_test_pause_quit_flag = false;
inline bool g_test_item_arc_flag = false;
inline bool g_test_combat_feel_flag = false;
inline bool g_test_night_break_flag = false;
inline bool g_test_visual_fixes_flag = false;
inline bool g_test_use_items_flag = false;
inline bool g_test_polish11_flag = false;
inline bool g_test_hurt_hands_flag = false;
inline bool g_test_title_flag = false;
inline bool g_allow_app_exit = false;
inline int g_camera_mode = 0;            // 0=first person, 1=third person back, 2=third person front
inline bool g_hide_hud = false;          // F1
inline bool g_show_chunk_borders = false;// F3+G
inline bool g_show_hitboxes = false;     // F3+B
inline bool g_advanced_tooltips = false; // F3+H
inline bool g_f3_held = false;
inline bool g_f3_chord_used = false;
inline bool g_gm_switcher_open = false;  // F3+F4
inline int g_gm_switcher_sel = 1;
inline int g_gm_switcher_prev = 0;
inline uint64_t g_last_space_press_ms = 0;
inline RbRect g_inv_panel_rect;
inline bool g_test_sky_clouds_flag = false;
inline bool g_test_chat_suggest_flag = false;
inline std::string g_test_chat_suggest_text;
inline bool g_test_flight_flag = false;
inline bool g_test_water_swim_flag = false;
inline bool g_test_mob_dodge_flag = false;
inline bool g_test_baritone_has_goal = false;
inline bool g_test_baritone_xz_only = false;
inline int g_test_bar_gx = 0, g_test_bar_gy = -60, g_test_bar_gz = 0;
inline bool g_test_baritone_break_flag = false;
inline bool g_test_baritone_place_flag = false;
inline bool g_test_freecam_pick_flag = false;
inline bool g_test_altoclef_flag = false;
inline bool g_test_altoclef_shelter_flag = false;
inline bool g_test_altoclef_get_flag = false;
inline std::string g_test_altoclef_get_item;
inline int g_test_altoclef_get_count = 1;
inline bool g_eat_by_auto = false;
inline int g_auto_eat_prev_slot = -1;
inline int g_auto_weapon_prev_slot = -1;
inline float g_anim_time = 0.0f;
inline double g_horiz_bps = 0.0;


inline bool g_headless_mode = false;
inline GLuint g_headless_fbo = 0;
inline GLuint g_headless_color_tex = 0;
inline GLuint g_headless_depth_rb = 0;

inline void apply_vsync() {
    gl_set_swap_interval((g_settings.vsync && !g_headless_mode) ? 1 : 0);
}

#ifdef _WIN32
inline void apply_dwm_window_chrome(HWND hwnd, bool rounded) {
    if (!hwnd || g_headless_mode) return;
    static HMODULE s_dwm = LoadLibraryW(L"dwmapi.dll");
    if (!s_dwm) return;
    using SetAttrFn = HRESULT (WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static auto pSetAttr = (SetAttrFn)GetProcAddress(s_dwm, "DwmSetWindowAttribute");
    if (pSetAttr) {
        BOOL dark = FALSE; // Light/white native Win11 title bar with soft light shadow
        pSetAttr(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        UINT corner = rounded ? 2u /* DWMWCP_ROUND */ : 1u /* DWMWCP_DONOTROUND */;
        pSetAttr(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
        COLORREF border = 0xFFFFFFFFu /* DWMWA_COLOR_DEFAULT */;
        pSetAttr(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    }
}
#endif

inline void toggle_fullscreen() {
    if (g_headless_mode) return;
#ifdef _WIN32
    if (!g_fullscreen) {
        MONITORINFO mi = { sizeof(mi) };
        if (GetWindowPlacement(g_hwnd, &g_wp_prev) &&
            GetMonitorInfo(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLong(g_hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            SetWindowPos(g_hwnd, HWND_TOP,
                         mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            g_fullscreen = true;
            apply_dwm_window_chrome(g_hwnd, false);
        }
    } else {
        SetWindowLong(g_hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPlacement(g_hwnd, &g_wp_prev);
        SetWindowPos(g_hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_fullscreen = false;
        apply_dwm_window_chrome(g_hwnd, !IsZoomed(g_hwnd));
    }
#elif !defined(__ANDROID__)
    mc_plat::linux_toggle_fullscreen();
#endif
}

struct MenuLayout {
    float cx, cy;
    float s;          // UI scale factor (1.0 at 720p, 1.5 at 1080p, 2.0 at 1440p)
    float txt_s;      // Text scale
    float col_w;      // Width of each column button/slider
    float gap;        // Horizontal gap between columns
    float full_w;     // Total width across both columns
    float left_x;     // X of left column
    float right_x;    // X of right column
    float btn_h;      // Height of button/slider
    float tab_h;      // Height of tab button
    float tab_y;      // Y of top tab buttons
    float sec1_y;     // Y of "显示" / form top
    float row1_y;     // Y of Row 1
    float row2_y;     // Y of Row 2
    float sec2_y;     // Y of "画面与光影" section header
    float row3_y;     // Y of Row 3
    float row4_y;     // Y of Row 4
    float row5_y;     // Y of Row 5
    float done_w;     // Width of bottom "完成" button
    float done_x;     // X of bottom "完成" button
    float done_y;     // Y of bottom "完成" button
    float hdr_h;      // Top header bar height
    float ftr_h;      // Bottom footer bar height
    float ftr_y;      // Bottom footer bar top Y
    float list_y;     // Scrollable server list top Y
    float list_h;     // Scrollable server list height
};

inline MenuLayout get_menu_layout() {
    MenuLayout L{};
    L.cx = std::floor(g_win_w * 0.5f);
    L.cy = std::floor(g_win_h * 0.5f);
    L.s = std::max(1.0f, (float)g_win_h / 720.0f);
    L.txt_s = std::clamp(std::round(2.0f * L.s), 2.0f, 4.0f); // crisp integer Vanilla font scale (2 at 720p, 3 at 1080p, 4 at 1440p)

    L.col_w = std::floor(std::min(430.0f * L.s, g_win_w * 0.44f));
    L.gap = std::floor(20.0f * L.s);
    L.full_w = L.col_w * 2.0f + L.gap;
    L.left_x = std::floor(L.cx - L.full_w * 0.5f);
    L.right_x = L.left_x + L.col_w + L.gap;
    L.btn_h = std::floor(44.0f * L.s);
    L.tab_h = std::floor(40.0f * L.s);

    L.hdr_h = std::floor(58.0f * L.s);
    L.ftr_h = (g_menu_page == MenuPage::SERVER_LIST || g_menu_page == MenuPage::SINGLEPLAYER) ? std::floor(110.0f * L.s) : std::floor(68.0f * L.s);
    L.ftr_y = (float)g_win_h - L.ftr_h;

    // Clean Vanilla subpage geometry (no crowded top tabs)
    float row_step = std::floor(52.0f * L.s);
    L.tab_y  = L.hdr_h + std::floor(10.0f * L.s);
    L.sec1_y = L.hdr_h + std::floor(18.0f * L.s);
    L.row1_y = L.sec1_y + std::floor(30.0f * L.s);
    L.row2_y = L.row1_y + row_step;
    L.sec2_y = L.row2_y + L.btn_h + std::floor(16.0f * L.s);
    L.row3_y = L.sec2_y + std::floor(30.0f * L.s);
    L.row4_y = L.row3_y + row_step;
    L.row5_y = L.row4_y + row_step;

    L.list_y = L.hdr_h + std::floor(12.0f * L.s);
    L.list_h = std::max(80.0f, L.ftr_y - L.list_y - std::floor(12.0f * L.s));

    L.done_w = std::floor(440.0f * L.s);
    L.done_x = std::floor(L.cx - L.done_w * 0.5f);
    L.done_y = L.ftr_y + std::floor((L.ftr_h - L.btn_h) * 0.5f);

    // On Android, lift form inputs dynamically above the soft keyboard and apply user drag scroll
    int ime_in = g_android_ime_inset.load();
    if (g_touch_mode && ime_in > 0 &&
        (g_menu_page == MenuPage::DIRECT_CONNECT || g_menu_page == MenuPage::ADD_EDIT_SERVER ||
         g_menu_page == MenuPage::CONFIG || g_menu_page == MenuPage::CREATE_WORLD)) {
        float ime_lift = (float)std::clamp(ime_in, 0, std::max(0, g_win_h - 48));
        float max_vis_y = (float)g_win_h - ime_lift - 10.0f * L.s;
        float focus_bot = L.row2_y + L.btn_h;
        if (g_focused_field == 1) focus_bot = L.row1_y + L.btn_h;
        else if (g_focused_field == 2) focus_bot = L.row2_y + L.btn_h;
        else if (g_focused_field == 3) focus_bot = L.row3_y + L.btn_h;
        else if (g_focused_field == 4) focus_bot = L.row4_y + L.btn_h;
        if (g_menu_page == MenuPage::CREATE_WORLD) {
            focus_bot = L.hdr_h + std::floor(98.0f * L.s) + L.btn_h;
        }
        float shift = std::min(0.0f, max_vis_y - focus_bot) + g_android_ime_scroll_y;
        shift = std::clamp(shift, -(float)g_win_h + 48.0f, 40.0f * L.s);
        L.hdr_h  += shift;
        L.tab_y  += shift;
        L.sec1_y += shift;
        L.row1_y += shift;
        L.row2_y += shift;
        L.sec2_y += shift;
        L.row3_y += shift;
        L.row4_y += shift;
        L.row5_y += shift;
    }
    return L;
}

inline int g_gui_scale_override = 0;
inline bool g_hide_meteor_hud = false;

// Vanilla "Auto" GUI scale (Window.calculateScale): largest integer s with width/s >= 320 and height/s >= 240
inline float get_gui_scale() {
    int target = (g_gui_scale_override > 0) ? g_gui_scale_override : g_settings.gui_scale;
    int s = 1;
    while (s != target && s < g_win_w && s < g_win_h &&
           g_win_w / (s + 1) >= 320 && g_win_h / (s + 1) >= 240) {
        s++;
    }
    if (target == 0 && g_win_h <= 1440 && s > 5) s = 5;
    return (float)std::max(1, s);
}

inline void update_slider_from_mouse(int slider_id, int mx) {
    MenuLayout L = get_menu_layout();
    float sx = (g_menu_page == MenuPage::OPTIONS && slider_id == 1) ? L.right_x : L.left_x;
    float sw = L.col_w;
    float bw = std::max(2.0f, std::floor(L.btn_h / 18.0f));
    float thumb_w = std::max(16.0f, std::floor(L.btn_h * 0.40f));
    float ratio = ((float)mx - (sx + bw + thumb_w * 0.5f)) / (sw - 2.0f * bw - thumb_w);
    ratio = std::max(0.0f, std::min(1.0f, ratio));
    if (slider_id == 1) {
        g_settings.set_fps_from_ratio(ratio);
    } else if (slider_id == 2) {
        g_settings.set_dist_from_ratio(ratio);
    } else if (slider_id == 3) {
        g_settings.set_fov_from_ratio(ratio);
    }
}

inline void limit_framerate(const std::chrono::high_resolution_clock::time_point& frame_start) {
    int eff_fps = g_headless_mode ? ((g_settings.max_fps > 0 && g_settings.max_fps < 60) ? g_settings.max_fps : 60)
                                  : g_settings.max_fps;
    if (eff_fps <= 0) return; // 0 is unlimited
    double target_sec = 1.0 / (double)eff_fps;
    while (true) {
        auto now = std::chrono::high_resolution_clock::now();
        double elapsed = std::chrono::duration<double>(now - frame_start).count();
        double rem = target_sec - elapsed;
        if (rem <= 0.0) break;
        if (rem > 0.0025) {
            uint32_t ms = (uint32_t)((rem - 0.0020) * 1000.0);
            if (ms > 0) mc_plat::sleep_ms(ms);
        } else {
            mc_plat::cpu_pause();
        }
    }
}

inline World g_world;
inline BlockData g_blockdata;
inline ChunkMesher g_mesher;
inline AsyncMesherPool g_mesh_pool;
inline UIRenderer g_ui;
inline SelectionRenderer g_sel_renderer;
inline SkinManager g_skin_mgr;
inline ServerPinger g_pinger;
inline EntityRenderer g_entity_renderer;
inline SignTextRenderer g_sign_renderer;
inline Player g_player;
inline std::atomic<int> g_selected_slot_atomic{0};
inline NetClient g_client(&g_world);
inline FreecamState g_freecam;
inline BaritonePathfinder g_baritone;
inline MobPredictor g_mob_predictor;
inline AltoClefBrain g_altoclef;
inline RecipeBookState g_recipe_book;
inline CreativeInventoryState g_creative_inv;
inline EmbeddedServerManager g_embedded_srv;
inline std::vector<EmbeddedServerManager::WorldEntry> g_sp_worlds;
inline int g_sp_selected = 0;
inline int g_sp_scroll = 0;
inline int g_last_sp_click_idx = -1;
inline uint64_t g_last_sp_click_ms = 0;
inline std::string g_sp_new_name = "New World";
inline std::string g_sp_new_seed;
inline SingleplayerWorldOptions g_sp_new_opts;
inline int g_sp_create_tab = 0; // 0=Game, 1=World, 2=GameRules
inline uint64_t g_sp_seed_copied_until_ms = 0;
inline int g_sp_delete_confirm_idx = -1;
inline bool g_sp_delete_modal_open = false;
inline std::string g_sp_status_msg;
inline std::vector<uint8_t> g_sp_pending_icon_rgba;
inline bool g_sp_capture_icon_now = false;
inline bool g_sp_icon_captured_once = false;
inline std::unordered_map<std::string, GLuint> g_sp_world_icon_tex;
inline bool g_test_singleplayer_flag = false;
inline bool g_test_create_world_flag = false;
inline bool g_test_superflat_flag = false;
inline bool g_test_loading_flag = false;

struct WorldLoadingState {
    bool active = false;
    bool is_singleplayer = false;
    bool is_saving = false;
    bool connect_started = false;
    std::string title_zh;
    std::string detail_zh;
    double start_t = 0.0;
    double spawned_t = -1.0;
    float smooth_pct = 0.0f;

    std::atomic<int> sp_boot_state{0}; // 0=idle, 1=booting, 2=ready, 3=error
    std::atomic<int> sp_stop_state{0}; // 0=idle, 1=saving, 2=done
    std::atomic<int> sp_ready_port{0};
    std::mutex sp_mtx;
    std::string sp_boot_err;
    std::string sp_user;
    std::thread sp_boot_thread;
    std::thread sp_stop_thread;

    float cancel_x = 0, cancel_y = 0, cancel_w = 0, cancel_h = 0;

    void join_boot_thread() {
        if (sp_boot_thread.joinable()) sp_boot_thread.join();
    }
    void join_stop_thread() {
        if (sp_stop_thread.joinable()) sp_stop_thread.join();
    }
    void begin_singleplayer(const std::string& wname, const std::string& user) {
        join_boot_thread();
        join_stop_thread();
        active = true;
        is_singleplayer = true;
        is_saving = false;
        connect_started = false;
        title_zh = u8"正在生成世界地形...";
        detail_zh = wname;
        start_t = NetClient::monotonic_now_sec();
        spawned_t = -1.0;
        smooth_pct = 0.0f;
        sp_ready_port.store(0);
        {
            std::lock_guard<std::mutex> lk(sp_mtx);
            sp_boot_err.clear();
            sp_user = user;
        }
        sp_boot_state.store(1);
        sp_stop_state.store(0);
    }
    void begin_saving_world(const std::string& wname) {
        join_boot_thread();
        join_stop_thread();
        active = true;
        is_singleplayer = true;
        is_saving = true;
        connect_started = false;
        title_zh = u8"正在保存世界...";
        detail_zh = wname;
        start_t = NetClient::monotonic_now_sec();
        spawned_t = -1.0;
        smooth_pct = 12.0f;
        sp_boot_state.store(0);
        sp_stop_state.store(1);
    }
    void begin_multiplayer(const std::string& addr) {
        join_boot_thread();
        join_stop_thread();
        active = true;
        is_singleplayer = false;
        is_saving = false;
        connect_started = true;
        title_zh = u8"正在连接服务器...";
        detail_zh = addr;
        start_t = NetClient::monotonic_now_sec();
        spawned_t = -1.0;
        smooth_pct = 0.0f;
        sp_boot_state.store(0);
        sp_stop_state.store(0);
    }
    void finish() {
        join_boot_thread();
        join_stop_thread();
        active = false;
        is_saving = false;
        connect_started = false;
        spawned_t = -1.0;
        smooth_pct = 0.0f;
        sp_boot_state.store(0);
        sp_stop_state.store(0);
    }
};
inline WorldLoadingState g_world_loading;

struct UiSlot {
    int slot_id = 0;
    float x = 0, y = 0, w = 0, h = 0;
    int container_id = 0;
};
inline std::vector<UiSlot> g_ui_slots;
inline SlotItem g_cursor_item;

inline GLuint g_tex_inventory = 0;
inline GLuint g_tex_crafting = 0;
inline GLuint g_tex_furnace = 0;
inline GLuint g_tex_blast_furnace = 0;
inline GLuint g_tex_smoker = 0;
inline GLuint g_tex_generic_54 = 0;
inline GLuint g_tex_furnace_lit = 0;
inline GLuint g_tex_furnace_burn = 0;
inline GLuint g_tex_slot_helmet = 0;
inline GLuint g_tex_slot_chestplate = 0;
inline GLuint g_tex_slot_leggings = 0;
inline GLuint g_tex_slot_boots = 0;
inline GLuint g_tex_slot_shield = 0;
inline GLuint g_tex_hotbar = 0;
inline GLuint g_tex_hotbar_selection = 0;
inline GLuint g_tex_crosshair = 0;
inline GLuint g_tex_heart_container = 0;
inline GLuint g_tex_heart_full = 0;
inline GLuint g_tex_heart_half = 0;
inline GLuint g_tex_food_empty = 0;
inline GLuint g_tex_food_full = 0;
inline GLuint g_tex_food_half = 0;
inline GLuint g_tex_xp_bg = 0, g_tex_xp_fill = 0;
inline GLuint g_tex_hud_armor_empty = 0, g_tex_hud_armor_half = 0, g_tex_hud_armor_full = 0;
inline GLuint g_tex_hud_air = 0, g_tex_hud_air_bursting = 0, g_tex_hud_air_empty = 0;
inline GLuint g_tex_hud_offhand_left = 0;
inline GLuint g_tex_item_shield = 0;
inline GLuint g_tex_item_compass = 0;
inline GLuint g_tex_item_crossbow = 0;
inline GLuint g_tex_item_clock = 0;
inline GLuint g_tex_item_recovery_compass = 0;
inline GLuint g_tex_item_banner_cloth = 0;
inline GLuint g_tex_recipe_book = 0;
inline GLuint g_tex_recipe_book_hl = 0;
inline GLuint g_tex_rb_bg = 0;
inline GLuint g_tex_rb_tab = 0, g_tex_rb_tab_sel = 0;
inline GLuint g_tex_rb_filter_off = 0, g_tex_rb_filter_off_hl = 0;
inline GLuint g_tex_rb_filter_on = 0, g_tex_rb_filter_on_hl = 0;
inline GLuint g_tex_rb_furn_filter_off = 0, g_tex_rb_furn_filter_off_hl = 0;
inline GLuint g_tex_rb_furn_filter_on = 0, g_tex_rb_furn_filter_on_hl = 0;
inline GLuint g_tex_rb_slot_ok = 0, g_tex_rb_slot_no = 0;
inline GLuint g_tex_rb_slot_many_ok = 0, g_tex_rb_slot_many_no = 0, g_tex_rb_overlay_bg = 0;
inline GLuint g_tex_rb_page_prev = 0, g_tex_rb_page_prev_hl = 0;
inline GLuint g_tex_rb_page_next = 0, g_tex_rb_page_next_hl = 0;
inline GLuint g_tex_cr_tab_items = 0, g_tex_cr_tab_search = 0, g_tex_cr_tab_inv = 0;
inline GLuint g_tex_cr_scroller = 0, g_tex_cr_scroller_dis = 0;
inline GLuint g_tex_cr_ts[3] = {0}, g_tex_cr_tu[3] = {0}, g_tex_cr_bs[3] = {0}, g_tex_cr_bu[3] = {0};
inline GLuint g_tex_gm_bg = 0, g_tex_gm_slot = 0, g_tex_gm_sel = 0;
inline float g_hurt_tilt_timer = 0.0f;
inline float g_prev_hud_hp = 20.0f;
inline float g_hp_flash_timer = 0.0f;
inline float g_held_name_timer = 0.0f;
inline std::string g_held_name_text;
inline float g_smooth_eye_h = 1.62f;
inline float g_ui_anim_time = 0.0f;
inline GLuint g_tex_btn = 0, g_tex_btn_hl = 0, g_tex_btn_dis = 0;
inline GLuint g_tex_slider = 0, g_tex_slider_hl = 0, g_tex_handle = 0, g_tex_handle_hl = 0;
inline GLuint g_tex_header_sep = 0, g_tex_footer_sep = 0;
inline GLuint g_tex_unknown_srv = 0, g_tex_srv_join = 0, g_tex_srv_join_hl = 0;
inline GLuint g_tex_ping_unreach = 0, g_tex_panorama = 0;
inline GLuint g_tex_title_logo = 0, g_tex_title_edition = 0;
inline PanoramaRenderer g_panorama;
inline std::string g_title_splash = "Also try Terraria!";
inline GLuint g_tex_ping[5] = {0}, g_tex_pinging[5] = {0};


inline bool g_is_eating = false;
inline bool g_is_using_item = false;
inline float g_eat_timer = 0.0f;
inline int g_eat_item_id = 0;
inline int g_eat_slot = -1;


inline std::string g_target_host = "127.0.0.1";
inline int g_target_port = 25565;
inline std::string g_target_user = "Steve";

inline size_t g_field_cursor = std::string::npos; // byte offset in active_input_field() (npos = end)
inline size_t g_field_scroll = 0;                 // horizontal scroll byte offset
inline int g_mouse_cur_x = 0;
inline int g_mouse_cur_y = 0;

// ---- Persistent startup config (mc_client.ini) & multiplayer server list (servers_native.txt) ----
inline ClientConfig g_client_cfg;
inline std::string g_active_login_cmd;
inline bool g_auto_login_sent = false;
inline float g_spawned_elapsed = 0.0f;

inline int g_selected_server = 0;
inline int g_server_scroll = 0;
inline int g_last_srv_click_idx = -1;
inline uint64_t g_last_srv_click_ms = 0;

inline int g_editing_server_idx = -1; // -1: add, >=0: edit index
inline std::string g_form_name;
inline std::string g_form_address;
inline std::string g_form_user;
inline std::string g_form_login_cmd;

inline std::string g_cfg_form_server;
inline std::string g_cfg_form_user;
inline std::string g_cfg_form_login_cmd;
inline std::string g_cfg_save_msg;
inline float g_cfg_save_msg_timer = 0.0f;

inline std::string exe_dir() {
    return mc_plat::exe_dir();
}

namespace mc_plat {
inline void request_quit() {
    g_app_quit_requested = true;
#ifdef _WIN32
    PostQuitMessage(0);
#elif defined(__ANDROID__)
    android_finish_activity();
#endif
}
inline bool is_window_focused() {
#ifdef _WIN32
    return !g_headless_mode && (GetForegroundWindow() == g_hwnd);
#else
    return !g_headless_mode && g_win_focused;
#endif
}
inline bool is_key_down(int vk) {
    if (vk <= 0 || vk >= 256) return false;
#ifdef _WIN32
    return g_keys[vk] || (is_window_focused() && ((GetAsyncKeyState(vk) & 0x8000) != 0));
#else
    return g_keys[vk];
#endif
}
inline bool is_mod_down(int vk) {
#ifdef _WIN32
    return !g_headless_mode && ((GetKeyState(vk) & 0x8000) != 0);
#else
    if (vk == VK_CONTROL) return g_keys[VK_CONTROL] || g_keys[VK_LCONTROL] || g_keys[VK_RCONTROL];
    if (vk == VK_SHIFT) return g_keys[VK_SHIFT] || g_keys[VK_LSHIFT] || g_keys[VK_RSHIFT];
    if (vk == VK_MENU) return g_keys[VK_MENU] || g_keys[VK_LMENU] || g_keys[VK_RMENU];
    return (vk > 0 && vk < 256) ? g_keys[vk] : false;
#endif
}
} // namespace mc_plat

inline void sync_config_form_from_cfg() {
    g_cfg_form_server = g_client_cfg.last_server;
    g_cfg_form_user = g_client_cfg.last_user;
    g_cfg_form_login_cmd = g_client_cfg.last_login_cmd;
}

inline bool g_gameplay_assets_ready = false;
void ensure_gameplay_assets_ready();
void lock_mouse(bool lock);
void save_screenshot_bmp(const char* filename);
void append_utf8(std::string& s, uint32_t cp);
void pop_utf8(std::string& s);
void connect_to_server(const std::string& addr, const std::string& user,
                              const std::string& login_cmd, bool persist_last = true);
enum class EntKind { PLAYER, HOSTILE, PASSIVE, ITEM, OTHER };
EntKind classify_entity(const Entity& e);
int find_best_tool_slot(const std::string& bn);

inline bool has_active_session() {
    int st = g_client.state.load();
    return st != NetClient::IDLE && st != NetClient::DISCONNECTED;
}

inline bool is_player_dead() {
    return g_client.gameMode.load() != -1 && g_client.health.load() <= 0.0f && g_client.state.load() == NetClient::PLAY;
}

struct DeathScreenState {
    bool active = false;
    double elapsed_sec = 0.0;
    bool confirm_quit = false;
    double confirm_elapsed_sec = 0.0;
};
inline DeathScreenState g_death_screen;
inline bool g_test_death_flag = false;


inline size_t chat_prev_utf8(const std::string& s, size_t pos) {
    if (pos == 0) return 0;
    pos = std::min(pos, s.size());
    do { pos--; } while (pos > 0 && ((unsigned char)s[pos] & 0xC0) == 0x80);
    return pos;
}

inline size_t chat_next_utf8(const std::string& s, size_t pos) {
    if (pos >= s.size()) return s.size();
    unsigned char c = (unsigned char)s[pos];
    size_t step = (c < 0x80) ? 1 : ((c >> 5) == 6 ? 2 : ((c >> 4) == 14 ? 3 : ((c >> 3) == 30 ? 4 : 1)));
    return std::min(s.size(), pos + step);
}

inline void chat_insert_utf8(std::string& s, size_t& cursor, const std::string& ins) {
    cursor = std::min(cursor, s.size());
    s.insert(cursor, ins);
    cursor += ins.size();
}

inline size_t utf16_offset_to_byte(const std::string& s, int u16_off) {
    if (u16_off <= 0) return 0;
    int u16 = 0;
    size_t i = 0;
    while (i < s.size() && u16 < u16_off) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp = c; size_t len = 1;
        if (c >= 0x80) {
            if ((c >> 5) == 6) { cp = c & 0x1F; len = 2; }
            else if ((c >> 4) == 14) { cp = c & 0x0F; len = 3; }
            else if ((c >> 3) == 30) { cp = c & 0x07; len = 4; }
            for (size_t k = 1; k < len && i + k < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        }
        i = std::min(s.size(), i + len);
        u16 += (cp >= 0x10000) ? 2 : 1;
    }
    return i;
}

inline void refresh_chat_suggestions(bool request_server, bool immediate_server = false) {
    g_chat_cursor = std::min(g_chat_cursor, g_chat_input.size());
    std::string prefix = g_chat_input.substr(0, g_chat_cursor);
    size_t sp = prefix.find_last_of(' ');
    size_t tok_start = (sp == std::string::npos) ? 0 : sp + 1;
    std::string base = prefix.substr(0, tok_start);
    std::string tok = prefix.substr(tok_start);

    auto lower = [](std::string s) {
        for (auto& c : s) c = (char)tolower((unsigned char)c);
        return s;
    };
    std::string lt = lower(tok);
    auto match_push = [&](std::vector<NetClient::CommandSuggestion>& dst, const std::string& cand, const std::string& tip = "") {
        if (cand.size() < tok.size()) return;
        if (lower(cand.substr(0, tok.size())) != lt) return;
        for (const auto& existing : dst) {
            if (existing.text == cand) return;
        }
        dst.push_back({cand, tip});
    };

    g_chat_sug_usage.clear();
    g_chat_sug_start = (int)tok_start;
    g_chat_sug_len = (int)tok.size();
    g_chat_sug_scroll = 0;

    if (prefix.empty()) {
        g_chat_sug_items.clear();
        g_chat_sug_sel = -1;
        g_chat_sug_popup_open = false;
        g_chat_sug_need_fetch = false;
        return;
    }

    if (prefix[0] == '#') {
        std::vector<NetClient::CommandSuggestion> list;
        if (tok_start == 0) {
            static const struct { const char* c; const char* tip; } kHash[] = {
                {"#goto", u8"<x> [y] <z> 自动寻路到坐标"},
                {"#get", u8"<item> [count] 自动获取物品"},
                {"#alto", u8"get|tree|food|shelter|stop"},
                {"#survive", u8"自动生存寻路模式"},
                {"#stop", u8"停止当前寻路/任务"},
                {"#pause", u8"暂停当前 Baritone 寻路"},
                {"#resume", u8"继续当前 Baritone 寻路"},
                {"#record", u8"录制/回放动作"},
                {"#freecam", u8"切换灵魂出窍"},
                {"#set", u8"<break|place|parkour|sprint|avoid_mobs|avoid_hazards> <true|false>"},
                {"#help", u8"查看命令帮助"},
            };
            for (const auto& h : kHash) match_push(list, h.c, h.tip);
            g_chat_sug_usage = u8"Baritone / AltoClef 本地指令";
        } else {
            if (base == "#get " || base == "#alto get " || base == "#alto tree ") {
                for (const auto& e : altoclef_cat::all()) match_push(list, e.name);
                for (const auto& a : altoclef_cat::aliases()) match_push(list, a.first);
                g_chat_sug_usage = u8"#get <物品名> [数量]";
            } else if (base == "#alto ") {
                for (const char* s : {"get", "tree", "food", "shelter", "stop"}) match_push(list, s);
                g_chat_sug_usage = u8"#alto <get|tree|food|shelter|stop>";
            } else if (base == "#set ") {
                for (const char* s : {"break", "place", "parkour", "sprint", "avoid_mobs", "avoid_hazards"}) match_push(list, s);
                g_chat_sug_usage = u8"#set <选项> <true|false>";
            } else if (base.rfind("#set ", 0) == 0) {
                for (const char* s : {"true", "false"}) match_push(list, s);
                g_chat_sug_usage = u8"<true|false>";
            } else if (base == "#goto ") {
                g_chat_sug_usage = u8"#goto <x> <z> 或 #goto <x> <y> <z>";
            }
        }
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.text < b.text; });
        g_chat_sug_items = std::move(list);
        g_chat_sug_sel = g_chat_sug_items.empty() ? -1 : 0;
        g_chat_sug_popup_open = !g_chat_sug_items.empty() || !g_chat_sug_usage.empty();
        g_chat_sug_need_fetch = false;
        return;
    }

    if (prefix[0] == '/') {
        std::vector<NetClient::CommandSuggestion> list;
        if (tok_start == 0) {
            std::vector<std::string> roots;
            {
                std::lock_guard<std::mutex> l(g_client.suggestMtx);
                roots = g_client.server_root_commands;
            }
            if (!roots.empty()) {
                for (const auto& c : roots) match_push(list, c);
            } else {
                static const char* slash_cmds[] = {
                    "/help", "/tp", "/teleport", "/gamemode", "/give", "/time", "/weather", "/kill", "/say", "/msg", "/tell",
                    "/me", "/home", "/sethome", "/spawn", "/back", "/tpa", "/tpaccept", "/tpdeny", "/list", "/seed",
                    "/clear", "/effect", "/enchant", "/difficulty", "/gamerule", "/setblock", "/fill", "/summon",
                    "/xp", "/experience", "/kick", "/ban", "/pardon", "/op", "/deop", "/whitelist", "/login", "/register",
                    "/l", "/reg", "/changepassword", "/trigger", "/title", "/scoreboard", "/locate", "/playsound", "/stop"
                };
                for (const char* c : slash_cmds) match_push(list, c);
            }
            std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.text < b.text; });
            g_chat_sug_items = std::move(list);
            g_chat_sug_sel = g_chat_sug_items.empty() ? -1 : 0;
            g_chat_sug_popup_open = !g_chat_sug_items.empty();
        } else {
            // Keep existing items only if they still match prefix, while awaiting fresh server reply
            if (!g_chat_sug_items.empty()) {
                for (const auto& it : g_chat_sug_items) match_push(list, it.text, it.tooltip);
            }
            if (list.empty() && !tok.empty()) {
                std::vector<std::string> nm = g_client.get_player_names();
                std::sort(nm.begin(), nm.end());
                for (const auto& n : nm) match_push(list, n);
            }
            g_chat_sug_items = std::move(list);
            g_chat_sug_sel = g_chat_sug_items.empty() ? -1 : 0;
            g_chat_sug_popup_open = !g_chat_sug_items.empty();
        }

        if (request_server && g_client.playing()) {
            if (immediate_server) {
                g_chat_sug_req_id = g_client.send_command_suggestion(prefix);
                g_chat_sug_last_req_ms = mc_plat::ticks_ms();
                g_chat_sug_need_fetch = false;
            } else {
                g_chat_sug_need_fetch = true;
            }
        }
        return;
    }

    // Normal chat: complete online player names + server custom_chat_completions when typing a token
    if (!tok.empty() || immediate_server) {
        std::vector<NetClient::CommandSuggestion> list;
        std::vector<std::string> nm = g_client.get_player_names();
        std::sort(nm.begin(), nm.end());
        for (const auto& n : nm) match_push(list, n);
        {
            std::lock_guard<std::mutex> l(g_client.suggestMtx);
            for (const auto& c : g_client.custom_chat_completions) match_push(list, c);
        }
        g_chat_sug_items = std::move(list);
        g_chat_sug_sel = g_chat_sug_items.empty() ? -1 : 0;
        g_chat_sug_popup_open = !g_chat_sug_items.empty();
    } else {
        g_chat_sug_items.clear();
        g_chat_sug_sel = -1;
        g_chat_sug_popup_open = false;
    }
    g_chat_sug_need_fetch = false;
}

inline void poll_server_chat_suggestions() {
    if (!g_chat_open || !g_client.playing()) return;
    if (!g_chat_sug_root_prefetched) {
        g_chat_sug_root_prefetched = true;
        g_client.send_command_suggestion("/");
    }
    uint64_t now = mc_plat::ticks_ms();
    if (g_chat_sug_need_fetch && now - g_chat_sug_last_req_ms >= 40) {
        std::string prefix = g_chat_input.substr(0, std::min(g_chat_cursor, g_chat_input.size()));
        if (!prefix.empty() && prefix[0] == '/') {
            g_chat_sug_req_id = g_client.send_command_suggestion(prefix);
            g_chat_sug_last_req_ms = now;
        }
        g_chat_sug_need_fetch = false;
    }
    uint32_t ver = g_client.suggest_version.load();
    if (ver != g_chat_sug_seen_ver) {
        g_chat_sug_seen_ver = ver;
        std::string prefix = g_chat_input.substr(0, std::min(g_chat_cursor, g_chat_input.size()));
        if (!prefix.empty() && prefix[0] == '/') {
            std::vector<NetClient::CommandSuggestion> items;
            int r_start = 0, r_len = 0, r_id = -1;
            std::string r_q;
            {
                std::lock_guard<std::mutex> l(g_client.suggestMtx);
                r_id = g_client.suggest_resp_id;
                r_start = g_client.suggest_start;
                r_len = g_client.suggest_length;
                r_q = g_client.suggest_resp_query;
                items = g_client.server_suggestions;
            }
            if (r_id >= 0 && r_q == prefix) {
                size_t bs = utf16_offset_to_byte(g_chat_input, r_start);
                size_t be = utf16_offset_to_byte(g_chat_input, r_start + r_len);
                if (bs > g_chat_input.size()) bs = g_chat_input.size();
                if (be < bs) be = bs;
                if (be > g_chat_input.size()) be = g_chat_input.size();
                // For root '/' command token, display leading '/' in popup just like Vanilla
                if (bs == 1 && prefix.find(' ') == std::string::npos) {
                    bs = 0;
                    for (auto& it : items) {
                        if (it.text.empty() || it.text[0] != '/') it.text.insert(it.text.begin(), '/');
                    }
                }
                g_chat_sug_start = (int)bs;
                g_chat_sug_len = (int)(be - bs);
                g_chat_sug_items = std::move(items);
                g_chat_sug_sel = g_chat_sug_items.empty() ? -1 : 0;
                g_chat_sug_scroll = 0;
                g_chat_sug_popup_open = !g_chat_sug_items.empty();
            }
        }
    }
}

inline void apply_chat_suggestion(int idx) {
    if (idx < 0 || idx >= (int)g_chat_sug_items.size()) return;
    size_t bs = std::clamp((size_t)g_chat_sug_start, (size_t)0, g_chat_input.size());
    size_t bl = std::min((size_t)std::max(0, g_chat_sug_len), g_chat_input.size() - bs);
    const std::string& rep = g_chat_sug_items[idx].text;
    g_chat_input.replace(bs, bl, rep);
    g_chat_cursor = bs + rep.size();
    g_chat_tab_idx = -1;
    refresh_chat_suggestions(true, true);
}

// Legacy helper kept for compatibility
inline std::vector<std::string> chat_candidates(const std::string& input, bool allow_empty_token) {
    std::vector<std::string> out;
    size_t sp = input.find_last_of(' ');
    size_t start = (sp == std::string::npos) ? 0 : sp + 1;
    std::string base = input.substr(0, start);
    std::string tok = input.substr(start);
    if (tok.empty() && !allow_empty_token) return out;
    auto lower = [](std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; };
    std::string lt = lower(tok);
    auto add = [&](const std::string& cand) {
        if (cand.size() < tok.size()) return;
        if (lower(cand.substr(0, tok.size())) != lt) return;
        std::string full = base + cand;
        if (std::find(out.begin(), out.end(), full) == out.end()) out.push_back(full);
    };
    if (start == 0 && !tok.empty() && (tok[0] == '/' || tok[0] == '#')) {
        static const char* slash_cmds[] = {
            "/help", "/tp", "/teleport", "/gamemode", "/give", "/time", "/weather", "/kill", "/say", "/msg", "/tell",
            "/me", "/home", "/sethome", "/spawn", "/back", "/tpa", "/tpaccept", "/tpdeny", "/list", "/seed",
            "/clear", "/effect", "/enchant", "/difficulty", "/gamerule", "/setblock", "/fill", "/summon",
            "/xp", "/experience", "/kick", "/ban", "/pardon", "/op", "/deop", "/whitelist", "/login", "/register",
            "/l", "/reg", "/changepassword", "/trigger", "/title", "/scoreboard", "/locate", "/playsound", "/stop"
        };
        static const char* hash_cmds[] = {
            "#goto", "#get", "#alto", "#survive", "#stop", "#pause", "#resume", "#record", "#freecam", "#set", "#help"
        };
        if (tok[0] == '/') for (const char* c : slash_cmds) add(c);
        else for (const char* c : hash_cmds) add(c);
    } else if (base == "#get " || base == "#alto get " || base == "#alto tree ") {
        for (const auto& e : altoclef_cat::all()) add(e.name);
        for (const auto& a : altoclef_cat::aliases()) add(a.first);
    } else {
        std::vector<std::string> nm = g_client.get_player_names();
        std::sort(nm.begin(), nm.end());
        for (const auto& n : nm) add(n);
    }
    return out;
}

struct MeteorItemPickerState {
    static constexpr int SPECIAL_FOOD_SAT_ID = -1001;
    struct PickedEntry {
        int item_id = 0;
        std::string key;
        std::string zh;
        int qty = 1;
        bool is_food_sat = false;
    };

    bool open = false;
    CreativeInventoryState cr;
    std::vector<PickedEntry> queue;
    bool confirm_open = false;
    bool confirm_is_food_sat = false;
    int confirm_item_id = 0;
    std::string confirm_item_key;
    std::string confirm_item_zh;
    int confirm_qty = 1;
    std::string confirm_qty_str = "1";
    bool qty_focused = false;
    CrRect close_btn_rect;
    CrRect confirm_rect;
    CrRect qty_box_rect;
    CrRect adj_rects[4];    // -16/-20, -1/-5, +1/+5, +16/+20
    CrRect preset_rects[5]; // x1..x64 or +10..+120
    CrRect add_queue_rect;
    CrRect ok_rect;
    CrRect cancel_rect;
    CrRect queue_bar_rect;
    CrRect queue_run_rect;
    CrRect queue_clear_rect;
    CrRect queue_chip_rects[8];
    int queue_chip_count = 0;

    static int default_qty_for_item(const std::string& key) {
        auto has = [&](const char* sub) { return key.find(sub) != std::string::npos; };
        if (has("_pickaxe") || has("_axe") || has("_shovel") || has("_hoe") || has("_sword") ||
            has("_helmet") || has("_chestplate") || has("_leggings") || has("_boots") ||
            has("_horse_armor") || has("_bucket") || has("_boat") || has("_raft") || has("_bed") ||
            key == "shield" || key == "bow" || key == "crossbow" || key == "trident" ||
            key == "mace" || key == "shears" || key == "flint_and_steel" || key == "fishing_rod" ||
            key == "elytra" || key == "totem_of_undying" || key == "bucket" || key == "spyglass" ||
            key == "brush" || key == "compass" || key == "clock" || key == "crafting_table" ||
            key == "furnace" || key == "blast_furnace" || key == "smoker" || key == "anvil" ||
            key == "enchanting_table" || key == "brewing_stand" || key == "smithing_table" ||
            key == "stonecutter" || key == "loom" || key == "grindstone") {
            return 1;
        }
        return 16;
    }

    int find_in_queue(const std::string& key) const {
        for (size_t i = 0; i < queue.size(); i++) {
            if (queue[i].key == key) return (int)i;
        }
        return -1;
    }

    void add_or_update_queue(int item_id, const std::string& key, const std::string& zh, int qty, bool is_food_sat) {
        if (key.empty()) return;
        qty = std::clamp(qty, 1, 9999);
        int idx = find_in_queue(key);
        if (idx >= 0) {
            queue[idx].qty = qty;
            queue[idx].zh = zh;
            queue[idx].item_id = item_id;
            queue[idx].is_food_sat = is_food_sat;
        } else if (queue.size() < 16) {
            queue.push_back({item_id, key, zh, qty, is_food_sat});
        }
    }

    std::string build_get_command_from_queue() const {
        if (queue.empty()) return "";
        std::string cmd = "get ";
        for (size_t i = 0; i < queue.size(); i++) {
            if (i > 0) cmd += ", ";
            cmd += queue[i].key + " " + std::to_string(std::max(1, queue[i].qty));
        }
        return cmd;
    }

    std::string build_summary_zh_from_queue() const {
        std::string s;
        for (size_t i = 0; i < queue.size(); i++) {
            if (i > 0) s += (const char*)u8"、";
            if (queue[i].is_food_sat) {
                s += std::string((const char*)u8"饱和度 +") + std::to_string(queue[i].qty);
            } else {
                s += queue[i].zh + " x" + std::to_string(queue[i].qty);
            }
        }
        return s;
    }

    void open_confirm(int item_id, const std::string& key, const std::string& zh, bool is_food_sat = false) {
        confirm_open = true;
        confirm_is_food_sat = is_food_sat;
        confirm_item_id = item_id;
        confirm_item_key = key;
        confirm_item_zh = zh;
        int ex = find_in_queue(key);
        confirm_qty = (ex >= 0) ? queue[ex].qty : (is_food_sat ? 20 : default_qty_for_item(key));
        confirm_qty_str = std::to_string(confirm_qty);
        qty_focused = false;
        cr.dragging_scroll = false;
    }

    void set_qty(int q) {
        confirm_qty = std::clamp(q, 1, 9999);
        confirm_qty_str = std::to_string(confirm_qty);
    }

    void clear_confirm_hitboxes() {
        confirm_rect = {};
        qty_box_rect = {};
        for (int i = 0; i < 4; i++) adj_rects[i] = {};
        for (int i = 0; i < 5; i++) preset_rects[i] = {};
        add_queue_rect = {};
        ok_rect = {};
        cancel_rect = {};
    }

    void clear_queue_hitboxes() {
        queue_bar_rect = {};
        queue_run_rect = {};
        queue_clear_rect = {};
        for (int i = 0; i < 8; i++) queue_chip_rects[i] = {};
        queue_chip_count = 0;
    }

    void close_all() {
        open = false;
        confirm_open = false;
        confirm_is_food_sat = false;
        qty_focused = false;
        cr.dragging_scroll = false;
        close_btn_rect = {};
        clear_confirm_hitboxes();
        clear_queue_hitboxes();
    }
};
inline MeteorItemPickerState g_meteor_picker;

inline bool is_text_input_active() {
    return g_chat_open || (g_menu_open && g_focused_field != 0) ||
           (g_meteor.gui_open && !g_meteor_picker.open &&
            (g_meteor.search_focused || g_meteor.cmd_focused || g_meteor.bar_focus != 0)) ||
           (g_meteor.gui_open && g_meteor_picker.open &&
            ((g_meteor_picker.confirm_open && g_meteor_picker.qty_focused) ||
             (!g_meteor_picker.confirm_open && g_meteor_picker.cr.active_tab == CreativeInventoryState::TAB_SEARCH))) ||
           (g_inventory_open && g_recipe_book.open && g_recipe_book.search_focused) ||
           (g_inventory_open && g_client.gameMode == 1 && g_client.open_container_id.load() == 0 &&
            g_creative_inv.active_tab == CreativeInventoryState::TAB_SEARCH);
}

inline int g_chat_scroll_offset = 0;
inline float g_hand_swing = 0.0f;
inline float g_walk_dist = 0.0f, g_walk_bob = 0.0f;
inline int g_last_held_slot = -1, g_last_held_id = -1;
inline float g_equip_dip = 0.0f;
inline float g_main_hand_height = 1.0f;
inline float g_fov_mul = 1.0f;
inline bool g_lmb_down = false;
inline bool g_rmb_down = false;
inline float g_rmb_repeat_timer = 0.0f;
inline bool g_queued_lmb_click = false;
inline float g_attack_cd_elapsed = 10.0f;


struct MiningState {
    bool active = false;
    int bx = 0, by = 0, bz = 0, face = 1;
    int slot = -1;
    float progress = 0.0f;
    int swing_tick = 0;
    int finish_cooldown = 0;
};
inline MiningState g_mining;

inline float current_block_reach() {
    if (const auto* rm = g_meteor.find("reach")) {
        if (rm->enabled) return std::max(4.5f, rm->get_float("block_reach", 5.5f));
    }
    return (g_client.gameMode == 1) ? 5.0f : 4.5f;
}

inline float current_entity_reach() {
    if (const auto* rm = g_meteor.find("reach")) {
        if (rm->enabled) return std::max(3.0f, rm->get_float("entity_reach", 4.5f));
    }
    return (g_client.gameMode == 1) ? 5.0f : 3.0f;
}


inline int g_xray_burst_remesh = 0;
struct StorageEspTarget {
    int bx, by, bz;
    float r, g, b;
};
inline std::vector<StorageEspTarget> g_storage_esp_cache;
inline int g_storage_esp_tick_cd = 0;

