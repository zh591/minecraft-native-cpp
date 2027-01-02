// Headless CLI & visual smoke-test hooks extracted from main.cpp (PC only).
#ifndef __ANDROID__
#include "headless_tests.hpp"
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

int run_headless_cli_tests(bool render_world, double dt, int menu_frame_idx,
                           const std::chrono::high_resolution_clock::time_point& frame_start,
                           bool s_auto_snap) {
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

        if (s_auto_snap) {
            static float total_time = 0.0f;
            static float last_snap_time = 0.0f;
            total_time += (float)dt;
            if (total_time - last_snap_time >= 5.0f) {
                last_snap_time = total_time;
                save_screenshot_bmp("native_screen.bmp");
            }
        }

        return 0;
}
#endif // __ANDROID__
