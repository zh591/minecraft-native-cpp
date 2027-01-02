// Android native init, resize, frame loop & shutdown extracted from main.cpp.
#ifdef __ANDROID__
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
#include "camera_fx.hpp"
#include "headless_tests.hpp"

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
    apply_camera_bob_and_hurt(view);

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
    join_bg_cpu_preload();
    g_mob_predictor.stop();
    g_mesh_pool.stop();
    g_skin_mgr.shutdown();
    g_client.disconnect();
    g_world_loading.join_boot_thread();
    g_embedded_srv.stop_world();
    log_debug("[ANDROID] shutdown complete");
}
#endif // __ANDROID__
