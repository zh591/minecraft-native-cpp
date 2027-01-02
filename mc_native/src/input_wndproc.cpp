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

void perform_right_click_action(bool is_repeat) {
    if (g_freecam.active) {
        if (!is_repeat) pick_freecam_goal(false);
        return;
    }
    int held_slot = 36 + g_player.selected_slot;
    SlotItem held_item;
    {
        std::lock_guard<std::mutex> l(g_client.slotsMtx);
        if (held_slot >= 0 && held_slot < (int)g_client.player_slots.size()) {
            held_item = g_client.player_slots[held_slot];
        }
    }

    std::string iname = (held_item.id > 0 && held_item.id < (int)g_item_names.size()) ? g_item_names[held_item.id] : "";
    auto ends_w = [&](const char* suf) {
        size_t sl = std::strlen(suf);
        return iname.size() >= sl && iname.compare(iname.size() - sl, sl, suf) == 0;
    };
    bool is_bucket = (iname == "bucket" || (ends_w("_bucket") && iname != "milk_bucket"));
    bool is_powder_bucket = (iname == "powder_snow_bucket");
    bool is_instant_use = (iname == "snowball" || iname == "wind_charge" || iname == "egg" ||
                           iname == "blue_egg" || iname == "brown_egg" || iname == "ender_pearl" ||
                           iname == "experience_bottle" || iname == "splash_potion" || iname == "lingering_potion" ||
                           iname == "ender_eye" || iname == "fishing_rod" || iname == "firework_rocket" ||
                           iname == "writable_book" || iname == "written_book" || iname == "filled_map" || iname == "map");
    bool is_hold_use = (iname == "bow" || iname == "crossbow" || iname == "shield" || iname == "trident" ||
                        iname == "spyglass" || iname == "goat_horn" || iname == "brush");
    bool is_block_target_item = (iname == "item_frame" || iname == "glow_item_frame" || iname == "painting" ||
                                 iname == "armor_stand" || iname == "flint_and_steel" || iname == "fire_charge" ||
                                 iname == "bone_meal" || iname == "end_crystal" || iname == "honeycomb" ||
                                 iname == "ink_sac" || iname == "glow_ink_sac" || iname == "lead" ||
                                 iname == "shears" || iname == "firework_rocket" ||
                                 ends_w("_boat") || ends_w("_raft") || ends_w("_minecart") ||
                                 ends_w("_spawn_egg") || ends_w("_hoe") || ends_w("_axe") ||
                                 ends_w("_shovel") || ends_w("_dye") ||
                                 iname.rfind("music_disc_", 0) == 0);

    float ex, ey, ez;
    g_player.get_eye_pos(ex, ey, ez);
    RaycastResult res = g_player.raycast(g_world, g_blockdata, current_block_reach());
    double block_dist = res.hit ? std::sqrt((res.hit_x - ex) * (res.hit_x - ex) +
                                            (res.hit_y - ey) * (res.hit_y - ey) +
                                            (res.hit_z - ez) * (res.hit_z - ez)) : 999.0;

    // Check interactable entities first (item frames, villagers, armor stands, boats, horses, etc.)
    if (!is_repeat) {
        double hx = 0.0, hy = 0.0, hz = 0.0;
        EntityRaycastResult ent_hit;
        {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            ent_hit = raycast_interactable_entity(g_player, g_client.entities, g_client.entityId.load(),
                                                  g_entity_renderer.entity_type_names,
                                                  (float)std::min((double)current_entity_reach(), block_dist + 0.08),
                                                  hx, hy, hz);
        }
        if (ent_hit.hit) {
            g_client.send_interact_entity(ent_hit.entity_id, 0, hx, hy, hz, g_keys[VK_SHIFT]);
            g_client.send_swing();
            g_hand_swing = 0.001f;
            return;
        }
    }

    bool block_interacted = false;
    if (res.hit) {
        float cx = std::clamp(res.hit_x - (float)res.bx, 0.0f, 1.0f);
        float cy = std::clamp(res.hit_y - (float)res.by, 0.0f, 1.0f);
        float cz = std::clamp(res.hit_z - (float)res.bz, 0.0f, 1.0f);

        bool is_interact = Player::is_interactable_block(g_blockdata, res.state);
        bool sneaking = g_keys[VK_SHIFT];
        bool is_bone_meal = (iname == "bone_meal");
        const std::string* hit_bn = g_blockdata.name_of(res.state);
        bool is_eye_on_portal = (iname == "ender_eye" && hit_bn && *hit_bn == "end_portal_frame");

        if (is_bone_meal || is_eye_on_portal) {
            // Bone meal and Eye of Ender on End Portal Frame always apply directly to the targeted block
            g_client.send_place(res.bx, res.by, res.bz, res.face, cx, cy, cz);
            g_client.send_swing();
            g_hand_swing = 0.001f;
            block_interacted = true;
        } else if (is_interact && !sneaking) {
            if (!is_repeat) {
                g_client.send_place(res.bx, res.by, res.bz, res.face, cx, cy, cz);
                g_client.send_swing();
                g_hand_swing = 0.001f;
            }
            block_interacted = true;
        } else {
            uint16_t place_st = 0;
            if (held_item.id > 0 && held_item.count > 0 && held_item.id < (int)g_item_to_state.size()) {
                place_st = g_item_to_state[held_item.id];
            }
            if (place_st > 0) {
                int dx = 0, dy = 0, dz = 0;
                ChunkMesher::get_dir_delta(res.face, dx, dy, dz);
                int px = res.bx + dx, py = res.by + dy, pz = res.bz + dz;
                int min_bx = (int)std::floor(g_player.x - g_player.width * 0.5);
                int max_bx = (int)std::floor(g_player.x + g_player.width * 0.5);
                int min_by = (int)std::floor(g_player.y);
                int max_by = (int)std::floor(g_player.y + g_player.height);
                int min_bz = (int)std::floor(g_player.z - g_player.width * 0.5);
                int max_bz = (int)std::floor(g_player.z + g_player.width * 0.5);
                bool inside = (px >= min_bx && px <= max_bx && py >= min_by && py <= max_by && pz >= min_bz && pz <= max_bz);
                const Model* pm = g_blockdata.model_of(place_st);
                bool is_solid_place = pm && !(pm->flags & 1);
                if (!is_solid_place || !inside) {
                    if (g_client.gameMode == 1) g_world.set(px, py, pz, place_st);
                    g_client.send_place(res.bx, res.by, res.bz, res.face, cx, cy, cz);
                    g_client.send_swing();
                    g_hand_swing = 0.001f;
                    block_interacted = true;
                }
            } else if (is_block_target_item || is_powder_bucket ||
                       (held_item.id > 0 && held_item.count > 0 &&
                        !is_food_item(held_item.id) && !is_hold_use && !is_instant_use &&
                        !(is_bucket && !is_powder_bucket))) {
                g_client.send_place(res.bx, res.by, res.bz, res.face, cx, cy, cz);
                g_client.send_swing();
                g_hand_swing = 0.001f;
                block_interacted = true;
            }
        }
    }

    if (!is_repeat && !block_interacted && g_meteor.is_on("clicktp") && mc_plat::is_mod_down(VK_CONTROL)) {
        float md = g_meteor.find("clicktp")->get_float("max_dist", 50.0f);
        RaycastResult tp_hit = g_player.raycast(g_world, g_blockdata, md);
        if (tp_hit.hit) {
            g_player.x = tp_hit.bx + 0.5;
            g_player.y = tp_hit.by + 1.0;
            g_player.z = tp_hit.bz + 0.5;
            g_player.prev_x = g_player.x; g_player.prev_y = g_player.y; g_player.prev_z = g_player.z;
            g_player.vx = g_player.vy = g_player.vz = 0.0;
            g_player.on_ground = true;
            float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
            float vpitch = -g_player.pitch * (180.0f / PI_F);
            g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, true, false, true, false);
            g_client.add_chat((const char*)u8"[ClickTP] 已传送至目标方块上方");
        }
    }

    if (!block_interacted && held_item.id > 0 && held_item.count > 0) {
        float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
        float vpitch = -g_player.pitch * (180.0f / PI_F);
        if (is_food_item(held_item.id)) {
            if (!g_is_eating) {
                int cur_food = g_client.food.load();
                bool always_edible = (iname == "golden_apple" || iname == "enchanted_golden_apple" ||
                                      iname == "chorus_fruit" || iname == "milk_bucket" ||
                                      iname == "honey_bottle" || iname == "potion" || iname == "ominous_bottle");
                if (cur_food < 20 || always_edible || g_client.gameMode == 1) {
                    g_client.send_use_item(0, vyaw, vpitch);
                    g_is_eating = true;
                    g_eat_timer = 0.0f;
                    g_eat_item_id = held_item.id;
                    g_eat_slot = held_slot;
                }
            }
        } else if ((is_bucket && !is_powder_bucket) || is_instant_use) {
            if (!is_repeat || iname == "snowball" || iname == "wind_charge" || iname == "egg") {
                g_client.send_use_item(0, vyaw, vpitch);
                g_client.send_swing();
                g_hand_swing = 0.001f;
            }
        } else if (is_hold_use && !is_repeat) {
            g_client.send_use_item(0, vyaw, vpitch);
            g_is_using_item = true;
        }
    } else if (!block_interacted && !g_is_eating && !g_is_using_item) {
        // Offhand fallback (hand = 1, player slot 45) when main hand did not consume right-click
        SlotItem off_item;
        {
            std::lock_guard<std::mutex> l(g_client.slotsMtx);
            if (g_client.player_slots.size() > 45) {
                off_item = g_client.player_slots[45];
            }
        }
        if (off_item.id > 0 && off_item.count > 0) {
            std::string off_name = (off_item.id < (int)g_item_names.size()) ? g_item_names[off_item.id] : "";
            auto off_ends_w = [&](const char* suf) {
                size_t sl = std::strlen(suf);
                return off_name.size() >= sl && off_name.compare(off_name.size() - sl, sl, suf) == 0;
            };
            bool off_bucket = (off_name == "bucket" || (off_ends_w("_bucket") && off_name != "milk_bucket"));
            bool off_powder_bucket = (off_name == "powder_snow_bucket");
            bool off_instant_use = (off_name == "snowball" || off_name == "wind_charge" || off_name == "egg" ||
                                    off_name == "blue_egg" || off_name == "brown_egg" || off_name == "ender_pearl" ||
                                    off_name == "experience_bottle" || off_name == "splash_potion" || off_name == "lingering_potion" ||
                                    off_name == "ender_eye" || off_name == "fishing_rod" || off_name == "firework_rocket" ||
                                    off_name == "writable_book" || off_name == "written_book" || off_name == "filled_map" || off_name == "map");
            bool off_hold_use = (off_name == "bow" || off_name == "crossbow" || off_name == "shield" || off_name == "trident" ||
                                 off_name == "spyglass" || off_name == "goat_horn" || off_name == "brush");
            bool off_block_target = (off_name == "item_frame" || off_name == "glow_item_frame" || off_name == "painting" ||
                                     off_name == "armor_stand" || off_name == "flint_and_steel" || off_name == "fire_charge" ||
                                     off_name == "bone_meal" || off_name == "end_crystal" || off_name == "honeycomb" ||
                                     off_name == "ink_sac" || off_name == "glow_ink_sac" || off_name == "lead" ||
                                     off_name == "shears" || off_name == "firework_rocket" ||
                                     off_ends_w("_boat") || off_ends_w("_raft") || off_ends_w("_minecart") ||
                                     off_ends_w("_spawn_egg") || off_ends_w("_hoe") || off_ends_w("_axe") ||
                                     off_ends_w("_shovel") || off_ends_w("_dye") ||
                                     off_name.rfind("music_disc_", 0) == 0);
            uint16_t off_place_st = (off_item.id < (int)g_item_to_state.size()) ? g_item_to_state[off_item.id] : 0;
            bool off_handled_block = false;
            if (res.hit) {
                float cx = std::clamp(res.hit_x - (float)res.bx, 0.0f, 1.0f);
                float cy = std::clamp(res.hit_y - (float)res.by, 0.0f, 1.0f);
                float cz = std::clamp(res.hit_z - (float)res.bz, 0.0f, 1.0f);
                const std::string* off_hit_bn = g_blockdata.name_of(res.state);
                bool off_eye_on_portal = (off_name == "ender_eye" && off_hit_bn && *off_hit_bn == "end_portal_frame");
                if (off_eye_on_portal) {
                    g_client.send_place(res.bx, res.by, res.bz, res.face, cx, cy, cz, 1);
                    g_client.send_swing();
                    g_hand_swing = 0.001f;
                    off_handled_block = true;
                    block_interacted = true;
                } else if (off_place_st > 0) {
                    int dx = 0, dy = 0, dz = 0;
                    ChunkMesher::get_dir_delta(res.face, dx, dy, dz);
                    int px = res.bx + dx, py = res.by + dy, pz = res.bz + dz;
                    int min_bx = (int)std::floor(g_player.x - g_player.width * 0.5);
                    int max_bx = (int)std::floor(g_player.x + g_player.width * 0.5);
                    int min_by = (int)std::floor(g_player.y);
                    int max_by = (int)std::floor(g_player.y + g_player.height);
                    int min_bz = (int)std::floor(g_player.z - g_player.width * 0.5);
                    int max_bz = (int)std::floor(g_player.z + g_player.width * 0.5);
                    bool inside = (px >= min_bx && px <= max_bx && py >= min_by && py <= max_by && pz >= min_bz && pz <= max_bz);
                    const Model* off_pm = g_blockdata.model_of(off_place_st);
                    bool off_solid_place = off_pm && !(off_pm->flags & 1);
                    if (!off_solid_place || !inside) {
                        if (g_client.gameMode == 1) g_world.set(px, py, pz, off_place_st);
                        g_client.send_place(res.bx, res.by, res.bz, res.face, cx, cy, cz, 1);
                        g_client.send_swing();
                        g_hand_swing = 0.001f;
                        off_handled_block = true;
                        block_interacted = true;
                    }
                } else if (off_block_target || off_powder_bucket ||
                           (!is_food_item(off_item.id) && !off_hold_use && !off_instant_use &&
                            !(off_bucket && !off_powder_bucket))) {
                    g_client.send_place(res.bx, res.by, res.bz, res.face, cx, cy, cz, 1);
                    g_client.send_swing();
                    g_hand_swing = 0.001f;
                    off_handled_block = true;
                    block_interacted = true;
                }
            }
            if (!off_handled_block) {
                float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
                float vpitch = -g_player.pitch * (180.0f / PI_F);
                if (is_food_item(off_item.id)) {
                    int cur_food = g_client.food.load();
                    bool always_edible = (off_name == "golden_apple" || off_name == "enchanted_golden_apple" ||
                                          off_name == "chorus_fruit" || off_name == "milk_bucket" ||
                                          off_name == "honey_bottle" || off_name == "potion" || off_name == "ominous_bottle");
                    if (cur_food < 20 || always_edible || g_client.gameMode == 1) {
                        g_client.send_use_item(1, vyaw, vpitch);
                        g_is_eating = true;
                        g_eat_timer = 0.0f;
                        g_eat_item_id = off_item.id;
                        g_eat_slot = 45;
                    }
                } else if ((off_bucket && !off_powder_bucket) || off_instant_use) {
                    if (!is_repeat || off_name == "snowball" || off_name == "wind_charge" || off_name == "egg") {
                        g_client.send_use_item(1, vyaw, vpitch);
                        g_client.send_swing();
                        g_hand_swing = 0.001f;
                    }
                } else if (off_hold_use && !is_repeat) {
                    g_client.send_use_item(1, vyaw, vpitch);
                    g_is_using_item = true;
                }
            }
        }
    }
    if (block_interacted || g_is_eating || g_is_using_item) {
        g_client.flush_out();
    }
}

