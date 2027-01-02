#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "automation_bridge.hpp"
#include "menu_ui.hpp"
#include "input_wndproc.hpp"
#include "game_tick.hpp"
#include "world_render.hpp"
#include "hud_and_inventory.hpp"

void drain_play_packets_main(GameLoopState& gs) {
        g_client.drain_play_packets(
            [&](const NetClient::TeleportData& tp) {
                float cur_vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
                float cur_vpitch = -g_player.pitch * (180.0f / PI_F);

                double fx = (tp.flags & 1) ? g_player.x + tp.x : tp.x;
                double fy = (tp.flags & 2) ? g_player.y + tp.y : tp.y;
                double fz = (tp.flags & 4) ? g_player.z + tp.z : tp.z;
                float fyaw = (tp.flags & 8) ? cur_vyaw + tp.yaw : tp.yaw;
                float fpitch = (tp.flags & 16) ? cur_vpitch + tp.pitch : tp.pitch;
                double fvx = (tp.flags & 32) ? g_player.vx + tp.vx : tp.vx;
                double fvy = (tp.flags & 64) ? g_player.vy + tp.vy : tp.vy;
                double fvz = (tp.flags & 128) ? g_player.vz + tp.vz : tp.vz;

                double dist_sq = (g_player.x - fx) * (g_player.x - fx) +
                                 (g_player.y - fy) * (g_player.y - fy) +
                                 (g_player.z - fz) * (g_player.z - fz);
                double old_x = g_player.x, old_y = g_player.y, old_z = g_player.z;
                if (g_baritone.is_running()) {
                    double tp_dist = std::sqrt(dist_sq);
                    if (tp_dist > 0.8) {
                        baritone_log_line("[SETBACK] from=(" + std::to_string(old_x) + "," + std::to_string(old_y) + "," +
                                          std::to_string(old_z) + ") to=(" + std::to_string(fx) + "," + std::to_string(fy) +
                                          "," + std::to_string(fz) + ") dist=" + std::to_string(tp_dist) +
                                          " flags=" + std::to_string(tp.flags) + " status=" + g_baritone.status_text);
                    }
                }
                g_player.x = fx;
                g_player.y = fy;
                g_player.z = fz;
                if (dist_sq < 0.25 && dist_sq > 1e-8) {
                    g_player.prev_x = old_x; g_player.prev_y = old_y; g_player.prev_z = old_z;
                } else {
                    g_player.prev_x = g_player.x; g_player.prev_y = g_player.y; g_player.prev_z = g_player.z;
                }
                g_player.vx = fvx;
                g_player.vy = fvy;
                g_player.vz = fvz;

                // Keep camera angle continuous on relative-rotation setbacks (flags & 8/16),
                // and sync accurately on absolute teleports.
                if (!(tp.flags & 8) || tp.yaw != 0.0f) {
                    g_player.yaw = (180.0f - fyaw) * (PI_F / 180.0f);
                }
                if (!(tp.flags & 16) || tp.pitch != 0.0f) {
                    g_player.pitch = -fpitch * (PI_F / 180.0f);
                }

                Player::AABB probe = g_player.get_player_box(g_player.x, g_player.y - 1.0e-3, g_player.z);
                g_player.on_ground = Player::box_collides(g_world, g_blockdata, probe);
                if (g_baritone.is_running() && dist_sq > 0.8 * 0.8) {
                    g_baritone.on_server_teleport(fx, fy, fz);
                }

                gs.s_sx = g_player.x; gs.s_sy = g_player.y; gs.s_sz = g_player.z;
                gs.s_syaw = 180.0f - g_player.yaw * (180.0f / PI_F);
                gs.s_spitch = -g_player.pitch * (180.0f / PI_F);
                gs.s_sground = false;
                gs.s_lasthcol = false;
                gs.s_reminder = 0;

                {
                    std::lock_guard<std::mutex> l(g_client.sync.m);
                    g_client.sync.cur_x = fx; g_client.sync.cur_y = fy; g_client.sync.cur_z = fz;
                    g_client.sync.cur_yaw = gs.s_syaw; g_client.sync.cur_pitch = gs.s_spitch;
                    g_client.sync.has_spawned = true;
                }

                log_debug("[RECV_TELEPORT] tid=" + std::to_string(tp.tid) +
                          " raw_pos=(" + std::to_string(tp.x) + ", " + std::to_string(tp.y) + ", " + std::to_string(tp.z) +
                          ") final_pos=(" + std::to_string(fx) + ", " + std::to_string(fy) + ", " + std::to_string(fz) +
                          ") flags=" + std::to_string(tp.flags) +
                          " vel=(" + std::to_string(fvx) + ", " + std::to_string(fvy) + ", " + std::to_string(fvz) + ")");

                g_client.send_teleport_ack(tp.tid, fx, fy, fz, fyaw, fpitch);
            },
            [&](double fx, double fy, double fz, bool is_add) {
                if (const auto* vm = g_meteor.find("velocity")) {
                    if (vm->enabled) {
                        double h_mul = vm->get_float("horiz", 0.0f);
                        double v_mul = vm->get_float("vert", 0.0f);
                        fx *= h_mul; fy *= v_mul; fz *= h_mul;
                    }
                }
                if (is_add) {
                    g_player.vx += fx;
                    g_player.vy += fy;
                    g_player.vz += fz;
                } else {
                    g_player.vx = fx;
                    g_player.vy = fy;
                    g_player.vz = fz;
                }
            }
        );
}
void run_game_ticks(GameLoopState& gs, double frame_now_t, double dt) {
    gs.s_total_run_time += (float)dt;
    g_anim_time += (float)dt;
    g_selected_slot_atomic.store(g_player.selected_slot);
        // Sync server-driven hotbar slot updates (join, respawn, SetHeldSlot)
        static bool s_join_slot_synced = false;
        {
            static uint32_t s_last_held_ver = 0;
            uint32_t hv = g_client.server_held_slot_ver.load();
            if (hv != s_last_held_ver) {
                s_last_held_ver = hv;
                int hs = g_client.server_held_slot.load();
                if (hs >= 0 && hs < 9) {
                    g_player.selected_slot = hs;
                    g_attack_cd_elapsed = 0.0f;
                    s_join_slot_synced = false;
                }
            }
        }

        // Check if player's current chunk is loaded from server
        int pcx = (int)std::floor(g_player.x) >> 4;
        int pcz = (int)std::floor(g_player.z) >> 4;
        bool chunk_loaded = (g_world.find(pcx, pcz) != nullptr);
        bool is_dead = g_client.health.load() <= 0.0f;
    gs.is_dead = is_dead;

        double timer_speed = 1.0;
        if (const auto* tm = g_meteor.find("timer")) {
            if (tm->enabled) {
                timer_speed = std::clamp((double)tm->get_float("speed", 1.5f), 0.2, 4.0);
                g_meteor.find("timer")->hud_tag = std::to_string((int)(timer_speed * 10.0) / 10) + "." + std::to_string(((int)(timer_speed * 10.0)) % 10) + "x";
            }
        }
        gs.s_acc += dt * timer_speed;   // real time always counts; only the simulation below is gated
        if (gs.s_acc > 2.0) gs.s_acc = 2.0;   // sanity cap only (vanilla resets after 10 catch-up ticks)


        if (g_client.state.load() == NetClient::DISCONNECTED && g_client.sync.has_spawned) {
            {
                std::lock_guard<std::mutex> l(g_client.sync.m);
                g_client.sync.has_spawned = false;
            }
            bool was_singleplayer = g_embedded_srv.is_running();
            g_altoclef.stop();
            g_baritone.clear_goal();
            if (g_freecam.active) g_freecam.exit();
            g_mining = {};
            g_lmb_down = false;
            g_rmb_down = false;
            g_is_eating = false;
            g_is_using_item = false;
            g_inventory_open = false;
            g_chat_open = false;
            g_meteor.gui_open = false;
            g_death_screen = {};
            set_ime_enabled(false);
            if (was_singleplayer) {
                g_embedded_srv.stop_world();
            }
            g_menu_open = true;
            g_menu_page = was_singleplayer ? MenuPage::SINGLEPLAYER : MenuPage::SERVER_LIST;
            g_focused_field = 0;
            lock_mouse(false);
        }

        if (!g_client.sync.has_spawned) {
            g_player.sprinting = false;
            g_player.prev_fw = false;
            g_player.sprint_trigger_time = 0;
            gs.s_last_sprint = false;
            gs.s_last_input = 0;
            g_mining.active = false;
            g_mining.progress = 0.0f;
            if (g_freecam.active) g_freecam.exit();
            if (g_baritone.running) g_baritone.clear_goal();
            if (g_altoclef.active) g_altoclef.stop();
        }
        if (g_client.sync.has_spawned && chunk_loaded && g_client.playing()) {
            if (!s_join_slot_synced) {
                s_join_slot_synced = true;
                if (g_player.selected_slot > 0 && g_player.selected_slot < 9) {
                    g_client.send_held_slot(g_player.selected_slot);
                    g_client.flush_out();
                }
            }
            // CLI automated verification triggers (for Meteor UI / Baritone / Freecam / Manual Mining tests)
            static bool s_test_util_ui_done = false;
            if ((g_test_util_ui_flag || g_test_meteor_gui_flag) && !s_test_util_ui_done && gs.s_total_run_time >= 1.8f) {
                s_test_util_ui_done = true;
                if (!g_meteor.gui_open) toggle_util_ui();
            }
            static bool s_test_settings_done = false;
            if (!g_test_meteor_settings_id.empty() && !s_test_settings_done && gs.s_total_run_time >= 1.8f) {
                s_test_settings_done = true;
                if (!g_meteor.gui_open) toggle_util_ui();
                if (auto* mod = g_meteor.find(g_test_meteor_settings_id)) {
                    g_meteor.settings_mod_idx = (int)(mod - g_meteor.modules.data());
                    g_meteor.set_win_pos_inited = false;
                }
            }
            static bool s_test_esp_done = false;
            if (g_test_meteor_esp_flag && !s_test_esp_done && gs.s_total_run_time >= 1.8f) {
                s_test_esp_done = true;
                const char* ids[] = { "esp", "tracers", "storageesp", "fullbright", "autosprint", "nametags" };
                for (const char* id : ids) {
                    if (auto* m = g_meteor.find(id)) {
                        if (!m->enabled) g_meteor.toggle_module(*m);
                    }
                }
                update_storage_esp_cache(32);
            }
            static bool s_test_xray_done = false;
            if (g_test_meteor_xray_flag && !s_test_xray_done && gs.s_total_run_time >= 1.8f) {
                s_test_xray_done = true;
                if (auto* m = g_meteor.find("fullbright")) { if (!m->enabled) g_meteor.toggle_module(*m); }
                if (auto* m = g_meteor.find("xray")) { if (!m->enabled) g_meteor.toggle_module(*m); }
                sync_xray_from_meteor();
            }
            static bool s_test_pause_done = false;
            if (g_test_pause_flag && !s_test_pause_done && gs.s_total_run_time >= 1.8f) {
                s_test_pause_done = true;
                g_menu_open = true;
                g_menu_page = MenuPage::PAUSE;
                g_show_f3 = false;
                lock_mouse(false);
            }
            static bool s_test_options_done = false;
            if (g_test_options_flag && !s_test_options_done && gs.s_total_run_time >= 1.8f) {
                s_test_options_done = true;
                g_options_return_page = MenuPage::PAUSE;
                g_menu_open = true;
                g_menu_page = MenuPage::OPTIONS;
                g_show_f3 = false;
                lock_mouse(false);
            }
            static bool s_test_sky_done = false;
            if (g_test_sky_clouds_flag && !s_test_sky_done && gs.s_total_run_time >= 1.6f) {
                s_test_sky_done = true;
                g_show_f3 = false;
                g_player.pitch = 0.62f; // ~+35.5 deg up toward 3D clouds
                g_player.yaw = 0.35f;
            }
            static bool s_test_chat_sug_done = false;
            if (g_test_chat_suggest_flag && !s_test_chat_sug_done && gs.s_total_run_time >= 1.8f) {
                s_test_chat_sug_done = true;
                g_show_f3 = false;
                g_chat_open = true;
                g_chat_input = g_test_chat_suggest_text;
                g_chat_cursor = g_chat_input.size();
                g_chat_sug_root_prefetched = true;
                refresh_chat_suggestions(true, true);
                lock_mouse(false);
            }
            static bool s_test_dodge_done = false;
            if (g_test_mob_dodge_flag && !s_test_dodge_done && gs.s_total_run_time >= 1.6f) {
                s_test_dodge_done = true;
                if (auto* ad = g_meteor.find("arrowdodge")) { if (!ad->enabled) g_meteor.toggle_module(*ad); }
                if (auto* ma = g_meteor.find("mobavoid")) { if (!ma->enabled) g_meteor.toggle_module(*ma); }
            }
            static bool s_test_bar_started = false;
            if (g_test_baritone_has_goal && !g_test_freecam_pick_flag && !s_test_bar_started && gs.s_total_run_time >= 1.8f) {
                s_test_bar_started = true;
                g_settings.baritone_break = g_test_baritone_xz_only ? true : g_test_baritone_break_flag;
                g_settings.baritone_place = g_test_baritone_xz_only ? true : g_test_baritone_place_flag;
                g_settings.baritone_parkour = true;
                g_settings.baritone_sprint = true;
                g_settings.baritone_sprint_jump = true;
                g_settings.baritone_avoid_mobs = true;
                g_settings.baritone_render_path = true;
                g_meteor.sync_from_settings(g_settings);
                plan_and_start_baritone(g_test_bar_gx, g_test_bar_gy, g_test_bar_gz, !g_test_baritone_xz_only);
            }
            static bool s_test_alto_started = false;
            if (g_test_altoclef_flag && !s_test_alto_started && gs.s_total_run_time >= 1.8f) {
                s_test_alto_started = true;
                g_altoclef.start_expedition(g_test_bar_gx, g_test_bar_gy, g_test_bar_gz, true);
            }
            static bool s_test_alto_sh_started = false;
            if (g_test_altoclef_shelter_flag && !s_test_alto_sh_started && gs.s_total_run_time >= 1.8f) {
                s_test_alto_sh_started = true;
                g_altoclef.trigger_shelter_now();
            }
            static bool s_test_alto_get_started = false;
            if (g_test_altoclef_get_flag && !s_test_alto_get_started && gs.s_total_run_time >= 1.8f) {
                s_test_alto_get_started = true;
                g_altoclef.start_get_item(g_test_altoclef_get_item, g_test_altoclef_get_count);
            }
            static int s_test_fc_stage = 0;
            static float s_test_fc_t = 0.0f;
            if (g_test_freecam_pick_flag && g_test_baritone_has_goal) {
                if (s_test_fc_stage == 0 && gs.s_total_run_time >= 1.8f) {
                    s_test_fc_stage = 1;
                    s_test_fc_t = gs.s_total_run_time;
                    g_settings.baritone_break = g_test_baritone_break_flag;
                    g_settings.baritone_place = g_test_baritone_place_flag;
                    g_settings.baritone_parkour = true;
                    g_settings.baritone_sprint = true;
                    g_settings.baritone_render_path = true;
                    g_freecam.enter(g_player);
                    double tx = g_test_bar_gx + 0.5;
                    double ty = (double)g_test_bar_gy - 0.1;
                    double tz = g_test_bar_gz + 0.5;
                    g_freecam.x = g_player.x - 3.5;
                    g_freecam.y = g_player.y + 8.5;
                    g_freecam.z = g_player.z - 5.0;
                    double ax = tx - g_freecam.x, ay = ty - g_freecam.y, az = tz - g_freecam.z;
                    double ah = std::max(1e-4, std::hypot(ax, az));
                    g_freecam.yaw = (float)std::atan2(-ax, -az);
                    g_freecam.pitch = (float)std::atan2(ay, ah);
                    log_debug("[FREECAM_TEST_ENTER] cam=(" + std::to_string(g_freecam.x) + "," +
                              std::to_string(g_freecam.y) + "," + std::to_string(g_freecam.z) + ")");
                } else if (s_test_fc_stage == 1 && gs.s_total_run_time >= s_test_fc_t + 0.5f) {
                    s_test_fc_stage = 2;
                    pick_freecam_goal(true);
                    log_debug("[FREECAM_TEST_PICK] running=" + std::to_string((int)g_baritone.is_running()) +
                              " steps=" + std::to_string(g_baritone.path.size()));
                }
            }
            // Vanilla Minecraft.runTick(): consume whole 50 ms ticks and carry the
            // remainder, so the client clock stays exactly at 20 TPS. Clamping the
            // accumulator (an earlier attempt to avoid bursts) silently discarded time
            // and made the client run at ~18.25 TPS - Grim's server-side simulation then
            // drifts one tick ahead of us and flags every movement. Vanilla caps a frame
            // at 10 catch-up ticks and drops the rest only after a real stall.
            int ticks = 0;
            while (gs.s_acc >= 0.05) {
                gs.s_acc -= 0.05;
                if (++ticks > 10) { gs.s_acc = 0.0; break; }
                g_client.tick_day_time();
                static int s_meteor_tick = 0;
                s_meteor_tick++;
                double tick_prev_x = g_player.x, tick_prev_z = g_player.z;

                bool can_input = !g_chat_open && !g_menu_open && !g_meteor.gui_open && !g_inventory_open && !is_dead;
                bool manual_in = can_input && !g_freecam.active;
                bool focused = mc_plat::is_window_focused();
                auto phys_key = [&](int vk) -> bool {
                    return mc_plat::is_key_down(vk);
                };
                (void)focused;
                bool kw = manual_in && (phys_key('W') || phys_key(VK_UP));
                bool ks = manual_in && (phys_key('S') || phys_key(VK_DOWN));
                bool ka = manual_in && (phys_key('A') || phys_key(VK_LEFT));
                bool kd = manual_in && (phys_key('D') || phys_key(VK_RIGHT));
                bool ksp = manual_in && phys_key(VK_SPACE);
                bool ksh = manual_in && (phys_key(VK_SHIFT) || phys_key(VK_LSHIFT) || phys_key(VK_RSHIFT));
                bool ctrl_down = phys_key(VK_CONTROL) || phys_key(VK_LCONTROL) || phys_key(VK_RCONTROL);
                bool kct = manual_in && ctrl_down;
                if (gs.s_test_walk && gs.s_total_run_time >= 4.0f && gs.s_total_run_time <= 7.0f) kw = true;
                if (gs.s_test_parkour && gs.s_total_run_time >= 2.0f) {
                    kw = true;
                    if (std::fmod(gs.s_total_run_time, 1.4f) < 0.12f) ksp = true;
                }
                if (gs.s_test_jump && gs.s_total_run_time >= 2.0f && gs.s_total_run_time < 7.0f) {
                    kw = true;                                   // walk forward the whole time
                    if (gs.s_total_run_time >= 3.0f && gs.s_total_run_time < 3.12f) ksp = true;   // one jump
                }
                if (gs.s_test_sprint && gs.s_total_run_time >= 2.0f && gs.s_total_run_time < 7.0f) {
                    kw = true;
                    if (gs.s_total_run_time >= 2.5f && gs.s_total_run_time < 2.75f) kct = true; // brief Ctrl tap
                }

                // Manual mining verification hook (--test-manual-mine, pure Vanilla, zero cheats)
                bool sim_manual_mine = g_test_manual_mine_flag && (gs.s_total_run_time >= 2.0f && gs.s_total_run_time < 11.5f);
                if (sim_manual_mine && !g_mining.active) {
                    static float s_mm_pitch = -0.68f;
                    RaycastResult tr = g_player.raycast(g_world, g_blockdata, 4.5f);
                    if (!tr.hit) {
                        const float pitches[5] = { -0.68f, -0.88f, -0.48f, -1.10f, -0.30f };
                        for (int pi = 0; pi < 5; pi++) {
                            g_player.pitch = pitches[pi];
                            tr = g_player.raycast(g_world, g_blockdata, 4.5f);
                            if (tr.hit) { s_mm_pitch = pitches[pi]; break; }
                        }
                    }
                    if (!tr.hit) {
                        g_player.yaw += 0.35f;
                        g_player.pitch = s_mm_pitch;
                    } else if (g_mining.finish_cooldown == 0) {
                        g_queued_lmb_click = true;
                    }
                }

                // Sync physics-level Meteor Movement modules (all default OFF -> pure Vanilla)
                g_player.safe_walk = g_meteor.is_on("safewalk");
                g_player.jesus_solid = g_meteor.is_on("jesus");
                g_player.max_up_step = g_meteor.is_on("step") ? g_meteor.find("step")->get_float("height", 1.25f) : 0.6f;
                if (const auto* spm = g_meteor.find("speed")) {
                    g_player.speed_mul = spm->enabled ? (double)spm->get_float("factor", 1.35f) : 1.0;
                    if (spm->enabled) g_meteor.find("speed")->hud_tag = (spm->get_enum("mode", 0) == 0 ? "Strafe" : "Vanilla");
                }
                {
                    // Vanilla jump velocity is 0.42 (plus block jump factor); Jump Boost
                    // adds 0.1*(amplifier+1). The native client used to ignore the effect,
                    // so it could not make the same jumps a real-client player can.
                    double jumpMul = 1.0;
                    int ja = g_client.jumpAmp.load();
                    if (ja >= 0) jumpMul = (0.42 + 0.1 * (double)(ja + 1)) / 0.42;
                    if (const auto* hjm = g_meteor.find("highjump")) {
                        if (hjm->enabled) jumpMul *= (double)hjm->get_float("multiplier", 1.5f);
                    }
                    g_player.jump_mul = jumpMul;
                    g_settings.baritone_jump_mul = (float)jumpMul;
                }
                if (manual_in && g_meteor.is_on("autowalk")) {
                    kw = true;
                    if (g_meteor.find("autowalk")->get_bool("jump", true) && g_player.h_collision && g_player.on_ground) ksp = true;
                }
                if (manual_in && g_meteor.is_on("autosprint") && kw && !ksh) {
                    kct = true;
                }
                if (manual_in && g_meteor.is_on("parkour") && g_player.on_ground && !ksh && (kw || ks || ka || kd)) {
                    bool spr_only = g_meteor.find("parkour")->get_bool("sprint_only", false);
                    if (!spr_only || g_player.sprinting || kct) {
                        float fwd = (kw ? 1.0f : 0.0f) - (ks ? 1.0f : 0.0f);
                        float str = (kd ? 1.0f : 0.0f) - (ka ? 1.0f : 0.0f);
                        float sy = std::sin(g_player.yaw), cy = std::cos(g_player.yaw);
                        double mx = (double)(-sy * fwd + cy * str);
                        double mz = (double)(-cy * fwd - sy * str);
                        double mh = std::hypot(mx, mz);
                        if (mh > 1e-4) {
                            int ax = (int)std::floor(g_player.x + (mx / mh) * 0.38);
                            int ay = (int)std::floor(g_player.y - 0.5);
                            int az = (int)std::floor(g_player.z + (mz / mh) * 0.38);
                            if (!g_player.is_block_solid(g_world, g_blockdata, ax, ay, az)) {
                                ksp = true;
                            }
                        }
                    }
                }
                if (manual_in && g_meteor.is_on("jesus") && g_meteor.find("jesus")->get_bool("auto_float", true) && g_player.in_water && !ksh) {
                    ksp = true;
                }
                if (const auto* afk = g_meteor.find("antiafk")) {
                    if (afk->enabled && !is_dead && !kw && !ks && !ka && !kd) {
                        int iv = std::max(1, (int)std::round(afk->get_float("interval", 8.0f))) * 20;
                        if ((s_meteor_tick % iv) == 0) {
                            g_player.yaw += 0.25f;
                            if (afk->get_bool("jump", true) && g_player.on_ground) ksp = true;
                        }
                    }
                }
                if (g_meteor.is_on("autorespawn") && is_dead) {
                    static int s_respawn_wait = 0;
                    int dly = (int)std::round(g_meteor.find("autorespawn")->get_float("delay", 0.3f) * 20.0f);
                    if (++s_respawn_wait >= dly) {
                        s_respawn_wait = 0;
                        g_client.send_respawn();
                    }
                }
                if (const auto* alm = g_meteor.find("autolog")) {
                    if (alm->enabled && !is_dead && g_client.playing()) {
                        float thr = alm->get_float("health", 6.0f);
                        if (g_client.health.load() > 0.0f && g_client.health.load() <= thr) {
                            g_meteor.find("autolog")->enabled = false;
                            g_client.disconnect();
                            g_menu_open = true;
                            g_menu_page = MenuPage::SERVER_LIST;
                            lock_mouse(false);
                            g_client.add_chat((const char*)u8"[AutoLog] 生命值过低，已自动安全断开连接");
                            break;
                        }
                    }
                }

                auto try_attack_with_modules = [&](int target_eid) {
                    if (const auto* awm = g_meteor.find("autoweapon")) {
                        if (awm->enabled) {
                            int bws = find_best_weapon_slot(awm->get_bool("prefer_axe", false));
                            if (bws >= 0 && bws < 9 && bws != g_player.selected_slot) {
                                if (awm->get_bool("swap_back", false)) g_auto_weapon_prev_slot = g_player.selected_slot;
                                g_player.selected_slot = bws;
                                g_client.send_held_slot(bws);
                            }
                        }
                    }
                    if (const auto* crm = g_meteor.find("criticals")) {
                        if (crm->enabled && g_player.on_ground && !g_player.in_water) {
                            float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
                            float vpitch = -g_player.pitch * (180.0f / PI_F);
                            g_client.send_move_ex(g_player.x, g_player.y + 0.0625, g_player.z, vyaw, vpitch, false, false, true, false);
                            g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, false, false, true, false);
                        }
                    }
                    int held_iid = 0;
                    std::string held_name;
                    {
                        std::lock_guard<std::mutex> l(g_client.slotsMtx);
                        int hs = 36 + g_player.selected_slot;
                        if (hs >= 0 && hs < (int)g_client.player_slots.size()) held_iid = g_client.player_slots[hs].id;
                    }
                    if (held_iid > 0 && held_iid < (int)g_item_names.size()) held_name = g_item_names[held_iid];
                    float cd_sec = std::max(0.05f, get_attack_cooldown_sec(held_iid));
                    float cd_prog = std::clamp(g_attack_cd_elapsed / cd_sec, 0.0f, 1.0f);
                    bool is_sword = (held_name.size() >= 6 && held_name.compare(held_name.size() - 6, 6, "_sword") == 0);
                    bool is_crit = (!g_player.on_ground && !g_player.in_water && g_player.vy < -0.05 && cd_prog > 0.9f);
                    bool is_sweep = (is_sword && g_player.on_ground && !g_player.sprinting && cd_prog > 0.9f);
                    if (g_player.sprinting) {
                        g_player.vx *= 0.6;
                        g_player.vz *= 0.6;
                        g_player.sprinting = false;
                    }
                    bool target_alive = false;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        auto it = g_client.entities.find(target_eid);
                        if (it != g_client.entities.end() && it->second.death_time <= 0.0f) {
                            target_alive = true;
                            const Entity& te = it->second;
                            float tx = (float)(te.render_inited ? te.render_x : te.x);
                            float ty = (float)(te.render_inited ? te.render_y : te.y) + std::max(0.35f, te.height * 0.55f);
                            float tz = (float)(te.render_inited ? te.render_z : te.z);
                            g_particles.spawn_hit_fx(tx, ty, tz, is_crit, is_sweep, g_player.yaw);
                        }
                    }
                    if (!target_alive) return;
                    g_client.send_attack(target_eid);
                    g_hand_swing = 0.001f;
                    g_attack_cd_elapsed = 0.0f;
                };

                // Process queued LMB click, mining, and --test-combat BEFORE movement & tick_end (matches Vanilla handleKeybinds order & passes GrimAC Post)
                bool started_mining_this_tick = false;
                if (g_queued_lmb_click) {
                    g_queued_lmb_click = false;
                    if (can_input && !g_freecam.active && (g_mouse_locked || sim_manual_mine)) {
                        float attack_reach = current_entity_reach();
                        EntityRaycastResult ent_res;
                        {
                            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                            ent_res = raycast_entity(g_player, g_client.entities, g_client.entityId.load(), attack_reach);
                        }
                        RaycastResult block_res = g_player.raycast(g_world, g_blockdata, current_block_reach());
                        double block_dist = block_res.hit ? std::sqrt((block_res.hit_x - g_player.x)*(block_res.hit_x - g_player.x) +
                                                                      (block_res.hit_y - (g_player.y + g_player.eye_height))*(block_res.hit_y - (g_player.y + g_player.eye_height)) +
                                                                      (block_res.hit_z - g_player.z)*(block_res.hit_z - g_player.z)) : 999.0;
                        if (ent_res.hit && ent_res.dist <= block_dist) {
                            try_attack_with_modules(ent_res.entity_id);
                        } else if (block_res.hit) {
                            g_client.send_swing();
                            g_hand_swing = 0.001f;
                            g_attack_cd_elapsed = 0.0f;
                            if (g_client.gameMode == 1) {
                                g_client.send_block_action(0, block_res.bx, block_res.by, block_res.bz, block_res.face);
                                { g_client.push_break_fx(block_res.bx, block_res.by, block_res.bz, g_world.get(block_res.bx, block_res.by, block_res.bz)); g_world.set(block_res.bx, block_res.by, block_res.bz, 0); }
                            } else if (g_mining.finish_cooldown == 0) {
                                start_mining_block(block_res);
                                started_mining_this_tick = true;
                            }
                        } else {
                            g_client.send_swing();
                            g_hand_swing = 0.001f;
                            g_attack_cd_elapsed = 0.0f;
                        }
                    }
                }

                // KillAura / TriggerBot / BowAimbot
                if (manual_in && g_meteor.is_on("killaura") && !g_is_eating) {
                    const auto* kam = g_meteor.find("killaura");
                    float krange = kam->get_float("range", 4.2f);
                    bool kp = kam->get_bool("players", true);
                    bool km = kam->get_bool("mobs", true);
                    bool ka_f = kam->get_bool("animals", false);
                    bool krot = kam->get_bool("rotate", true);
                    bool kcd = kam->get_bool("cooldown", true);
                    bool ksw = kam->get_bool("auto_switch", false);
                    int prio = kam->get_enum("priority", 0);

                    int best_eid = -1;
                    double best_score = 1e18;
                    double tx = 0, ty = 0, tz = 0;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        int self_id = g_client.entityId.load();
                        for (const auto& kv : g_client.entities) {
                            const Entity& e = kv.second;
                            if (e.id == self_id || e.death_time > 0.0f) continue;
                            EntKind ek = classify_entity(e);
                            if (ek == EntKind::ITEM || ek == EntKind::OTHER) continue;
                            if (ek == EntKind::PLAYER && !kp) continue;
                            if (ek == EntKind::HOSTILE && !km) continue;
                            if (ek == EntKind::PASSIVE && !ka_f) continue;
                            double dx = e.x - g_player.x;
                            double dy = (e.y + e.height * 0.5) - (g_player.y + g_player.eye_height);
                            double dz = e.z - g_player.z;
                            double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                            if (dist > (double)krange) continue;
                            double sc = dist;
                            if (prio == 2) {
                                double tyaw = std::atan2(-dx, -dz);
                                double dyaw = std::abs(std::remainder(tyaw - (double)g_player.yaw, 6.2831853));
                                sc = dyaw;
                            }
                            if (sc < best_score) { best_score = sc; best_eid = e.id; tx = e.x; ty = e.y + e.height * 0.55; tz = e.z; }
                        }
                    }
                    if (best_eid >= 0) {
                        g_meteor.find("killaura")->hud_tag = std::to_string((int)krange) + "." + std::to_string(((int)(krange * 10.0f)) % 10);
                        if (ksw) {
                            int bws = find_best_weapon_slot(false);
                            if (bws >= 0 && bws < 9 && bws != g_player.selected_slot) {
                                g_player.selected_slot = bws;
                                g_client.send_held_slot(bws);
                            }
                        }
                        if (krot) {
                            double dx = tx - g_player.x, dy = ty - (g_player.y + g_player.eye_height), dz = tz - g_player.z;
                            double h = std::max(1e-4, std::hypot(dx, dz));
                            g_player.yaw = (float)std::atan2(-dx, -dz);
                            g_player.pitch = (float)std::atan2(dy, h);
                        }
                        int held_iid = 0;
                        {
                            std::lock_guard<std::mutex> l(g_client.slotsMtx);
                            int hs = 36 + g_player.selected_slot;
                            if (hs >= 0 && hs < (int)g_client.player_slots.size()) held_iid = g_client.player_slots[hs].id;
                        }
                        float req_cd = kcd ? get_attack_cooldown_sec(held_iid) : 0.12f;
                        if (g_attack_cd_elapsed >= req_cd) {
                            try_attack_with_modules(best_eid);
                        }
                    } else {
                        g_meteor.find("killaura")->hud_tag.clear();
                    }
                } else if (manual_in && g_meteor.is_on("trigger") && !g_is_eating) {
                    const auto* tm = g_meteor.find("trigger");
                    float trange = tm->get_float("range", 3.5f);
                    EntityRaycastResult er;
                    EntKind ek = EntKind::OTHER;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        er = raycast_entity(g_player, g_client.entities, g_client.entityId.load(), trange);
                        if (er.hit) {
                            auto it = g_client.entities.find(er.entity_id);
                            if (it != g_client.entities.end()) ek = classify_entity(it->second);
                        }
                    }
                    if (er.hit && ((ek == EntKind::PLAYER && tm->get_bool("players", true)) ||
                                   ((ek == EntKind::HOSTILE || ek == EntKind::PASSIVE) && tm->get_bool("mobs", true)))) {
                        int held_iid = 0;
                        {
                            std::lock_guard<std::mutex> l(g_client.slotsMtx);
                            int hs = 36 + g_player.selected_slot;
                            if (hs >= 0 && hs < (int)g_client.player_slots.size()) held_iid = g_client.player_slots[hs].id;
                        }
                        if (g_attack_cd_elapsed >= get_attack_cooldown_sec(held_iid)) {
                            try_attack_with_modules(er.entity_id);
                        }
                    }
                }
                if (manual_in && g_meteor.is_on("bowaimbot") && mc_plat::is_mod_down(VK_RBUTTON)) {
                    std::string hin = get_held_item_name();
                    if (hin == "bow" || hin == "crossbow") {
                        const auto* bm = g_meteor.find("bowaimbot");
                        float br = bm->get_float("range", 36.0f);
                        bool pred = bm->get_bool("predict", true);
                        double best_d2 = (double)br * br;
                        double tx = 0, ty = 0, tz = 0;
                        bool found = false;
                        {
                            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                            int self_id = g_client.entityId.load();
                            for (const auto& kv : g_client.entities) {
                                const Entity& e = kv.second;
                                if (e.id == self_id) continue;
                                EntKind ek = classify_entity(e);
                                if (ek != EntKind::PLAYER && ek != EntKind::HOSTILE) continue;
                                double dx = e.x - g_player.x, dy = (e.y + e.height * 0.6) - (g_player.y + g_player.eye_height), dz = e.z - g_player.z;
                                double d2 = dx * dx + dy * dy + dz * dz;
                                if (d2 < best_d2) { best_d2 = d2; tx = e.x; ty = e.y + e.height * 0.65; tz = e.z; found = true; }
                            }
                        }
                        if (found) {
                            double dx = tx - g_player.x, dz = tz - g_player.z;
                            double h = std::max(1e-4, std::hypot(dx, dz));
                            double dy = ty - (g_player.y + g_player.eye_height);
                            if (pred) dy += h * h * 0.0065; // approximate arrow drop compensation
                            g_player.yaw = (float)std::atan2(-dx, -dz);
                            g_player.pitch = (float)std::clamp(std::atan2(dy, h), -1.5, 1.5);
                        }
                    }
                }

                // AutoTotem & AutoReplenish (rate-limited, only in player inventory)
                if (!is_dead && !g_inventory_open && g_client.open_container_id.load() == 0 && !g_is_eating && (s_meteor_tick % 5) == 0) {
                    if (const auto* atm = g_meteor.find("autototem")) {
                        if (atm->enabled) {
                            bool need = (atm->get_enum("mode", 0) == 1) || (g_client.health.load() <= atm->get_float("health", 10.0f));
                            if (need) {
                                int off_id = 0, src_slot = -1;
                                {
                                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                                    if (g_client.player_slots.size() > 45) off_id = g_client.player_slots[45].id;
                                    auto is_totem = [&](int id) { return id > 0 && id < (int)g_item_names.size() && g_item_names[id] == "totem_of_undying"; };
                                    if (!is_totem(off_id)) {
                                        for (int s = 9; s <= 44 && s < (int)g_client.player_slots.size(); s++) {
                                            if (g_client.player_slots[s].count > 0 && is_totem(g_client.player_slots[s].id)) {
                                                src_slot = s; break;
                                            }
                                        }
                                    }
                                }
                                if (src_slot >= 9) move_inv_item_to_slot(src_slot, 45);
                            }
                        }
                    }
                    if (const auto* arm = g_meteor.find("autoreplenish")) {
                        if (arm->enabled) {
                            int thr = arm->get_int("threshold", 16);
                            int hslot = 36 + g_player.selected_slot;
                            int src_slot = -1;
                            {
                                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                                if (hslot >= 36 && hslot < (int)g_client.player_slots.size()) {
                                    const SlotItem& cur = g_client.player_slots[hslot];
                                    if (cur.id > 0 && cur.count > 0 && cur.count <= thr) {
                                        for (int s = 9; s <= 35; s++) {
                                            if (g_client.player_slots[s].id == cur.id && g_client.player_slots[s].count > cur.count) {
                                                src_slot = s; break;
                                            }
                                        }
                                    }
                                }
                            }
                            if (src_slot >= 9) move_inv_item_to_slot(src_slot, hslot);
                        }
                    }
                }

                // AutoEat (Meteor AutoEat or emergency Baritone survival healing/feeding)
                bool ae_on = g_meteor.is_on("autoeat");
                bool bar_surv_eat = (g_baritone.is_running() && g_settings.baritone_avoid_mobs) || g_altoclef.active;
                if (!is_dead && !g_is_eating && !g_inventory_open && g_client.gameMode != 1 && (ae_on || bar_surv_eat)) {
                    const auto* aem = g_meteor.find("autoeat");
                    int hunger_thr = (ae_on && aem) ? aem->get_int("hunger", 14) : 14;
                    float min_hp_thr = (ae_on && aem) ? aem->get_float("min_hp", 12.0f) : 13.0f;
                    if (g_altoclef.is_sheltering()) { hunger_thr = 19; min_hp_thr = 19.0f; }
                    int cur_food = g_client.food.load();
                    float cur_hp = g_client.health.load();
                    bool need_heal = (cur_hp <= min_hp_thr);
                    if (cur_food <= hunger_thr || need_heal) {
                        // Never eat-slowdown (0.2x speed) when a hostile mob is chasing inside 4.5m unless critical HP <= 7.0!
                        bool mob_too_close = false;
                        if ((g_baritone.is_running() || g_altoclef.active) && !g_altoclef.is_sheltering() && cur_hp > 7.0f) {
                            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                            int self_id = g_client.entityId.load();
                            for (const auto& kv : g_client.entities) {
                                const Entity& e = kv.second;
                                if (e.id == self_id || classify_entity(e) != EntKind::HOSTILE) continue;
                                if (std::fabs(e.y - g_player.y) > 3.2) continue;
                                if (std::hypot(e.x - g_player.x, e.z - g_player.z) < 4.5) {
                                    mob_too_close = true; break;
                                }
                            }
                        }
                        int fslot = mob_too_close ? -1 : find_best_food_slot(need_heal, cur_food);
                        if (fslot >= 0 && fslot < 9) {
                            g_auto_eat_prev_slot = g_player.selected_slot;
                            if (fslot != g_player.selected_slot) {
                                g_player.selected_slot = fslot;
                                g_client.send_held_slot(fslot);
                            }
                            int fiid = 0;
                            {
                                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                                fiid = g_client.player_slots[36 + fslot].id;
                            }
                            float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
                            float vpitch = -g_player.pitch * (180.0f / PI_F);
                            g_client.send_use_item(0, vyaw, vpitch);
                            g_is_eating = true;
                            g_eat_by_auto = true;
                            g_eat_timer = 0.0f;
                            g_eat_item_id = fiid;
                            g_eat_slot = 36 + fslot;
                            if (g_debug_log_enabled) {
                                log_debug("[AUTOEAT] slot=" + std::to_string(fslot) + " id=" + std::to_string(fiid) +
                                          " hp=" + std::to_string(cur_hp) + " food=" + std::to_string(cur_food));
                            }
                            if (ae_on && aem && aem->get_bool("pause_baritone", false) && g_baritone.running) {
                                g_baritone.paused = true;
                            }
                        }
                    }
                }

                // Scaffold & Nuker
                if (!is_dead && !g_baritone.is_running() && !g_freecam.active && manual_in) {
                    if (const auto* scm = g_meteor.find("scaffold")) {
                        if (scm->enabled) {
                            int fx = (int)std::floor(g_player.x);
                            int fy = (int)std::floor(g_player.y - 0.05) - 1;
                            int fz = (int)std::floor(g_player.z);
                            uint16_t bst = g_world.get(fx, fy, fz);
                            if (bst == 0 || g_blockdata.is_air(bst) || (bst < g_blockdata.nStates && g_blockdata.states[bst].fluid != 0)) {
                                try_place_block_at(fx, fy, fz);
                            }
                            if (scm->get_bool("tower", true) && ksp && g_player.vy > 0.0 && !kw && !ks && !ka && !kd) {
                                int uy = (int)std::floor(g_player.y) - 1;
                                uint16_t ust = g_world.get(fx, uy, fz);
                                if (ust == 0 || g_blockdata.is_air(ust)) try_place_block_at(fx, uy, fz);
                            }
                        }
                    }
                    if (const auto* nkm = g_meteor.find("nuker")) {
                        if (nkm->enabled) {
                            int nr = std::clamp(nkm->get_int("radius", 3), 1, 4);
                            bool flat = nkm->get_bool("flatten", true);
                            int px = (int)std::floor(g_player.x), py = (int)std::floor(g_player.y), pz = (int)std::floor(g_player.z);
                            int broken_cnt = 0;
                            for (int dy = nr; dy >= (flat ? 0 : -nr) && broken_cnt < 2; dy--) {
                                for (int dx = -nr; dx <= nr && broken_cnt < 2; dx++) {
                                    for (int dz = -nr; dz <= nr && broken_cnt < 2; dz++) {
                                        if (dx * dx + dy * dy + dz * dz > nr * nr) continue;
                                        int bx = px + dx, by = py + dy, bz = pz + dz;
                                        uint16_t st = g_world.get(bx, by, bz);
                                        if (st == 0 || g_blockdata.is_air(st)) continue;
                                        if (st < g_blockdata.nStates && g_blockdata.states[st].fluid != 0) continue;
                                        const std::string* pbn = g_blockdata.name_of(st);
                                        if (pbn && *pbn == "bedrock") continue;
                                        if (g_client.gameMode == 1) {
                                            g_client.send_block_action(0, bx, by, bz, 1);
                                            { g_client.push_break_fx(bx, by, bz, g_world.get(bx, by, bz)); g_world.set(bx, by, bz, 0); }
                                            broken_cnt++;
                                        } else {
                                            g_client.send_block_action(0, bx, by, bz, 1);
                                            g_client.send_block_action(2, bx, by, bz, 1);
                                            { g_client.push_break_fx(bx, by, bz, g_world.get(bx, by, bz)); g_world.set(bx, by, bz, 0); }
                                            broken_cnt++;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Periodic StorageESP chunk scan & XRay setting sync
                if ((s_meteor_tick % 10) == 0) {
                    if (const auto* sem = g_meteor.find("storageesp")) {
                        if (sem->enabled) update_storage_esp_cache(sem->get_int("radius", 32));
                    }
                    sync_xray_from_meteor();
                }

#ifdef _WIN32
                if (g_lmb_down && ((!g_headless_mode && (GetKeyState(VK_LBUTTON) & 0x8000)) == 0)) {
#else
                if (false) {
#endif
                    g_lmb_down = false;
                }
                bool bot_mine = false;
                static int s_evade_replan_cd = 0;
                if (s_evade_replan_cd > 0) s_evade_replan_cd--;
                {
                    bool async_init = false, async_ok = false;
                    std::string async_err;
                    size_t async_steps = 0;
                    if (g_baritone.poll_async_plan(async_init, async_ok, async_err, async_steps)) {
                        if (auto* bm = g_meteor.find("baritone")) bm->enabled = g_baritone.is_running();
                        if (async_init) {
                            if (async_ok) {
                                if (!g_altoclef.active) {
                                    static int s_last_plan_gx = 0, s_last_plan_gy = 0, s_last_plan_gz = 0, s_last_plan_mode = -1;
                                    static uint64_t s_last_plan_ms = 0;
                                    uint64_t now_ms = mc_plat::ticks_ms();
                                    bool same_goal = (s_last_plan_gx == g_baritone.goal_x &&
                                                      s_last_plan_gy == g_baritone.goal_y &&
                                                      s_last_plan_gz == g_baritone.goal_z &&
                                                      s_last_plan_mode == (int)g_baritone.goal_mode);
                                    if (!same_goal || (now_ms - s_last_plan_ms) >= 3000ULL) {
                                        s_last_plan_gx = g_baritone.goal_x;
                                        s_last_plan_gy = g_baritone.goal_y;
                                        s_last_plan_gz = g_baritone.goal_z;
                                        s_last_plan_mode = (int)g_baritone.goal_mode;
                                        s_last_plan_ms = now_ms;
                                        bool has_y = (g_baritone.goal_mode == BaritonePathfinder::GOAL_BLOCK);
                                        g_client.add_chat(std::string((const char*)u8"[Baritone] 已规划路径 (") +
                                                          std::to_string(async_steps) +
                                                          (const char*)u8" 步) -> (" + std::to_string(g_baritone.goal_x) + ", " +
                                                          (has_y ? std::to_string(g_baritone.goal_y) : std::string("~")) + ", " +
                                                          std::to_string(g_baritone.goal_z) + ")");
                                    }
                                }
                            } else if (!g_altoclef.active) {
                                g_client.add_chat(std::string((const char*)u8"[Baritone] 寻路失败: ") + async_err);
                            }
                            if (g_test_baritone_has_goal && !g_test_freecam_pick_flag) {
                                log_debug("[BARITONE_TEST_START] ok=" + std::to_string((int)async_ok) +
                                          " steps=" + std::to_string(async_steps) +
                                          " xz_only=" + std::to_string((int)g_test_baritone_xz_only) +
                                          " break=" + std::to_string((int)g_settings.baritone_break) +
                                          " place=" + std::to_string((int)g_settings.baritone_place));
                            }
                        }
                        int nps = (g_baritone.last_search_ms > 0.05)
                            ? (int)((double)g_baritone.last_search_nodes * 1000.0 / g_baritone.last_search_ms)
                            : 0;
                        baritone_log_line(std::string("[PLAN] init=") + (async_init ? "1" : "0") +
                                          " ok=" + (async_ok ? "1" : "0") +
                                          " steps=" + std::to_string(async_steps) +
                                          " nodes=" + std::to_string(g_baritone.last_search_nodes) +
                                          " ms=" + std::to_string(g_baritone.last_search_ms) +
                                          " nps=" + std::to_string(nps) +
                                          " splice=" + (g_baritone.last_plan_spliced ? "1" : "0") +
                                          " partial=" + (g_baritone.is_partial ? "1" : "0") +
                                          " start=(" + std::to_string((int)std::floor(g_player.x)) + "," +
                                          std::to_string((int)std::floor(g_player.y + 0.15)) + "," +
                                          std::to_string((int)std::floor(g_player.z)) + ")" +
                                          " start_below=" + baritone_block_name((int)std::floor(g_player.x),
                                                                                (int)std::floor(g_player.y + 0.15) - 1,
                                                                                (int)std::floor(g_player.z)) +
                                          " err=" + async_err);
                    }
                }
                bool alto_override = false;
                if (!is_dead) tick_command_queue();
                if (!is_dead && g_altoclef.active) {
                    g_altoclef.tick(kw, ks, ka, kd, ksp, ksh, kct, bot_mine, alto_override);
                    if (auto* am = g_meteor.find("altoclef")) {
                        am->enabled = g_altoclef.active;
                        am->hud_tag = g_altoclef.active ? g_altoclef.status_text : std::string();
                    }
                }
                if (!is_dead && !alto_override && g_baritone.is_running() && !g_baritone.paused) {
                    uint16_t dummy_ps = 0;
                    int pslot = find_placeable_hotbar_slot(dummy_ps);
                    bool has_place = (pslot >= 0);
                    bool bar_arrived = false;
                    auto bar_threats = collect_baritone_threats();
                    BotInput bi = g_baritone.tick_execute(g_player, g_world, g_blockdata, g_settings,
                                                          has_place, pslot, find_best_tool_slot,
                                                          estimate_break_ticks_for_block, bar_arrived, bar_threats);
                    if (bar_arrived) {
                        if (auto* bm = g_meteor.find("baritone")) bm->enabled = false;
                        if (!g_altoclef.active) {
                            g_client.add_chat((const char*)u8"[Baritone] 已到达目标位置!");
                        }
                        baritone_log_line("[ARRIVE] pos=(" + std::to_string(g_player.x) + "," +
                                          std::to_string(g_player.y) + "," + std::to_string(g_player.z) +
                                          ") goal=(" + std::to_string(g_baritone.goal_x) + "," +
                                          std::to_string(g_baritone.goal_y) + "," + std::to_string(g_baritone.goal_z) + ")");
                        log_debug("[BARITONE_ARRIVED] pos=(" + std::to_string(g_player.x) + "," +
                                  std::to_string(g_player.y) + "," + std::to_string(g_player.z) + ")");
                    } else if (g_baritone.is_running() && !g_baritone.paused) {
                        if (bi.set_look) {
                            g_player.yaw = bi.target_yaw;
                            g_player.pitch = bi.target_pitch;
                        }
                        if (!g_is_eating && bi.want_slot >= 0 && bi.want_slot < 9 && bi.want_slot != g_player.selected_slot) {
                            g_player.selected_slot = bi.want_slot;
                            g_client.send_held_slot(bi.want_slot);
                            g_attack_cd_elapsed = 0.0f;
                        }
                        kw = bi.fw; ks = bi.bk; ka = bi.lf; kd = bi.rt;
                        ksp = bi.jump; ksh = bi.sneak; kct = g_is_eating ? false : bi.sprint;
                        bot_mine = !g_is_eating && bi.want_mine;
                        if (bot_mine && g_client.gameMode == 1) {
                            RaycastResult cr = g_player.raycast(g_world, g_blockdata);
                            if (cr.hit && cr.bx == bi.mine_bx && cr.by == bi.mine_by && cr.bz == bi.mine_bz) {
                                g_client.send_swing();
                                g_hand_swing = 0.001f;
                                g_client.send_block_action(0, cr.bx, cr.by, cr.bz, cr.face);
                                { g_client.push_break_fx(cr.bx, cr.by, cr.bz, g_world.get(cr.bx, cr.by, cr.bz)); g_world.set(cr.bx, cr.by, cr.bz, 0); }
                            }
                        }
                        if (!g_is_eating && bi.want_place) {
                            try_place_block_at(bi.place_bx, bi.place_by, bi.place_bz);
                        }
                        static int s_bar_log_ticks = 0;
                        if (g_debug_log_enabled && (++s_bar_log_ticks % 10) == 0) {
                            log_debug("[BARITONE_POS] pos=(" + std::to_string(g_player.x) + "," +
                                      std::to_string(g_player.y) + "," + std::to_string(g_player.z) +
                                      ") step=" + std::to_string(g_baritone.cur_idx) + "/" + std::to_string(g_baritone.path.size()) +
                                      " partial=" + std::to_string((int)g_baritone.is_partial) +
                                      " water=" + std::to_string((int)g_player.in_water) +
                                      " ground=" + std::to_string((int)g_player.on_ground) +
                                      " jump=" + std::to_string((int)bi.jump) +
                                      " mine=" + std::to_string((int)bi.want_mine) +
                                      " sprint=" + std::to_string((int)bi.sprint));
                        }
                    }
                }

                // Deterministic mob trajectory & action predictor (gated: only runs when enabled or automation avoids mobs)
                if (!is_dead) {
                    const auto* mpm = g_meteor.find("mobpredict");
                    bool need_pred = (mpm && mpm->enabled) ||
                                     (((g_baritone.is_running() && !g_baritone.paused) || g_altoclef.active) &&
                                      g_settings.baritone_avoid_mobs);
                    if (need_pred) {
                        float pred_hor = (mpm) ? mpm->get_float("horizon", 6.0f) : 6.0f;
                        g_mob_predictor.update_tick(g_world, g_blockdata, g_player, g_client, g_baritone, pred_hor);
                    } else {
                        g_mob_predictor.clear();
                    }
                }

                // Arrow Dodge & Hostile Mob Avoidance (forward-momentum preserving during Baritone)
                bool bar_active = g_baritone.is_running() && !g_baritone.paused;
                bool bar_moving = bar_active && (kw || ks || ka || kd);
                bool bar_in_pk = bar_active && g_baritone.in_parkour();
                double bar_ux = -std::sin((double)g_player.yaw), bar_uz = -std::cos((double)g_player.yaw);
                if (bar_active) {
                    double tx_b = (g_baritone.cur_idx < g_baritone.path.size())
                        ? ((double)g_baritone.path[g_baritone.cur_idx].x + 0.5)
                        : ((double)g_baritone.goal_x + 0.5);
                    double tz_b = (g_baritone.cur_idx < g_baritone.path.size())
                        ? ((double)g_baritone.path[g_baritone.cur_idx].z + 0.5)
                        : ((double)g_baritone.goal_z + 0.5);
                    double bdx = tx_b - g_player.x;
                    double bdz = tz_b - g_player.z;
                    double bl = std::hypot(bdx, bdz);
                    if (bl > 0.15) { bar_ux = bdx / bl; bar_uz = bdz / bl; }
                }

                bool do_arrow_dodge = !is_dead && !g_altoclef.is_sheltering() && (bar_active || !g_freecam.active) && !bar_in_pk &&
                                      (g_meteor.is_on("arrowdodge") || ((bar_active || g_altoclef.active) && g_settings.baritone_avoid_mobs));
                bool do_mob_avoid = !is_dead && !g_altoclef.is_sheltering() && (bar_active || !g_freecam.active) && !bar_in_pk && !g_meteor.is_on("killaura") &&
                                    (g_meteor.is_on("mobavoid") || ((bar_active || g_altoclef.active) && g_settings.baritone_avoid_mobs));

                auto is_safe_evade_dir = [&](double dx_u, double dz_u) -> bool {
                    for (double d : { 0.9, 1.8 }) {
                        int bx = (int)std::floor(g_player.x + dx_u * d);
                        int bz = (int)std::floor(g_player.z + dz_u * d);
                        int by = (int)std::floor(g_player.y + 0.1);
                        if (g_player.is_block_solid(g_world, g_blockdata, bx, by + 1, bz)) return false;
                        bool ground_ok = false;
                        for (int dy = -2; dy <= 1; dy++) {
                            if (g_player.is_block_solid(g_world, g_blockdata, bx, by + dy - 1, bz) &&
                                !g_player.is_block_solid(g_world, g_blockdata, bx, by + dy, bz)) {
                                ground_ok = true; break;
                            }
                        }
                        uint16_t stf = g_world.get(bx, by, bz);
                        if (stf < g_blockdata.nStates && g_blockdata.states[stf].fluid == 1) ground_ok = true;
                        if (stf < g_blockdata.nStates && g_blockdata.states[stf].fluid == 2) return false;
                        if (!ground_ok) return false;
                    }
                    return true;
                };

                bool evading_arrow = false;
                if (do_arrow_dodge) {
                    const auto* adm = g_meteor.find("arrowdodge");
                    float warn_r = (adm && adm->enabled) ? adm->get_float("range", 24.0f) : 24.0f;
                    bool ad_sprint = (adm && adm->enabled) ? adm->get_bool("sprint", true) : true;
                    double exp_vx = bar_moving ? (0.5 * g_player.vx + 0.5 * (bar_ux * 0.26)) : g_player.vx;
                    double exp_vz = bar_moving ? (0.5 * g_player.vz + 0.5 * (bar_uz * 0.26)) : g_player.vz;
                    double best_hit_t = 999.0;
                    double dodge_x = 0.0, dodge_z = 0.0;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        int self_id = g_client.entityId.load();
                        for (const auto& kv : g_client.entities) {
                            const Entity& e = kv.second;
                            if (e.id == self_id || !e.is_projectile || e.in_ground) continue;
                            double spd = std::sqrt(e.mvx * e.mvx + e.mvy * e.mvy + e.mvz * e.mvz);
                            if (spd < 0.12) continue;
                            double d0 = std::hypot(e.x - g_player.x, e.z - g_player.z);
                            if (d0 > warn_r) continue;
                            double ax = e.x, ay = e.y, az = e.z;
                            double avx = e.mvx, avy = e.mvy, avz = e.mvz;
                            int max_t = 18;
                            double hit_r = bar_moving ? 0.92 : 1.35;
                            for (int t = 1; t <= max_t; t++) {
                                ax += avx; ay += avy; az += avz;
                                avx *= 0.99; avy = avy * 0.99 - 0.05; avz *= 0.99;
                                double px_t = g_player.x + exp_vx * (double)t;
                                double pz_t = g_player.z + exp_vz * (double)t;
                                double hd = std::hypot(ax - px_t, az - pz_t);
                                if (hd < hit_r && ay >= g_player.y - 0.25 && ay <= g_player.y + 2.1) {
                                    if ((double)t < best_hit_t) {
                                        best_hit_t = (double)t;
                                        double hspd = std::max(1e-4, std::hypot(e.mvx, e.mvz));
                                        double rx = -e.mvz / hspd, rz = e.mvx / hspd;
                                        double s_fwd = bar_moving
                                            ? (((bar_ux * rx + bar_uz * rz) >= 0.0) ? 1.0 : -1.0)
                                            : (((px_t - ax) * rx + (pz_t - az) * rz >= 0.0) ? 1.0 : -1.0);
                                        dodge_x = rx * s_fwd; dodge_z = rz * s_fwd;
                                    }
                                    break;
                                }
                            }
                        }
                    }
                    if (best_hit_t < 20.0) {
                        if (!is_safe_evade_dir(dodge_x, dodge_z) && is_safe_evade_dir(-dodge_x, -dodge_z)) {
                            dodge_x = -dodge_x; dodge_z = -dodge_z;
                        }
                        if (bar_moving) {
                            // Keep moving toward goal while weaving laterally out of the arrow line
                            double bx = dodge_x * 0.85 + bar_ux * 0.55;
                            double bz = dodge_z * 0.85 + bar_uz * 0.55;
                            double bl = std::hypot(bx, bz);
                            if (bl > 1e-4 && is_safe_evade_dir(bx / bl, bz / bl)) {
                                dodge_x = bx / bl; dodge_z = bz / bl;
                            }
                        }
                        g_player.yaw = (float)std::atan2(-dodge_x, -dodge_z);
                        kw = true; ks = ka = kd = false;
                        kct = !g_is_eating && ad_sprint;
                        if (g_player.h_collision && g_player.on_ground) ksp = true;
                        g_mining.active = false;
                        evading_arrow = true;
                        if (g_debug_log_enabled) {
                            log_debug("[ARROW_DODGE] t_impact=" + std::to_string(best_hit_t) +
                                      " dir=(" + std::to_string(dodge_x) + "," + std::to_string(dodge_z) + ")");
                        }
                    }
                }

                // Pre-emptive sidestep right before a drawing skeleton releases its arrow (16..20 ticks)
                if (do_arrow_dodge && !evading_arrow) {
                    const auto* mpm = g_meteor.find("mobpredict");
                    bool allow_pre = (!mpm || mpm->get_bool("pre_dodge", true));
                    bool want_pre = (mpm && mpm->enabled && allow_pre) ||
                                    ((bar_active || g_altoclef.active) && g_settings.baritone_avoid_mobs && allow_pre);
                    ImminentSkeletonShot shot;
                    if (want_pre && g_mob_predictor.get_imminent_skeleton_shot(shot)) {
                        double adx = shot.aim_x - shot.sx, adz = shot.aim_z - shot.sz;
                        double ah = std::max(1e-4, std::hypot(adx, adz));
                        double rx = -adz / ah, rz = adx / ah;
                        double side = ((shot.eid & 1) ? 1.0 : -1.0);
                        double dx_e = rx * side, dz_e = rz * side;
                        if (!is_safe_evade_dir(dx_e, dz_e) && is_safe_evade_dir(-dx_e, -dz_e)) {
                            dx_e = -dx_e; dz_e = -dz_e;
                        }
                        if (is_safe_evade_dir(dx_e, dz_e)) {
                            g_player.yaw = (float)std::atan2(-dx_e, -dz_e);
                            kw = true; ks = ka = kd = false;
                            kct = !g_is_eating;
                            if (g_player.h_collision && g_player.on_ground) ksp = true;
                            g_mining.active = false;
                            evading_arrow = true;
                            if (g_debug_log_enabled) {
                                log_debug("[PRED_PRE_DODGE] skel=" + std::to_string(shot.eid) +
                                          " eta=" + std::to_string(shot.eta_sec));
                            }
                        }
                    }
                }

                // Swelling creeper fuse escape (30-tick / 1.5s deterministic countdown)
                if (do_mob_avoid && !evading_arrow) {
                    ImminentCreeper ic;
                    if (g_mob_predictor.get_imminent_creeper(ic) && ic.eta_sec <= 1.25f && ic.dist < 6.8) {
                        double fx = g_player.x - ic.cx, fz = g_player.z - ic.cz;
                        double fd = std::max(1e-4, std::hypot(fx, fz));
                        fx /= fd; fz /= fd;
                        if (is_safe_evade_dir(fx, fz)) {
                            g_player.yaw = (float)std::atan2(-fx, -fz);
                            kw = true; ks = ka = kd = false;
                            kct = !g_is_eating;
                            if (g_player.h_collision && g_player.on_ground) ksp = true;
                            g_mining.active = false;
                            evading_arrow = true;
                            if (g_debug_log_enabled) {
                                log_debug("[PRED_CREEPER_FLEE] eid=" + std::to_string(ic.eid) +
                                          " eta=" + std::to_string(ic.eta_sec) + " d=" + std::to_string(ic.dist));
                            }
                        }
                    }
                }

                if (do_mob_avoid && !evading_arrow) {
                    const auto* mam = g_meteor.find("mobavoid");
                    float mob_r = (mam && mam->enabled) ? mam->get_float("mob_dist", 4.0f) : 4.2f;
                    float crp_r = (mam && mam->enabled) ? mam->get_float("creeper_dist", 6.0f) : 6.0f;
                    bool do_replan = (mam && mam->enabled) ? mam->get_bool("replan", true) : true;
                    double aw_x = 0.0, aw_z = 0.0;
                    double min_d = 999.0;
                    double near_mx = 0.0, near_mz = 0.0;
                    bool need_evade = false;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        int self_id = g_client.entityId.load();
                        for (const auto& kv : g_client.entities) {
                            const Entity& e = kv.second;
                            if (e.id == self_id || classify_entity(e) != EntKind::HOSTILE) continue;
                            if (std::fabs(e.y - g_player.y) > 3.2) continue;
                            std::string en;
                            if (e.type >= 0 && e.type < (int)g_entity_renderer.entity_type_names.size()) {
                                en = g_entity_renderer.entity_type_names[e.type];
                            }
                            bool is_crp = (en == "creeper");
                            float thr = is_crp ? crp_r : mob_r;
                            double dx = g_player.x - e.x, dz = g_player.z - e.z;
                            double d = std::hypot(dx, dz);
                            if (d >= (double)thr || d <= 0.01) continue;
                            if (bar_moving) {
                                // Dot between unit vector player->mob and baritone travel direction
                                double fwd_dot = (-dx / d) * bar_ux + (-dz / d) * bar_uz;
                                // Outrun mobs behind us: only react if creeper or directly ahead / colliding
                                if (fwd_dot < 0.0 && !is_crp) continue;
                                if (fwd_dot < -0.20 && d > 3.6) continue;
                                if (d < (is_crp ? 5.2 : 1.9) || (fwd_dot > 0.25 && d < 3.5)) {
                                    need_evade = true;
                                }
                            } else {
                                need_evade = true;
                            }
                            double w = ((double)thr - d) / (double)thr;
                            aw_x += (dx / d) * w;
                            aw_z += (dz / d) * w;
                            if (d < min_d) { min_d = d; near_mx = e.x; near_mz = e.z; }
                        }
                    }
                    double alen = std::hypot(aw_x, aw_z);
                    if (need_evade && alen > 1e-4) {
                        double ux = aw_x / alen, uz = aw_z / alen;
                        if (bar_moving) {
                            // Skirt tangentially forward around the nearest mob; NEVER turn backward!
                            double rx = -uz, rz = ux;
                            double tx1 = bar_ux * 0.88 + rx * 0.65;
                            double tz1 = bar_uz * 0.88 + rz * 0.65;
                            double tx2 = bar_ux * 0.88 - rx * 0.65;
                            double tz2 = bar_uz * 0.88 - rz * 0.65;
                            double l1 = std::max(1e-4, std::hypot(tx1, tz1));
                            double l2 = std::max(1e-4, std::hypot(tx2, tz2));
                            bool ok1 = is_safe_evade_dir(tx1 / l1, tz1 / l1);
                            bool ok2 = is_safe_evade_dir(tx2 / l2, tz2 / l2);
                            if (ok1 && ok2) {
                                double d1 = std::hypot((g_player.x + (tx1 / l1) * 1.5) - near_mx, (g_player.z + (tz1 / l1) * 1.5) - near_mz);
                                double d2 = std::hypot((g_player.x + (tx2 / l2) * 1.5) - near_mx, (g_player.z + (tz2 / l2) * 1.5) - near_mz);
                                if (d1 >= d2) { ux = tx1 / l1; uz = tz1 / l1; }
                                else { ux = tx2 / l2; uz = tz2 / l2; }
                            } else if (ok1) { ux = tx1 / l1; uz = tz1 / l1; }
                            else if (ok2) { ux = tx2 / l2; uz = tz2 / l2; }
                            else { ux = bar_ux; uz = bar_uz; }
                            // Clamp against reversing away from Baritone forward direction
                            if (ux * bar_ux + uz * bar_uz < 0.25) {
                                ux = bar_ux; uz = bar_uz;
                            }
                        } else if (!is_safe_evade_dir(ux, uz)) {
                            const double angs[4] = { 0.785, -0.785, 1.57, -1.57 };
                            for (double a : angs) {
                                double ca = std::cos(a), sa = std::sin(a);
                                double tx = ux * ca - uz * sa, tz = ux * sa + uz * ca;
                                if (is_safe_evade_dir(tx, tz)) { ux = tx; uz = tz; break; }
                            }
                        }
                        g_player.yaw = (float)std::atan2(-ux, -uz);
                        kw = true; ks = ka = kd = false;
                        kct = !g_is_eating;
                        if (g_player.h_collision && g_player.on_ground) ksp = true;
                        (void)do_replan;
                        if (g_debug_log_enabled) {
                            log_debug("[MOB_AVOID] nearest=" + std::to_string(min_d) +
                                      " esc=(" + std::to_string(ux) + "," + std::to_string(uz) + ")");
                        }
                    }
                }

                // Flight test verification hook (--test-flight) driven by post-spawn ticks
                if (g_test_flight_flag && g_client.mayFly.load()) {
                    static int s_fly_test_ticks = 0;
                    s_fly_test_ticks++;
                    if (s_fly_test_ticks == 1) {
                        g_player.flying = true;
                        g_client.send_abilities(true);
                    }
                    if (s_fly_test_ticks <= 80) {
                        g_player.flying = true;
                        if (s_fly_test_ticks <= 26) { ksp = true; }
                        else if (s_fly_test_ticks <= 48) { kw = true; kct = false; }
                        else { kw = false; }
                    }
                }

                if (gs.s_test_combat && gs.s_total_run_time >= 1.5f) {
                    static int s_combat_tick = 0;
                    s_combat_tick++;
                    int target_skel = -1;
                    double best_d2 = 9999.0;
                    double sx = 0, sy = 0, sz = 0;
                    float sh = 1.99f;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        for (const auto& kv : g_client.entities) {
                            const Entity& e = kv.second;
                            if (e.type == 115) { // skeleton
                                double dx = e.x - g_player.x, dy = e.y - g_player.y, dz = e.z - g_player.z;
                                double d2 = dx * dx + dy * dy + dz * dz;
                                if (d2 < best_d2) { best_d2 = d2; target_skel = e.id; sx = e.x; sy = e.y; sz = e.z; sh = e.height; }
                                if ((s_combat_tick % 5) == 0 && d2 < 256.0) {
                                    log_debug("[SKELETON_STATE] eid=" + std::to_string(e.id) +
                                              " pos=(" + std::to_string(e.x) + "," + std::to_string(e.y) + "," + std::to_string(e.z) +
                                              ") main=" + std::to_string(e.main_hand.id) +
                                              " living_flags=" + std::to_string((int)e.living_flags) +
                                              " mob_flags=" + std::to_string((int)e.mob_flags) +
                                              " draw=" + std::to_string(e.bow_draw_time) +
                                              " hurt=" + std::to_string(e.hurt_time));
                                }
                            } else if (e.type == 6 || e.type == 123) {
                                if ((s_combat_tick % 3) == 0) {
                                    log_debug("[ARROW_FLIGHT] eid=" + std::to_string(e.id) +
                                              " pos=(" + std::to_string(e.x) + "," + std::to_string(e.y) + "," + std::to_string(e.z) +
                                              ") vel=(" + std::to_string(e.mvx) + "," + std::to_string(e.mvy) + "," + std::to_string(e.mvz) +
                                              ") inGround=" + std::to_string((int)e.in_ground) +
                                              " yaw=" + std::to_string(e.yaw) + " pitch=" + std::to_string(e.pitch));
                                }
                            }
                        }
                    }
                    if (gs.s_test_combat_attack && target_skel >= 0) {
                        double dx = sx - g_player.x;
                        double dy = (sy + sh * 0.5) - (g_player.y + g_player.eye_height);
                        double dz = sz - g_player.z;
                        double h = std::hypot(dx, dz);
                        if (h > 1e-4) {
                            g_player.yaw = (float)std::atan2(-dx, -dz);
                            g_player.pitch = (float)std::atan2(dy, h);
                        }
                        if (best_d2 > 2.3 * 2.3) kw = true;
                        if (gs.s_total_run_time >= 2.2f && g_attack_cd_elapsed >= 0.65f) {
                            EntityRaycastResult er;
                            {
                                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                                er = raycast_entity(g_player, g_client.entities, g_client.entityId.load(), 3.0f);
                            }
                            log_debug("[TEST_COMBAT_TRY] ray_hit=" + std::to_string((int)er.hit) +
                                      " eid=" + std::to_string(er.entity_id) + " dist=" + std::to_string(er.dist));
                            if (er.hit) {
                                g_client.send_attack(er.entity_id);
                                g_hand_swing = 0.001f;
                                g_attack_cd_elapsed = 0.0f;
                            }
                        }
                    }
                }

                // Execute survival mining BEFORE movement & tick_end (matches Vanilla Minecraft::tick()
                // order so GrimAC Post never flags START/ABORT/FINISH_DIGGING packets after block 1).
                {
                    bool sim_mine = gs.s_test_mine && (gs.s_total_run_time >= 4.4f && gs.s_total_run_time < 7.0f);
                    bool hold_mine = (can_input && !g_freecam.active && ((g_mouse_locked && g_lmb_down) || sim_mine || sim_manual_mine)) ||
                                     (bot_mine && g_client.gameMode != 1);
                    tick_survival_mining(hold_mine, started_mining_this_tick);
                }

                uint8_t in_flags = (kw ? 1 : 0) | (ks ? 2 : 0) | (ka ? 4 : 0) | (kd ? 8 : 0) |
                                   (ksp ? 16 : 0) | (ksh ? 32 : 0) | (kct ? 64 : 0);
                if (in_flags != gs.s_last_input) { g_client.send_input(in_flags); gs.s_last_input = in_flags; }

                // Use the server's movement_speed attribute (speed effects / plugins); sprint * 1.3 is applied inside physics.tick
                g_player.move_speed = g_client.effectiveMoveSpeed(false);
                g_settings.baritone_speed_mul = (float)std::clamp((double)g_player.move_speed / 0.1, 0.5, 2.0);
                bool allow_fly = g_client.mayFly.load() || g_meteor.is_on("flight") || g_test_flight_flag;
                g_player.fly_speed_mul = 1.0;
                if (const auto* flm = g_meteor.find("flight")) {
                    if (flm->enabled) {
                        g_player.flying = true;
                        g_player.fly_speed_mul = (double)std::clamp(flm->get_float("speed", 1.0f), 0.3f, 4.0f);
                    }
                }
                g_player.tick(g_world, g_blockdata, kw, ks, ka, kd, ksp, ksh, kct,
                              allow_fly, g_client.food.load(), (g_is_eating || g_is_using_item));
                if (g_test_flight_flag && g_player.flying) {
                    log_debug("[FLIGHT_VEL] t=" + std::to_string(gs.s_total_run_time) +
                              " kw=" + std::to_string((int)kw) +
                              " vx=" + std::to_string(g_player.vx) +
                              " vy=" + std::to_string(g_player.vy) +
                              " vz=" + std::to_string(g_player.vz) +
                              " hspd=" + std::to_string(std::hypot(g_player.vx, g_player.vz)));
                }
                if (const auto* flm = g_meteor.find("flight")) {
                    if (flm->enabled && flm->get_bool("anti_kick", true) && !g_player.on_ground && (s_meteor_tick % 40) == 0) {
                        g_player.y -= 0.04;
                    }
                }

                // Track horizontal blocks/sec for Meteor right-side HUD
                g_horiz_bps = std::hypot(g_player.x - tick_prev_x, g_player.z - tick_prev_z) * 20.0;

                if (g_player.sprinting != gs.s_last_sprint) {
                    g_client.send_player_command(g_player.sprinting ? 1 : 2);
                    gs.s_last_sprint = g_player.sprinting;
                }

                bool send_ground = g_player.on_ground;
                if (const auto* nfm = g_meteor.find("nofall")) {
                    if (nfm->enabled && !g_player.on_ground && g_player.vy < -0.45) {
                        send_ground = true;
                    }
                }

                float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
                float vpitch = -g_player.pitch * (180.0f / PI_F);
                double ddx = g_player.x - gs.s_sx, ddy = g_player.y - gs.s_sy, ddz = g_player.z - gs.s_sz;
                bool has_pos = (ddx * ddx + ddy * ddy + ddz * ddz) > 4.0e-8 || ++gs.s_reminder >= 20;
                bool has_rot = (vyaw != gs.s_syaw) || (vpitch != gs.s_spitch);
                if (has_pos || has_rot || send_ground != gs.s_sground || g_player.h_collision != gs.s_lasthcol) {
                    log_debug("[MOVE_STATE] water=" + std::to_string((int)g_player.in_water) +
                              " jump=" + std::to_string((int)ksp) +
                              " sprint=" + std::to_string((int)g_player.sprinting) +
                              " ground=" + std::to_string((int)send_ground) +
                              " hcol=" + std::to_string((int)g_player.h_collision) +
                              " vy=" + std::to_string(g_player.vy));
                    g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch,
                                          send_ground, g_player.h_collision, has_pos, has_rot);
                    if (has_pos) { gs.s_sx = g_player.x; gs.s_sy = g_player.y; gs.s_sz = g_player.z; gs.s_reminder = 0; }
                    if (has_rot) { gs.s_syaw = vyaw; gs.s_spitch = vpitch; }
                    gs.s_sground = send_ground;
                    gs.s_lasthcol = g_player.h_collision;
                }
                g_client.send_tick_end();
                g_client.flush_out();   // attack/input + move + tick_end in one write

                g_client.tick_entities([&](int bx, int by, int bz) {
                    return g_player.is_block_solid(g_world, g_blockdata, bx, by, bz);
                });
                traj_record_tick();
            }

            // Update eating state when right mouse button is held (or AutoEat is active)
            if (g_is_eating) {
                bool rmb_held = g_rmb_down || mc_plat::is_mod_down(VK_RBUTTON);
                if (!g_eat_by_auto && !rmb_held) {
                    if (g_eat_timer < 1.6f) {
                        g_client.send_block_action(5, 0, 0, 0, 255); // RELEASE_USE_ITEM
                    }
                    g_is_eating = false;
                    g_eat_timer = 0.0f;
                    g_eat_item_id = 0;
                } else {
                    // Check if player is still holding the same food item
                    int cur_held_slot = 36 + g_player.selected_slot;
                    SlotItem cur_item;
                    {
                        std::lock_guard<std::mutex> l(g_client.slotsMtx);
                        if (cur_held_slot >= 0 && cur_held_slot < (int)g_client.player_slots.size()) {
                            cur_item = g_client.player_slots[cur_held_slot];
                        }
                    }
                    if (cur_held_slot != g_eat_slot || cur_item.id != g_eat_item_id || cur_item.count <= 0) {
                        g_client.send_block_action(5, 0, 0, 0, 255);
                        g_is_eating = false;
                        g_eat_by_auto = false;
                        g_eat_timer = 0.0f;
                        g_eat_item_id = 0;
                    } else {
                        g_eat_timer += dt;

                        if (g_eat_timer >= 1.65f) {
                            bool was_auto = g_eat_by_auto;
                            g_is_eating = false;
                            g_eat_by_auto = false;
                            g_eat_timer = 0.0f;
                            g_eat_item_id = 0;
                            g_client.send_block_action(5, 0, 0, 0, 255); // cleanly release use state after 33 ticks
                            {
                                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                                if (cur_held_slot >= 0 && cur_held_slot < (int)g_client.player_slots.size()) {
                                    if (g_client.player_slots[cur_held_slot].count > 0) {
                                        g_client.player_slots[cur_held_slot].count--;
                                        if (g_client.player_slots[cur_held_slot].count == 0) {
                                            g_client.player_slots[cur_held_slot].id = 0;
                                        }
                                    }
                                }
                            }
                            if (was_auto) {
                                if (g_auto_eat_prev_slot >= 0 && g_auto_eat_prev_slot < 9 && g_auto_eat_prev_slot != g_player.selected_slot) {
                                    g_player.selected_slot = g_auto_eat_prev_slot;
                                    g_client.send_held_slot(g_auto_eat_prev_slot);
                                }
                                g_auto_eat_prev_slot = -1;
                                if (g_baritone.running && g_baritone.paused) g_baritone.paused = false;
                            }
                        }
                    }
                }
            } else if (g_rmb_down && g_mouse_locked && !g_is_using_item && !g_menu_open &&
                       !g_inventory_open && !g_chat_open && !g_freecam.active && !g_meteor.gui_open) {
                g_rmb_repeat_timer += dt;
                if (g_rmb_repeat_timer >= 0.20f) {
                    g_rmb_repeat_timer = 0.0f;
                    perform_right_click_action(true);
                }
            }

            if (gs.s_test_walk && gs.s_total_run_time >= 8.0f) gs.running = false;
        if (gs.s_test_parkour && gs.s_total_run_time >= 22.0f) gs.running = false;
        if (gs.s_test_jump && gs.s_total_run_time >= 8.0f) gs.running = false;
        if (gs.s_test_sprint && gs.s_total_run_time >= 7.5f) gs.running = false;
        if (gs.s_test_mine && gs.s_total_run_time >= 7.5f) gs.running = false;

            // Render interpolation between previous and current tick
            double alpha = std::clamp(gs.s_acc / 0.05, 0.0, 1.0);
            gs.s_real_x = g_player.x; gs.s_real_y = g_player.y; gs.s_real_z = g_player.z;
            g_player.x = g_player.prev_x + (g_player.x - g_player.prev_x) * alpha;
            g_player.y = g_player.prev_y + (g_player.y - g_player.prev_y) * alpha;
            g_player.z = g_player.prev_z + (g_player.z - g_player.prev_z) * alpha;
            gs.s_interp_applied = true;
        } else {
            if (g_client.state.load() == NetClient::DISCONNECTED && g_client.sync.has_spawned) {
            {
                std::lock_guard<std::mutex> l(g_client.sync.m);
                g_client.sync.has_spawned = false;
            }
            bool was_singleplayer = g_embedded_srv.is_running();
            g_altoclef.stop();
            g_baritone.clear_goal();
            if (g_freecam.active) g_freecam.exit();
            g_mining = {};
            g_lmb_down = false;
            g_rmb_down = false;
            g_is_eating = false;
            g_is_using_item = false;
            g_inventory_open = false;
            g_chat_open = false;
            g_meteor.gui_open = false;
            g_death_screen = {};
            set_ime_enabled(false);
            if (was_singleplayer) {
                g_embedded_srv.stop_world();
            }
            g_menu_open = true;
            g_menu_page = was_singleplayer ? MenuPage::SINGLEPLAYER : MenuPage::SERVER_LIST;
            g_focused_field = 0;
            lock_mouse(false);
        }

        if (!g_client.sync.has_spawned) {
                gs.s_acc = 0.0;   // not in the world yet
            } else {
                // Keep sub-50ms tick phase intact, but do not hoard multi-tick debt while waiting
                // for a missing chunk — bursting 10 ticks at once triggers anti-cheat Timer flags.
                while (gs.s_acc >= 0.05) gs.s_acc -= 0.05;
            }
        }

        static bool s_test_inv_done = false;
        if (gs.s_test_inv && !s_test_inv_done && g_client.sync.has_spawned && gs.s_total_run_time >= 2.5f) {
            s_test_inv_done = true;
            g_inventory_open = true;
            lock_mouse(false);
        }
        static bool s_test_open_done = false;
        if (g_test_open_pos_flag && !s_test_open_done && g_client.sync.has_spawned && gs.s_total_run_time >= 2.8f) {
            s_test_open_done = true;
            g_client.send_place(g_test_open_x, g_test_open_y, g_test_open_z, 1, 0.5f, 1.0f, 0.5f);
            g_client.send_swing();
            g_client.flush_out();
        }
        static bool s_test_rb_opened = false;
        static bool s_test_rb_crafted = false;
        static bool s_test_rb_logged = false;
        if (g_test_recipe_open_inv_flag && !s_test_rb_opened && g_client.sync.has_spawned && gs.s_total_run_time >= 3.2f) {
            if (g_test_open_pos_flag && g_client.open_container_id.load() <= 0) {
                // Wait for container open packet from server before opening Recipe Book
            } else {
                s_test_rb_opened = true;
                g_inventory_open = true;
                lock_mouse(false);
                if (g_test_recipe_book_flag) g_recipe_book.open = true;
                if (g_test_recipe_search_flag) {
                    g_recipe_book.search_text = g_test_recipe_search_text;
                    g_recipe_book.page = 0;
                }
                log_debug("[RB_TEST] opened inv cid=" + std::to_string(g_client.open_container_id.load()) +
                          " rb_open=" + std::to_string((int)g_recipe_book.open) +
                          " gui_scale=" + std::to_string((int)get_gui_scale()) +
                          " win=" + std::to_string(g_win_w) + "x" + std::to_string(g_win_h) +
                          " recipes_loaded=" + std::to_string((int)g_recipe_book.recipes.size()));
            }
        }
        if (g_test_recipe_craft_flag && s_test_rb_opened && !s_test_rb_crafted && gs.s_total_run_time >= 4.2f) {
            s_test_rb_crafted = true;
            std::unordered_map<int, int> cnts;
            int cid = 0, mode = 0;
            {
                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                cid = g_client.open_container_id.load();
                int ts = (cid > 0 && g_client.open_container_slots.size() >= 36) ? (int)g_client.open_container_slots.size() - 36 : 0;
                mode = (cid == 0) ? 0 : (ts == 10 ? 1 : (ts == 3 ? 2 : 0));
                if (cid == 0) {
                    for (int s = 9; s < 45 && s < (int)g_client.player_slots.size(); s++)
                        if (g_client.player_slots[s].id > 0) cnts[g_client.player_slots[s].id] += g_client.player_slots[s].count;
                } else {
                    for (int s = ts; s < ts + 36 && s < (int)g_client.open_container_slots.size(); s++)
                        if (g_client.open_container_slots[s].id > 0) cnts[g_client.open_container_slots[s].id] += g_client.open_container_slots[s].count;
                }
            }
            int ridx = g_recipe_book.find_recipe_by_result(mode, g_test_recipe_craft_name, g_item_names, &cnts);
            bool ok = (ridx >= 0) ? place_recipe_into_container(ridx, false) : false;
            log_debug("[RB_TEST] craft target=" + g_test_recipe_craft_name + " ridx=" + std::to_string(ridx) + " placed=" + std::to_string((int)ok));
        }
        if (g_test_recipe_craft_flag && s_test_rb_crafted && !s_test_rb_logged && gs.s_total_run_time >= 5.5f) {
            s_test_rb_logged = true;
            std::lock_guard<std::mutex> l(g_client.slotsMtx);
            int cid = g_client.open_container_id.load();
            const SlotItem& out_it = (cid == 0) ? g_client.player_slots[0] : g_client.open_container_slots[0];
            std::string nm = (out_it.id > 0 && out_it.id < (int)g_item_names.size()) ? g_item_names[out_it.id] : "air";
            log_debug("[RB_TEST] result_slot0=" + nm + " x" + std::to_string(out_it.count));
        }

        if (g_client.inventory_requested.exchange(false)) {
            if (!g_altoclef.active) {
                g_inventory_open = true;
                lock_mouse(false);
            }
        }
        if (g_client.container_close_requested.exchange(false)) {
            g_inventory_open = false;
            if (!g_chat_open && !g_menu_open && !g_meteor.gui_open) {
                lock_mouse(true);
            }
        }

        static uint32_t s_last_carried_version = 0;
        uint32_t cur_cv = g_client.carried_version.load();
        if (cur_cv != s_last_carried_version) {
            s_last_carried_version = cur_cv;
            std::lock_guard<std::mutex> l(g_client.slotsMtx);
            g_cursor_item = g_client.carried_item;
        }

        if (is_player_dead()) {
            if (!g_death_screen.active) {
                g_death_screen.active = true;
                g_death_screen.elapsed_sec = 0.0;
                g_death_screen.confirm_quit = false;
                g_death_screen.confirm_elapsed_sec = 0.0;
                g_inventory_open = false;
                g_chat_open = false;
                g_meteor.gui_open = false;
                g_menu_open = false;
                set_ime_enabled(false);
                lock_mouse(false);
            } else {
                g_death_screen.elapsed_sec += dt;
                if (g_death_screen.confirm_quit) g_death_screen.confirm_elapsed_sec += dt;
                if (g_mouse_locked) lock_mouse(false);
            }
        } else if (g_death_screen.active) {
            g_death_screen.active = false;
            g_death_screen.confirm_quit = false;
            g_death_screen.elapsed_sec = 0.0;
            g_death_screen.confirm_elapsed_sec = 0.0;
            if (g_client.state.load() == NetClient::PLAY && !g_menu_open && !g_inventory_open && !g_chat_open && !g_meteor.gui_open) {
                lock_mouse(true);
            }
        }

        static bool s_auto_respawn_sent = false;
        if ((float)g_client.health <= 0.0f && g_client.state == NetClient::PLAY && g_altoclef.active) {
            if (!s_auto_respawn_sent) {
                s_auto_respawn_sent = true;
                g_client.send_respawn();
            }
        } else {
            s_auto_respawn_sent = false;
        }

        if (g_cfg_save_msg_timer > 0.0f) {
            g_cfg_save_msg_timer = std::max(0.0f, g_cfg_save_msg_timer - (float)dt);
        }

        // Send per-server / configured auto-login command once after spawning in world
        if (g_client.state == NetClient::PLAY && g_client.sync.has_spawned) {
            g_spawned_elapsed += (float)dt;
            if (!g_auto_login_sent && !g_active_login_cmd.empty() && g_spawned_elapsed >= 1.5f) {
                g_auto_login_sent = true;
                g_client.send_chat(g_active_login_cmd);
                log_debug("[AUTO] sent configured login command");
            }
        } else {
            g_spawned_elapsed = 0.0f;
        }

        // Amortized graveyard VBO cleanup (at most 4 chunks/frame, GL calls outside world mutex)
        {
            std::vector<std::shared_ptr<Chunk>> to_free;
            {
                std::unique_lock<std::shared_mutex> l(g_world.mtx);
                for (int i = 0; i < 4 && !g_world.graveyard.empty(); i++) {
                    to_free.push_back(std::move(g_world.graveyard.back()));
                    g_world.graveyard.pop_back();
                }
            }
            for (auto& c : to_free) {
                for (auto v : c->vaoOpaque)  if (v) glDeleteVertexArrays(1, &v);
                for (auto v : c->vaoCutout)  if (v) glDeleteVertexArrays(1, &v);
                for (auto v : c->vaoTrans)   if (v) glDeleteVertexArrays(1, &v);
                for (auto v : c->meshOpaque) if (v) glDeleteBuffers(1, &v);
                for (auto v : c->meshCutout) if (v) glDeleteBuffers(1, &v);
                for (auto v : c->meshTrans)  if (v) glDeleteBuffers(1, &v);
            }
        }

        // Asynchronous multi-threaded chunk meshing: dispatch nearest dirty sections, upload completed buffers within frame budget
        if (g_gameplay_assets_ready && !g_mesh_pool.is_started()) {
            g_mesh_pool.start(&g_world, &g_blockdata, &g_mesher);
        }
        int px_c = (int)std::floor(g_player.x) >> 4;
        int pz_c = (int)std::floor(g_player.z) >> 4;
        int max_remesh_dist_sq = (g_settings.render_distance + 2) * (g_settings.render_distance + 2);
        bool xray_burst = (g_xray_burst_remesh > 0);
        if (xray_burst) g_xray_burst_remesh--;

        if (g_mesh_pool.is_started()) {
            size_t max_in_flight = xray_burst ? 128 : 48;
            if (g_mesh_pool.in_flight_count() < max_in_flight) {
                struct DirtyCand { int d2, cx, cz, sy; std::shared_ptr<Chunk> chunk; };
                std::vector<DirtyCand> cands;
                size_t slots = max_in_flight - g_mesh_pool.in_flight_count();
                {
                    std::unique_lock<std::shared_mutex> l(g_world.mtx);
                    if (!g_world.dirtySections.empty()) {
                        cands.reserve(g_world.dirtySections.size());
                        for (auto it = g_world.dirtySections.begin(); it != g_world.dirtySections.end(); ) {
                            int cx = std::get<0>(*it);
                            int cz = std::get<1>(*it);
                            int sy = std::get<2>(*it);
                            int dx = cx - px_c;
                            int dz = cz - pz_c;
                            int d2 = dx * dx + dz * dz;
                            if (d2 > max_remesh_dist_sq) {
                                it = g_world.dirtySections.erase(it);
                                continue;
                            }
                            cands.push_back({d2, cx, cz, sy, nullptr});
                            ++it;
                        }
                        if (cands.size() > slots) {
                            std::partial_sort(cands.begin(), cands.begin() + (ptrdiff_t)slots, cands.end(),
                                              [](const DirtyCand& a, const DirtyCand& b) { return a.d2 < b.d2; });
                            cands.resize(slots);
                        }
                        for (auto& dc : cands) {
                            g_world.dirtySections.erase({dc.cx, dc.cz, dc.sy});
                            auto cit = g_world.chunks.find(World::key(dc.cx, dc.cz));
                            if (cit != g_world.chunks.end() && cit->second && dc.sy >= 0 && dc.sy < cit->second->nsec) {
                                dc.chunk = cit->second;
                            }
                        }
                    }
                }
                if (!cands.empty()) {
                    uint64_t w_ep = g_world.epoch.load(std::memory_order_relaxed);
                    uint64_t p_ep = g_mesh_pool.epoch();
                    ChunkMesher::XRayConfig xr = g_mesher.get_xray_config();
                    for (auto& dc : cands) {
                        if (dc.chunk) {
                            g_mesh_pool.submit(dc.chunk, dc.cx, dc.cz, dc.sy, dc.d2, w_ep, p_ep, xr);
                        }
                    }
                }
            }

            int max_uploads = xray_burst ? 64 : 16;
            float max_upload_ms = xray_burst ? 8.0f : 2.0f;
            auto upload_start = std::chrono::high_resolution_clock::now();
            std::vector<std::tuple<int, int, int>> redirty_list;
            AsyncMesherPool::MeshResult res;
            for (int ui = 0; ui < max_uploads; ui++) {
                if (!g_mesh_pool.pop_done(res)) break;
                uint64_t cur_w_ep = g_world.epoch.load(std::memory_order_relaxed);
                uint64_t cur_p_ep = g_mesh_pool.epoch();
                if (!res.skipped && res.world_epoch == cur_w_ep && res.pool_epoch == cur_p_ep &&
                    res.chunk && g_world.find(res.cx, res.cz) == res.chunk &&
                    res.sy >= 0 && res.sy < res.chunk->nsec) {
                    g_mesher.upload_buffers(*res.chunk, res.sy, res.opaque, res.cutout, res.trans);
                    g_mesh_pool.total_uploaded.fetch_add(1, std::memory_order_relaxed);
                }
                if (g_mesh_pool.mark_finished_and_recycle(res.cx, res.cz, res.sy,
                                                          std::move(res.opaque), std::move(res.cutout), std::move(res.trans))) {
                    redirty_list.emplace_back(res.cx, res.cz, res.sy);
                }
                if (ui + 1 < max_uploads &&
                    std::chrono::duration<float, std::milli>(std::chrono::high_resolution_clock::now() - upload_start).count() > max_upload_ms) {
                    break;
                }
            }
            if (!redirty_list.empty()) {
                std::unique_lock<std::shared_mutex> l(g_world.mtx);
                for (const auto& t : redirty_list) g_world.dirtySections.insert(t);
            }
            static uint64_t s_last_log_up = 0;
            uint64_t cur_up = g_mesh_pool.total_uploaded.load(std::memory_order_relaxed);
            if (cur_up >= s_last_log_up + 50) {
                s_last_log_up = cur_up;
                log_debug("[MESH_POOL] uploaded=" + std::to_string(cur_up) +
                          " in_flight=" + std::to_string(g_mesh_pool.in_flight_count()) +
                          " workers=" + std::to_string(g_mesh_pool.worker_count()));
            }
        }

        // Advance attack cooldown & smoothly interpolate entity positions/angles at full framerate
        g_attack_cd_elapsed += (float)dt;
        {
            float ent_alpha = std::clamp((float)(gs.s_acc / 0.05), 0.0f, 1.0f);
            g_client.interpolate_entities(ent_alpha, (float)dt, frame_now_t);
        }
        if (gs.s_test_mob_smooth && gs.s_total_run_time >= 1.5f && gs.s_total_run_time <= 8.0f) {
            static int s_ms_eid = -1;
            static double s_ms_rx = 0, s_ms_ry = 0, s_ms_rz = 0;
            static int s_ms_count = 0;
            if (s_ms_count < 3500) {
                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                const Entity* best = nullptr;
                double best_d2 = 9999.0;
                for (const auto& kv : g_client.entities) {
                    const Entity& e = kv.second;
                    if ((e.type == 151 || e.type == 115) && e.id != g_client.entityId.load()) {
                        double d2 = (e.x - g_player.x) * (e.x - g_player.x) + (e.z - g_player.z) * (e.z - g_player.z);
                        if (d2 < best_d2) { best_d2 = d2; best = &e; }
                    }
                }
                if (best) {
                    const Entity& e = *best;
                    if (e.id != s_ms_eid) {
                        s_ms_eid = e.id;
                        s_ms_rx = e.render_x; s_ms_ry = e.render_y; s_ms_rz = e.render_z;
                    } else {
                        double dx = e.render_x - s_ms_rx, dy = e.render_y - s_ms_ry, dz = e.render_z - s_ms_rz;
                        double step_h = std::hypot(dx, dz);
                        double speed_h = step_h / std::max(dt, 1e-5);
                        log_debug("[MOB_SMOOTH] eid=" + std::to_string(e.id) +
                                  " dt=" + std::to_string(dt) +
                                  " speed=" + std::to_string(speed_h) +
                                  " amp=" + std::to_string(e.render_limb_swing_amount) +
                                  " snaps=" + std::to_string((int)e.snaps.size()) +
                                  " delay=" + std::to_string(e.render_delay) +
                                  " rx=" + std::to_string(e.render_x) +
                                  " rz=" + std::to_string(e.render_z));
                        s_ms_count++;
                        s_ms_rx = e.render_x; s_ms_ry = e.render_y; s_ms_rz = e.render_z;
                    }
                }
            }
        }
        if (gs.s_test_combat && gs.s_total_run_time >= 1.5f) {
            static int s_last_logged_eid = -1;
            static double s_last_rx = 0, s_last_ry = 0, s_last_rz = 0;
            static int s_smooth_samples = 0;
            if (s_smooth_samples < 40) {
                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                const Entity* best = nullptr;
                double best_d2 = 9999.0;
                for (const auto& kv : g_client.entities) {
                    const Entity& e = kv.second;
                    if (e.type == 115 && e.id != g_client.entityId.load()) {
                        double d2 = (e.x - g_player.x)*(e.x - g_player.x) + (e.z - g_player.z)*(e.z - g_player.z);
                        if (d2 < best_d2) { best_d2 = d2; best = &e; }
                    }
                }
                if (best) {
                    const Entity& e = *best;
                    if (e.id != s_last_logged_eid) {
                        s_last_logged_eid = e.id;
                        s_last_rx = e.render_x; s_last_ry = e.render_y; s_last_rz = e.render_z;
                    } else {
                        double step = std::sqrt((e.render_x - s_last_rx)*(e.render_x - s_last_rx) +
                                                (e.render_y - s_last_ry)*(e.render_y - s_last_ry) +
                                                (e.render_z - s_last_rz)*(e.render_z - s_last_rz));
                        if (step > 1e-5) {
                            log_debug("[ENTITY_SMOOTH] eid=" + std::to_string(e.id) + " dt=" + std::to_string(dt) +
                                      " frame_step=" + std::to_string(step) + " speed=" + std::to_string(step / std::max(dt, 1e-4)));
                            s_smooth_samples++;
                        }
                        s_last_rx = e.render_x; s_last_ry = e.render_y; s_last_rz = e.render_z;
                    }
                }
            }
        }

        // Update first-person hand animation & dynamic sprint FOV
        if (g_hand_swing > 0.0f) {
            g_hand_swing += (float)dt * 3.333f; // Exact Vanilla 6-tick (0.30s) swing
            if (g_hand_swing >= 1.0f) g_hand_swing = 0.0f;
        }
        {
            float hspd = (float)std::hypot(g_player.vx, g_player.vz);
            if (g_player.on_ground && !g_player.flying) {
                g_walk_dist += hspd * (float)dt * 12.0f;
            }
            float target_bob = (g_player.on_ground && !g_player.flying) ? std::min(1.0f, hspd * 3.5f) : 0.0f;
            g_walk_bob += (target_bob - g_walk_bob) * std::min(1.0f, (float)dt * 10.0f);
            float target_fov_mul = (!g_freecam.active && g_player.sprinting) ? 1.10f : 1.0f;
            g_fov_mul += (target_fov_mul - g_fov_mul) * std::min(1.0f, (float)dt * 12.0f);
        }

        // Update Freecam free-flight camera & 128-block hover raycast
        if (g_freecam.active && has_active_session()) {
            bool fc_input = !g_chat_open && !g_menu_open && !g_meteor.gui_open && !g_inventory_open;
            if (fc_input) {
                bool f_w = g_keys['W'] || g_keys[VK_UP];
                bool f_s = g_keys['S'] || g_keys[VK_DOWN];
                bool f_a = g_keys['A'] || g_keys[VK_LEFT];
                bool f_d = g_keys['D'] || g_keys[VK_RIGHT];
                bool f_up = g_keys[VK_SPACE];
                bool f_dn = g_keys[VK_SHIFT];
                bool f_boost = mc_plat::is_mod_down(VK_LCONTROL);
                g_freecam.update((float)dt, g_settings.freecam_speed, f_w, f_s, f_a, f_d, f_up, f_dn, f_boost);
            }
            float fcp = std::cos(g_freecam.pitch), fsp = std::sin(g_freecam.pitch);
            float fcy = std::cos(g_freecam.yaw), fsy = std::sin(g_freecam.yaw);
            g_freecam.hover_hit = Player::raycast_from(g_world, g_blockdata,
                                                       (float)g_freecam.x, (float)g_freecam.y, (float)g_freecam.z,
                                                       -fsy * fcp, fsp, -fcy * fcp, 128.0f);
        }

}
