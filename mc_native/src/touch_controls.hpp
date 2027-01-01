#pragma once
// Multi-touch virtual controls overlay and touch-to-input dispatcher for Android.
#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "input_wndproc.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

struct TouchControls {
    static constexpr int ACTION_DOWN = 0;
    static constexpr int ACTION_UP = 1;
    static constexpr int ACTION_MOVE = 2;
    static constexpr int ACTION_CANCEL = 3;
    static constexpr int ACTION_POINTER_DOWN = 5;
    static constexpr int ACTION_POINTER_UP = 6;

    enum class Role {
        NONE,
        JOYSTICK,
        SNEAK,
        SPRINT,
        LOOK,
        JUMP,
        ATTACK,
        USE,
        HOTBAR,
        UTIL_BTN,
        UI_DRAG,
    };

    struct PointerState {
        Role role = Role::NONE;
        float x = 0.0f, y = 0.0f;
        float start_x = 0.0f, start_y = 0.0f;
        float accum_scroll = 0.0f;
        uint64_t down_ms = 0;
        bool is_right_side = false;
        bool dragged = false;
        bool long_press_mining = false;
        bool ui_deferred_click = false;
        int util_vk = 0;
        bool util_rshift = false;
    };

    struct Rect {
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        bool contains(float px, float py) const {
            return px >= x && px <= x + w && py >= y && py <= y + h;
        }
    };

    struct Layout {
        float btn = 72.0f;
        float pad = 18.0f;
        float gap = 8.0f;
        // Bottom-left virtual joystick (cardinal-snapped) + sneak/sprint toggles above
        float joy_cx = 0.0f, joy_cy = 0.0f;
        float joy_r = 90.0f;
        float joy_knob_r = 32.0f;
        Rect btn_sneak, btn_sprint;
        // Bottom-right actions
        Rect btn_jump, btn_atk, btn_use;
        // Top-right utilities
        Rect btn_pause, btn_chat, btn_inv, btn_f5, btn_mod;
        // Hotbar (matches hud_and_inventory.cpp)
        Rect hotbar;
        float hud_scale = 2.0f;
    };

    std::unordered_map<int, PointerState> pointers;
    bool dpad_w = false, dpad_s = false, dpad_a = false, dpad_d = false;
    bool joy_active = false;
    float joy_nx = 0.0f, joy_ny = 0.0f;
    bool sneak_toggled = false;
    bool sprint_toggled = false;
    bool jump_held = false;
    bool atk_held = false;
    bool use_held = false;
    uint64_t last_jump_tap_ms = 0;

    static Layout compute_layout(int w, int h) {
        Layout L{};
        float min_dim = (float)std::min(std::max(1, w), std::max(1, h));
        float b = std::clamp(min_dim * 0.115f, 52.0f, 118.0f);
        float gap = std::max(6.0f, std::round(b * 0.09f));
        float pad = std::max(14.0f, std::round(b * 0.28f));
        L.btn = b;
        L.gap = gap;
        L.pad = pad;

        // Bottom-left cardinal-snapping virtual joystick
        L.joy_r = std::clamp(min_dim * 0.145f, 64.0f, 118.0f);
        L.joy_knob_r = L.joy_r * 0.36f;
        L.joy_cx = pad + L.joy_r + 8.0f;
        L.joy_cy = (float)h - pad - L.joy_r - 8.0f;
        float sb = std::clamp(b * 0.72f, 44.0f, 70.0f);
        L.btn_sneak  = { L.joy_cx - L.joy_r,      L.joy_cy - L.joy_r - gap - sb, sb, sb };
        L.btn_sprint = { L.joy_cx + L.joy_r - sb, L.joy_cy - L.joy_r - gap - sb, sb, sb };

        // Bottom-right Action buttons (vertical stack: Jump largest at bottom, Use above Jump, Attack above Use)
        float jb = std::round(b * 1.18f);
        float ab = std::round(b * 0.92f);
        L.btn_jump = { (float)w - pad - jb, (float)h - pad - jb, jb, jb };
        float ax = std::floor(L.btn_jump.x + (jb - ab) * 0.5f);
        L.btn_use  = { ax, L.btn_jump.y - gap - ab, ab, ab };
        L.btn_atk  = { ax, L.btn_use.y - gap - ab, ab, ab };

        // Top-right Utility strip (pause, mod, f5, chat) + Top-center Open Inventory (same size ub)
        float ub = std::clamp(b * 0.68f, 40.0f, 76.0f);
        float ugap = std::max(5.0f, std::round(ub * 0.14f));
        float uy = std::max(10.0f, std::round(ub * 0.22f));
        float ux = (float)w - pad - ub;
        L.btn_pause = {ux, uy, ub, ub}; ux -= (ub + ugap);
        L.btn_mod   = {ux, uy, ub, ub}; ux -= (ub + ugap);
        L.btn_f5    = {ux, uy, ub, ub}; ux -= (ub + ugap);
        L.btn_chat  = {ux, uy, ub, ub};
        L.btn_inv   = {std::floor(((float)w - ub) * 0.5f), uy, ub, ub};

        // Hotbar rect matching hud_and_inventory.cpp
        L.hud_scale = get_gui_scale();
        float hbw = 182.0f * L.hud_scale;
        float hbh = 22.0f * L.hud_scale;
        L.hotbar = {((float)w - hbw) * 0.5f, (float)h - hbh - 6.0f, hbw, hbh + 6.0f};
        return L;
    }