void plat_set_capture() {
#ifdef _WIN32
    SetCapture(g_hwnd);
#endif
}
void plat_release_capture() {
#ifdef _WIN32
    ReleaseCapture();
#endif
}

#ifdef _WIN32
namespace mc_plat {
std::string get_clipboard_utf8() {
    std::string out;
    if (!OpenClipboard(g_hwnd)) return out;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* ws = (const wchar_t*)GlobalLock(h);
        if (ws) {
            int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) {
                out.resize((size_t)(n - 1));
                WideCharToMultiByte(CP_UTF8, 0, ws, -1, &out[0], n, nullptr, nullptr);
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}
} // namespace mc_plat
static void plat_set_clipboard_utf8(const char* text) {
    if (!text || !OpenClipboard(g_hwnd)) return;
    EmptyClipboard();
    size_t len = std::strlen(text) + 1;
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, len);
    if (hg) {
        void* dst = GlobalLock(hg);
        if (dst) { std::memcpy(dst, text, len); GlobalUnlock(hg); SetClipboardData(CF_TEXT, hg); }
        else GlobalFree(hg);
    }
    CloseClipboard();
}
#else
static void plat_set_clipboard_utf8(const char* text) {
    (void)text;
}
#endif

void on_window_resize(int w, int h) {
    if (g_headless_mode) return;
    g_win_w = std::max(100, w);
    g_win_h = std::max(100, h);
#ifdef _WIN32
    if (g_hglrc) glViewport(0, 0, g_win_w, g_win_h);
    apply_dwm_window_chrome(g_hwnd, !g_fullscreen && !IsZoomed(g_hwnd));
    if (g_mouse_locked && GetForegroundWindow() == g_hwnd) {
        RECT rc;
        GetClientRect(g_hwnd, &rc);
        MapWindowPoints(g_hwnd, NULL, (POINT*)&rc, 2);
        ClipCursor(&rc);
    }
#else
    glViewport(0, 0, g_win_w, g_win_h);
#endif
}

