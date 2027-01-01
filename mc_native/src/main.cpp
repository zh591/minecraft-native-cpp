// Native C++ Minecraft 26.2 Client Entry Point & Frame Orchestrator
#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "automation_bridge.hpp"
#include "menu_ui.hpp"
#include "input_wndproc.hpp"
#include "game_tick.hpp"
#include "world_render.hpp"
#include "hud_and_inventory.hpp"
#include "touch_controls.hpp"

static bool init_headless_fbo(int w, int h) {
    if (!glGenFramebuffers || !glBindFramebuffer || !glFramebufferTexture2D ||
        !glGenRenderbuffers || !glBindRenderbuffer || !glRenderbufferStorage ||
        !glFramebufferRenderbuffer || !glCheckFramebufferStatus) {
        return false;
    }
    glGenFramebuffers(1, &g_headless_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_headless_fbo);

    glGenTextures(1, &g_headless_color_tex);
    glBindTexture(GL_TEXTURE_2D, g_headless_color_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_headless_color_tex, 0);

    glGenRenderbuffers(1, &g_headless_depth_rb);
    glBindRenderbuffer(GL_RENDERBUFFER, g_headless_depth_rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_headless_depth_rb);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        log_debug("[HEADLESS] Virtual FBO incomplete status=" + std::to_string((unsigned)status));
        return false;
    }
    glViewport(0, 0, w, h);
    return true;
}

static std::thread g_preload_thread;
static std::atomic<bool> g_cpu_preload_done{false};
static std::atomic<bool> g_cpu_preload_ok{false};
static BlockData g_staged_blockdata;
static ChunkMesher::PreloadedData g_staged_mesher_data;

static void start_bg_cpu_preload() {
    if (g_preload_thread.joinable()) return;
    g_preload_thread = std::thread([]() {
        log_debug("[MAIN] bg_cpu_preload_start");
        bool ok = g_staged_blockdata.load("mc_native/data");
        if (ok) {
            ChunkMesher::preload_cpu_data(g_staged_blockdata, g_staged_mesher_data);
        }
        g_cpu_preload_ok.store(ok);
        g_cpu_preload_done.store(true);
        log_debug(std::string("[MAIN] bg_cpu_preload_done ok=") + (ok ? "1" : "0"));
    });
}

void ensure_gameplay_assets_ready() {
    if (g_gameplay_assets_ready) return;
    if (g_preload_thread.joinable()) {
        g_preload_thread.join();
    }
    if (!g_cpu_preload_done.load()) {
        bool ok = g_staged_blockdata.load("mc_native/data");
        if (ok) ChunkMesher::preload_cpu_data(g_staged_blockdata, g_staged_mesher_data);
        g_cpu_preload_ok.store(ok);
        g_cpu_preload_done.store(true);
    }
    if (!g_cpu_preload_ok.load()) {
        log_debug("[MAIN] Failed g_blockdata.load!");
        if (!g_headless_mode) {
#ifdef _WIN32
            MessageBox(NULL, "Failed to load mc_native/data/blocks.bin or atlas.rgba!\nPlease run gen_data.py first.", "Error", MB_ICONERROR);
#else
            std::cerr << "Failed to load mc_native/data/blocks.bin or atlas.rgba! Please run gen_data.py first.\n";
#endif
        }
        g_gameplay_assets_ready = true;
        return;
    }
    g_blockdata = std::move(g_staged_blockdata);
    g_mesher.init(g_blockdata, &g_staged_mesher_data);
    g_ui.set_atlas_texture(g_mesher.terrain_tex);
    load_gameplay_item_data();
    g_sel_renderer.init();
    g_break_renderer.init();
    g_particles.init();
    g_skin_mgr.init();
    g_entity_renderer.init();
    g_sign_renderer.init();
    g_gameplay_assets_ready = true;
    log_debug("[MAIN] gameplay_gl_init_done");
}

static void shutdown_headless_fbo() {
    if (g_headless_fbo && glBindFramebuffer) glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (g_headless_depth_rb && glDeleteRenderbuffers) { glDeleteRenderbuffers(1, &g_headless_depth_rb); g_headless_depth_rb = 0; }
    if (g_headless_color_tex) { glDeleteTextures(1, &g_headless_color_tex); g_headless_color_tex = 0; }
    if (g_headless_fbo && glDeleteFramebuffers) { glDeleteFramebuffers(1, &g_headless_fbo); g_headless_fbo = 0; }
}