    bool in_gameplay() const {
        bool render_world = has_active_session() || g_client.sync.has_spawned;
        return render_world && !is_player_dead() && !g_test_death_flag &&
               !g_menu_open && !g_inventory_open && !g_chat_open && !g_meteor.gui_open;
    }

    bool is_scrollable_ui_touch(float x, float y) const {
        if (g_meteor.gui_open) {
            if (g_meteor_picker.open) {
                if (g_meteor_picker.confirm_open) return false;
                return !g_meteor_picker.cr.scroll_track.hit(x, y);
            }
            return g_meteor.settings_mod_idx < 0;
        }
        if (g_inventory_open) {
            bool on_cr_bar = (g_client.gameMode == 1 && g_client.open_container_id.load() == 0 &&
                              g_creative_inv.scroll_track.hit(x, y));
            if (!on_cr_bar) return true;
        }
        if (g_chat_open) return true;
        if (g_menu_open && (g_menu_page == MenuPage::SERVER_LIST || g_menu_page == MenuPage::SINGLEPLAYER)) {
            return true;
        }
        return false;
    }

    void release_dpad() {
        if (dpad_w) { g_keys['W'] = false; dpad_w = false; }
        if (dpad_s) { g_keys['S'] = false; dpad_s = false; }
        if (dpad_a) { g_keys['A'] = false; dpad_a = false; }
        if (dpad_d) { g_keys['D'] = false; dpad_d = false; }
        joy_active = false;
        joy_nx = 0.0f;
        joy_ny = 0.0f;
    }

    bool any_mining_pointer() const {
        for (const auto& kv : pointers) {
            if (kv.second.role == Role::ATTACK || kv.second.long_press_mining) return true;
        }
        return false;
    }

    void reset_all() {
        pointers.clear();
        release_dpad();
        if (jump_held) { g_keys[VK_SPACE] = false; jump_held = false; }
        if (atk_held || g_lmb_down) { g_lmb_down = false; atk_held = false; }
        if (use_held) { on_mouse_rbutton_up(); use_held = false; }
        if (sneak_toggled) { g_keys[VK_SHIFT] = false; sneak_toggled = false; }
        if (sprint_toggled) { g_keys[VK_CONTROL] = false; sprint_toggled = false; }
    }

    // Strict cardinal-snapping joystick: +-35 deg (70 deg total) lock per axis so slight tilt never walks diagonally
    void apply_joystick_point(const Layout& L, float x, float y) {
        float dx = x - L.joy_cx;
        float dy = y - L.joy_cy;
        float dist = std::hypot(dx, dy);
        float max_travel = std::max(1.0f, L.joy_r - L.joy_knob_r * 0.35f);
        joy_active = true;
        if (dist > 1e-3f) {
            float scale = std::min(dist, max_travel) / max_travel;
            joy_nx = (dx / dist) * scale;
            joy_ny = (dy / dist) * scale;
        } else {
            joy_nx = 0.0f;
            joy_ny = 0.0f;
        }

        bool nw = false, ns = false, na = false, nd = false;
        float dead = L.joy_r * 0.22f;
        if (dist >= dead) {
            float deg = std::atan2(dy, dx) * (180.0f / 3.14159265f);
            if (deg >= -125.0f && deg <= -55.0f) {
                nw = true;
            } else if (deg >= 55.0f && deg <= 125.0f) {
                ns = true;
            } else if (deg >= -35.0f && deg <= 35.0f) {
                nd = true;
            } else if (deg >= 145.0f || deg <= -145.0f) {
                na = true;
            } else if (dist >= L.joy_r * 0.55f) {
                // Narrow 20 deg corner wedge: diagonal only when pushed well past center
                nw = (dy < 0.0f);
                ns = (dy > 0.0f);
                na = (dx < 0.0f);
                nd = (dx > 0.0f);
            } else {
                // Snap softly to nearest single cardinal when not pushed far out
                if (std::abs(dx) >= std::abs(dy)) { nd = (dx > 0.0f); na = (dx < 0.0f); }
                else { ns = (dy > 0.0f); nw = (dy < 0.0f); }
            }
        }
        dpad_w = nw; g_keys['W'] = nw;
        dpad_s = ns; g_keys['S'] = ns;
        dpad_a = na; g_keys['A'] = na;
        dpad_d = nd; g_keys['D'] = nd;
    }