void on_window_focus_lost() {
    g_win_focused = false;
    std::memset(g_keys, 0, sizeof(g_keys));
    g_lmb_down = false;
    g_rmb_down = false;
    if (g_mouse_locked) lock_mouse(false);
}

void on_window_focus_gained() {
    g_win_focused = true;
    if (!is_text_input_active()) set_ime_enabled(false);
}

void on_raw_mouse_delta(int dx, int dy) {
    if (!g_mouse_locked || (dx == 0 && dy == 0)) return;
    const float sens = 0.0022f;
    const float max_pitch = 1.55f;
    if (g_freecam.active) {
        g_freecam.yaw -= dx * sens;
        g_freecam.pitch -= dy * sens;
        if (g_freecam.pitch > max_pitch) g_freecam.pitch = max_pitch;
        if (g_freecam.pitch < -max_pitch) g_freecam.pitch = -max_pitch;
        while (g_freecam.yaw > 3.14159265f) g_freecam.yaw -= 6.2831853f;
        while (g_freecam.yaw < -3.14159265f) g_freecam.yaw += 6.2831853f;
    } else {
        g_player.yaw -= dx * sens;
        g_player.pitch -= dy * sens;
        if (g_player.pitch > max_pitch) g_player.pitch = max_pitch;
        if (g_player.pitch < -max_pitch) g_player.pitch = -max_pitch;
    }
}

static inline size_t clamp_field_cursor(const std::string& s) {
    if (g_field_cursor > s.size()) g_field_cursor = s.size();
    while (g_field_cursor > 0 && g_field_cursor < s.size() && (((unsigned char)s[g_field_cursor] & 0xC0) == 0x80)) {
        g_field_cursor--;
    }
    return g_field_cursor;
}