static int run_app(const std::string& cmdline_str
#ifdef _WIN32
                   , HINSTANCE hInstance
#endif
) {
    const char* lpCmdLine = cmdline_str.c_str();
    g_client_cfg.load_config(exe_dir());
    g_client_cfg.load_servers(exe_dir());
    sync_config_form_from_cfg();
    ClientConfig::parse_host_port(g_client_cfg.last_server, g_target_host, g_target_port);
    g_target_user = g_client_cfg.last_user;
    g_active_login_cmd = g_client_cfg.last_login_cmd;

    bool cli_explicit_connect = false;
    bool cli_test_ui_page = false;
    if (lpCmdLine && strlen(lpCmdLine) > 0) {
        if (strstr(lpCmdLine, "--headless") || strstr(lpCmdLine, "--virtual-screen")) {
            g_headless_mode = true;
        }
        if (strstr(lpCmdLine, "--debug-log") || strstr(lpCmdLine, "--test-walk") ||
            strstr(lpCmdLine, "--test-parkour") || strstr(lpCmdLine, "--test-jump") ||
            strstr(lpCmdLine, "--test-sprint") || strstr(lpCmdLine, "--test-combat") ||
            strstr(lpCmdLine, "--test-util-ui") || strstr(lpCmdLine, "--test-baritone-goto") ||
            strstr(lpCmdLine, "--test-baritone-xz") || strstr(lpCmdLine, "--test-freecam-pick") ||
            strstr(lpCmdLine, "--test-meteor-gui") || strstr(lpCmdLine, "--test-meteor-settings") ||
            strstr(lpCmdLine, "--test-meteor-esp") || strstr(lpCmdLine, "--test-meteor-xray") ||
            strstr(lpCmdLine, "--test-manual-mine") || strstr(lpCmdLine, "--test-pause") ||
            strstr(lpCmdLine, "--test-options") || strstr(lpCmdLine, "--test-flight") ||
            strstr(lpCmdLine, "--test-water-swim") || strstr(lpCmdLine, "--test-mob-dodge") ||
            strstr(lpCmdLine, "--test-altoclef-goto") || strstr(lpCmdLine, "--test-altoclef-shelter") ||
            strstr(lpCmdLine, "--test-altoclef-get") || strstr(lpCmdLine, "--test-chat-suggest") ||
            strstr(lpCmdLine, "--test-sky-clouds") || strstr(lpCmdLine, "--test-open-pos") ||
            strstr(lpCmdLine, "--test-polish11") || strstr(lpCmdLine, "--test-hurt-hands") ||
            strstr(lpCmdLine, "--test-singleplayer") || strstr(lpCmdLine, "--test-title") ||
            strstr(lpCmdLine, "--test-create-world") || strstr(lpCmdLine, "--test-superflat")) {
            g_debug_log_enabled = true;
        }
        std::istringstream iss(lpCmdLine);
        std::string token;
        while (iss >> token) {
            if (token == "--headless" || token == "--virtual-screen") {
                g_headless_mode = true;
            } else if (token == "--width" && (iss >> token)) {
                try { g_win_w = std::clamp(std::stoi(token), 640, 3840); } catch (...) {}
            } else if (token == "--height" && (iss >> token)) {
                try { g_win_h = std::clamp(std::stoi(token), 480, 2160); } catch (...) {}
            } else if (token == "--fullscreen") {
#ifdef _WIN32
                g_win_w = GetSystemMetrics(SM_CXSCREEN);
                g_win_h = GetSystemMetrics(SM_CYSCREEN);
#endif
                g_fullscreen = true;
            } else if (token == "--gui-scale" && (iss >> token)) {
                try { g_gui_scale_override = std::clamp(std::stoi(token), 1, 6); } catch (...) {}
            } else if (token == "--hide-meteor-hud") {
                g_hide_meteor_hud = true;
            } else if (token == "--touch-ui") {
                g_touch_mode = true;
            } else if (token == "--server" && (iss >> token)) {
                ClientConfig::parse_host_port(token, g_target_host, g_target_port);
                cli_explicit_connect = true;
            } else if (token == "--user" && (iss >> token)) {
                g_target_user = token;
            } else if (token == "--test-menu") {
                g_menu_open = true;
                g_menu_page = MenuPage::VIDEO;
                cli_test_ui_page = true;
            } else if (token == "--test-title") {
                g_test_title_flag = true;
                g_menu_open = true;
                g_menu_page = MenuPage::TITLE;
                cli_test_ui_page = true;
            } else if (token == "--test-create-world") {
                g_test_create_world_flag = true;
                open_create_world_page();
                g_menu_open = true;
                cli_test_ui_page = true;
            } else if (token == "--test-superflat") {
                g_test_superflat_flag = true;
                g_test_singleplayer_flag = true;
            } else if (token == "--test-loading") {
                g_test_loading_flag = true;
            } else if (token == "--test-death") {
                g_test_death_flag = true;
                g_menu_open = false;
                cli_test_ui_page = true;
            } else if (token == "--test-servers") {
                g_menu_open = true;
                g_menu_page = MenuPage::SERVER_LIST;
                cli_test_ui_page = true;
            } else if (token == "--test-add-server") {
                g_menu_open = true;
                open_add_server_page(-1);
                cli_test_ui_page = true;
            } else if (token == "--test-direct") {
                g_menu_open = true;
                open_direct_connect_page();
                cli_test_ui_page = true;
            } else if (token == "--test-pause") {
                g_test_pause_flag = true;
            } else if (token == "--test-options") {
                g_test_options_flag = true;
            } else if (token == "--test-sky-clouds") {
                g_test_sky_clouds_flag = true;
            } else if (token == "--test-chat-suggest" && (iss >> token)) {
                g_test_chat_suggest_flag = true;
                // Decode '_' placeholders as spaces for CLI convenience (e.g. "/time_" -> "/time ")
                std::string s = token;
                for (char& c : s) { if (c == '^') c = ' '; }
                g_test_chat_suggest_text = s;
            } else if (token == "--test-flight") {
                g_test_flight_flag = true;
            } else if (token == "--test-water-swim") {
                g_test_water_swim_flag = true;
            } else if (token == "--test-mob-dodge") {
                g_test_mob_dodge_flag = true;
            } else if (token == "--test-util-ui") {
                g_test_util_ui_flag = true;
            } else if (token == "--test-meteor-gui") {
                g_test_meteor_gui_flag = true;
            } else if (token == "--test-meteor-tabs") {
                g_test_meteor_tabs_flag = true;
                g_debug_log_enabled = true;
            } else if (token == "--test-meteor-settings" && (iss >> token)) {
                g_test_meteor_settings_id = token;
            } else if (token == "--test-meteor-esp") {
                g_test_meteor_esp_flag = true;
            } else if (token == "--test-meteor-xray") {
                g_test_meteor_xray_flag = true;
            } else if (token == "--test-manual-mine") {
                g_test_manual_mine_flag = true;
            } else if (token == "--test-baritone-xz" && (iss >> token)) {
                int gx = 0, gz = 0;
                if (sscanf(token.c_str(), "%d,%d", &gx, &gz) == 2) {
                    g_test_baritone_has_goal = true;
                    g_test_baritone_xz_only = true;
                    g_test_bar_gx = gx; g_test_bar_gy = 64; g_test_bar_gz = gz;
                }
            } else if (token == "--test-baritone-goto" && (iss >> token)) {
                int gx = 0, gy = -60, gz = 0;
                if (sscanf(token.c_str(), "%d,%d,%d", &gx, &gy, &gz) == 3) {
                    g_test_baritone_has_goal = true;
                    g_test_baritone_xz_only = false;
                    g_test_bar_gx = gx; g_test_bar_gy = gy; g_test_bar_gz = gz;
                }
            } else if (token == "--test-baritone-break") {
                g_test_baritone_break_flag = true;
            } else if (token == "--test-baritone-place") {
                g_test_baritone_place_flag = true;
            } else if (token == "--test-freecam-pick") {
                g_test_freecam_pick_flag = true;
            } else if (token == "--test-open-pos" && (iss >> token)) {
                if (sscanf(token.c_str(), "%d,%d,%d", &g_test_open_x, &g_test_open_y, &g_test_open_z) == 3) {
                    g_test_open_pos_flag = true;
                }
            } else if (token == "--test-recipe-book") {
                g_test_recipe_book_flag = true;
                g_test_recipe_open_inv_flag = true;
            } else if (token == "--test-recipe-open-inv") {
                g_test_recipe_open_inv_flag = true;
            } else if (token == "--test-recipe-search" && (iss >> token)) {
                g_test_recipe_search_flag = true;
                if (token == "ZH_TABLE") g_test_recipe_search_text = (const char*)u8"工作台";
                else g_test_recipe_search_text = token;
            } else if (token == "--test-recipe-craft" && (iss >> token)) {
                g_test_recipe_craft_flag = true;
                g_test_recipe_craft_name = token;
            } else if (token == "--test-recipe-out" && (iss >> token)) {
                g_test_recipe_out_prefix = token;
            } else if (token == "--test-creative") {
                g_test_creative_flag = true;
            } else if (token == "--test-f5-f3") {
                g_test_f5_f3_flag = true;
            } else if (token == "--test-gm-switcher") {
                g_test_gm_switcher_flag = true;
            } else if (token == "--test-pause-quit") {
                g_test_pause_quit_flag = true;
            } else if (token == "--test-item-arc") {
                g_test_item_arc_flag = true;
            } else if (token == "--test-combat-feel") {
                g_test_combat_feel_flag = true;
            } else if (token == "--test-night-break") {
                g_test_night_break_flag = true;
            } else if (token == "--test-visual-fixes") {
                g_test_visual_fixes_flag = true;
            } else if (token == "--test-use-items") {
                g_test_use_items_flag = true;
            } else if (token == "--test-polish11") {
                g_test_polish11_flag = true;
            } else if (token == "--test-hurt-hands") {
                g_test_hurt_hands_flag = true;
            } else if (token == "--test-singleplayer") {
                g_test_singleplayer_flag = true;
            } else if (token == "--test-altoclef-goto" && (iss >> token)) {
                int gx = 0, gy = 64, gz = 0;
                if (sscanf(token.c_str(), "%d,%d,%d", &gx, &gy, &gz) == 3) {
                    g_test_altoclef_flag = true;
                    g_test_bar_gx = gx; g_test_bar_gy = gy; g_test_bar_gz = gz;
                }
            } else if (token == "--test-altoclef-shelter") {
                g_test_altoclef_shelter_flag = true;
            } else if (token == "--test-altoclef-get" && (iss >> token)) {
                size_t cm = token.find(',');
                if (cm != std::string::npos) {
                    g_test_altoclef_get_item = token.substr(0, cm);
                    try { g_test_altoclef_get_count = std::max(1, std::stoi(token.substr(cm + 1))); } catch (...) { g_test_altoclef_get_count = 1; }
                } else {
                    g_test_altoclef_get_item = token;
                    g_test_altoclef_get_count = 1;
                }
                g_test_altoclef_get_flag = true;
            } else if (token.find("--") != 0) {
                cli_explicit_connect = true;
                size_t colon = token.find(':');
                if (colon != std::string::npos) {
                    ClientConfig::parse_host_port(token, g_target_host, g_target_port);
                } else {
                    try {
                        int p = std::stoi(token);
                        if (p > 0 && p <= 65535) g_target_port = p;
                        else { g_target_user = token; cli_explicit_connect = false; }
                    } catch (...) {
                        if (token.find('.') != std::string::npos || token == "localhost") {
                            ClientConfig::parse_host_port(token, g_target_host, g_target_port);
                        } else {
                            g_target_user = token;
                            cli_explicit_connect = false;
                        }
                    }
                }
            }
        }
    }
    log_debug("[MAIN] Starting client, target=" + g_target_host + ":" + std::to_string(g_target_port) +
              " user=" + g_target_user + " headless=" + std::to_string((int)g_headless_mode));

    // Overlap CPU loading of blocks.bin, atlas.rgba, colormaps, and mipmaps with window + GL context init
    start_bg_cpu_preload();
    struct PreloadJoinGuard {
        ~PreloadJoinGuard() { if (g_preload_thread.joinable()) g_preload_thread.join(); }
    } preload_join_guard;
    struct MeshPoolStopGuard {
        ~MeshPoolStopGuard() { g_mesh_pool.stop(); }
    } mesh_pool_stop_guard;

    mc_plat::net_init();

#ifdef _WIN32
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"Minecraft26Native";
    log_debug("[MAIN] step 1: RegisterClass");
    ATOM atom = RegisterClassExW(&wc);
    log_debug("[MAIN] RegisterClassEx returned " + std::to_string(atom) + " err=" + std::to_string(GetLastError()));

    log_debug("[MAIN] step 2: CreateWindow");
    if (g_headless_mode) {
        std::wstring vt = std::wstring(L"Minecraft ") + mc_proto::VERSION_NAME_W + L" (Virtual Screen)";
        g_hwnd = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            L"Minecraft26Native", vt.c_str(),
            WS_POPUP,
            -32000, -32000, g_win_w, g_win_h,
            NULL, NULL, hInstance, NULL
        );
    } else {
        // Standard light/white Win11 title bar with rounded corners & soft light shadow
        std::wstring wt = std::wstring(L"Minecraft ") + mc_proto::VERSION_NAME_W +
                          L" (Native Client - Protocol " + std::to_wstring(mc_proto::PROTOCOL_VERSION) + L")";
        DWORD style = g_fullscreen ? WS_POPUP : WS_OVERLAPPEDWINDOW;
        int win_w = g_win_w, win_h = g_win_h;
        MONITORINFO mi = { sizeof(mi) };
        int wx = CW_USEDEFAULT, wy = CW_USEDEFAULT;
        if (GetMonitorInfo(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            int mw = mi.rcWork.right - mi.rcWork.left;
            int mh = mi.rcWork.bottom - mi.rcWork.top;
            if (g_fullscreen) {
                wx = mi.rcMonitor.left; wy = mi.rcMonitor.top;
                win_w = g_win_w = mi.rcMonitor.right - mi.rcMonitor.left;
                win_h = g_win_h = mi.rcMonitor.bottom - mi.rcMonitor.top;
            } else {
                RECT wr = { 0, 0, g_win_w, g_win_h };
                AdjustWindowRectEx(&wr, style, FALSE, 0);
                win_w = wr.right - wr.left;
                win_h = wr.bottom - wr.top;
                wx = mi.rcWork.left + std::max(0, (mw - win_w) / 2);
                wy = mi.rcWork.top + std::max(0, (mh - win_h) / 2);
            }
        }
        g_hwnd = CreateWindowExW(
            0, L"Minecraft26Native", wt.c_str(),
            style,
            wx, wy, win_w, win_h,
            NULL, NULL, hInstance, NULL
        );
        apply_dwm_window_chrome(g_hwnd, !g_fullscreen && !IsZoomed(g_hwnd));
        // Paint and show window immediately on Windows instead of hiding it until after GL/asset init
        ShowWindow(g_hwnd, SW_SHOW);
        HDC init_dc = GetDC(g_hwnd);
        if (init_dc) {
            RECT rc_init{};
            GetClientRect(g_hwnd, &rc_init);
            HBRUSH br = CreateSolidBrush(RGB(18, 18, 22));
            FillRect(init_dc, &rc_init, br);
            DeleteObject(br);
            ReleaseDC(g_hwnd, init_dc);
        }
        UpdateWindow(g_hwnd);
    }
    log_debug("[MAIN] CreateWindow returned " + std::to_string((uintptr_t)g_hwnd) + " err=" + std::to_string(GetLastError()));
    if (!g_headless_mode) {
        set_ime_enabled(false);
        if (g_debug_log_enabled) log_debug("[IME] direct_keyboard_preserve_ime=1");
    }
    g_hdc = GetDC(g_hwnd);

    if (!g_headless_mode) {
        RAWINPUTDEVICE rids[2]{};
        // Raw Mouse for 3D camera look
        rids[0].usUsagePage = 0x01;
        rids[0].usUsage = 0x02;
        rids[0].dwFlags = 0;
        rids[0].hwndTarget = g_hwnd;
        // Raw Keyboard for physical key state independent of Chinese/English IME
        rids[1].usUsagePage = 0x01;
        rids[1].usUsage = 0x06;
        rids[1].dwFlags = 0;
        rids[1].hwndTarget = g_hwnd;
        RegisterRawInputDevices(rids, 2, sizeof(RAWINPUTDEVICE));
    }

    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    int format = ChoosePixelFormat(g_hdc, &pfd);
    SetPixelFormat(g_hdc, format, &pfd);

    g_hglrc = wglCreateContext(g_hdc);
    log_debug("[MAIN] wglCreateContext returned hglrc=" + std::to_string((uintptr_t)g_hglrc));
    wglMakeCurrent(g_hdc, g_hglrc);
    log_debug("[MAIN] wglMakeCurrent finished");
#elif !defined(__ANDROID__)
    std::string title_u8 = std::string("Minecraft ") + mc_proto::VERSION_NAME +
                           " (Native Client - Protocol " + std::to_string(mc_proto::PROTOCOL_VERSION) + ")";
    if (!mc_plat::linux_init_window(g_win_w, g_win_h, g_fullscreen, g_headless_mode, title_u8.c_str())) {
        log_debug("[MAIN] Failed linux_init_window!");
        return 1;
    }
#else
    return 1;
#endif

    log_debug("[MAIN] step 3: load_gl_extensions");
    if (!load_gl_extensions()) {
        log_debug("[MAIN] Failed load_gl_extensions!");
#ifdef _WIN32
        if (!g_headless_mode) MessageBox(NULL, "Failed to load modern OpenGL functions!", "Error", MB_ICONERROR);
#endif
        return 1;
    }
    if (g_headless_mode) {
        if (!init_headless_fbo(g_win_w, g_win_h)) {
            log_debug("[HEADLESS] Failed to create off-screen FBO");
            return 1;
        }
        log_debug("[HEADLESS] Virtual FBO ready " + std::to_string(g_win_w) + "x" + std::to_string(g_win_h));
    }

    {
        bool had_opts = std::ifstream("options_native.txt").is_open();
        g_settings.load("options_native.txt");
        if (!had_opts) {
            g_settings.render_distance = 7;
            g_settings.max_fps = 60;
            g_settings.vsync = true;
            g_settings.save("options_native.txt");
        }
    }
    g_meteor.init_defaults();
    g_meteor.sync_from_settings(g_settings);
    g_meteor.load_config();
    g_meteor.sync_to_settings(g_settings);
    init_meteor_callbacks();
    g_client.view_distance = g_settings.render_distance;
#ifdef _WIN32
    timeBeginPeriod(1);
#endif
    apply_vsync();

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    log_debug("[MAIN] step 4: init menu UI");
    g_ui.init();
    load_menu_ui_assets();
    log_debug("[MAIN] menu UI ready");

    if (g_test_singleplayer_flag) {
        ensure_gameplay_assets_ready();
        auto t0 = std::chrono::steady_clock::now();
        int sp_port = 0;
        std::string sp_err;
        SingleplayerWorldOptions sp_opts;
        sp_opts.gamemode = 1;
        sp_opts.difficulty = 2;
        if (g_test_superflat_flag) {
            sp_opts.world_type = 1;
            sp_opts.keep_inventory = 1;
            sp_opts.advance_time = 0;
        }
        bool ok = g_embedded_srv.start_world_ex(exe_dir(), g_test_superflat_flag ? "sp_flat_test" : "sp_test", "12345", sp_opts, sp_port, sp_err);
        auto boot_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        log_debug("[SP_TEST] start_world ok=" + std::to_string((int)ok) + " port=" + std::to_string(sp_port) +
                  " boot_ms=" + std::to_string(boot_ms) + (sp_err.empty() ? "" : (" err=" + sp_err)));
        if (ok) {
            connect_to_server("127.0.0.1:" + std::to_string(sp_port), "SPTest", "", false);
        } else {
            g_menu_open = true;
            g_menu_page = MenuPage::SINGLEPLAYER;
        }
    } else if (cli_test_ui_page) {
        log_debug("[MAIN] UI test mode");
        g_menu_open = !g_test_death_flag;
    } else if (cli_explicit_connect) {
        std::string cli_addr = g_target_host + ":" + std::to_string(g_target_port);
        log_debug("[MAIN] CLI connect_to " + cli_addr + " as " + g_target_user);
        connect_to_server(cli_addr, g_target_user, g_active_login_cmd, false);
    } else if (g_client_cfg.connect_last_on_start) {
        log_debug("[MAIN] startup_mode=last, connecting to " + g_client_cfg.last_server + " as " + g_client_cfg.last_user);
        connect_to_server(g_client_cfg.last_server, g_client_cfg.last_user, g_client_cfg.last_login_cmd, false);
    } else {
        log_debug("[MAIN] startup_mode=menu, opening title screen");
        g_menu_open = true;
        g_menu_page = MenuPage::TITLE;
    }

    auto last_time = std::chrono::high_resolution_clock::now();
    double last_frame_t = NetClient::monotonic_now_sec();
    int frame_count = 0;
    auto last_fps_time = last_time;

    GameLoopState gs;
    gs.s_test_walk = (lpCmdLine && strstr(lpCmdLine, "--test-walk") != nullptr);
    gs.s_test_parkour = (lpCmdLine && strstr(lpCmdLine, "--test-parkour") != nullptr);
    gs.s_test_jump = (lpCmdLine && strstr(lpCmdLine, "--test-jump") != nullptr);
    gs.s_test_sprint = (lpCmdLine && strstr(lpCmdLine, "--test-sprint") != nullptr);
    gs.s_test_mine = (lpCmdLine && strstr(lpCmdLine, "--test-mine") != nullptr);
    gs.s_test_inv = (lpCmdLine && strstr(lpCmdLine, "--test-inv") != nullptr);
    gs.s_test_combat = (lpCmdLine && strstr(lpCmdLine, "--test-combat") != nullptr);
    gs.s_test_combat_attack = (lpCmdLine && strstr(lpCmdLine, "--test-combat-attack") != nullptr);
    gs.s_test_mob_smooth = (lpCmdLine && strstr(lpCmdLine, "--test-mob-smooth") != nullptr);
    gs.s_auto_snap = (lpCmdLine && (strstr(lpCmdLine, "--test-menu") != nullptr ||
                                    strstr(lpCmdLine, "--auto-screenshot") != nullptr));

    lock_mouse(!g_menu_open);
    bool last_ime_ui = is_text_input_active();
    set_ime_enabled(last_ime_ui);

    bool first_frame_shown = false;
    int menu_frame_idx = 0;
#ifdef _WIN32
    MSG msg;
#endif
    while (gs.running && !g_app_quit_requested) {
        auto frame_start = std::chrono::high_resolution_clock::now();
#ifdef _WIN32
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { gs.running = false; break; }
            bool is_key_msg = (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP ||
                               msg.message == WM_SYSKEYDOWN || msg.message == WM_SYSKEYUP);
            if (!is_key_msg || is_text_input_active()) {
                TranslateMessage(&msg);
            }
            DispatchMessageW(&msg);
        }
#elif !defined(__ANDROID__)
        mc_plat::linux_pump_events();
        if (g_app_quit_requested) gs.running = false;
#endif
        if (!gs.running) break;
        if (!g_headless_mode) {
            bool want_ime = is_text_input_active();
            if (want_ime != last_ime_ui) {
                set_ime_enabled(want_ime);
                last_ime_ui = want_ime;
            }
        }

        auto now = std::chrono::high_resolution_clock::now();
        double frame_now_t = NetClient::monotonic_now_sec();
        double dt = frame_now_t - last_frame_t;
        if (dt > 0.1) dt = 0.1;
        if (dt < 0.0) dt = 0.0;
        last_frame_t = frame_now_t;
        last_time = now;

        frame_count++;
        if (std::chrono::duration<float>(now - last_fps_time).count() >= 1.0f) {
            gs.cur_fps = frame_count;
            frame_count = 0;
            last_fps_time = now;
            g_world.prune_far_chunks((int)std::floor(g_player.x) >> 4, (int)std::floor(g_player.z) >> 4, g_settings.render_distance);
        }

        if (gs.s_interp_applied) {
            g_player.x = gs.s_real_x; g_player.y = gs.s_real_y; g_player.z = gs.s_real_z;
            gs.s_interp_applied = false;
        }

        drain_play_packets_main(gs);
        update_world_loading_screen();
        if (g_touch_mode) g_touch_controls.tick();
        run_game_ticks(gs, frame_now_t, dt);

        if (g_headless_mode && g_headless_fbo && glBindFramebuffer) {
            glBindFramebuffer(GL_FRAMEBUFFER, g_headless_fbo);
            glViewport(0, 0, g_win_w, g_win_h);
        }

        float aspect = (float)g_win_w / (float)g_win_h;
        float eff_fov = g_settings.fov * (g_freecam.active ? 1.0f : g_fov_mul);
        if (const auto* zm = g_meteor.find("zoom")) {
            if (zm->enabled) eff_fov = zm->get_float("fov", 25.0f);
        }
        Mat4 proj = Mat4::perspective(eff_fov * (3.14159265f / 180.0f), aspect, 0.1f, 1000.0f);
        float ex, ey, ez;
        float cam_yaw = g_player.yaw, cam_pitch = g_player.pitch;
        static float s_auto_cam_yaw = 0.0f, s_auto_cam_pitch = 0.0f;
        static bool s_auto_cam_inited = false;
        if (g_freecam.active) {
            ex = (float)g_freecam.x;
            ey = (float)g_freecam.y;
            ez = (float)g_freecam.z;
            cam_yaw = g_freecam.yaw;
            cam_pitch = g_freecam.pitch;
            s_auto_cam_inited = false;
        } else {
            // Smooth visual camera interpolation while automated Baritone/AltoClef drives 20 TPS angles
            if (g_baritone.is_running() || g_altoclef.active) {
                if (!s_auto_cam_inited) {
                    s_auto_cam_yaw = g_player.yaw;
                    s_auto_cam_pitch = g_player.pitch;
                    s_auto_cam_inited = true;
                }
                float alpha_c = 1.0f - std::exp(-(float)dt * 16.0f);
                float dyaw = g_player.yaw - s_auto_cam_yaw;
                while (dyaw > PI_F) dyaw -= 2.0f * PI_F;
                while (dyaw < -PI_F) dyaw += 2.0f * PI_F;
                s_auto_cam_yaw += dyaw * alpha_c;
                s_auto_cam_pitch += (g_player.pitch - s_auto_cam_pitch) * alpha_c;
                cam_yaw = s_auto_cam_yaw;
                cam_pitch = s_auto_cam_pitch;
            } else {
                s_auto_cam_inited = false;
            }
            // Smooth crouch eye height easing + Vanilla bobView / bobHurt camera sway
            float target_eye = g_player.eye_height;
            float e_alpha = std::min(1.0f, (float)dt * 14.0f);
            g_smooth_eye_h += (target_eye - g_smooth_eye_h) * e_alpha;
            ex = (float)g_player.x;
            ey = (float)g_player.y + g_smooth_eye_h;
            ez = (float)g_player.z;

            // F5 Third-Person Camera (1=back, 2=front) with wall-clip raycast
            if (g_camera_mode != 0 && (has_active_session() || g_client.sync.has_spawned)) {
                float fwd_x, fwd_y, fwd_z;
                g_player.get_forward(fwd_x, fwd_y, fwd_z);
                float dir_x = (g_camera_mode == 1) ? -fwd_x : fwd_x;
                float dir_y = (g_camera_mode == 1) ? -fwd_y : fwd_y;
                float dir_z = (g_camera_mode == 1) ? -fwd_z : fwd_z;
                float max_d = 4.0f;
                float dist = max_d;
                for (float t = 0.25f; t <= max_d; t += 0.12f) {
                    int bx = (int)std::floor(ex + dir_x * t);
                    int by = (int)std::floor(ey + dir_y * t);
                    int bz = (int)std::floor(ez + dir_z * t);
                    if (g_player.is_block_solid(g_world, g_blockdata, bx, by, bz)) {
                        dist = std::max(0.35f, t - 0.18f);
                        break;
                    }
                }
                ex += dir_x * dist;
                ey += dir_y * dist;
                ez += dir_z * dist;
                if (g_camera_mode == 2) {
                    cam_yaw += PI_F;
                    cam_pitch = -cam_pitch;
                }
            }
        }
        Mat4 view = Mat4::look_at(ex, ey, ez, cam_yaw, cam_pitch);
        if (!g_freecam.active && g_camera_mode == 0) {
            // Vanilla-matched GameRenderer.bobView (gentle sway + subtle step nod, never seasick)
            float roll = 0.0f, pitch_bob = 0.0f, bob_y_cam = 0.0f, bob_x_cam = 0.0f;
            if (g_walk_bob > 0.005f) {
                bob_x_cam = std::sin(g_walk_dist * PI_F) * g_walk_bob * 0.05f;
                bob_y_cam = -std::abs(std::cos(g_walk_dist * PI_F) * g_walk_bob * 0.08f);
                roll += std::sin(g_walk_dist * PI_F) * g_walk_bob * 0.0052f;
                pitch_bob = std::abs(std::cos(g_walk_dist * PI_F - 0.2f) * g_walk_bob) * 0.0087f;
            }
            if (g_hurt_tilt_timer > 0.0f) {
                float ht = g_hurt_tilt_timer / 0.35f;
                roll += std::sin(ht * ht * PI_F) * 0.14f;
            }
            if (std::abs(roll) > 1e-4f || std::abs(pitch_bob) > 1e-4f || std::abs(bob_x_cam) > 1e-4f || std::abs(bob_y_cam) > 1e-4f) {
                Mat4 rz = Mat4::identity();
                float cr = std::cos(roll), sr = std::sin(roll);
                rz.m[0] = cr; rz.m[1] = sr;
                rz.m[4] = -sr; rz.m[5] = cr;
                Mat4 rx = Mat4::identity();
                float cp = std::cos(pitch_bob), sp = std::sin(pitch_bob);
                rx.m[5] = cp; rx.m[6] = sp;
                rx.m[9] = -sp; rx.m[10] = cp;
                Mat4 tr = Mat4::identity();
                tr.m[12] = bob_x_cam;
                tr.m[13] = bob_y_cam;
                view = tr * rz * rx * view;
            }
        }

        bool render_world = has_active_session() || g_client.sync.has_spawned;
        bool underwater = false;
        if (render_world && g_gameplay_assets_ready) {
            uint16_t eye_state = g_world.get((int)std::floor(ex), (int)std::floor(ey), (int)std::floor(ez));
            underwater = (eye_state < g_blockdata.nStates && g_blockdata.states[eye_state].fluid == 1);
        }
        RaycastResult hit{};
        int64_t cur_day_time = g_client.dayTime.load();
        if (const auto* tcm = g_meteor.find("timechanger")) {
            if (tcm->enabled) cur_day_time = (int64_t)std::round(tcm->get_float("time", 6.0f) * 1000.0f);
        }
        bool eff_bright = g_settings.bright_lighting || g_meteor.is_on("fullbright");
        DayNightParams dn = ChunkMesher::compute_day_night_params(cur_day_time, eff_bright, g_client.dimension_kind.load());
        if (!render_world) glClearColor(0.07f, 0.07f, 0.09f, 1.0f);
        else if (underwater) glClearColor(0.06f, 0.22f, 0.52f, 1.0f);
        else glClearColor(dn.fog_r, dn.fog_g, dn.fog_b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        render_world_3d(gs, proj, view, ex, ey, ez, cam_yaw, cam_pitch, eff_fov, aspect,
                        underwater, cur_day_time, eff_bright, dn, render_world, dt, hit);
        if (!g_world_loading.active) {
            render_2d_hud(gs, ex, ey, ez, render_world, underwater, hit, dt);
        }
        if (!render_world && (g_menu_open || g_test_death_flag) && g_panorama.ready()) {
            g_panorama.render(aspect, (float)dt, !g_test_title_flag && !g_test_death_flag);
            if (g_menu_open && g_menu_page != MenuPage::TITLE) {
                g_ui.apply_backdrop_blur(g_win_w, g_win_h,
                                         (g_headless_mode && g_headless_fbo) ? g_headless_fbo : 0,
                                         0.08f, 0.14f);
            }
        }
        if (render_world && (g_menu_open || g_meteor.gui_open)) {
            g_ui.flush(g_win_w, g_win_h);
            g_ui.apply_backdrop_blur(g_win_w, g_win_h,
                                     (g_headless_mode && g_headless_fbo) ? g_headless_fbo : 0,
                                     0.14f, 0.24f);
        }
        render_menu_screens(render_world);
        if (g_world_loading.active) {
            render_world_loading_screen(aspect, dt);
        } else {
            render_hud_overlays(gs, proj, view, ex, ey, ez, render_world);
            render_inventory_screen();
            render_death_screen(dt);
        }

        g_ui.flush(g_win_w, g_win_h);
        if (g_headless_mode && g_headless_fbo) {
            glFinish();
        } else {
#ifdef _WIN32
            SwapBuffers(g_hdc);
#elif !defined(__ANDROID__)
            mc_plat::linux_swap_buffers();
#endif
        }
        if (!first_frame_shown) {
            first_frame_shown = true;
            if (!g_headless_mode) {
#ifdef _WIN32
                ShowWindow(g_hwnd, SW_SHOW);
                UpdateWindow(g_hwnd);
#elif !defined(__ANDROID__)
                mc_plat::linux_show_window();
#endif
            }
            log_debug("[MAIN] first_frame_shown");
        }
        menu_frame_idx++;
        if (g_test_loading_flag && g_world_loading.active) {
            static float s_ld_t = 0.0f;
            static bool s_ld_saved = false;
            s_ld_t += (float)dt;
            if (!s_ld_saved && s_ld_t >= 0.45f) {
                s_ld_saved = true;
                save_screenshot_bmp((g_test_recipe_out_prefix.empty() ? std::string("loading_screen") : g_test_recipe_out_prefix).append(".bmp").c_str());
                log_debug("[LOADING_TEST] saved screenshot");
                mc_plat::request_quit();
            }
        }
        limit_framerate(frame_start);

        if (g_test_recipe_open_inv_flag && g_inventory_open) {
            static bool s_rb_snap_done = false;
            static float s_rb_snap_t = 0.0f;
            s_rb_snap_t += (float)dt;
            float wait_s = g_test_recipe_craft_flag ? 2.5f : 0.8f;
            if (!s_rb_snap_done && s_rb_snap_t >= wait_s) {
                s_rb_snap_done = true;
                std::string bmp = g_test_recipe_out_prefix + ".bmp";
                save_screenshot_bmp(bmp.c_str());
                log_debug("[RB_TEST] saved " + bmp);
                mc_plat::request_quit();
            }
        }
        if (g_test_use_items_flag && render_world) {
            static float s_ui_t = 0.0f;
            static int s_ui_step = 0;
            s_ui_t += (float)dt;
            if (s_ui_step == 0 && s_ui_t >= 2.6f) {
                s_ui_step = 1;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_snow_ice.bmp").c_str());
                log_debug("[USE_TEST] saved snow_ice");
            } else if (s_ui_step == 1 && s_ui_t >= 3.0f) {
                // Slot 0: item_frame -> right click stone wall at (0, -59, 3)
                s_ui_step = 2;
                g_player.selected_slot = 0;
                g_client.send_held_slot(0);
                double dx = 0.5 - g_player.x, dy = -58.5 - (g_player.y + g_player.eye_height), dz = 3.0 - g_player.z;
                g_player.yaw = (float)std::atan2(-dx, -dz);
                g_player.pitch = (float)std::atan2(dy, std::max(1e-4, std::hypot(dx, dz)));
                float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F), vpitch = -g_player.pitch * (180.0f / PI_F);
                g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, g_player.on_ground, false, true, false);
                g_mouse_locked = true; g_menu_open = false; g_inventory_open = false;
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                log_debug("[USE_TEST] rmb item_frame");
            } else if (s_ui_step == 2 && s_ui_t >= 3.5f) {
                // Slot 1: water_bucket -> right click grass at (2.5, -60, 3.5)
                s_ui_step = 3;
                g_player.selected_slot = 1;
                g_client.send_held_slot(1);
                double dx = 2.5 - g_player.x, dy = -60.0 - (g_player.y + g_player.eye_height), dz = 3.5 - g_player.z;
                g_player.yaw = (float)std::atan2(-dx, -dz);
                g_player.pitch = (float)std::atan2(dy, std::max(1e-4, std::hypot(dx, dz)));
                float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F), vpitch = -g_player.pitch * (180.0f / PI_F);
                g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, g_player.on_ground, false, true, false);
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                log_debug("[USE_TEST] rmb water_bucket");
            } else if (s_ui_step == 3 && s_ui_t >= 4.0f) {
                // Slot 2: snowball
                s_ui_step = 4;
                g_player.selected_slot = 2;
                g_client.send_held_slot(2);
                g_player.yaw = PI_F; g_player.pitch = 0.08f; // looking +Z slightly up
                float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F), vpitch = -g_player.pitch * (180.0f / PI_F);
                g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, g_player.on_ground, false, true, false);
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                log_debug("[USE_TEST] rmb snowball");
            } else if (s_ui_step == 4 && s_ui_t >= 4.5f) {
                // Slot 3: wind_charge
                s_ui_step = 5;
                g_player.selected_slot = 3;
                g_client.send_held_slot(3);
                g_player.yaw = PI_F; g_player.pitch = 0.08f;
                float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F), vpitch = -g_player.pitch * (180.0f / PI_F);
                g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, g_player.on_ground, false, true, false);
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                log_debug("[USE_TEST] rmb wind_charge");
            } else if (s_ui_step == 5 && s_ui_t >= 5.2f) {
                // Check world entities & water block placed!
                s_ui_step = 6;
                int cnt_if = 0, cnt_sb = 0, cnt_wc = 0;
                {
                    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                    for (const auto& kv : g_client.entities) {
                        const Entity& e = kv.second;
                        if (e.type >= 0 && e.type < (int)g_entity_renderer.entity_type_names.size()) {
                            const auto& en = g_entity_renderer.entity_type_names[e.type];
                            if (en == "item_frame" || en == "glow_item_frame") cnt_if++;
                            else if (en == "snowball") cnt_sb++;
                            else if (en == "wind_charge") cnt_wc++;
                        }
                    }
                }
                uint16_t wst = g_world.get(2, -60, 3);
                const std::string* wn = g_blockdata.name_of(wst);
                log_debug("[USE_TEST_RES] item_frame=" + std::to_string(cnt_if) +
                          " snowball=" + std::to_string(cnt_sb) +
                          " wind_charge=" + std::to_string(cnt_wc) +
                          " water_blk=" + (wn ? *wn : "none"));
                // Open Creative Combat tab (tab 7)
                ensure_inventory_ui_assets();
                g_client.gameMode = 1;
                g_inventory_open = true;
                g_creative_inv.active_tab = 7;
                g_creative_inv.scroll_row = 0;
                lock_mouse(false);
            } else if (s_ui_step == 6 && s_ui_t >= 5.7f) {
                s_ui_step = 7;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_creative_combat.bmp").c_str());
                // Switch to Colored Blocks tab (tab 1) and scroll to banners!
                g_creative_inv.active_tab = 1;
                g_creative_inv.scroll_row = 12;
            } else if (s_ui_step == 7 && s_ui_t >= 6.2f) {
                s_ui_step = 8;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_creative_colored.bmp").c_str());
                // Switch to Building Blocks tab (tab 0) scroll to resin_clump / bamboo_fence
                g_creative_inv.active_tab = 0;
                g_creative_inv.scroll_row = 8;
            } else if (s_ui_step == 8 && s_ui_t >= 6.7f) {
                s_ui_step = 9;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_creative_building.bmp").c_str());
                mc_plat::request_quit();
            }
            if (s_ui_t >= 12.0f) mc_plat::request_quit();
        }
        if (g_test_polish11_flag && render_world) {
            static float s_p11_t = 0.0f;
            static int s_p11_step = 0;
            static int s_fps_frames = 0;
            static double s_fps_sum = 0.0, s_fps_max = 0.0, s_fps_min = 999.0;
            s_p11_t += (float)dt;
            double frame_ms = std::chrono::duration<double, std::milli>(
                std::chrono::high_resolution_clock::now() - frame_start).count();
            if (s_p11_t >= 1.5f && s_p11_t <= 3.5f && frame_ms > 0.01) {
                s_fps_frames++;
                s_fps_sum += frame_ms;
                s_fps_max = std::max(s_fps_max, frame_ms);
                s_fps_min = std::min(s_fps_min, frame_ms);
            }
            auto look_at_pt = [&](double tx, double ty, double tz) {
                double dx = tx - g_player.x, dy = ty - (g_player.y + g_player.eye_height), dz = tz - g_player.z;
                g_player.yaw = (float)std::atan2(-dx, -dz);
                g_player.pitch = (float)std::atan2(dy, std::max(1e-4, std::hypot(dx, dz)));
                float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F), vpitch = -g_player.pitch * (180.0f / PI_F);
                g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, g_player.on_ground, false, true, false);
            };
            if (s_p11_step == 0 && s_p11_t >= 3.6f) {
                s_p11_step = 1;
                double avg_ms = (s_fps_frames > 0) ? (s_fps_sum / s_fps_frames) : 0.0;
                log_debug("[P11_FPS] frames=" + std::to_string(s_fps_frames) +
                          " min_ms=" + std::to_string(s_fps_min) +
                          " avg_ms=" + std::to_string(avg_ms) +
                          " max_ms=" + std::to_string(s_fps_max));
                // Force a few falling leaves nearby to guarantee clear visual verification
                g_particles.spawn_falling_leaf((float)g_player.x + 1.2f, (float)g_player.y + 3.2f, (float)g_player.z + 3.0f, 1, 1, 1, 1);
                g_particles.spawn_falling_leaf((float)g_player.x - 0.8f, (float)g_player.y + 2.8f, (float)g_player.z + 3.2f, 0, 0.36f, 0.65f, 0.22f);
                g_particles.spawn_falling_leaf((float)g_player.x + 0.3f, (float)g_player.y + 2.5f, (float)g_player.z + 2.6f, 2, 0.80f, 0.82f, 0.81f);
                save_screenshot_bmp((g_test_recipe_out_prefix + "_1_smooth_leaves.bmp").c_str());
                log_debug("[P11] scene1 saved");
            } else if (s_p11_step == 1 && s_p11_t >= 4.0f) {
                // Scene 2: Bone meal on oak_sapling at (-25, -59, 3) -> right-click with slot 0 (bone_meal)
                s_p11_step = 2;
                g_player.selected_slot = 0; g_client.send_held_slot(0);
                g_mouse_locked = true; g_menu_open = false; g_inventory_open = false;
                look_at_pt(-24.5, -58.6, 3.5);
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                on_mouse_rbutton_up();
                log_debug("[P11] bonemeal rmb sent");
            } else if (s_p11_step == 2 && s_p11_t >= 4.35f) {
                s_p11_step = 3;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_2_bonemeal.bmp").c_str());
                log_debug("[P11] scene2 saved");
            } else if (s_p11_step == 3 && s_p11_t >= 4.8f) {
                // Scene 3: Right-click item_frame on stone wall at (-23, -59, 3) facing NORTH -> center (-22.5, -58.5, 2.96875)
                s_p11_step = 4;
                g_player.selected_slot = 1; g_client.send_held_slot(1);
                look_at_pt(-22.5, -58.5, 2.96875);
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                on_mouse_rbutton_up();
                log_debug("[P11] item_frame interact sent");
            } else if (s_p11_step == 4 && s_p11_t >= 5.35f) {
                s_p11_step = 5;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_3_item_frame.bmp").c_str());
                log_debug("[P11] scene3 saved");
            } else if (s_p11_step == 5 && s_p11_t >= 5.75f) {
                // Scene 4: Look at phantom + burning zombie + xp orb, throw snowball & wind_charge
                s_p11_step = 6;
                look_at_pt(-26.8, -58.0, 5.0);
                g_player.selected_slot = 2; g_client.send_held_slot(2); // snowball
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                on_mouse_rbutton_up();
                g_player.selected_slot = 3; g_client.send_held_slot(3); // wind_charge
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                on_mouse_rbutton_up();
                log_debug("[P11] threw snowball+wind_charge");
            } else if (s_p11_step == 6 && s_p11_t >= 6.0f) {
                s_p11_step = 7;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_4_mobs_proj.bmp").c_str());
                log_debug("[P11] scene4 saved");
            } else if (s_p11_step == 7 && s_p11_t >= 6.35f) {
                // Scene 5a: Eating animation (slot 4 = cooked_beef, food lowered by server)
                s_p11_step = 8;
                g_client.food.store(12);
                g_client.gameMode.store(0);
                g_player.selected_slot = 4; g_client.send_held_slot(4);
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                log_debug("[P11] eating started");
            } else if (s_p11_step == 8 && s_p11_t >= 6.85f) {
                s_p11_step = 9;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_5_eating.bmp").c_str());
                log_debug("[P11] scene5_eating saved is_eating=" + std::to_string((int)g_is_eating) +
                          " timer=" + std::to_string(g_eat_timer) + " swing=" + std::to_string(g_hand_swing));
                on_mouse_rbutton_up();
                // Scene 5b: Weapon attack swing + sweep arc + damage hearts
                g_player.selected_slot = 1; g_client.send_held_slot(1);
                g_hand_swing = 0.35f;
                float fx = (float)g_player.x - std::sin(g_player.yaw) * 1.4f;
                float fy = (float)(g_player.y + g_player.eye_height - 0.15);
                float fz = (float)g_player.z - std::cos(g_player.yaw) * 1.4f;
                g_particles.spawn_hit_fx(fx, fy, fz, false, true, g_player.yaw);
            } else if (s_p11_step == 9 && s_p11_t >= 6.92f) {
                s_p11_step = 10;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_6_combat_swing.bmp").c_str());
                log_debug("[P11] scene6_combat saved");
                mc_plat::request_quit();
            }
            if (s_p11_t >= 11.0f) mc_plat::request_quit();
        }
        if (g_test_hurt_hands_flag && render_world) {
            static float s_hh_t = 0.0f;
            static int s_hh_step = 0;
            s_hh_t += (float)dt;
            auto look_at_pt = [&](double tx, double ty, double tz) {
                double dx = tx - g_player.x, dy = ty - (g_player.y + g_player.eye_height), dz = tz - g_player.z;
                g_player.yaw = (float)std::atan2(-dx, -dz);
                g_player.pitch = (float)std::atan2(dy, std::max(1e-4, std::hypot(dx, dz)));
                float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F), vpitch = -g_player.pitch * (180.0f / PI_F);
                g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, g_player.on_ground, false, true, false);
            };
            if (s_hh_step == 0 && s_hh_t >= 2.2f) {
                // Shot A: Punch stationary zombie straight ahead at (-24.5, -60, 2.5)
                s_hh_step = 1;
                g_player.selected_slot = 0; g_client.send_held_slot(0); // diamond_sword
                g_mouse_locked = true; g_menu_open = false; g_inventory_open = false;
                look_at_pt(-24.5, -59.0, 2.5);
                int zeid = -1;
                {
                    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                    for (const auto& kv : g_client.entities) {
                        if (kv.second.type == 151) { zeid = kv.first; break; }
                    }
                }
                if (zeid >= 0) {
                    g_client.send_attack(zeid);
                    g_hand_swing = 0.25f;
                    log_debug("[HH_TEST] attacked zombie eid=" + std::to_string(zeid));
                }
            } else if (s_hh_step == 1 && s_hh_t >= 2.30f) {
                s_hh_step = 2;
                float lsa = 0.0f, rlsa = 0.0f, ht = 0.0f;
                {
                    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                    for (const auto& kv : g_client.entities) {
                        if (kv.second.type == 151) {
                            lsa = kv.second.limb_swing_amount;
                            rlsa = kv.second.render_limb_swing_amount;
                            ht = kv.second.hurt_time;
                            break;
                        }
                    }
                }
                log_debug("[HH_TEST] shotA hurt_time=" + std::to_string(ht) + " lsa=" + std::to_string(lsa) + " rlsa=" + std::to_string(rlsa));
                save_screenshot_bmp((g_test_recipe_out_prefix + "_A_hurt_zombie.bmp").c_str());
            } else if (s_hh_step == 2 && s_hh_t >= 2.8f) {
                // Shot B: Centered eating steak (slot 1 = cooked_beef, food=12, survival)
                s_hh_step = 3;
                g_client.food.store(12);
                g_client.gameMode.store(0);
                g_player.selected_slot = 1; g_client.send_held_slot(1);
                look_at_pt(-24.5, -58.5, 6.0);
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
            } else if (s_hh_step == 3 && s_hh_t >= 3.35f) {
                s_hh_step = 4;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_B_eat_center.bmp").c_str());
                log_debug("[HH_TEST] shotB eat is_eating=" + std::to_string((int)g_is_eating) + " timer=" + std::to_string(g_eat_timer));
                on_mouse_rbutton_up();
            } else if (s_hh_step == 4 && s_hh_t >= 3.7f) {
                // Shot C: Mainhand diamond_sword (slot 0) + Offhand apple/torch
                s_hh_step = 5;
                g_player.selected_slot = 0; g_client.send_held_slot(0);
                log_debug("[HH_TEST] ready_shotC");
            } else if (s_hh_step == 5 && s_hh_t >= 4.15f) {
                s_hh_step = 6;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_C_sword_apple.bmp").c_str());
                // Shot D: Mainhand cooked_beef (slot 1) + Offhand grass_block
                g_player.selected_slot = 1; g_client.send_held_slot(1);
                log_debug("[HH_TEST] ready_shotD");
            } else if (s_hh_step == 6 && s_hh_t >= 4.6f) {
                s_hh_step = 7;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_D_beef_block.bmp").c_str());
                mc_plat::request_quit();
            }
            if (s_hh_t >= 9.0f) mc_plat::request_quit();
        }
        if (g_test_visual_fixes_flag && render_world) {
            static float s_vf_t = 0.0f;
            static int s_vf_stage = 0;
            s_vf_t += (float)dt;
            if (s_vf_stage == 0 && s_vf_t >= 3.2f) {
                // Scene 1: flowing water around pumpkin + farmland + snow + lava pool + Creative empty hand
                s_vf_stage = 1;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_scene1.bmp").c_str());
                log_debug("[VISUAL_FIX] saved scene1 t=" + std::to_string(s_vf_t));
            } else if (s_vf_stage == 1 && s_vf_t >= 4.2f) {
                // Scene 2 trigger marker for Python script to teleport to campfire + wall torch scene
                s_vf_stage = 2;
                log_debug("[VISUAL_FIX] ready scene2 t=" + std::to_string(s_vf_t));
            } else if (s_vf_stage == 2 && s_vf_t >= 7.8f) {
                s_vf_stage = 3;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_scene2.bmp").c_str());
                log_debug("[VISUAL_FIX] saved scene2 t=" + std::to_string(s_vf_t));
            } else if (s_vf_stage == 3 && s_vf_t >= 11.2f) {
                // Scene 3a: after >10s with no new chat, verify chat auto-hid completely
                s_vf_stage = 4;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_chat_hidden.bmp").c_str());
                log_debug("[VISUAL_FIX] saved chat_hidden t=" + std::to_string(s_vf_t));
                g_chat_open = true;
                g_chat_scroll_offset = 0;
                lock_mouse(false);
            } else if (s_vf_stage == 4 && s_vf_t >= 11.8f) {
                // Scene 3b: open chat shows full history with Vanilla fixed-width dark bar + left indicator
                s_vf_stage = 5;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_chat_open.bmp").c_str());
                log_debug("[VISUAL_FIX] saved chat_open t=" + std::to_string(s_vf_t));
                mc_plat::request_quit();
            }
            if (s_vf_t >= 16.0f) mc_plat::request_quit();
        }
        if (g_test_night_break_flag && render_world) {
            static float s_nb_t = 0.0f;
            static bool s_nb_spawned = false;
            static bool s_nb_snap = false;
            s_nb_t += (float)dt;
            if (!s_nb_spawned && s_nb_t >= 2.2f) {
                s_nb_spawned = true;
                int bx = 0, by = -59, bz = 3;
                uint16_t st = g_world.get(bx, by, bz);
                if (st == 0) st = g_world.get(0, -61, 3);
                g_particles.spawn_block_break(bx, by, bz, st, g_blockdata);
                g_particles.spawn_block_break(bx + 1, by, bz, st, g_blockdata);
                log_debug("[NIGHT_BREAK] spawned crumbs st=" + std::to_string(st) +
                          " dayTime=" + std::to_string(g_client.dayTime.load()) +
                          " ps=" + std::to_string((int)g_particles.ps.size()));
            }
            if (s_nb_spawned && !s_nb_snap && s_nb_t >= 2.34f) {
                s_nb_snap = true;
                save_screenshot_bmp((g_test_recipe_out_prefix + ".bmp").c_str());
                log_debug("[NIGHT_BREAK] saved shot ps=" + std::to_string((int)g_particles.ps.size()));
                mc_plat::request_quit();
            }
            if (s_nb_t >= 6.0f) mc_plat::request_quit();
        }
        if (g_test_item_arc_flag && render_world) {
            static float s_ia_t = 0.0f;
            static float s_ia_log_t = 0.0f;
            s_ia_t += (float)dt;
            s_ia_log_t += (float)dt;
            if (s_ia_t >= 1.5f && s_ia_log_t >= 0.025f) {
                s_ia_log_t = 0.0f;
                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                for (const auto& kv : g_client.entities) {
                    const Entity& e = kv.second;
                    if (!e.is_item) continue;
                    log_debug("[ITEM_ARC] t=" + std::to_string(s_ia_t) +
                              " eid=" + std::to_string(e.id) +
                              " rx=" + std::to_string(e.render_x) +
                              " ry=" + std::to_string(e.render_y) +
                              " rz=" + std::to_string(e.render_z) +
                              " sx=" + std::to_string(e.x) +
                              " sy=" + std::to_string(e.y) +
                              " sz=" + std::to_string(e.z) +
                              " mvy=" + std::to_string(e.mvy) +
                              " gnd=" + std::to_string((int)e.in_ground) +
                              " lerp=" + std::to_string(e.lerp_steps));
                }
            }
            if (s_ia_t >= 5.2f) {
                log_debug("[ITEM_ARC_DONE]");
                mc_plat::request_quit();
            }
        }
        if (g_test_combat_feel_flag && render_world) {
            static float s_cf_t = 0.0f;
            static bool s_cf_hit = false;
            static bool s_cf_snap_hurt = false;
            static bool s_cf_snap_death = false;
            s_cf_t += (float)dt;
            bool has_mob = false;
            double mtx = 0, mty = 0, mtz = 0;
            float max_death = 0.0f, max_hurt = 0.0f;
            {
                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                int self_id = g_client.entityId.load();
                double best_d2 = 100.0;
                for (const auto& kv : g_client.entities) {
                    const Entity& e = kv.second;
                    if (e.id == self_id || e.is_item || e.is_projectile) continue;
                    double dx = (e.render_inited ? e.render_x : e.x) - g_player.x;
                    double dz = (e.render_inited ? e.render_z : e.z) - g_player.z;
                    double d2 = dx * dx + dz * dz;
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        has_mob = true;
                        mtx = e.render_inited ? e.render_x : e.x;
                        mty = (e.render_inited ? e.render_y : e.y) + e.height * 0.55;
                        mtz = e.render_inited ? e.render_z : e.z;
                        max_death = std::max(max_death, e.death_time);
                        max_hurt = std::max(max_hurt, e.hurt_time);
                    }
                }
            }
            if (has_mob && s_cf_t >= 2.2f) {
                double dx = mtx - g_player.x;
                double dy = mty - (g_player.y + g_player.eye_height);
                double dz = mtz - g_player.z;
                double h = std::max(1e-4, std::hypot(dx, dz));
                g_player.yaw = (float)std::atan2(-dx, -dz);
                g_player.pitch = (float)std::atan2(dy, h);
                if (!s_cf_hit && s_cf_t >= 2.5f) {
                    s_cf_hit = true;
                    g_mouse_locked = true;
                    g_queued_lmb_click = true;
                    log_debug("[COMBAT_FEEL] queued hit at t=" + std::to_string(s_cf_t));
                }
            }
            if (s_cf_hit && !s_cf_snap_hurt && s_cf_t >= 2.62f) {
                s_cf_snap_hurt = true;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_hurt.bmp").c_str());
                log_debug("[COMBAT_FEEL] saved hurt hurt_t=" + std::to_string(max_hurt) + " death_t=" + std::to_string(max_death));
            }
            if (!s_cf_snap_death && max_death >= 0.45f) {
                s_cf_snap_death = true;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_death.bmp").c_str());
                log_debug("[COMBAT_FEEL] saved death death_t=" + std::to_string(max_death));
            }
            if (s_cf_t >= 6.5f) {
                log_debug("[COMBAT_FEEL_DONE]");
                mc_plat::request_quit();
            }
        }
        if ((g_test_creative_flag || g_test_f5_f3_flag || g_test_gm_switcher_flag || g_test_pause_quit_flag) && render_world) {
            static bool s_ft_init = false;
            static bool s_ft_snap = false;
            static float s_ft_t = 0.0f;
            s_ft_t += (float)dt;
            if (!s_ft_init && s_ft_t >= 3.0f) {
                s_ft_init = true;
                if (g_test_creative_flag) {
                    ensure_inventory_ui_assets();
                    g_client.gameMode = 1;
                    g_inventory_open = true;
                    g_creative_inv.active_tab = 0;
                    lock_mouse(false);
                } else if (g_test_f5_f3_flag) {
                    g_camera_mode = 1;
                    g_show_chunk_borders = true;
                    g_show_hitboxes = true;
                } else if (g_test_gm_switcher_flag) {
                    ensure_inventory_ui_assets();
                    g_gm_switcher_open = true;
                    g_gm_switcher_sel = 1;
                    g_gm_switcher_prev = 0;
                } else if (g_test_pause_quit_flag) {
                    g_menu_open = true;
                    g_menu_page = MenuPage::PAUSE;
                    lock_mouse(false);
                }
            }
            if (s_ft_init && !s_ft_snap && s_ft_t >= 3.9f) {
                s_ft_snap = true;
                save_screenshot_bmp((g_test_recipe_out_prefix + ".bmp").c_str());
                mc_plat::request_quit();
            }
        }

        if (g_test_create_world_flag && g_menu_open) {
            static int s_cw_step = 0;
            static float s_cw_t = 0.0f;
            s_cw_t += (float)dt;
            if (s_cw_step == 0 && menu_frame_idx >= 10 && s_cw_t >= 0.35f) {
                s_cw_step = 1;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_tab0.bmp").c_str());
                g_sp_create_tab = 1;
                g_focused_field = 2;
            } else if (s_cw_step == 1 && s_cw_t >= 0.70f) {
                s_cw_step = 2;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_tab1.bmp").c_str());
                g_sp_create_tab = 2;
                g_focused_field = 0;
            } else if (s_cw_step == 2 && s_cw_t >= 1.05f) {
                s_cw_step = 3;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_tab2.bmp").c_str());
                log_debug("[CW_TEST] saved all 3 tabs");
                mc_plat::request_quit();
            }
        }

        if (g_test_death_flag) {
            static float s_td_t = 0.0f;
            static bool s_td_snap = false;
            s_td_t += (float)dt;
            if (!s_td_snap && menu_frame_idx >= 12 && s_td_t >= 0.45f) {
                s_td_snap = true;
                std::string bmp = (g_test_recipe_out_prefix.empty() ? std::string("death_test") : g_test_recipe_out_prefix) + ".bmp";
                save_screenshot_bmp(bmp.c_str());
                log_debug("[DEATH_TEST] saved " + bmp);
                mc_plat::request_quit();
            }
        }

        if (g_test_title_flag && g_menu_open) {
            static float s_tt_t = 0.0f;
            static bool s_tt_snap = false;
            s_tt_t += (float)dt;
            if (!s_tt_snap && menu_frame_idx >= 12 && s_tt_t >= 0.45f) {
                s_tt_snap = true;
                std::string bmp = g_test_recipe_out_prefix + "_title.bmp";
                save_screenshot_bmp(bmp.c_str());
                log_debug("[TITLE_TEST] saved " + bmp + " pano_ready=" + std::to_string((int)g_panorama.ready()) +
                          " logo=" + std::to_string(g_tex_title_logo) + " edition=" + std::to_string(g_tex_title_edition));
                mc_plat::request_quit();
            }
        }

        if (g_test_meteor_tabs_flag && render_world) {
            static int s_mt_step = 0;
            static float s_mt_t = 0.0f;
            s_mt_t += (float)dt;
            if (s_mt_step == 0 && s_mt_t >= 2.2f) {
                s_mt_step = 1;
                g_show_f3 = false;
                if (!g_meteor.gui_open) toggle_util_ui();
                g_meteor.active_tab = MeteorTab::MODULES;
            } else if (s_mt_step == 1 && s_mt_t >= 2.6f) {
                s_mt_step = 2;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_tab1.bmp").c_str());
                g_meteor.active_tab = MeteorTab::PATHING;
                g_meteor.cmd_text = "get diamond_pickaxe";
                g_meteor.cmd_cursor = g_meteor.cmd_text.size();
                handle_baritone_command(g_meteor.cmd_text);
            } else if (s_mt_step == 2 && s_mt_t >= 3.2f) {
                s_mt_step = 3;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_tab2.bmp").c_str());
                log_debug("[METEOR_TABS] steps=" + std::to_string(g_cmd_steps_log.size()) +
                          " queue=" + std::to_string(g_cmd_queue.size()) +
                          " alto_active=" + std::to_string((int)g_altoclef.active));
                g_meteor.gui_open = false;
                g_inventory_open = true;
                ensure_inventory_ui_assets();
            } else if (s_mt_step == 3 && s_mt_t >= 3.6f) {
                s_mt_step = 4;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_inv_close.bmp").c_str());
                mc_plat::request_quit();
            }
            if (s_mt_t >= 15.0f) mc_plat::request_quit();
        }

        if (g_test_singleplayer_flag && !g_test_meteor_tabs_flag && render_world) {
            static float s_sp_t = 0.0f;
            static bool s_sp_snap = false;
            s_sp_t += (float)dt;
            int nchunks = 0;
            {
                std::shared_lock<std::shared_mutex> l(g_world.mtx);
                nchunks = (int)g_world.chunks.size();
            }
            if (!s_sp_snap && ((nchunks >= 25 && s_sp_t >= 3.5f) || s_sp_t >= 10.0f)) {
                s_sp_snap = true;
                save_screenshot_bmp((g_test_recipe_out_prefix + "_sp.bmp").c_str());
                log_debug("[SP_TEST] snapshot chunks=" + std::to_string(nchunks) +
                          " pos=(" + std::to_string(g_player.x) + "," + std::to_string(g_player.y) + "," + std::to_string(g_player.z) + ")" +
                          " hp=" + std::to_string(g_client.health.load()) +
                          " t=" + std::to_string(s_sp_t));
                mc_plat::request_quit();
            }
        }

        if (gs.s_auto_snap) {
            static float total_time = 0.0f;
            static float last_snap_time = 0.0f;
            total_time += (float)dt;
            if (total_time - last_snap_time >= 5.0f) {
                last_snap_time = total_time;
                save_screenshot_bmp("native_screen.bmp");
            }
        }

        if (gs.s_interp_applied) {
            g_player.x = gs.s_real_x; g_player.y = gs.s_real_y; g_player.z = gs.s_real_z;
            gs.s_interp_applied = false;
        }
    }

    if (g_preload_thread.joinable()) g_preload_thread.join();
    g_mesh_pool.stop();
    shutdown_headless_fbo();
    g_skin_mgr.shutdown();
    g_client.disconnect();
    g_world_loading.join_boot_thread();
    g_embedded_srv.stop_world();