    // Per-frame tick: keeps g_mouse_locked active during gameplay and triggers right-screen long-press mining
    void tick() {
        if (!in_gameplay()) {
            bool had_mine = false;
            for (auto& kv : pointers) {
                if (kv.second.long_press_mining) { kv.second.long_press_mining = false; had_mine = true; }
            }
            if (dpad_w || dpad_s || dpad_a || dpad_d || joy_active || jump_held || atk_held || use_held || had_mine) {
                release_dpad();
                if (jump_held) { g_keys[VK_SPACE] = false; jump_held = false; }
                if (atk_held || had_mine) { g_lmb_down = false; atk_held = false; }
                if (use_held) { on_mouse_rbutton_up(); use_held = false; }
            }
            return;
        }
        if (!g_mouse_locked) g_mouse_locked = true;
        uint64_t now = mc_plat::ticks_ms();
        for (auto& kv : pointers) {
            PointerState& ps = kv.second;
            if (ps.role == Role::LOOK && ps.is_right_side && !ps.dragged && !ps.long_press_mining) {
                if (now - ps.down_ms >= 220ULL) {
                    ps.long_press_mining = true;
                    g_lmb_down = true;
                    g_queued_lmb_click = true;
                }
            }
        }
    }

    void on_touch(int action, int pid, float x, float y) {
        if (!in_gameplay()) {
            // Release any lingering gameplay holds when transitioning to UI
            bool had_mine = false;
            for (auto& kv : pointers) {
                if (kv.second.long_press_mining) { kv.second.long_press_mining = false; had_mine = true; }
            }
            if (dpad_w || dpad_s || dpad_a || dpad_d || joy_active || jump_held || atk_held || use_held || had_mine) {
                release_dpad();
                if (jump_held) { g_keys[VK_SPACE] = false; jump_held = false; }
                if (atk_held || had_mine) { g_lmb_down = false; atk_held = false; }
                if (use_held) { on_mouse_rbutton_up(); use_held = false; }
            }
            if (action == ACTION_DOWN) {
                pointers.clear();
                bool defer = is_scrollable_ui_touch(x, y);
                PointerState ps;
                ps.role = Role::UI_DRAG;
                ps.x = ps.start_x = x;
                ps.y = ps.start_y = y;
                ps.dragged = false;
                ps.accum_scroll = 0.0f;
                ps.ui_deferred_click = defer;
                pointers[pid] = ps;
                on_mouse_move((int)x, (int)y, false);
                if (!defer) {
                    on_mouse_lbutton_down((int)x, (int)y);
                    if (is_text_input_active()) {
                        set_ime_enabled(true);
                    }
                }
            } else if (action == ACTION_MOVE) {
                auto it = pointers.find(pid);
                if (it != pointers.end() && it->second.role == Role::UI_DRAG) {
                    PointerState& ps = it->second;
                    float dy = y - ps.y;
                    if (ps.ui_deferred_click || ps.dragged) {
                        float d_start = std::hypot(x - ps.start_x, y - ps.start_y);
                        float slop = std::max(12.0f, std::min((float)g_win_w, (float)g_win_h) * 0.018f);
                        if (!ps.dragged && d_start >= slop) {
                            ps.dragged = true;
                            ps.ui_deferred_click = false;
                            ps.accum_scroll = y - ps.start_y;
                        } else if (ps.dragged) {
                            ps.accum_scroll += dy;
                        }
                        if (ps.dragged) {
                            constexpr float kStep = 28.0f;
                            while (std::abs(ps.accum_scroll) >= kStep) {
                                int dir = (ps.accum_scroll > 0.0f) ? 120 : -120;
                                on_mouse_wheel(dir);
                                ps.accum_scroll += (ps.accum_scroll > 0.0f) ? -kStep : kStep;
                            }
                        }
                        ps.x = x;
                        ps.y = y;
                        on_mouse_move((int)x, (int)y, false);
                    } else {
                        ps.x = x;
                        ps.y = y;
                        on_mouse_move((int)x, (int)y, true);
                    }
                }
            } else if (action == ACTION_UP) {
                auto it = pointers.find(pid);
                if (it != pointers.end() && it->second.role == Role::UI_DRAG) {
                    PointerState ps = it->second;
                    pointers.erase(it);
                    if (ps.ui_deferred_click && !ps.dragged) {
                        on_mouse_move((int)x, (int)y, false);
                        on_mouse_lbutton_down((int)x, (int)y);
                        on_mouse_lbutton_up();
                        if (is_text_input_active()) {
                            set_ime_enabled(true);
                        }
                    } else if (!ps.dragged) {
                        on_mouse_lbutton_up();
                    } else {
                        g_lmb_down = false;
                    }
                }
            } else if (action == ACTION_CANCEL) {
                auto it = pointers.find(pid);
                if (it != pointers.end() && it->second.role == Role::UI_DRAG) {
                    PointerState ps = it->second;
                    pointers.erase(it);
                    if (!ps.ui_deferred_click && !ps.dragged) {
                        on_mouse_lbutton_up();
                    } else {
                        g_lmb_down = false;
                    }
                }
            }
            return;
        }

        Layout L = compute_layout(g_win_w, g_win_h);
        if (!g_mouse_locked) g_mouse_locked = true;

        if (action == ACTION_DOWN || action == ACTION_POINTER_DOWN) {
            PointerState ps;
            ps.x = ps.start_x = x;
            ps.y = ps.start_y = y;
            ps.down_ms = mc_plat::ticks_ms();

            // 1. Top-right utility buttons
            if (L.btn_pause.contains(x, y)) {
                ps.role = Role::UTIL_BTN; ps.util_vk = VK_ESCAPE;
                pointers[pid] = ps;
                on_key_down(VK_ESCAPE, false, false);
                on_key_up(VK_ESCAPE);
                return;
            }
            if (L.btn_chat.contains(x, y)) {
                ps.role = Role::UTIL_BTN; ps.util_vk = 'T';
                pointers[pid] = ps;
                on_key_down('T', false, false);
                on_key_up('T');
                return;
            }
            if (L.btn_inv.contains(x, y)) {
                ps.role = Role::UTIL_BTN; ps.util_vk = 'E';
                pointers[pid] = ps;
                on_key_down('E', false, false);
                on_key_up('E');
                return;
            }
            if (L.btn_f5.contains(x, y)) {
                ps.role = Role::UTIL_BTN; ps.util_vk = VK_F5;
                pointers[pid] = ps;
                on_key_down(VK_F5, false, false);
                on_key_up(VK_F5);
                return;
            }
            if (L.btn_mod.contains(x, y)) {
                ps.role = Role::UTIL_BTN; ps.util_vk = VK_SHIFT; ps.util_rshift = true;
                pointers[pid] = ps;
                on_key_down(VK_SHIFT, false, true);
                on_key_up(VK_SHIFT);
                return;
            }

            // 2. Bottom-center hotbar direct tap
            if (L.hotbar.contains(x, y)) {
                int slot = (int)((x - L.hotbar.x) / (L.hotbar.w / 9.0f));
                slot = std::clamp(slot, 0, 8);
                g_player.selected_slot = slot;
                g_client.send_held_slot(slot);
                ps.role = Role::HOTBAR;
                pointers[pid] = ps;
                return;
            }

            // 3. Bottom-right actions
            if (L.btn_jump.contains(x, y)) {
                ps.role = Role::JUMP;
                pointers[pid] = ps;
                jump_held = true;
                g_keys[VK_SPACE] = true;
                uint64_t now = mc_plat::ticks_ms();
                if (now - last_jump_tap_ms <= 300 && g_client.gameMode == 1) {
                    g_player.flying = !g_player.flying;
                    if (g_player.flying) g_player.vy = 0.0;
                    last_jump_tap_ms = 0;
                } else {
                    last_jump_tap_ms = now;
                }
                return;
            }
            if (L.btn_atk.contains(x, y)) {
                ps.role = Role::ATTACK;
                pointers[pid] = ps;
                g_mouse_locked = true;
                atk_held = true;
                g_lmb_down = true;
                g_queued_lmb_click = true;
                return;
            }
            if (L.btn_use.contains(x, y)) {
                ps.role = Role::USE;
                pointers[pid] = ps;
                g_mouse_locked = true;
                use_held = true;
                on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                g_client.flush_out();
                return;
            }

            // 4. Bottom-left sneak/sprint toggles and cardinal-snapping joystick
            if (L.btn_sneak.contains(x, y)) {
                ps.role = Role::SNEAK;
                pointers[pid] = ps;
                sneak_toggled = !sneak_toggled;
                g_keys[VK_SHIFT] = sneak_toggled;
                return;
            }
            if (L.btn_sprint.contains(x, y)) {
                ps.role = Role::SPRINT;
                pointers[pid] = ps;
                sprint_toggled = !sprint_toggled;
                g_keys[VK_CONTROL] = sprint_toggled;
                return;
            }
            if (std::hypot(x - L.joy_cx, y - L.joy_cy) <= L.joy_r * 1.28f) {
                ps.role = Role::JOYSTICK;
                pointers[pid] = ps;
                apply_joystick_point(L, x, y);
                return;
            }

            // 5. Free area -> drag to look around; right side also supports short-tap place & long-press mine
            ps.role = Role::LOOK;
            ps.is_right_side = (x >= (float)g_win_w * 0.5f);
            pointers[pid] = ps;
            return;
        }

        if (action == ACTION_MOVE) {
            auto it = pointers.find(pid);
            if (it == pointers.end()) return;
            float dx = x - it->second.x;
            float dy = y - it->second.y;
            it->second.x = x;
            it->second.y = y;

            if (it->second.role == Role::JOYSTICK) {
                apply_joystick_point(L, x, y);
            } else if (it->second.role == Role::ATTACK || it->second.role == Role::USE) {
                float d_start = std::hypot(x - it->second.start_x, y - it->second.start_y);
                if (!it->second.dragged && d_start >= 6.0f) {
                    it->second.dragged = true;
                }
                if (it->second.dragged) {
                    if (!g_mouse_locked) g_mouse_locked = true;
                    int idx = (int)std::lround(dx * 1.4f);
                    int idy = (int)std::lround(dy * 1.4f);
                    if (idx != 0 || idy != 0) on_raw_mouse_delta(idx, idy);
                }
            } else if (it->second.role == Role::LOOK) {
                float d_start = std::hypot(x - it->second.start_x, y - it->second.start_y);
                float slop = std::max(10.0f, std::min((float)g_win_w, (float)g_win_h) * 0.022f);
                if (!it->second.dragged && !it->second.long_press_mining && d_start >= slop) {
                    it->second.dragged = true;
                }
                if (it->second.dragged || it->second.long_press_mining) {
                    if (!g_mouse_locked) g_mouse_locked = true;
                    int idx = (int)std::lround(dx * 1.4f);
                    int idy = (int)std::lround(dy * 1.4f);
                    if (idx != 0 || idy != 0) on_raw_mouse_delta(idx, idy);
                }
            }
            return;
        }

        if (action == ACTION_UP || action == ACTION_POINTER_UP || action == ACTION_CANCEL) {
            auto it = pointers.find(pid);
            if (it == pointers.end()) return;
            PointerState ps = it->second;
            pointers.erase(it);
            if (ps.role == Role::JOYSTICK) {
                bool still_joy = false;
                for (const auto& kv : pointers) if (kv.second.role == Role::JOYSTICK) still_joy = true;
                if (!still_joy) release_dpad();
            } else if (ps.role == Role::JUMP) {
                bool still = false;
                for (const auto& kv : pointers) if (kv.second.role == Role::JUMP) still = true;
                if (!still) { jump_held = false; g_keys[VK_SPACE] = false; }
            } else if (ps.role == Role::ATTACK) {
                bool still = false;
                for (const auto& kv : pointers) if (kv.second.role == Role::ATTACK) still = true;
                if (!still) {
                    atk_held = false;
                    if (!any_mining_pointer()) g_lmb_down = false;
                }
            } else if (ps.role == Role::USE) {
                bool still = false;
                for (const auto& kv : pointers) if (kv.second.role == Role::USE) still = true;
                if (!still) { use_held = false; on_mouse_rbutton_up(); }
            } else if (ps.role == Role::LOOK) {
                if (ps.long_press_mining) {
                    if (!any_mining_pointer()) g_lmb_down = false;
                } else if (action != ACTION_CANCEL && ps.is_right_side && !ps.dragged &&
                           (mc_plat::ticks_ms() - ps.down_ms) < 220ULL) {
                    g_mouse_locked = true;
                    // Smart short tap: empty hand / weapon attacks; blocks / throwables / food / tools use/place
                    int held_id = 0;
                    {
                        std::lock_guard<std::mutex> l(g_client.slotsMtx);
                        int hs = 36 + g_player.selected_slot;
                        if (hs >= 0 && hs < (int)g_client.player_slots.size()) held_id = g_client.player_slots[hs].id;
                    }
                    bool do_attack = (held_id <= 0);
                    if (!do_attack && held_id > 0 && held_id < (int)g_item_names.size()) {
                        const std::string& nm = g_item_names[held_id];
                        auto ends = [&](const char* suf) {
                            size_t sl = std::strlen(suf);
                            return nm.size() >= sl && nm.compare(nm.size() - sl, sl, suf) == 0;
                        };
                        if (ends("_sword") || ends("_axe") || nm == "trident" || nm == "mace") {
                            do_attack = true;
                        }
                    }
                    if (do_attack) {
                        g_queued_lmb_click = true;
                        g_client.flush_out();
                    } else {
                        on_mouse_rbutton_down(g_win_w / 2, g_win_h / 2);
                        on_mouse_rbutton_up();
                        g_client.flush_out();
                    }
                }
            }
        }
    }