void on_key_down(int vk, bool is_repeat, bool is_rshift) {
    int wParam = vk;
    (void)is_repeat;
    if (wParam >= 0 && wParam < 256) g_keys[wParam] = true;

            if (!g_menu_open && is_player_dead()) {
                if (wParam == VK_F2) {
                    save_screenshot_bmp("native_screen.bmp");
                    return;
                }
                if (wParam == VK_F11) {
                    toggle_fullscreen();
                    return;
                }
                if (wParam == VK_ESCAPE) {
                    if (g_death_screen.confirm_quit) {
                        g_death_screen.confirm_quit = false;
                        g_death_screen.confirm_elapsed_sec = 0.0;
                    }
                    return;
                }
                if (!g_death_screen.confirm_quit && g_death_screen.elapsed_sec >= 1.0 &&
                    (wParam == VK_RETURN || wParam == VK_SPACE || wParam == 'R')) {
                    g_client.send_respawn();
                    return;
                }
                return;
            }

            if (g_chat_open) {
                g_chat_cursor = std::min(g_chat_cursor, g_chat_input.size());
                if (wParam == VK_RETURN) {
                    if (!g_chat_input.empty()) {
                        if (g_chat_input[0] == '#' || g_chat_input[0] == '@') {
                            handle_baritone_command(g_chat_input);
                        } else {
                            g_client.send_chat(g_chat_input);
                            if (g_chat_input[0] != '/') g_client.add_chat("<" + g_target_user + "> " + g_chat_input);
                        }
                        if (g_chat_history.empty() || g_chat_history.back() != g_chat_input) g_chat_history.push_back(g_chat_input);
                        if (g_chat_history.size() > 50) g_chat_history.erase(g_chat_history.begin());
                        g_chat_input.clear();
                        g_chat_cursor = 0;
                    }
                    g_chat_open = false;
                    g_chat_scroll_offset = 0;
                    g_chat_sug_popup_open = false;
                    g_chat_sug_items.clear();
                    g_chat_sug_sel = -1;
                    g_chat_sug_usage.clear();
                    lock_mouse(true);
                } else if (wParam == VK_ESCAPE) {
                    g_chat_open = false;
                    g_chat_scroll_offset = 0;
                    g_chat_sug_popup_open = false;
                    g_chat_sug_items.clear();
                    g_chat_sug_sel = -1;
                    g_chat_sug_usage.clear();
                    lock_mouse(true);
                } else if (wParam == VK_LEFT) {
                    g_chat_cursor = chat_prev_utf8(g_chat_input, g_chat_cursor);
                    refresh_chat_suggestions(true, false);
                } else if (wParam == VK_RIGHT) {
                    g_chat_cursor = chat_next_utf8(g_chat_input, g_chat_cursor);
                    refresh_chat_suggestions(true, false);
                } else if (wParam == VK_HOME) {
                    g_chat_cursor = 0;
                    refresh_chat_suggestions(true, false);
                } else if (wParam == VK_END) {
                    g_chat_cursor = g_chat_input.size();
                    refresh_chat_suggestions(true, false);
                } else if (wParam == VK_BACK) {
                    if (g_chat_cursor > 0) {
                        size_t prev = chat_prev_utf8(g_chat_input, g_chat_cursor);
                        g_chat_input.erase(prev, g_chat_cursor - prev);
                        g_chat_cursor = prev;
                        g_chat_tab_idx = -1;
                        refresh_chat_suggestions(true, false);
                    }
                } else if (wParam == VK_DELETE) {
                    if (g_chat_cursor < g_chat_input.size()) {
                        size_t nxt = chat_next_utf8(g_chat_input, g_chat_cursor);
                        g_chat_input.erase(g_chat_cursor, nxt - g_chat_cursor);
                        g_chat_tab_idx = -1;
                        refresh_chat_suggestions(true, false);
                    }
                } else if (wParam == 'V' && mc_plat::is_mod_down(VK_CONTROL)) {
                    std::string u8 = mc_plat::get_clipboard_utf8();
                    for (char& c : u8) if (c == '\r' || c == '\n') c = ' ';
                    if (!u8.empty() && g_chat_input.size() + u8.size() <= 250) {
                        chat_insert_utf8(g_chat_input, g_chat_cursor, u8);
                        refresh_chat_suggestions(true, true);
                    }
                } else if (wParam == VK_TAB) {
                    if (!g_chat_sug_popup_open || g_chat_sug_items.empty()) {
                        refresh_chat_suggestions(true, true);
                    }
                    if (!g_chat_sug_items.empty()) {
                        if (g_chat_sug_items.size() == 1 || g_chat_sug_sel < 0) {
                            apply_chat_suggestion(std::max(0, g_chat_sug_sel));
                        } else {
                            // First Tab applies selected item if it differs from current token, otherwise cycles
                            size_t bs = std::clamp((size_t)g_chat_sug_start, (size_t)0, g_chat_input.size());
                            size_t bl = std::min((size_t)std::max(0, g_chat_sug_len), g_chat_input.size() - bs);
                            std::string cur_tok = g_chat_input.substr(bs, bl);
                            if (g_chat_sug_items[g_chat_sug_sel].text != cur_tok) {
                                apply_chat_suggestion(g_chat_sug_sel);
                            } else {
                                int n = (int)g_chat_sug_items.size();
                                bool back = mc_plat::is_mod_down(VK_SHIFT) != 0;
                                g_chat_sug_sel = (g_chat_sug_sel + (back ? n - 1 : 1)) % n;
                                int max_vis = std::min(10, n);
                                if (g_chat_sug_sel < g_chat_sug_scroll) g_chat_sug_scroll = g_chat_sug_sel;
                                if (g_chat_sug_sel >= g_chat_sug_scroll + max_vis) g_chat_sug_scroll = g_chat_sug_sel - max_vis + 1;
                            }
                        }
                    }
                } else if (wParam == VK_UP || wParam == VK_DOWN) {
                    if (g_chat_sug_popup_open && !g_chat_sug_items.empty()) {
                        int n = (int)g_chat_sug_items.size();
                        if (wParam == VK_UP) g_chat_sug_sel = (g_chat_sug_sel <= 0) ? (n - 1) : (g_chat_sug_sel - 1);
                        else g_chat_sug_sel = (g_chat_sug_sel + 1) % n;
                        int max_vis = std::min(10, n);
                        if (g_chat_sug_sel < g_chat_sug_scroll) g_chat_sug_scroll = g_chat_sug_sel;
                        if (g_chat_sug_sel >= g_chat_sug_scroll + max_vis) g_chat_sug_scroll = g_chat_sug_sel - max_vis + 1;
                    } else {
                        int n = (int)g_chat_history.size();
                        if (n > 0) {
                            if (wParam == VK_UP) g_chat_hist_idx = (g_chat_hist_idx < 0) ? n - 1 : std::max(0, g_chat_hist_idx - 1);
                            else g_chat_hist_idx = (g_chat_hist_idx < 0 || g_chat_hist_idx >= n - 1) ? -1 : g_chat_hist_idx + 1;
                            g_chat_input = (g_chat_hist_idx < 0) ? std::string() : g_chat_history[g_chat_hist_idx];
                            g_chat_cursor = g_chat_input.size();
                            g_chat_tab_idx = -1;
                            refresh_chat_suggestions(true, false);
                        }
                    }
                }
                return;
            }

            if (g_menu_open) {
                if (wParam == VK_ESCAPE) {
                    if (g_world_loading.active) {
                        if (!g_world_loading.is_saving) cancel_world_loading();
                        return;
                    }
                    g_focused_field = 0;
                    if (g_menu_page == MenuPage::DIRECT_CONNECT || g_menu_page == MenuPage::ADD_EDIT_SERVER) {
                        g_menu_page = MenuPage::SERVER_LIST;
                    } else if (g_menu_page == MenuPage::CREATE_WORLD) {
                        g_menu_page = MenuPage::SINGLEPLAYER;
                    } else if (g_menu_page == MenuPage::SINGLEPLAYER) {
                        if (g_sp_delete_modal_open) {
                            g_sp_delete_modal_open = false;
                        } else {
                            g_menu_page = g_sp_return_page;
                        }
                    } else if (g_menu_page == MenuPage::VIDEO || g_menu_page == MenuPage::CONFIG) {
                        g_menu_page = MenuPage::OPTIONS;
                    } else if (g_menu_page == MenuPage::OPTIONS) {
                        g_menu_page = g_options_return_page;
                    } else if (g_menu_page == MenuPage::SERVER_LIST) {
                        if (has_active_session()) g_menu_page = g_server_return_page;
                    } else if (g_menu_page == MenuPage::PAUSE) {
                        if (has_active_session() || g_client.sync.has_spawned) { g_menu_open = false; lock_mouse(true); }
                        else g_menu_page = MenuPage::SERVER_LIST;
                    }
                    return;
                }
                if (wParam == VK_TAB) {
                    int fc = get_form_field_count(g_menu_page);
                    if (fc > 0) {
                        g_focused_field = (g_focused_field >= 1 && g_focused_field < fc) ? (g_focused_field + 1) : 1;
                        g_field_cursor = std::string::npos;
                        g_field_scroll = 0;
                    }
                    return;
                }
                if (wParam == 'C' && mc_plat::is_mod_down(VK_CONTROL)) {
                    if (std::string* fld = active_input_field()) {
                        mc_plat::set_clipboard_utf8(*fld);
                        if (g_menu_page == MenuPage::CREATE_WORLD && g_focused_field == 2) {
                            g_sp_seed_copied_until_ms = mc_plat::ticks_ms() + 1500ULL;
                        }
                    }
                    return;
                }
                if (wParam == 'V' && mc_plat::is_mod_down(VK_CONTROL)) {
                    if (std::string* fld = active_input_field()) {
                        clamp_field_cursor(*fld);
                        std::string u8 = mc_plat::get_clipboard_utf8();
                        std::string clean;
                        for (size_t i = 0; i < u8.size() && fld->size() + clean.size() < 240; ) {
                            uint32_t cp = UIRenderer::next_cp(u8, i);
                            if (cp >= 32 && cp != 127) append_utf8(clean, cp);
                        }
                        if (!clean.empty()) chat_insert_utf8(*fld, g_field_cursor, clean);
                    }
                    return;
                }
                if (active_input_field() != nullptr) {
                    std::string* fld = active_input_field();
                    if (wParam == VK_LEFT) {
                        clamp_field_cursor(*fld);
                        g_field_cursor = chat_prev_utf8(*fld, g_field_cursor);
                        return;
                    }
                    if (wParam == VK_RIGHT) {
                        clamp_field_cursor(*fld);
                        g_field_cursor = chat_next_utf8(*fld, g_field_cursor);
                        return;
                    }
                    if (wParam == VK_HOME) {
                        g_field_cursor = 0;
                        g_field_scroll = 0;
                        return;
                    }
                    if (wParam == VK_END) {
                        g_field_cursor = fld->size();
                        return;
                    }
                    if (wParam == VK_DELETE) {
                        clamp_field_cursor(*fld);
                        if (g_field_cursor < fld->size()) {
                            size_t nxt = chat_next_utf8(*fld, g_field_cursor);
                            fld->erase(g_field_cursor, nxt - g_field_cursor);
                        }
                        return;
                    }
                }
                if (g_menu_page == MenuPage::SERVER_LIST) {
                    int total = (int)g_client_cfg.servers.size();
                    if (wParam == VK_UP && total > 0) {
                        g_selected_server = std::max(0, g_selected_server - 1);
                        if (g_selected_server < g_server_scroll) g_server_scroll = g_selected_server;
                        return;
                    }
                    if (wParam == VK_DOWN && total > 0) {
                        g_selected_server = std::min(total - 1, g_selected_server + 1);
                        MenuLayout L = get_menu_layout();
                        int max_vis = std::max(1, (int)(L.list_h / get_server_row_stride(L)));
                        if (g_selected_server >= g_server_scroll + max_vis) g_server_scroll = g_selected_server - max_vis + 1;
                        return;
                    }
                }
                if (wParam == VK_RETURN) {
                    if (g_menu_page == MenuPage::SERVER_LIST) {
                        join_selected_server();
                    } else if (g_menu_page == MenuPage::SINGLEPLAYER) {
                        join_selected_world();
                    } else if (g_menu_page == MenuPage::CREATE_WORLD) {
                        create_and_join_world();
                    } else if (g_menu_page == MenuPage::DIRECT_CONNECT ||
                               g_menu_page == MenuPage::ADD_EDIT_SERVER ||
                               g_menu_page == MenuPage::CONFIG) {
                        submit_server_form();
                    } else {
                        if (has_active_session()) { g_menu_open = false; lock_mouse(true); }
                        else g_menu_page = MenuPage::SERVER_LIST;
                    }
                    return;
                }
                if (wParam == VK_BACK) {
                    if (std::string* fld = active_input_field()) {
                        clamp_field_cursor(*fld);
                        if (g_field_cursor > 0) {
                            size_t prev = chat_prev_utf8(*fld, g_field_cursor);
                            fld->erase(prev, g_field_cursor - prev);
                            g_field_cursor = prev;
                        }
                    }
                    return;
                }
                if (wParam == VK_F2) {
                    save_screenshot_bmp("native_screen.bmp");
                    g_client.add_chat("[Screenshot] Saved native_screen.bmp");
                }
                // Consume all other keys (e.g. 'T', 'E', 'F', '/', '1'..'9') while menu is open!
                return;
            }

            if (!g_menu_open && !g_chat_open && (wParam == VK_F3 || (g_f3_held && !is_repeat))) {
                if (wParam == VK_F3) {
                    if (!is_repeat) {
                        g_f3_held = true;
                        g_f3_chord_used = false;
                    }
                    return;
                }
                if (wParam == VK_F4) {
                    g_f3_chord_used = true;
                    static const int kOrder[4] = {1, 0, 2, 3};
                    if (!g_gm_switcher_open) {
                        ensure_inventory_ui_assets();
                        g_gm_switcher_open = true;
                        g_gm_switcher_prev = std::clamp(g_client.gameMode.load(), 0, 3);
                        g_gm_switcher_sel = (g_gm_switcher_prev == 1) ? 0 : 1;
                    } else {
                        int idx = 0;
                        for (int i = 0; i < 4; i++) if (kOrder[i] == g_gm_switcher_sel) { idx = i; break; }
                        g_gm_switcher_sel = kOrder[(idx + 1) % 4];
                    }
                    return;
                } else if (wParam == 'G') {
                    g_f3_chord_used = true;
                    g_show_chunk_borders = !g_show_chunk_borders;
                    g_client.add_chat(g_show_chunk_borders ? (const char*)u8"[调试] 区块边界：显示" : (const char*)u8"[调试] 区块边界：隐藏");
                    return;
                } else if (wParam == 'B') {
                    g_f3_chord_used = true;
                    g_show_hitboxes = !g_show_hitboxes;
                    g_client.add_chat(g_show_hitboxes ? (const char*)u8"[调试] 实体碰撞箱：显示" : (const char*)u8"[调试] 实体碰撞箱：隐藏");
                    return;
                } else if (wParam == 'H') {
                    g_f3_chord_used = true;
                    g_advanced_tooltips = !g_advanced_tooltips;
                    g_client.add_chat(g_advanced_tooltips ? (const char*)u8"[调试] 高级提示框：开启" : (const char*)u8"[调试] 高级提示框：关闭");
                    return;
                } else if (wParam == 'D') {
                    g_f3_chord_used = true;
                    std::lock_guard<std::mutex> l(g_client.chatMtx);
                    g_client.chat.clear();
                    return;
                } else if (wParam == 'A') {
                    g_f3_chord_used = true;
                    std::shared_lock<std::shared_mutex> l(g_world.mtx);
                    for (auto& kv : g_world.chunks) {
                        for (int s = 0; s < kv.second->nsec; s++) kv.second->dirty[s] = true;
                    }
                    g_client.add_chat((const char*)u8"[调试] 已重新加载所有区块网格");
                    return;
                } else if (wParam == 'N') {
                    g_f3_chord_used = true;
                    int next_gm = (g_client.gameMode.load() == 3) ? 1 : 3;
                    g_client.send_change_game_mode(next_gm);
                    return;
                } else if (wParam == 'C') {
                    g_f3_chord_used = true;
                    char cb[160];
                    snprintf(cb, sizeof(cb), "/execute in minecraft:overworld run tp @s %.2f %.2f %.2f %.1f %.1f",
                             g_player.x, g_player.y, g_player.z, 180.0f - g_player.yaw * 57.2958f, -g_player.pitch * 57.2958f);
                    plat_set_clipboard_utf8(cb);
                    g_client.add_chat((const char*)u8"[调试] 已复制当前坐标传送指令到剪贴板");
                    return;
                } else if (wParam == 'Q') {
                    g_f3_chord_used = true;
                    g_client.add_chat((const char*)u8"[快捷键] F1=隐藏HUD F3=调试 F5=视角 F11=全屏 Q/Ctrl+Q=扔出 F=副手交换 中键=吸取方块");
                    g_client.add_chat((const char*)u8"[F3组合] F3+F4=切换模式 F3+G=区块网格 F3+B=碰撞箱 F3+H=高级提示 F3+A=重载区块 F3+D=清屏 F3+N=旁观 F3+C=复制坐标");
                    return;
                }
            }

            {
                if (g_meteor.gui_open) {
                    if (wParam == VK_F2) {
                        save_screenshot_bmp("native_screen.bmp");
                        g_client.add_chat("[Screenshot] Saved native_screen.bmp");
                        return;
                    }
                    if (g_meteor_picker.open) {
                        if (g_meteor_picker.confirm_open) {
                            if (wParam == VK_ESCAPE) {
                if (g_world_loading.active) {
                    cancel_world_loading();
                    return;
                }
                                g_meteor_picker.confirm_open = false;
                                g_meteor_picker.qty_focused = false;
                                set_ime_enabled(false);
                            } else if (wParam == VK_RETURN) {
                                submit_meteor_picker_confirm();
                            } else if (wParam == VK_BACK && g_meteor_picker.qty_focused) {
                                if (!g_meteor_picker.confirm_qty_str.empty()) g_meteor_picker.confirm_qty_str.pop_back();
                                int v = 1;
                                if (!g_meteor_picker.confirm_qty_str.empty()) {
                                    try { v = std::stoi(g_meteor_picker.confirm_qty_str); } catch (...) { v = 1; }
                                }
                                g_meteor_picker.confirm_qty = std::clamp(v, 1, 9999);
                            }
                            return;
                        }
                        if (wParam == VK_ESCAPE) {
                if (g_world_loading.active) {
                    cancel_world_loading();
                    return;
                }
                            g_meteor_picker.close_all();
                            set_ime_enabled(false);
                        } else if (wParam == VK_BACK && g_meteor_picker.cr.active_tab == CreativeInventoryState::TAB_SEARCH) {
                            pop_utf8(g_meteor_picker.cr.search_text);
                            g_meteor_picker.cr.scroll_row = 0;
                        }
                        return;
                    }
                    bool want_close = false;
                    g_meteor.handle_key(wParam, is_rshift, want_close);
                    if (want_close) toggle_util_ui();
                    return;
                }
                if (!g_inventory_open && (wParam == 'B' || is_rshift)) {
                    toggle_util_ui();
                    return;
                }
            }

            if (g_inventory_open && g_recipe_book.open && g_recipe_book.search_focused) {
                if (wParam == VK_BACK) {
                    pop_utf8(g_recipe_book.search_text);
                    g_recipe_book.page = 0;
                } else if (wParam == VK_ESCAPE || wParam == VK_RETURN) {
                    g_recipe_book.search_focused = false;
                    set_ime_enabled(false);
                } else if (wParam == VK_F2) {
                    save_screenshot_bmp("native_screen.bmp");
                    g_client.add_chat("[Screenshot] Saved native_screen.bmp");
                }
                return;
            }

            if (g_inventory_open && g_client.gameMode == 1 && g_client.open_container_id.load() == 0 &&
                g_creative_inv.active_tab == CreativeInventoryState::TAB_SEARCH) {
                if (wParam == VK_BACK) {
                    pop_utf8(g_creative_inv.search_text);
                    g_creative_inv.scroll_row = 0;
                    return;
                } else if (wParam == VK_ESCAPE) {
                    g_inventory_open = false;
                    g_creative_inv.dragging_scroll = false;
                    lock_mouse(true);
                    return;
                } else if (wParam == VK_F2) {
                    save_screenshot_bmp("native_screen.bmp");
                    return;
                }
                return;
            }

            if (g_inventory_open && !g_recipe_book.search_focused &&
                (wParam == 'Q' || wParam == 'F' || (wParam >= '1' && wParam <= '9'))) {
                // Hovering a slot inside inventory/container: Q/Ctrl+Q drop, 1..9 hotbar swap, F offhand swap
                int hov_idx = -1;
                for (size_t i = 0; i < g_ui_slots.size(); i++) {
                    const auto& s = g_ui_slots[i];
                    if (g_mouse_cur_x >= s.x && g_mouse_cur_x < s.x + s.w &&
                        g_mouse_cur_y >= s.y && g_mouse_cur_y < s.y + s.h) {
                        hov_idx = (int)i;
                        break;
                    }
                }
                if (hov_idx >= 0) {
                    const auto& us = g_ui_slots[hov_idx];
                    int cid = us.container_id, slot = us.slot_id;
                    bool ctrl = mc_plat::is_mod_down(VK_CONTROL) != 0;
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    SlotItem* ts = (cid == 0 && slot >= 0 && slot < (int)g_client.player_slots.size())
                        ? &g_client.player_slots[slot]
                        : ((cid > 0 && slot >= 0 && slot < (int)g_client.open_container_slots.size()) ? &g_client.open_container_slots[slot] : nullptr);
                    if (ts) {
                        int sid = (cid == 0) ? g_client.player_state_id.load() : g_client.open_container_state_id.load();
                        if (wParam == 'Q') {
                            if (ts->id > 0 && ts->count > 0) {
                                if (ctrl) { *ts = {}; }
                                else { ts->count--; if (ts->count <= 0) *ts = {}; }
                                g_client.send_container_click(cid, sid, slot, ctrl ? 1 : 0, 4, g_cursor_item, {{(short)slot, *ts}});
                            }
                        } else if (wParam == 'F' && cid == 0 && slot != 45) {
                            std::swap(*ts, g_client.player_slots[45]);
                            g_client.send_container_click(cid, sid, slot, 40, 2, g_cursor_item, {{(short)slot, *ts}, {(short)45, g_client.player_slots[45]}});
                        } else if (wParam >= '1' && wParam <= '9') {
                            int hb_btn = (int)(wParam - '1');
                            int hb_slot = (cid == 0) ? (36 + hb_btn) : ((int)g_client.open_container_slots.size() - 9 + hb_btn);
                            if (hb_slot >= 0 && hb_slot != slot) {
                                SlotItem* hs = (cid == 0) ? &g_client.player_slots[hb_slot] : &g_client.open_container_slots[hb_slot];
                                std::swap(*ts, *hs);
                                g_client.send_container_click(cid, sid, slot, hb_btn, 2, g_cursor_item, {{(short)slot, *ts}, {(short)hb_slot, *hs}});
                            }
                        }
                        if (cid > 0) g_client.sync_open_container_to_player_locked();
                    }
                    return;
                }
            }

            if (wParam == VK_ESCAPE) {
                if (g_world_loading.active) {
                    if (!g_world_loading.is_saving) cancel_world_loading();
                    return;
                }
                if (g_meteor.gui_open) {
                    if (g_meteor_picker.open) {
                        if (g_meteor_picker.confirm_open) {
                            g_meteor_picker.confirm_open = false;
                            g_meteor_picker.qty_focused = false;
                        } else {
                            g_meteor_picker.close_all();
                        }
                        set_ime_enabled(false);
                        return;
                    }
                    if (g_meteor.settings_mod_idx >= 0) {
                        g_meteor.settings_mod_idx = -1;
                        g_meteor.binding_key = false;
                        return;
                    }
                    g_meteor.gui_open = false;
                    g_meteor.search_focused = false;
                    g_meteor.cmd_focused = false;
                    g_meteor.bar_focus = 0;
                    g_meteor.binding_key = false;
                    set_ime_enabled(false);
                    if (!has_active_session() && !g_client.sync.has_spawned) {
                        g_menu_open = true;
                        lock_mouse(false);
                    } else {
                        lock_mouse(!g_chat_open && !g_menu_open && !g_inventory_open);
                    }
                    return;
                }
                if (g_inventory_open) {
                    g_inventory_open = false;
                    g_recipe_book.search_focused = false;
                    set_ime_enabled(false);
                    lock_mouse(true);
                    int ocid = g_client.open_container_id.load();
                    g_client.send_close_container(ocid > 0 ? ocid : 0);
                    g_client.open_container_id = 0;
                    if (g_cursor_item.id > 0 && g_cursor_item.count > 0) {
                        std::lock_guard<std::mutex> l(g_client.slotsMtx);
                        for (int i = 9; i < 45; i++) {
                            if (g_client.player_slots[i].id == 0) {
                                g_client.player_slots[i] = g_cursor_item;
                                g_cursor_item.id = 0; g_cursor_item.count = 0;
                                break;
                            }
                        }
                        g_client.carried_item = g_cursor_item;
                    }
                } else if (g_menu_open && !(has_active_session() || g_client.sync.has_spawned)) {
                    if (g_menu_page == MenuPage::DIRECT_CONNECT || g_menu_page == MenuPage::ADD_EDIT_SERVER) {
                        g_menu_page = MenuPage::SERVER_LIST;
                    } else if (g_menu_page == MenuPage::CREATE_WORLD) {
                        g_menu_page = MenuPage::SINGLEPLAYER;
                    } else if (g_menu_page == MenuPage::VIDEO) {
                        g_menu_page = MenuPage::OPTIONS;
                    } else if (g_menu_page == MenuPage::CONFIG) {
                        g_menu_page = g_config_return_page;
                    } else if (g_menu_page == MenuPage::SINGLEPLAYER) {
                        if (g_sp_delete_modal_open) g_sp_delete_modal_open = false;
                        else g_menu_page = g_sp_return_page;
                    } else if (g_menu_page != MenuPage::TITLE) {
                        g_menu_page = MenuPage::TITLE;
                    }
                    g_focused_field = 0;
                    lock_mouse(false);
                } else {
                    g_menu_open = !g_menu_open;
                    if (g_menu_open) {
                        bool in_game = (has_active_session() || g_client.sync.has_spawned);
                        g_menu_page = in_game ? MenuPage::PAUSE : MenuPage::TITLE;
                        if (in_game && g_embedded_srv.is_running()) {
                            g_sp_capture_icon_now = true;
                        }
                    }
                    g_focused_field = 0;
                    lock_mouse(!g_menu_open);
                }
            } else if (wParam == 'E' && !g_chat_open && !g_menu_open) {
                g_inventory_open = !g_inventory_open;
                if (g_inventory_open) ensure_inventory_ui_assets();
                if (!g_inventory_open) {
                    g_recipe_book.search_focused = false;
                    set_ime_enabled(false);
                }
                lock_mouse(!g_inventory_open);
                if (!g_inventory_open) {
                    int ocid = g_client.open_container_id.load();
                    g_client.send_close_container(ocid > 0 ? ocid : 0);
                    g_client.open_container_id = 0;
                    if (g_cursor_item.id > 0 && g_cursor_item.count > 0) {
                        std::lock_guard<std::mutex> l(g_client.slotsMtx);
                        for (int i = 9; i < 45; i++) {
                            if (g_client.player_slots[i].id == 0) {
                                g_client.player_slots[i] = g_cursor_item;
                                g_cursor_item.id = 0; g_cursor_item.count = 0;
                                break;
                            }
                        }
                        g_client.carried_item = g_cursor_item;
                    }
                }
            } else if (wParam == 'T' || wParam == VK_RETURN) {
                if (g_inventory_open) {
                    g_inventory_open = false;
                    int ocid = g_client.open_container_id.load();
                    g_client.send_close_container(ocid > 0 ? ocid : 0);
                    g_client.open_container_id = 0;
                }
                g_chat_open = true;
                g_chat_scroll_offset = 0;
                g_chat_input.clear();
                g_chat_cursor = 0;
                g_chat_swallow_char = false;   // TranslateMessage is skipped during gameplay
                g_chat_tab_idx = -1; g_chat_hist_idx = -1;
                refresh_chat_suggestions(false, false);
                lock_mouse(false);
            } else if (wParam == VK_OEM_2) {   // '/' opens chat prefilled with a slash
                if (g_inventory_open) {
                    g_inventory_open = false;
                    int ocid = g_client.open_container_id.load();
                    g_client.send_close_container(ocid > 0 ? ocid : 0);
                    g_client.open_container_id = 0;
                }
                g_chat_open = true;
                g_chat_scroll_offset = 0;
                g_chat_input = "/";
                g_chat_cursor = 1;
                g_chat_swallow_char = false;   // TranslateMessage is skipped during gameplay
                g_chat_tab_idx = -1; g_chat_hist_idx = -1;
                refresh_chat_suggestions(true, true);
                lock_mouse(false);
            } else if (wParam == VK_F1) {
                g_hide_hud = !g_hide_hud;
            } else if (wParam == VK_F2) {
                save_screenshot_bmp("native_screen.bmp");
                g_client.add_chat("[Screenshot] Saved native_screen.bmp");
            } else if (wParam == VK_F3) {
                g_show_f3 = !g_show_f3;
            } else if (wParam == VK_F5) {
                g_camera_mode = (g_camera_mode + 1) % 3;
            } else if (wParam == VK_F11) {
                toggle_fullscreen();
            } else if (wParam == VK_F6) {
                g_settings.cycle_fps(1);
                apply_vsync();
                g_client.add_chat(std::string((const char*)u8"[设置] 最高帧率限制: ") + g_settings.get_fps_label());
            } else if (wParam == VK_F7) {
                g_settings.cycle_dist(-1);
                g_client.send_client_information(g_settings.render_distance);
                g_client.add_chat(std::string((const char*)u8"[设置] 渲染区块视距: ") + g_settings.get_dist_label());
            } else if (wParam == VK_F8) {
                g_settings.cycle_dist(1);
                g_client.send_client_information(g_settings.render_distance);
                g_client.add_chat(std::string((const char*)u8"[设置] 渲染区块视距: ") + g_settings.get_dist_label());
            } else if (wParam == 'Q' && !g_inventory_open && !g_chat_open && !g_menu_open) {
                bool ctrl = mc_plat::is_mod_down(VK_CONTROL) != 0;
                g_client.send_drop_held(ctrl);
                {
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    int hs = 36 + g_player.selected_slot;
                    if (hs >= 0 && hs < (int)g_client.player_slots.size() && g_client.player_slots[hs].id > 0) {
                        if (ctrl) g_client.player_slots[hs] = {};
                        else {
                            g_client.player_slots[hs].count--;
                            if (g_client.player_slots[hs].count <= 0) g_client.player_slots[hs] = {};
                        }
                    }
                }
                g_client.send_swing();
                g_hand_swing = 0.001f;
            } else if (wParam == 'F' && !g_inventory_open && !g_chat_open && !g_menu_open) {
                g_client.send_swap_offhand();
                {
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    int hs = 36 + g_player.selected_slot;
                    if (hs >= 0 && hs < (int)g_client.player_slots.size()) {
                        std::swap(g_client.player_slots[hs], g_client.player_slots[45]);
                    }
                }
            } else if (wParam == VK_SPACE && !g_inventory_open && !g_chat_open && !g_menu_open && !is_repeat) {
                uint64_t now_ms = mc_plat::ticks_ms();
                if (g_client.mayFly.load() && now_ms - g_last_space_press_ms <= 300ULL && now_ms - g_last_space_press_ms >= 30ULL) {
                    g_player.flying = !g_player.flying;
                    g_client.send_abilities(g_player.flying);
                    g_last_space_press_ms = 0;
                } else {
                    g_last_space_press_ms = now_ms;
                }
            } else if (wParam >= '1' && wParam <= '9') {
                int ns = (int)(wParam - '1');
                if (ns != g_player.selected_slot) {
                    g_player.selected_slot = ns;
                    g_client.send_held_slot(g_player.selected_slot);
                    g_attack_cd_elapsed = 0.0f;
                }
            } else if (!g_inventory_open && !g_chat_open && !g_menu_open) {
                if (!is_repeat) {
                    for (auto& m : g_meteor.modules) {
                        if (m.keybind > 0 && m.keybind == (int)wParam) {
                            g_meteor.toggle_module(m);
                            g_meteor.sync_to_settings(g_settings);
                            g_settings.save();
                            break;
                        }
                    }
                }
            }
            return;
}