#ifdef _WIN32
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(g_hglrc);
    ReleaseDC(g_hwnd, g_hdc);
    DestroyWindow(g_hwnd);
    timeEndPeriod(1);
#elif !defined(__ANDROID__)
    mc_plat::linux_shutdown_window();
#endif
    return 0;
}

#ifdef __ANDROID__
extern void mc_android_drain_events();
static GameLoopState g_android_gs;
static bool g_android_inited = false;
static bool g_android_last_ime_ui = false;
static int g_android_frame_count = 0;
static int g_android_menu_frame_idx = 0;
static double g_android_last_frame_t = 0.0;
static std::chrono::high_resolution_clock::time_point g_android_last_fps_t;

bool mc_android_init(int w, int h) {
    if (g_android_inited) {
        g_win_w = std::max(1, w);
        g_win_h = std::max(1, h);
        glViewport(0, 0, g_win_w, g_win_h);
        return true;
    }
    g_touch_mode = true;
    g_headless_mode = false;
    g_debug_log_enabled = false; // avoid per-packet/per-tick log I/O overhead on mobile (startup [MAIN] logs still go to logcat)
    g_win_w = std::max(1, w);
    g_win_h = std::max(1, h);
    g_fullscreen = true;

    g_client_cfg.load_config(exe_dir());
    g_client_cfg.load_servers(exe_dir());
    sync_config_form_from_cfg();
    ClientConfig::parse_host_port(g_client_cfg.last_server, g_target_host, g_target_port);
    g_target_user = g_client_cfg.last_user;
    g_active_login_cmd = g_client_cfg.last_login_cmd;

    log_debug("[MAIN] Android init " + std::to_string(g_win_w) + "x" + std::to_string(g_win_h) +
              " dir=" + exe_dir());
    start_bg_cpu_preload();
    mc_plat::net_init();

    {
        bool had_opts = std::ifstream("options_native.txt").is_open();
        g_settings.load("options_native.txt");
        if (!had_opts) {
            g_settings.render_distance = 7;
            g_settings.max_fps = 60;
            g_settings.vsync = true;
            g_settings.save("options_native.txt");
        }
    }
    g_meteor.init_defaults();
    g_meteor.sync_from_settings(g_settings);
    g_meteor.load_config();
    g_meteor.sync_to_settings(g_settings);
    init_meteor_callbacks();
    g_client.view_distance = g_settings.render_distance;

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glViewport(0, 0, g_win_w, g_win_h);

    log_debug("[MAIN] step 4: init menu UI");
    g_ui.init();
    load_menu_ui_assets();
    log_debug("[MAIN] menu UI ready");

    g_menu_open = true;
    g_menu_page = MenuPage::TITLE;
    g_android_gs = GameLoopState{};
    g_android_last_frame_t = NetClient::monotonic_now_sec();
    g_android_last_fps_t = std::chrono::high_resolution_clock::now();
    g_android_frame_count = 0;
    g_android_menu_frame_idx = 0;
    g_android_last_ime_ui = false;
    g_android_inited = true;
    return true;
}