    static void draw_pixel_icon(UIRenderer& ui, const Rect& r, const char* const rows[11],
                                float scale_frac, float cr, float cg, float cb, float ca) {
        constexpr int N = 11;
        float px = std::max(1.0f, std::floor(std::min(r.w, r.h) * scale_frac / (float)N));
        float ox = std::floor(r.x + (r.w - (float)N * px) * 0.5f);
        float oy = std::floor(r.y + (r.h - (float)N * px) * 0.5f);

        auto emit_pass = [&](float dx, float dy, float pr, float pg, float pb, float pa) {
            for (int y = 0; y < N; y++) {
                const char* row = rows[y];
                int x = 0;
                while (x < N && row[x] != '\0') {
                    if (row[x] != '#') { x++; continue; }
                    int start = x;
                    while (x < N && row[x] == '#') x++;
                    ui.draw_rect(ox + (float)start * px + dx, oy + (float)y * px + dy,
                                 (float)(x - start) * px, px, pr, pg, pb, pa);
                }
            }
        };

        // 1px drop shadow, then crisp foreground pixel icon
        emit_pass(px, px, 0.0f, 0.0f, 0.0f, ca * 0.55f);
        emit_pass(0.0f, 0.0f, cr, cg, cb, ca);
    }

    static void draw_btn(UIRenderer& ui, const Rect& r, const char* const icon[11],
                         bool active, bool toggled = false, float scale_frac = 0.58f) {
        float bg = active ? 0.34f : (toggled ? 0.24f : 0.10f);
        float bg_b = active ? 0.38f : (toggled ? 0.30f : 0.12f);
        float alpha = active ? 0.62f : (toggled ? 0.54f : 0.36f);
        float t = 2.0f;

        // Outer dark border
        ui.draw_rect(r.x - t, r.y - t, r.w + 2.0f * t, r.h + 2.0f * t, 0.0f, 0.0f, 0.0f, 0.45f);
        // Translucent fill
        ui.draw_rect(r.x, r.y, r.w, r.h, bg, bg, bg_b, alpha);
        // Inner Minecraft bevel (top/left highlight, bottom/right shade)
        float hi_a = active ? 0.45f : (toggled ? 0.38f : 0.22f);
        ui.draw_rect(r.x, r.y, r.w, t, 1.0f, 1.0f, 1.0f, hi_a);
        ui.draw_rect(r.x, r.y, t, r.h, 1.0f, 1.0f, 1.0f, hi_a);
        ui.draw_rect(r.x, r.y + r.h - t, r.w, t, 0.0f, 0.0f, 0.0f, 0.38f);
        ui.draw_rect(r.x + r.w - t, r.y, t, r.h, 0.0f, 0.0f, 0.0f, 0.38f);

        if (toggled) {
            draw_pixel_icon(ui, r, icon, scale_frac, 0.72f, 0.96f, 1.0f, 1.0f);
        } else {
            draw_pixel_icon(ui, r, icon, scale_frac, 1.0f, 1.0f, 1.0f, active ? 1.0f : 0.90f);
        }
    }