void on_key_up(int vk) {
    int wParam = vk;
    if (wParam == VK_F3) {
        g_f3_held = false;
        if (g_gm_switcher_open) {
            g_gm_switcher_open = false;
            if (g_gm_switcher_sel != g_client.gameMode.load()) {
                g_client.send_change_game_mode(g_gm_switcher_sel);
            }
        } else if (!g_f3_chord_used) {
            g_show_f3 = !g_show_f3;
        }
        g_f3_chord_used = false;
    }
    if (wParam >= 0 && wParam < 256) g_keys[wParam] = false;
    g_chat_swallow_char = false;
}

void on_char_input(uint32_t cp) {
    if (cp < 32 || cp == 127) return;
    if (g_chat_open) {
        if (g_chat_swallow_char) { g_chat_swallow_char = false; return; }
        g_chat_tab_idx = -1; g_chat_hist_idx = -1;
        if (g_chat_input.size() < 250) {
            std::string tmp;
            append_utf8(tmp, cp);
            chat_insert_utf8(g_chat_input, g_chat_cursor, tmp);
            refresh_chat_suggestions(true, (cp == ' ' || cp == '/'));
        }
    } else if (g_menu_open) {
        if (std::string* fld = active_input_field()) {
            if (fld->size() < 240) {
                clamp_field_cursor(*fld);
                std::string tmp;
                append_utf8(tmp, cp);
                chat_insert_utf8(*fld, g_field_cursor, tmp);
            }
        }
    } else if (g_meteor.gui_open) {
        if (g_meteor_picker.open) {
            if (g_meteor_picker.confirm_open) {
                if (g_meteor_picker.qty_focused && cp >= '0' && cp <= '9' && g_meteor_picker.confirm_qty_str.size() < 4) {
                    if (g_meteor_picker.confirm_qty_str == "0") g_meteor_picker.confirm_qty_str.clear();
                    g_meteor_picker.confirm_qty_str.push_back((char)cp);
                    try { g_meteor_picker.confirm_qty = std::clamp(std::stoi(g_meteor_picker.confirm_qty_str), 1, 9999); } catch (...) {}
                }
            } else if (g_meteor_picker.cr.active_tab == CreativeInventoryState::TAB_SEARCH && g_meteor_picker.cr.search_text.size() < 64) {
                append_utf8(g_meteor_picker.cr.search_text, cp);
                g_meteor_picker.cr.scroll_row = 0;
            }
            return;
        }
        g_meteor.handle_char(cp);
    } else if (g_inventory_open && g_recipe_book.open && g_recipe_book.search_focused) {
        if (g_recipe_book.search_text.size() < 64) {
            append_utf8(g_recipe_book.search_text, cp);
            g_recipe_book.page = 0;
        }
    } else if (g_inventory_open && g_client.gameMode == 1 && g_client.open_container_id.load() == 0 &&
               g_creative_inv.active_tab == CreativeInventoryState::TAB_SEARCH) {
        if (g_creative_inv.search_text.size() < 64) {
            append_utf8(g_creative_inv.search_text, cp);
            g_creative_inv.scroll_row = 0;
        }
    }
}