void mc_android_resize(int w, int h) {
    g_win_w = std::max(1, w);
    g_win_h = std::max(1, h);
    glViewport(0, 0, g_win_w, g_win_h);
    on_window_resize(g_win_w, g_win_h);
}

void mc_android_frame() {
    if (!g_android_inited) return;
    mc_android_drain_events();

    static int g_android_last_focused_field = 0;
    bool want_ime = is_text_input_active();
    if (want_ime != g_android_last_ime_ui || (want_ime && g_focused_field != g_android_last_focused_field)) {
        set_ime_enabled(want_ime);
        g_android_last_ime_ui = want_ime;
        g_android_last_focused_field = g_focused_field;
    }

    auto now = std::chrono::high_resolution_clock::now();
    double frame_now_t = NetClient::monotonic_now_sec();
    double dt = frame_now_t - g_android_last_frame_t;
    if (dt > 0.1) dt = 0.1;
    if (dt < 0.0) dt = 0.0;
    g_android_last_frame_t = frame_now_t;

    g_android_frame_count++;
    if (std::chrono::duration<float>(now - g_android_last_fps_t).count() >= 1.0f) {
        g_android_gs.cur_fps = g_android_frame_count;
        g_android_frame_count = 0;
        g_android_last_fps_t = now;
        g_world.prune_far_chunks((int)std::floor(g_player.x) >> 4, (int)std::floor(g_player.z) >> 4, g_settings.render_distance);
    }

    if (g_android_gs.s_interp_applied) {
        g_player.x = g_android_gs.s_real_x; g_player.y = g_android_gs.s_real_y; g_player.z = g_android_gs.s_real_z;
        g_android_gs.s_interp_applied = false;
    }

    auto pf_t0 = std::chrono::high_resolution_clock::now();
    drain_play_packets_main(g_android_gs);
    g_touch_controls.tick();
    run_game_ticks(g_android_gs, frame_now_t, dt);
    auto pf_tick_end = std::chrono::high_resolution_clock::now();
    g_android_gs.ms_tick = g_android_gs.ms_tick * 0.90f +
        std::chrono::duration<float, std::milli>(pf_tick_end - pf_t0).count() * 0.10f;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, g_win_w, g_win_h);

    float aspect = (float)g_win_w / (float)std::max(1, g_win_h);
    float eff_fov = g_settings.fov * (g_freecam.active ? 1.0f : g_fov_mul);
    if (const auto* zm = g_meteor.find("zoom")) {
        if (zm->enabled) eff_fov = zm->get_float("fov", 25.0f);
    }
    Mat4 proj = Mat4::perspective(eff_fov * (3.14159265f / 180.0f), aspect, 0.1f, 1000.0f);
    float ex, ey, ez;
    float cam_yaw = g_player.yaw, cam_pitch = g_player.pitch;
    if (g_freecam.active) {
        ex = (float)g_freecam.x;
        ey = (float)g_freecam.y;
        ez = (float)g_freecam.z;
        cam_yaw = g_freecam.yaw;
        cam_pitch = g_freecam.pitch;
    } else {
        static float s_android_cam_yaw = 0.0f, s_android_cam_pitch = 0.0f;
        bool auto_cam = (g_baritone.is_running() || g_altoclef.active);
        if (auto_cam) {
            float ca = 1.0f - std::exp(-(float)dt * 16.0f);
            float dyaw = g_player.yaw - s_android_cam_yaw;
            while (dyaw > PI_F) dyaw -= 2.0f * PI_F;
            while (dyaw < -PI_F) dyaw += 2.0f * PI_F;
            s_android_cam_yaw += dyaw * ca;
            s_android_cam_pitch += (g_player.pitch - s_android_cam_pitch) * ca;
            cam_yaw = s_android_cam_yaw;
            cam_pitch = s_android_cam_pitch;
        } else {
            s_android_cam_yaw = g_player.yaw;
            s_android_cam_pitch = g_player.pitch;
        }
        float target_eye = g_player.eye_height;
        float e_alpha = std::min(1.0f, (float)dt * 14.0f);
        g_smooth_eye_h += (target_eye - g_smooth_eye_h) * e_alpha;
        ex = (float)g_player.x;
        ey = (float)g_player.y + g_smooth_eye_h;
        ez = (float)g_player.z;

        if (g_camera_mode != 0 && (has_active_session() || g_client.sync.has_spawned)) {
            float fwd_x, fwd_y, fwd_z;
            g_player.get_forward(fwd_x, fwd_y, fwd_z);
            float dir_x = (g_camera_mode == 1) ? -fwd_x : fwd_x;
            float dir_y = (g_camera_mode == 1) ? -fwd_y : fwd_y;
            float dir_z = (g_camera_mode == 1) ? -fwd_z : fwd_z;
            float max_d = 4.0f;
            float dist = max_d;
            for (float t = 0.25f; t <= max_d; t += 0.12f) {
                int bx = (int)std::floor(ex + dir_x * t);
                int by = (int)std::floor(ey + dir_y * t);
                int bz = (int)std::floor(ez + dir_z * t);
                if (g_player.is_block_solid(g_world, g_blockdata, bx, by, bz)) {
                    dist = std::max(0.35f, t - 0.18f);
                    break;
                }
            }
            ex += dir_x * dist;
            ey += dir_y * dist;
            ez += dir_z * dist;
            if (g_camera_mode == 2) {
                cam_yaw += PI_F;
                cam_pitch = -cam_pitch;
            }
        }
    }
    Mat4 view = Mat4::look_at(ex, ey, ez, cam_yaw, cam_pitch);
    bool render_world = has_active_session() || g_client.sync.has_spawned;
    bool underwater = false;
    if (render_world && g_gameplay_assets_ready) {
        uint16_t eye_state = g_world.get((int)std::floor(ex), (int)std::floor(ey), (int)std::floor(ez));
        underwater = (eye_state < g_blockdata.nStates && g_blockdata.states[eye_state].fluid == 1);
    }
    RaycastResult hit{};
    int64_t cur_day_time = g_client.dayTime.load();
    if (const auto* tcm = g_meteor.find("timechanger")) {
        if (tcm->enabled) cur_day_time = (int64_t)std::round(tcm->get_float("time", 6.0f) * 1000.0f);
    }
    bool eff_bright = g_settings.bright_lighting || g_meteor.is_on("fullbright");
    DayNightParams dn = ChunkMesher::compute_day_night_params(cur_day_time, eff_bright, g_client.dimension_kind.load());
    if (!render_world) glClearColor(0.07f, 0.07f, 0.09f, 1.0f);
    else if (underwater) glClearColor(0.06f, 0.22f, 0.52f, 1.0f);
    else glClearColor(dn.fog_r, dn.fog_g, dn.fog_b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    render_world_3d(g_android_gs, proj, view, ex, ey, ez, cam_yaw, cam_pitch, eff_fov, aspect,
                    underwater, cur_day_time, eff_bright, dn, render_world, dt, hit);
    auto pf_ui_t0 = std::chrono::high_resolution_clock::now();
    if (!g_world_loading.active) {
        render_2d_hud(g_android_gs, ex, ey, ez, render_world, underwater, hit, dt);
    }
    if (!render_world && g_menu_open && g_panorama.ready()) {
        g_panorama.render(aspect, (float)dt, true);
        if (g_menu_page != MenuPage::TITLE) {
            g_ui.apply_backdrop_blur(g_win_w, g_win_h, 0, 0.08f, 0.14f);
        }
    }
    if (render_world && (g_menu_open || g_meteor.gui_open)) {
        g_ui.flush(g_win_w, g_win_h);
        g_ui.apply_backdrop_blur(g_win_w, g_win_h, 0, 0.14f, 0.24f);
    }
    render_menu_screens(render_world);
    if (g_world_loading.active) {
        update_world_loading_screen();
        render_world_loading_screen(aspect, dt);
    } else {
        render_hud_overlays(g_android_gs, proj, view, ex, ey, ez, render_world);
        render_inventory_screen();
        render_death_screen(dt);
    }
    g_ui.flush(g_win_w, g_win_h);
    auto pf_end = std::chrono::high_resolution_clock::now();
    g_android_gs.ms_ui = g_android_gs.ms_ui * 0.90f +
        std::chrono::duration<float, std::milli>(pf_end - pf_ui_t0).count() * 0.10f;
    g_android_gs.ms_frame = g_android_gs.ms_frame * 0.90f +
        std::chrono::duration<float, std::milli>(pf_end - pf_t0).count() * 0.10f;

    static double s_perf_log_t = 0.0;
    if (render_world && frame_now_t - s_perf_log_t >= 3.0) {
        s_perf_log_t = frame_now_t;
        char pbuf[220];
        snprintf(pbuf, sizeof(pbuf),
                 "[PERF] fps=%d frame=%.1fms (tick=%.1f ter=%.1f sky=%.1f ent=%.1f ui=%.1f) dc=%d tris=%d rd=%d anim=%d",
                 g_android_gs.cur_fps, g_android_gs.ms_frame, g_android_gs.ms_tick,
                 g_android_gs.ms_terrain, g_android_gs.ms_sky_cloud, g_android_gs.ms_ent,
                 g_android_gs.ms_ui, g_android_gs.frame_terrain_dc, g_android_gs.frame_terrain_tris,
                 g_settings.render_distance, g_settings.anim_textures ? 1 : 0);
        log_debug(pbuf);
    }

    g_android_menu_frame_idx++;
    if (g_android_menu_frame_idx == 1) {
        log_debug("[MAIN] first_frame_shown");
    }
    if (g_android_gs.s_interp_applied) {
        g_player.x = g_android_gs.s_real_x; g_player.y = g_android_gs.s_real_y; g_player.z = g_android_gs.s_real_z;
        g_android_gs.s_interp_applied = false;
    }
}

void mc_android_shutdown() {
    if (!g_android_inited) return;
    g_android_inited = false;
    if (g_preload_thread.joinable()) g_preload_thread.join();
    g_mesh_pool.stop();
    g_skin_mgr.shutdown();
    g_client.disconnect();
    g_world_loading.join_boot_thread();
    g_embedded_srv.stop_world();
    log_debug("[ANDROID] shutdown complete");
}
#endif // __ANDROID__

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR lpCmdLine, int nCmdShow) {
    (void)nCmdShow;
    return run_app(lpCmdLine ? std::string(lpCmdLine) : std::string(), hInstance);
}
#elif !defined(__ANDROID__)
int main(int argc, char** argv) {
    std::string cmd;
    for (int i = 1; i < argc; i++) {
        if (i > 1) cmd.push_back(' ');
        cmd += argv[i];
    }
    return run_app(cmd);
}
#endif