    void render(UIRenderer& ui, int w, int h) {
        static constexpr const char* ICON_UP[11] = {
            "...........",
            "...........",
            ".....#.....",
            "....###....",
            "...#####...",
            "..#######..",
            ".#########.",
            "###########",
            "...........",
            "...........",
            "...........",
        };
        static constexpr const char* ICON_DOWN[11] = {
            "...........",
            "...........",
            "...........",
            "###########",
            ".#########.",
            "..#######..",
            "...#####...",
            "....###....",
            ".....#.....",
            "...........",
            "...........",
        };
        static constexpr const char* ICON_LEFT[11] = {
            ".......#...",
            "......##...",
            ".....###...",
            "....####...",
            "...#####...",
            "..######...",
            "...#####...",
            "....####...",
            ".....###...",
            "......##...",
            ".......#...",
        };
        static constexpr const char* ICON_RIGHT[11] = {
            "...#.......",
            "...##......",
            "...###.....",
            "...####....",
            "...#####...",
            "...######..",
            "...#####...",
            "...####....",
            "...###.....",
            "...##......",
            "...#.......",
        };
        static constexpr const char* ICON_SNEAK_OFF[11] = {
            ".....#.....",
            "....###....",
            "...##.##...",
            "..##...##..",
            ".##.....##.",
            "##.......##",
            ".##.....##.",
            "..##...##..",
            "...##.##...",
            "....###....",
            ".....#.....",
        };
        static constexpr const char* ICON_SNEAK_ON[11] = {
            ".....#.....",
            "....###....",
            "...#####...",
            "..#######..",
            ".#########.",
            "###########",
            ".#########.",
            "..#######..",
            "...#####...",
            "....###....",
            ".....#.....",
        };
        static constexpr const char* ICON_SPRINT[11] = {
            "...........",
            ".#....#....",
            ".##...##...",
            ".###..###..",
            "..###..###.",
            "...###..###",
            "..###..###.",
            ".###..###..",
            ".##...##...",
            ".#....#....",
            "...........",
        };
        static constexpr const char* ICON_JUMP[11] = {
            ".....#.....",
            "....###....",
            "...#####...",
            "..#######..",
            ".#########.",
            "....###....",
            "....###....",
            "....###....",
            "...........",
            "..#######..",
            "..#######..",
        };
        static constexpr const char* ICON_FLY_UP[11] = {
            ".....#.....",
            "....###....",
            "...#####...",
            "..##...##..",
            ".##..#..##.",
            "....###....",
            "...#####...",
            "..##...##..",
            ".##.....##.",
            "...........",
            "...........",
        };
        static constexpr const char* ICON_ATTACK[11] = {
            ".........##",
            "........###",
            ".......###.",
            "......###..",
            "..#..###...",
            "...####....",
            "....##.....",
            "...####....",
            "..##..#....",
            ".##........",
            "##.........",
        };
        static constexpr const char* ICON_USE[11] = {
            "....###....",
            "..##...##..",
            "##.......##",
            "#.###.###.#",
            "#...###...#",
            "#....#....#",
            "#....#....#",
            "#....#....#",
            "##...#...##",
            "..##.#.##..",
            "....###....",
        };
        static constexpr const char* ICON_PAUSE[11] = {
            "...........",
            "..##...##..",
            "..##...##..",
            "..##...##..",
            "..##...##..",
            "..##...##..",
            "..##...##..",
            "..##...##..",
            "..##...##..",
            "..##...##..",
            "...........",
        };
        static constexpr const char* ICON_CHAT[11] = {
            "...........",
            ".#########.",
            "#.........#",
            "#.#######.#",
            "#.........#",
            "#.#####...#",
            "#.........#",
            ".####..###.",
            "...##.#....",
            "...###.....",
            "...........",
        };
        static constexpr const char* ICON_INV[11] = {
            "...........",
            ".#########.",
            "#.........#",
            "#.........#",
            "####...####",
            "####.#.####",
            "####...####",
            "#.........#",
            "#.........#",
            ".#########.",
            "...........",
        };
        static constexpr const char* ICON_CAMERA[11] = {
            "...........",
            "...........",
            "...#####...",
            ".##.....##.",
            "#...###...#",
            "#..#.#.#..#",
            "#...###...#",
            ".##.....##.",
            "...#####...",
            "...........",
            "...........",
        };
        static constexpr const char* ICON_MOD[11] = {
            ".....#.....",
            ".....#.....",
            "....###....",
            "...#####...",
            "..#######..",
            "###########",
            "..#######..",
            "...#####...",
            "....###....",
            ".....#.....",
            ".....#.....",
        };

        Layout L = compute_layout(w, h);

        // Helper: crisp Minecraft pixel-beveled octagon/rounded-square pad
        auto draw_pixel_pad = [&](float cx, float cy, float r, float cr, float cg, float cb, float ca, bool highlight) {
            float d = std::floor(r * 2.0f);
            float c = std::floor(r * 0.34f); // corner cut for pixel octagon
            float x0 = std::floor(cx - d * 0.5f);
            float y0 = std::floor(cy - d * 0.5f);
            float t = 2.0f;
            // Subtle outer shadow
            ui.draw_rect(x0 + c - t, y0 - t, d - 2.0f * c + 2.0f * t, d + 2.0f * t, 0.0f, 0.0f, 0.0f, ca * 0.65f);
            ui.draw_rect(x0 - t, y0 + c - t, d + 2.0f * t, d - 2.0f * c + 2.0f * t, 0.0f, 0.0f, 0.0f, ca * 0.65f);
            // Main fill
            ui.draw_rect(x0 + c, y0, d - 2.0f * c, d, cr, cg, cb, ca);
            ui.draw_rect(x0, y0 + c, c, d - 2.0f * c, cr, cg, cb, ca);
            ui.draw_rect(x0 + d - c, y0 + c, c, d - 2.0f * c, cr, cg, cb, ca);
            // Top highlight / bottom shade bevel
            float ha = highlight ? 0.48f : 0.24f;
            ui.draw_rect(x0 + c, y0, d - 2.0f * c, t, 1.0f, 1.0f, 1.0f, ha);
            ui.draw_rect(x0, y0 + c, t, d - 2.0f * c, 1.0f, 1.0f, 1.0f, ha * 0.85f);
            ui.draw_rect(x0 + c, y0 + d - t, d - 2.0f * c, t, 0.0f, 0.0f, 0.0f, 0.36f);
            ui.draw_rect(x0 + d - t, y0 + c, t, d - 2.0f * c, 0.0f, 0.0f, 0.0f, 0.36f);
        };

        // Bottom-left cardinal-snapping virtual joystick base + directional chevrons + thumb knob
        draw_pixel_pad(L.joy_cx, L.joy_cy, L.joy_r, 0.10f, 0.10f, 0.12f, joy_active ? 0.44f : 0.32f, joy_active);
        float chev_sz = std::floor(L.joy_r * 0.36f);
        float chev_off = L.joy_r * 0.68f;
        auto draw_chev = [&](float cx, float cy, const char* const icon[11], bool on) {
            Rect rr{ cx - chev_sz * 0.5f, cy - chev_sz * 0.5f, chev_sz, chev_sz };
            if (on) draw_pixel_icon(ui, rr, icon, 0.88f, 0.72f, 0.96f, 1.0f, 1.0f);
            else    draw_pixel_icon(ui, rr, icon, 0.82f, 1.0f, 1.0f, 1.0f, 0.52f);
        };
        draw_chev(L.joy_cx, L.joy_cy - chev_off, ICON_UP,    dpad_w);
        draw_chev(L.joy_cx, L.joy_cy + chev_off, ICON_DOWN,  dpad_s);
        draw_chev(L.joy_cx - chev_off, L.joy_cy, ICON_LEFT,  dpad_a);
        draw_chev(L.joy_cx + chev_off, L.joy_cy, ICON_RIGHT, dpad_d);

        float max_travel = std::max(1.0f, L.joy_r - L.joy_knob_r * 0.35f);
        float kx = L.joy_cx + joy_nx * max_travel;
        float ky = L.joy_cy + joy_ny * max_travel;
        draw_pixel_pad(kx, ky, L.joy_knob_r,
                       joy_active ? 0.34f : 0.22f,
                       joy_active ? 0.36f : 0.23f,
                       joy_active ? 0.42f : 0.27f,
                       joy_active ? 0.78f : 0.58f,
                       joy_active);

        // Sneak & Sprint toggle buttons above joystick
        draw_btn(ui, L.btn_sneak,  sneak_toggled ? ICON_SNEAK_ON : ICON_SNEAK_OFF, false, sneak_toggled, 0.58f);
        draw_btn(ui, L.btn_sprint, ICON_SPRINT, false, sprint_toggled, 0.58f);

        // Right-screen long-press hold/mining tactile ring
        uint64_t now_ms = mc_plat::ticks_ms();
        for (const auto& kv : pointers) {
            const PointerState& ps = kv.second;
            if (ps.role != Role::LOOK || !ps.is_right_side || ps.dragged) continue;
            uint64_t held = now_ms - ps.down_ms;
            if (!ps.long_press_mining && held < 60ULL) continue;
            float prog = ps.long_press_mining ? 1.0f : std::clamp((float)(held - 60ULL) / 160.0f, 0.0f, 1.0f);
            float sz = std::floor(44.0f + prog * 18.0f);
            float rx = std::floor(ps.x - sz * 0.5f), ry = std::floor(ps.y - sz * 0.5f);
            float bw = ps.long_press_mining ? 4.0f : 3.0f;
            float cr = ps.long_press_mining ? 1.0f : 0.95f;
            float cg = ps.long_press_mining ? 0.85f : 0.95f;
            float cb = ps.long_press_mining ? 0.28f : 0.95f;
            float ca = ps.long_press_mining ? 0.85f : (0.35f + 0.45f * prog);
            ui.draw_rect(rx, ry, sz * prog, bw, cr, cg, cb, ca);
            ui.draw_rect(rx, ry + sz - bw, sz, bw, cr, cg, cb, ca * 0.7f);
            ui.draw_rect(rx, ry, bw, sz, cr, cg, cb, ca * 0.7f);
            ui.draw_rect(rx + sz - bw, ry, bw, sz, cr, cg, cb, ca * 0.7f);
        }

        // Bottom-right actions (Jump / Fly, Attack sword, Use block)
        draw_btn(ui, L.btn_jump, g_player.flying ? ICON_FLY_UP : ICON_JUMP, jump_held, false, 0.58f);
        draw_btn(ui, L.btn_atk,  ICON_ATTACK, atk_held, false, 0.60f);
        draw_btn(ui, L.btn_use,  ICON_USE,    use_held, false, 0.60f);

        // Top-right utilities (Pause, Chat, Inventory, Perspective, Meteor)
        draw_btn(ui, L.btn_pause, ICON_PAUSE,  false, false, 0.58f);
        draw_btn(ui, L.btn_chat,  ICON_CHAT,   false, false, 0.60f);
        draw_btn(ui, L.btn_inv,   ICON_INV,    false, false, 0.60f);
        draw_btn(ui, L.btn_f5,    ICON_CAMERA, false, g_camera_mode != 0, 0.64f);
        draw_btn(ui, L.btn_mod,   ICON_MOD,    false, g_meteor.gui_open, 0.60f);
    }
};