void on_mouse_move(int mx, int my, bool lmb_held) {
    g_mouse_cur_x = mx;
    g_mouse_cur_y = my;
    if (g_chat_open && g_chat_sug_popup_open && g_chat_sug_vis_count > 0) {
        if (g_mouse_cur_x >= g_chat_sug_box_x && g_mouse_cur_x <= g_chat_sug_box_x + g_chat_sug_box_w &&
            g_mouse_cur_y >= g_chat_sug_box_y && g_mouse_cur_y <= g_chat_sug_box_y + g_chat_sug_box_h) {
            int vi = (int)((g_mouse_cur_y - g_chat_sug_box_y) / g_chat_sug_row_h);
            int idx = g_chat_sug_scroll + std::clamp(vi, 0, g_chat_sug_vis_count - 1);
            if (idx >= 0 && idx < (int)g_chat_sug_items.size()) g_chat_sug_sel = idx;
        }
        return;
    }
    if (g_meteor.gui_open) {
        if (g_meteor_picker.open) {
            if (!g_meteor_picker.confirm_open && g_meteor_picker.cr.dragging_scroll && lmb_held &&
                g_meteor_picker.cr.scroll_track.h > 10.0f) {
                float frac = std::clamp(((float)g_mouse_cur_y - g_meteor_picker.cr.scroll_track.y) / g_meteor_picker.cr.scroll_track.h, 0.0f, 1.0f);
                g_meteor_picker.cr.scroll_row = (int)std::round(frac * (float)g_meteor_picker.cr.max_scroll_row);
            }
            return;
        }
        g_meteor.handle_mouse_move(g_mouse_cur_x, g_mouse_cur_y, lmb_held, g_win_w, g_win_h);
        return;
    }
    if (g_inventory_open && g_creative_inv.dragging_scroll && lmb_held && g_creative_inv.scroll_track.h > 10.0f) {
        float frac = std::clamp(((float)g_mouse_cur_y - g_creative_inv.scroll_track.y) / g_creative_inv.scroll_track.h, 0.0f, 1.0f);
        g_creative_inv.scroll_row = (int)std::round(frac * (float)g_creative_inv.max_scroll_row);
        return;
    }
    if (g_menu_open && g_dragging_slider != 0) {
        if (lmb_held) {
            update_slider_from_mouse(g_dragging_slider, g_mouse_cur_x);
        } else {
            g_settings.save();
            if (g_dragging_slider == 2) g_client.send_client_information(g_settings.render_distance);
            g_dragging_slider = 0;
            plat_release_capture();
        }
    }
}

