#pragma once
// 20 TPS client physics/protocol tick loop, packet draining, chunk meshing, and Freecam update

struct GameLoopState {
    bool running = true;
    int cur_fps = 0;
    float avg_render_ms = 0.5f;
    float ms_tick = 0.0f;
    float ms_terrain = 0.0f;
    float ms_sky_cloud = 0.0f;
    float ms_ent = 0.0f;
    float ms_ui = 0.0f;
    float ms_frame = 0.0f;
    int frame_terrain_dc = 0;
    int frame_terrain_tris = 0;
    float s_total_run_time = 0.0f;
    bool is_dead = false;
    bool s_interp_applied = false;
    double s_real_x = 0.0, s_real_y = 0.0, s_real_z = 0.0;
    double s_sx = 0.0, s_sy = 0.0, s_sz = 0.0;
    float s_syaw = 0.0f, s_spitch = 0.0f;
    bool s_sground = false, s_lasthcol = false;
    int s_reminder = 0;
    uint8_t s_last_input = 0;
    bool s_last_sprint = false;
    double s_acc = 0.0;
    bool s_test_walk = false, s_test_parkour = false, s_test_jump = false;
    bool s_test_sprint = false, s_test_mine = false, s_test_inv = false;
    bool s_test_combat = false, s_test_combat_attack = false, s_test_mob_smooth = false;
    bool s_auto_snap = false;
    std::vector<BlockVertex> opaque_buf, trans_buf;
};

void drain_play_packets_main(GameLoopState& gs);

void run_game_ticks(GameLoopState& gs, double frame_now_t, double dt);