inline TouchControls g_touch_controls;

// Shared top-center pixel-art '×' close button for overlays (Meteor GUI, Inventory, Chat)
inline TouchControls::Rect get_overlay_close_rect(int win_w, int win_h) {
    float sz = std::clamp(std::min((float)win_w, (float)win_h) * 0.062f, 34.0f, 52.0f);
    return { std::floor(((float)win_w - sz) * 0.5f), 8.0f, sz, sz };
}

inline void draw_overlay_close_btn(UIRenderer& ui, int win_w, int win_h, float fmx, float fmy) {
    static constexpr const char* ICON_CLOSE[11] = {
        "##.......##",
        "###.....###",
        ".###...###.",
        "..###.###..",
        "...#####...",
        "....###....",
        "...#####...",
        "..###.###..",
        ".###...###.",
        "###.....###",
        "##.......##",
    };
    TouchControls::Rect r = get_overlay_close_rect(win_w, win_h);
    bool hov = r.contains(fmx, fmy);
    float t = 2.0f;
    ui.draw_rect(r.x - t, r.y - t, r.w + 2.0f * t, r.h + 2.0f * t, 0.0f, 0.0f, 0.0f, 0.55f);
    ui.draw_rect(r.x, r.y, r.w, r.h, hov ? 0.58f : 0.16f, hov ? 0.16f : 0.16f, hov ? 0.18f : 0.20f, hov ? 0.85f : 0.62f);
    ui.draw_rect(r.x, r.y, r.w, t, 1.0f, 1.0f, 1.0f, hov ? 0.55f : 0.28f);
    ui.draw_rect(r.x, r.y, t, r.h, 1.0f, 1.0f, 1.0f, hov ? 0.55f : 0.28f);
    ui.draw_rect(r.x, r.y + r.h - t, r.w, t, 0.0f, 0.0f, 0.0f, 0.42f);
    ui.draw_rect(r.x + r.w - t, r.y, t, r.h, 0.0f, 0.0f, 0.0f, 0.42f);
    TouchControls::draw_pixel_icon(ui, r, ICON_CLOSE, 0.52f, 1.0f, 1.0f, 1.0f, 0.96f);
}