void on_mouse_lbutton_up() {
    g_lmb_down = false;
    g_creative_inv.dragging_scroll = false;
    g_meteor_picker.cr.dragging_scroll = false;
    if (g_meteor.gui_open) {
        if (!g_meteor_picker.open) g_meteor.handle_lmb_up();
        return;
    }
    if (g_dragging_slider != 0) {
        g_settings.save();
        if (g_dragging_slider == 2) {
            g_client.send_client_information(g_settings.render_distance);
        }
        g_dragging_slider = 0;
        plat_release_capture();
    }
}

void on_mouse_lbutton_down(int mx, int my) {
    g_mouse_cur_x = mx;
    g_mouse_cur_y = my;
    if (g_world_loading.active) {
        MenuRect cr = { g_world_loading.cancel_x, g_world_loading.cancel_y, g_world_loading.cancel_w, g_world_loading.cancel_h };
        if (rect_hit((float)mx, (float)my, cr)) {
            cancel_world_loading();
        }
        return;
    }
    // Shared top-center pixel-art '×' close button for touch mode only (PC uses Esc/E/RShift)
    if (g_touch_mode && (g_meteor.gui_open || g_inventory_open || g_chat_open) && !g_menu_open) {
        if (handle_overlay_close_click(mx, my)) return;
    }
    if (!g_menu_open && (is_player_dead() || g_test_death_flag)) {
        handle_death_screen_lbutton_down(mx, my);
        return;
    }
    if (g_chat_open) {
        handle_chat_lbutton_down(mx, my);
        return;
    }
    if (!g_mouse_locked && !g_chat_open && !g_menu_open && !g_inventory_open && !g_meteor.gui_open) {
        if (has_active_session()) lock_mouse(true);
        else g_menu_open = true;
        return;
    }
    if (g_meteor.gui_open) {
        handle_meteor_lbutton_down(mx, my);
        return;
    }
    if (g_inventory_open) {
        handle_inventory_lbutton_down(mx, my);
        return;
    }
    if (g_menu_open) {
        handle_menu_lbutton_down(mx, my);
        return;
    }
            // In-game Left Click: Freecam pick or queue for start of next 20 TPS tick (satisfies GrimAC Post order)
            if (g_mouse_locked) {
                if (g_freecam.active) {
                    pick_freecam_goal(true);
                    return;
                }
                g_lmb_down = true;
                g_queued_lmb_click = true;
            }
            return;

}

void on_mouse_rbutton_down(int mx, int my) {
    g_mouse_cur_x = mx;
    g_mouse_cur_y = my;
    if (g_meteor.gui_open) {
        g_meteor.handle_rmb_down(mx, my, g_win_w, g_win_h, g_touch_mode);
        return;
    }
    if (g_inventory_open) {
        handle_inventory_rbutton_down(mx, my);
        return;
    }
            // In-game Right Click: Freecam pick-and-return or Interact with entity/block, place block, or consume food/use item
            if (g_mouse_locked) {
                g_rmb_down = true;
                g_rmb_repeat_timer = 0.0f;
                perform_right_click_action(false);
            }
            return;

}

void on_mouse_rbutton_up() {
    g_rmb_down = false;
    g_rmb_repeat_timer = 0.0f;
    if (g_is_eating && !g_eat_by_auto) {
        // If released right click before finishing eating (1.6s)
        if (g_eat_timer < 1.6f) {
            // Send action 5 (RELEASE_USE_ITEM) to cancel
            g_client.send_block_action(5, 0, 0, 0, 255);
        }
        g_is_eating = false;
        g_eat_timer = 0.0f;
        g_eat_item_id = 0;
    }
    if (g_is_using_item) {
        g_client.send_block_action(5, 0, 0, 0, 255);
        g_is_using_item = false;
    }
}

void on_mouse_mbutton_down() {
            if (g_mouse_locked && !g_meteor.gui_open && !g_menu_open && !g_inventory_open && g_meteor.is_on("clicktp")) {
                float md = g_meteor.find("clicktp")->get_float("max_dist", 50.0f);
                RaycastResult tp_hit = g_player.raycast(g_world, g_blockdata, md);
                if (tp_hit.hit) {
                    g_player.x = tp_hit.bx + 0.5;
                    g_player.y = tp_hit.by + 1.0;
                    g_player.z = tp_hit.bz + 0.5;
                    g_player.prev_x = g_player.x; g_player.prev_y = g_player.y; g_player.prev_z = g_player.z;
                    g_player.vx = g_player.vy = g_player.vz = 0.0;
                    g_player.on_ground = true;
                    float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
                    float vpitch = -g_player.pitch * (180.0f / PI_F);
                    g_client.send_move_ex(g_player.x, g_player.y, g_player.z, vyaw, vpitch, true, false, true, false);
                    g_client.add_chat((const char*)u8"[ClickTP] 已传送至目标方块上方");
                }
                return;
            }
            if (g_mouse_locked && !g_menu_open && !g_inventory_open && !g_chat_open) {
                RaycastResult hit = g_player.raycast(g_world, g_blockdata, current_block_reach());
                if (hit.hit) {
                    bool ctrl = mc_plat::is_mod_down(VK_CONTROL) != 0;
                    g_client.send_pick_item_from_block(hit.bx, hit.by, hit.bz, ctrl);
                }
                return;
            }
            return;

}

void on_mouse_wheel(int delta) {
    if (handle_ui_mouse_wheel(delta)) return;
                if (!g_menu_open && !g_inventory_open && !g_meteor.gui_open) {
                    if (g_freecam.active) {
                        float old_spd = g_settings.freecam_speed;
                        float new_spd = std::clamp(old_spd + (delta > 0 ? 2.0f : -2.0f), 4.0f, 40.0f);
                        if (new_spd != old_spd) {
                            g_settings.freecam_speed = new_spd;
                            g_settings.save();
                            g_client.add_chat(std::string((const char*)u8"[灵魂出窍] 飞行速度: ") +
                                              std::to_string((int)std::round(g_settings.freecam_speed)) +
                                              (const char*)u8" 格/秒");
                        }
                    } else {
                        if (delta > 0) {
                            g_player.selected_slot = (g_player.selected_slot + 8) % 9;
                        } else if (delta < 0) {
                            g_player.selected_slot = (g_player.selected_slot + 1) % 9;
                        }
                        g_client.send_held_slot(g_player.selected_slot);
                        g_attack_cd_elapsed = 0.0f;
                    }
                }
}

#ifdef _WIN32
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE:
            on_window_resize(LOWORD(lParam), HIWORD(lParam));
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_SETCURSOR:
            if (g_headless_mode) break;
            if (LOWORD(lParam) == HTCLIENT) {
                SetCursor(g_mouse_locked ? NULL : LoadCursor(NULL, IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_INPUT: {
            if (g_headless_mode) return DefWindowProcW(hwnd, msg, wParam, lParam);
            UINT dwSize = sizeof(RAWINPUT);
            static BYTE lpb[sizeof(RAWINPUT)];
            if (GetRawInputData((HRAWINPUT)lParam, RID_INPUT, lpb, &dwSize, sizeof(RAWINPUTHEADER)) != (UINT)-1) {
                RAWINPUT* raw = (RAWINPUT*)lpb;
                if (raw->header.dwType == RIM_TYPEMOUSE && g_mouse_locked && GetForegroundWindow() == hwnd) {
                    on_raw_mouse_delta(raw->data.mouse.lLastX, raw->data.mouse.lLastY);
                } else if (raw->header.dwType == RIM_TYPEKEYBOARD && !is_text_input_active() && GetForegroundWindow() == hwnd) {
                    const RAWKEYBOARD& kb = raw->data.keyboard;
                    bool pressed = !(kb.Flags & RI_KEY_BREAK);
                    UINT vk = kb.VKey;
                    if (vk == VK_PROCESSKEY || vk == 0) {
                        UINT sc = kb.MakeCode;
                        if (kb.Flags & RI_KEY_E0) sc |= 0xE000;
                        vk = MapVirtualKeyW(sc, MAPVK_VSC_TO_VK_EX);
                    }
                    if (vk == VK_SHIFT) {
                        vk = (kb.MakeCode == 0x36) ? VK_RSHIFT : VK_LSHIFT;
                        g_keys[VK_SHIFT] = pressed;
                    } else if (vk == VK_CONTROL) {
                        vk = (kb.Flags & RI_KEY_E0) ? VK_RCONTROL : VK_LCONTROL;
                        g_keys[VK_CONTROL] = pressed;
                    } else if (vk == VK_MENU) {
                        vk = (kb.Flags & RI_KEY_E0) ? VK_RMENU : VK_LMENU;
                        g_keys[VK_MENU] = pressed;
                    }
                    if (vk > 0 && vk < 256) g_keys[vk] = pressed;
                }
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_KEYDOWN: {
            if (wParam == VK_PROCESSKEY && !is_text_input_active()) {
                UINT sc = (UINT)((lParam >> 16) & 0xFF);
                if (lParam & (1L << 24)) sc |= 0xE000;
                UINT mapped = MapVirtualKeyW(sc, MAPVK_VSC_TO_VK_EX);
                if (mapped != 0) wParam = mapped;
            }
            bool is_rshift = (wParam == VK_RSHIFT) ||
                             (wParam == VK_SHIFT && (((lParam >> 16) & 0xFF) == (LPARAM)MapVirtualKeyW(VK_RSHIFT, MAPVK_VK_TO_VSC) ||
                                                     (GetKeyState(VK_RSHIFT) & 0x8000)));
            on_key_down((int)wParam, (lParam & (1 << 30)) != 0, is_rshift);
            return 0;
        }

        case WM_KEYUP:
            if (wParam == VK_PROCESSKEY && !is_text_input_active()) {
                UINT sc = (UINT)((lParam >> 16) & 0xFF);
                if (lParam & (1L << 24)) sc |= 0xE000;
                UINT mapped = MapVirtualKeyW(sc, MAPVK_VSC_TO_VK_EX);
                if (mapped != 0) wParam = mapped;
            }
            on_key_up((int)wParam);
            return 0;

        case WM_KILLFOCUS:
            on_window_focus_lost();
            return 0;

        case WM_SETFOCUS:
            on_window_focus_gained();
            return 0;

        case WM_ACTIVATE:
            if (LOWORD(wParam) != WA_INACTIVE && !is_text_input_active()) set_ime_enabled(false);
            break;

        case WM_IME_SETCONTEXT:
            if (!is_text_input_active()) lParam &= ~((LPARAM)MC_ISC_SHOWUIALL);
            return DefWindowProcW(hwnd, msg, wParam, lParam);

        case WM_IME_STARTCOMPOSITION:
            if (!is_text_input_active()) return 0;
            return DefWindowProcW(hwnd, msg, wParam, lParam);

        case WM_CHAR: {
            static wchar_t s_hi = 0;
            uint32_t cp = (uint32_t)wParam;
            if (cp >= 0xD800 && cp < 0xDC00) { s_hi = (wchar_t)cp; return 0; }
            if (cp >= 0xDC00 && cp < 0xE000) {
                if (!s_hi) return 0;
                cp = 0x10000 + (((uint32_t)s_hi - 0xD800) << 10) + (cp - 0xDC00);
                s_hi = 0;
            }
            on_char_input(cp);
            return 0;
        }

        case WM_MOUSEMOVE:
            on_mouse_move((short)LOWORD(lParam), (short)HIWORD(lParam), (wParam & MK_LBUTTON) != 0);
            return 0;

        case WM_LBUTTONUP:
            on_mouse_lbutton_up();
            return 0;

        case WM_LBUTTONDOWN:
            on_mouse_lbutton_down((short)LOWORD(lParam), (short)HIWORD(lParam));
            return 0;

        case WM_RBUTTONDOWN:
            on_mouse_rbutton_down((short)LOWORD(lParam), (short)HIWORD(lParam));
            return 0;

        case WM_RBUTTONUP:
            on_mouse_rbutton_up();
            return 0;

        case WM_MBUTTONDOWN:
            on_mouse_mbutton_down();
            return 0;

        case WM_MOUSEWHEEL:
            on_mouse_wheel((int)GET_WHEEL_DELTA_WPARAM(wParam));
            return 0;

        case WM_DESTROY:
            mc_plat::request_quit();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
#endif // _WIN32
