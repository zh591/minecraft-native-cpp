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

void render_2d_hud(const GameLoopState& gs, float ex, float ey, float ez,
                          bool render_world, bool underwater, const RaycastResult& hit, double dt) {
        // 5. Render 2D HUD (Crosshair, hotbar, survival status) only when inventory is closed
        if (underwater && render_world) {
            g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.04f, 0.18f, 0.48f, 0.32f);
        }
        const float slot_sz = 36.0f;
        const float hb_w = slot_sz * 9.0f;
        float hb_x = (g_win_w - hb_w) * 0.5f;
        float hb_y = g_win_h - slot_sz - 16.0f;

        if (!g_inventory_open && !g_menu_open && !g_hide_hud && render_world) {
            float hud_scale = get_gui_scale();
            const float txt_k = std::min(hud_scale, 4.0f); // match Vanilla text scale up to 4x (scales cleanly at 1440p)
            // Center crosshair (Vanilla inverted-color blending) + attack cooldown indicator
            if (g_tex_crosshair) {
                float cs = 15.0f * hud_scale;
                float cx = std::floor((g_win_w - cs) * 0.5f);
                float cy = std::floor((g_win_h - cs) * 0.5f);
                g_ui.flush(g_win_w, g_win_h);
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE_MINUS_DST_COLOR, GL_ONE_MINUS_SRC_COLOR);
                g_ui.draw_tex_quad(g_tex_crosshair, cx, cy, cs, cs);
                g_ui.flush(g_win_w, g_win_h, true);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            } else {
                float ch_cx = g_win_w * 0.5f, ch_cy = g_win_h * 0.5f;
                g_ui.draw_rect(ch_cx - 8.0f, ch_cy - 1.0f, 16.0f, 2.0f, 1.0f, 1.0f, 1.0f, 0.85f);
                g_ui.draw_rect(ch_cx - 1.0f, ch_cy - 8.0f, 2.0f, 16.0f, 1.0f, 1.0f, 1.0f, 0.85f);
            }
            {
                int held_iid = 0;
                {
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    int hs = 36 + g_player.selected_slot;
                    if (hs >= 0 && hs < (int)g_client.player_slots.size()) held_iid = g_client.player_slots[hs].id;
                }
                float cd_sec = get_attack_cooldown_sec(held_iid);
                float cd_prog = std::clamp(g_attack_cd_elapsed / cd_sec, 0.0f, 1.0f);
                float bar_w = 16.0f * hud_scale;
                float bar_h = 2.0f * hud_scale;
                float bx = (g_win_w - bar_w) * 0.5f;
                float by = g_win_h * 0.5f + 10.0f * hud_scale;
                if (cd_prog < 1.0f) {
                    g_ui.draw_rect(bx, by, bar_w, bar_h, 0.1f, 0.1f, 0.1f, 0.65f);
                    g_ui.draw_rect(bx, by, bar_w * cd_prog, bar_h, 0.95f, 0.95f, 0.95f, 0.92f);
                } else {
                    float attack_reach = (g_client.gameMode == 1) ? 5.0f : 3.0f;
                    EntityRaycastResult er;
                    {
                        std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                        er = raycast_entity(g_player, g_client.entities, g_client.entityId.load(), attack_reach);
                    }
                    if (er.hit) {
                        float ps = 2.0f * hud_scale;
                        g_ui.draw_rect(g_win_w * 0.5f - ps * 0.5f, by - ps, ps, ps * 2.5f, 1.0f, 0.95f, 0.45f, 0.95f);
                    }
                }
            }

            // Hotbar at bottom center (182x22 in vanilla)
            float real_hb_w = 182.0f * hud_scale;
            float real_hb_h = 22.0f * hud_scale;
            float real_hb_x = (g_win_w - real_hb_w) * 0.5f;
            float real_hb_y = (float)g_win_h - real_hb_h; // vanilla: hotbar flush with the bottom edge
            if (g_tex_hotbar) {
                g_ui.draw_single_texture(g_tex_hotbar, real_hb_x, real_hb_y, real_hb_w, real_hb_h, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
            } else {
                g_ui.draw_rect(real_hb_x - 3.0f, real_hb_y - 3.0f, real_hb_w + 6.0f, real_hb_h + 6.0f, 0.1f, 0.1f, 0.1f, 0.65f);
            }
            if (g_tex_hotbar_selection) {
                float sel_w = 24.0f * hud_scale;
                float sel_h = 23.0f * hud_scale;
                float sel_x = real_hb_x - 1.0f * hud_scale + (float)g_player.selected_slot * 20.0f * hud_scale;
                float sel_y = real_hb_y - 1.0f * hud_scale;
                g_ui.draw_single_texture(g_tex_hotbar_selection, sel_x, sel_y, sel_w, sel_h, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
            }

            // Hotbar Items
            {
                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                for (int i = 0; i < 9; i++) {
                    const SlotItem& item = g_client.player_slots[36 + i];
                    if (item.id > 0 && item.count > 0) {
                        float ix = real_hb_x + (3.0f + (float)i * 20.0f) * hud_scale;
                        float iy = real_hb_y + 3.0f * hud_scale;
                        draw_item_icon(ix, iy, 16.0f * hud_scale, item.id, item.count);
                    }
                }
            }

            // Offhand Hotbar Slot (Vanilla 29x24 flush left of hotbar)
            {
                SlotItem off_it;
                {
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    off_it = g_client.player_slots[45];
                }
                if (off_it.id > 0 && off_it.count > 0) {
                    float oh_w = 29.0f * hud_scale;
                    float oh_h = 24.0f * hud_scale;
                    float oh_x = real_hb_x - oh_w;
                    float oh_y = (float)g_win_h - 23.0f * hud_scale;
                    if (g_tex_hud_offhand_left) {
                        g_ui.draw_single_texture(g_tex_hud_offhand_left, oh_x, oh_y, oh_w, oh_h,
                                                 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    } else {
                        g_ui.draw_rect(oh_x + 2.0f * hud_scale, oh_y + 1.0f * hud_scale, 22.0f * hud_scale, 22.0f * hud_scale, 0.1f, 0.1f, 0.1f, 0.65f);
                    }
                    draw_item_icon(oh_x + 3.0f * hud_scale, oh_y + 4.0f * hud_scale, 16.0f * hud_scale, off_it.id, off_it.count);
                }
            }

            // Held-item localized name fade-in/out centered above hotbar
            if (g_held_name_timer > 0.0f && !g_held_name_text.empty()) {
                g_held_name_timer -= (float)dt;
                float alpha = std::clamp(g_held_name_timer / 0.5f, 0.0f, 1.0f);
                if (alpha > 0.01f) {
                    float ns = 0.95f * txt_k;
                    float nw = g_ui.text_width(g_held_name_text, ns);
                    float nx = std::floor((g_win_w - nw) * 0.5f);
                    float ny = std::floor(real_hb_y - 36.0f * hud_scale);
                    g_ui.draw_string(g_held_name_text, nx, ny, ns, 1.0f, 1.0f, 1.0f, alpha, true);
                }
            }

            // Survival HUD: XP bar + hearts + armor + food + air bubbles
            if (g_client.gameMode == 0 || g_client.gameMode == 2) {
                // Vanilla Experience Bar (182x5 right above hotbar)
                float xp_prog = std::clamp(g_client.xp_progress.load(), 0.0f, 1.0f);
                int xp_lvl = g_client.xp_level.load();
                float xp_w = 182.0f * hud_scale;
                float xp_h = 5.0f * hud_scale;
                float xp_x = real_hb_x;
                float xp_y = real_hb_y - 7.0f * hud_scale;
                if (g_tex_xp_bg) {
                    g_ui.draw_single_texture(g_tex_xp_bg, xp_x, xp_y, xp_w, xp_h, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                } else {
                    g_ui.draw_rect(xp_x, xp_y, xp_w, xp_h, 0.08f, 0.14f, 0.08f, 0.85f);
                }
                if (xp_prog > 0.002f) {
                    float fill_w = xp_w * xp_prog;
                    if (g_tex_xp_fill) {
                        g_ui.draw_single_texture(g_tex_xp_fill, xp_x, xp_y, fill_w, xp_h, 0.0f, 0.0f, xp_prog, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    } else {
                        g_ui.draw_rect(xp_x, xp_y, fill_w, xp_h, 0.50f, 0.92f, 0.18f, 1.0f);
                    }
                }
                if (xp_lvl > 0) {
                    std::string lvl_s = std::to_string(xp_lvl);
                    float ls = 1.22f * txt_k;
                    float lw = g_ui.text_width(lvl_s, ls);
                    float lx = std::floor((g_win_w - lw) * 0.5f);
                    float ly = std::floor(xp_y - 7.8f * hud_scale);
                    float o = std::max(1.0f, std::round(hud_scale * 0.85f));
                    g_ui.draw_string(lvl_s, lx + o, ly, ls, 0.0f, 0.0f, 0.0f, 1.0f, false);
                    g_ui.draw_string(lvl_s, lx - o, ly, ls, 0.0f, 0.0f, 0.0f, 1.0f, false);
                    g_ui.draw_string(lvl_s, lx, ly + o, ls, 0.0f, 0.0f, 0.0f, 1.0f, false);
                    g_ui.draw_string(lvl_s, lx, ly - o, ls, 0.0f, 0.0f, 0.0f, 1.0f, false);
                    g_ui.draw_string(lvl_s, lx, ly, ls, 0.50f, 1.00f, 0.13f, 1.0f, false);
                }

                float hp = (float)g_client.health;
                int fd = (int)g_client.food;
                g_ui_anim_time += (float)dt;
                if (hp < g_prev_hud_hp - 0.1f) {
                    g_hurt_tilt_timer = 0.35f;
                    g_hp_flash_timer = 0.45f;
                }
                g_prev_hud_hp = hp;
                if (g_hurt_tilt_timer > 0.0f) g_hurt_tilt_timer = std::max(0.0f, g_hurt_tilt_timer - (float)dt);
                if (g_hp_flash_timer > 0.0f) g_hp_flash_timer = std::max(0.0f, g_hp_flash_timer - (float)dt);

                float icon_sz = 9.0f * hud_scale;
                float icon_y = real_hb_y - 17.0f * hud_scale; // vanilla: health/food at H-39
                // Hearts (10 hearts on left) batched in 2 passes (containers then fills) with low-HP bounce jitter
                float hy_off[10] = {0};
                if (hp <= 4.0f) {
                    int base_j = (int)(g_ui_anim_time * 20.0f);
                    for (int i = 0; i < 10; i++) {
                        int j = (base_j + i * 7) % 3;
                        hy_off[i] = (j == 0 ? -1.0f : (j == 1 ? 1.0f : 0.0f)) * hud_scale;
                    }
                }
                if (g_tex_heart_container) {
                    for (int i = 0; i < 10; i++) {
                        float hx = real_hb_x + (float)i * 8.0f * hud_scale;
                        g_ui.draw_tex_quad(g_tex_heart_container, hx, icon_y + hy_off[i], icon_sz, icon_sz);
                    }
                }
                for (int i = 0; i < 10; i++) {
                    float hx = real_hb_x + (float)i * 8.0f * hud_scale;
                    if (hp >= (float)(i + 1) * 2.0f && g_tex_heart_full) {
                        g_ui.draw_tex_quad(g_tex_heart_full, hx, icon_y + hy_off[i], icon_sz, icon_sz);
                    } else if (hp >= (float)i * 2.0f + 1.0f && g_tex_heart_half) {
                        g_ui.draw_tex_quad(g_tex_heart_half, hx, icon_y + hy_off[i], icon_sz, icon_sz);
                    }
                }
                // Armor Bar (10 armor icons above hearts whenever equipped armor > 0)
                int armor_pts = 0;
                {
                    auto armor_val = [](const std::string& n) -> int {
                        if (n == "leather_helmet" || n == "leather_boots" || n == "golden_boots" || n == "chainmail_boots") return 1;
                        if (n == "leather_leggings" || n == "golden_helmet" || n == "chainmail_helmet" || n == "iron_helmet" || n == "iron_boots" || n == "turtle_helmet" || n == "copper_helmet" || n == "copper_boots") return 2;
                        if (n == "leather_chestplate" || n == "golden_leggings" || n == "diamond_helmet" || n == "diamond_boots" || n == "netherite_helmet" || n == "netherite_boots") return 3;
                        if (n == "chainmail_leggings" || n == "copper_leggings") return 4;
                        if (n == "chainmail_chestplate" || n == "golden_chestplate" || n == "iron_leggings" || n == "copper_chestplate") return 5;
                        if (n == "iron_chestplate" || n == "diamond_leggings" || n == "netherite_leggings") return 6;
                        if (n == "diamond_chestplate" || n == "netherite_chestplate") return 8;
                        return 0;
                    };
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    for (int s = 5; s <= 8; s++) {
                        int iid = g_client.player_slots[s].id;
                        if (iid > 0 && iid < (int)g_item_names.size()) armor_pts += armor_val(g_item_names[iid]);
                    }
                }
                if (armor_pts > 0) {
                    float ay = icon_y - 10.0f * hud_scale;
                    for (int i = 0; i < 10; i++) {
                        float ax = real_hb_x + (float)i * 8.0f * hud_scale;
                        GLuint tex = g_tex_hud_armor_empty;
                        if (armor_pts >= (i + 1) * 2) tex = g_tex_hud_armor_full;
                        else if (armor_pts >= i * 2 + 1) tex = g_tex_hud_armor_half;
                        if (tex) g_ui.draw_single_texture(tex, ax, ay, icon_sz, icon_sz, 0, 0, 1, 1, 1, 1, 1, 1, g_win_w, g_win_h);
                    }
                }
                // Food (10 food icons on right, drawn from right to left) batched in 2 passes
                if (g_tex_food_empty) {
                    for (int i = 0; i < 10; i++) {
                        float fx = real_hb_x + (182.0f - 9.0f - (float)i * 8.0f) * hud_scale;
                        g_ui.draw_tex_quad(g_tex_food_empty, fx, icon_y, icon_sz, icon_sz);
                    }
                }
                for (int i = 0; i < 10; i++) {
                    float fx = real_hb_x + (182.0f - 9.0f - (float)i * 8.0f) * hud_scale;
                    if (fd >= (i + 1) * 2 && g_tex_food_full) {
                        g_ui.draw_tex_quad(g_tex_food_full, fx, icon_y, icon_sz, icon_sz);
                    } else if (fd >= i * 2 + 1 && g_tex_food_half) {
                        g_ui.draw_tex_quad(g_tex_food_half, fx, icon_y, icon_sz, icon_sz);
                    }
                }
                // Air Bubbles (shown above food when underwater or air < 300)
                int air = g_client.air_ticks.load();
                if (underwater || air < 300) {
                    float by_air = icon_y - 10.0f * hud_scale;
                    int full_b = std::clamp((int)std::ceil((double)(air - 2) * 10.0 / 300.0), 0, 10);
                    int burst_b = std::clamp((int)std::ceil((double)air * 10.0 / 300.0) - full_b, 0, 1);
                    for (int i = 0; i < 10; i++) {
                        float ax = real_hb_x + (182.0f - 9.0f - (float)i * 8.0f) * hud_scale;
                        GLuint tex = g_tex_hud_air_empty;
                        if (i < full_b) tex = g_tex_hud_air;
                        else if (i < full_b + burst_b) tex = g_tex_hud_air_bursting;
                        if (tex) g_ui.draw_single_texture(tex, ax, by_air, icon_sz, icon_sz, 0, 0, 1, 1, 1, 1, 1, 1, g_win_w, g_win_h);
                    }
                }
            }

            // Action Bar Text (e.g. 3C3U queue progress: "521 正在游玩 | 队列位置: 83")
            std::string ab_text;
            {
                std::lock_guard<std::mutex> l(g_client.overlayMtx);
                if (g_client.action_bar_timer > 0.0f) {
                    g_client.action_bar_timer -= dt;
                    ab_text = g_client.action_bar_text;
                }
            }
            if (!ab_text.empty()) {
                float ab_scale = 1.6f * txt_k;
                float ab_w = g_ui.text_width(ab_text, ab_scale);
                float ab_x = std::floor((g_win_w - ab_w) * 0.5f);
                float ab_y = std::floor(real_hb_y - 48.0f * hud_scale);
                g_ui.draw_rect(ab_x - 8.0f, ab_y - 4.0f, ab_w + 16.0f, 8.0f * ab_scale + 8.0f, 0.0f, 0.0f, 0.0f, 0.45f);
                g_ui.draw_string(ab_text, ab_x, ab_y, ab_scale, 1.0f, 1.0f, 1.0f, 1.0f, true);
            }

            // Title & Subtitle
            std::string cur_title, cur_sub;
            {
                std::lock_guard<std::mutex> l(g_client.overlayMtx);
                if (g_client.title_timer > 0.0f) {
                    g_client.title_timer -= dt;
                    cur_title = g_client.title_text;
                    cur_sub = g_client.subtitle_text;
                }
            }
            if (!cur_title.empty()) {
                float t_scale = 2.5f * txt_k;
                float tw = g_ui.text_width(cur_title, t_scale);
                float tx = std::floor((g_win_w - tw) * 0.5f);
                float ty = std::floor(g_win_h * 0.38f);
                g_ui.draw_string(cur_title, tx, ty, t_scale, 1.0f, 1.0f, 1.0f, 1.0f, true);
            }
            if (!cur_sub.empty()) {
                float sub_scale = cur_title.empty() ? (1.55f * txt_k) : (1.4f * txt_k);
                float sw = g_ui.text_width(cur_sub, sub_scale);
                float sx = std::floor((g_win_w - sw) * 0.5f);
                float sy = std::floor(g_win_h * 0.5f + 14.0f * hud_scale);
                g_ui.draw_string(cur_sub, sx, sy, sub_scale, 1.0f, 1.0f, 1.0f, 1.0f, true);
            }

            // Boss Bars (Vanilla 26.2 layout: title cleanly visible above bar + segmented notches)
            std::vector<NetClient::BossBarInfo> bars;
            {
                std::lock_guard<std::mutex> l(g_client.overlayMtx);
                for (const auto& kv : g_client.boss_bars) bars.push_back(kv.second);
            }
            float bar_y = std::floor(12.0f * hud_scale);
            float bar_w = std::floor(182.0f * hud_scale);
            float bar_h = std::max(3.0f, std::floor(5.0f * hud_scale));
            for (const auto& b : bars) {
                float bx = std::floor((g_win_w - bar_w) * 0.5f);
                if (!b.title.empty()) {
                    float ts = std::max(1.0f, txt_k);
                    float bw = g_ui.text_width(b.title, ts);
                    g_ui.draw_string(b.title, std::floor((g_win_w - bw) * 0.5f),
                                     std::max(1.0f, std::floor(bar_y - 9.0f * hud_scale)),
                                     ts, 1.0f, 1.0f, 1.0f, 1.0f, true);
                }
                g_ui.draw_rect(bx - 1.0f, bar_y - 1.0f, bar_w + 2.0f, bar_h + 2.0f, 0.0f, 0.0f, 0.0f, 0.80f);
                g_ui.draw_rect(bx, bar_y, bar_w, bar_h, 0.14f, 0.14f, 0.14f, 0.90f);
                float fill_w = std::clamp(b.health, 0.0f, 1.0f) * bar_w;
                if (fill_w > 0.0f) {
                    float cr = 0.92f, cg = 0.22f, cb = 0.88f; // pink
                    if (b.color == 1) { cr = 0.18f; cg = 0.55f; cb = 1.0f; }      // blue
                    else if (b.color == 2) { cr = 0.95f; cg = 0.22f; cb = 0.18f; } // red
                    else if (b.color == 3) { cr = 0.20f; cg = 0.92f; cb = 0.22f; } // green
                    else if (b.color == 4) { cr = 0.98f; cg = 0.90f; cb = 0.18f; } // yellow
                    else if (b.color == 5) { cr = 0.58f; cg = 0.18f; cb = 0.92f; } // purple
                    else if (b.color == 6) { cr = 0.96f; cg = 0.96f; cb = 0.96f; } // white
                    g_ui.draw_rect(bx, bar_y, fill_w, bar_h, cr * 0.72f, cg * 0.72f, cb * 0.72f, 0.98f);
                    g_ui.draw_rect(bx, bar_y, fill_w, std::max(1.0f, std::floor(bar_h * 0.45f)), cr, cg, cb, 0.98f);
                }
                int segs = 0;
                if (b.divisions == 1) segs = 6;
                else if (b.divisions == 2) segs = 10;
                else if (b.divisions == 3) segs = 12;
                else if (b.divisions == 4) segs = 20;
                for (int si = 1; si < segs; si++) {
                    float sx = std::floor(bx + bar_w * ((float)si / (float)segs));
                    g_ui.draw_rect(sx, bar_y, 1.0f, bar_h, 0.0f, 0.0f, 0.0f, 0.65f);
                }
                bar_y += std::floor(19.0f * hud_scale);
            }

            // Player List (Tab Overlay)
            if (g_keys[VK_TAB]) {
                std::string hdr, ftr;
                {
                    std::lock_guard<std::mutex> l(g_client.overlayMtx);
                    hdr = g_client.tab_header;
                    ftr = g_client.tab_footer;
                }
                float tab_scale = 1.1f * txt_k;
                float tab_y = bar_y + 10.0f;
                if (!hdr.empty()) {
                    float hw = g_ui.text_width(hdr, tab_scale);
                    float hx = std::floor((g_win_w - hw) * 0.5f);
                    g_ui.draw_rect(hx - 6.0f, tab_y - 3.0f, hw + 12.0f, 14.0f * tab_scale, 0.0f, 0.0f, 0.0f, 0.55f);
                    g_ui.draw_string(hdr, hx, tab_y, tab_scale, 1.0f, 1.0f, 1.0f, 1.0f, true);
                    tab_y += 18.0f * tab_scale;
                }
                if (!ftr.empty()) {
                    float fw = g_ui.text_width(ftr, tab_scale);
                    float fx = std::floor((g_win_w - fw) * 0.5f);
                    g_ui.draw_rect(fx - 6.0f, tab_y - 3.0f, fw + 12.0f, 14.0f * tab_scale, 0.0f, 0.0f, 0.0f, 0.55f);
                    g_ui.draw_string(ftr, fx, tab_y, tab_scale, 1.0f, 1.0f, 1.0f, 1.0f, true);
                }
            }
        }

        // F3 Debug Info
        if (g_show_f3 && !g_menu_open) {
            std::ostringstream ss;
            ss << "Minecraft " << mc_proto::VERSION_NAME << " (Native Client - Protocol " << mc_proto::PROTOCOL_VERSION << ")\n";
            int render_fps_capacity = (int)(1000.0f / (gs.avg_render_ms > 0.05f ? gs.avg_render_ms : 0.05f));
            ss << "FPS: " << gs.cur_fps << " / " << g_settings.get_fps_label()
               << " | Render Engine: " << std::fixed << std::setprecision(2) << gs.avg_render_ms
               << " ms (~" << render_fps_capacity << " FPS capacity) | View Dist: " << g_settings.render_distance << " chunks\n";
            ss << "Frame: " << std::fixed << std::setprecision(1) << gs.ms_frame
               << "ms (Tick " << gs.ms_tick << " / Ter " << gs.ms_terrain
               << " / Sky " << gs.ms_sky_cloud << " / Ent " << gs.ms_ent
               << " / UI " << gs.ms_ui << ") | DC: " << gs.frame_terrain_dc
               << " Tris: " << gs.frame_terrain_tris
               << " | AnimTex: " << (g_settings.anim_textures ? "ON" : "OFF") << "\n";
            ss << "XYZ: " << std::fixed << std::setprecision(2) << g_player.x << " / " << g_player.y << " / " << g_player.z << "\n";
            ss << "Facing: " << (std::abs(g_player.yaw) < 0.78f ? "South" : (g_player.yaw > 2.35f || g_player.yaw < -2.35f ? "North" : (g_player.yaw > 0 ? "West" : "East")))
               << " (Yaw: " << (int)(g_player.yaw * 180.0f / 3.14159f) << ", Pitch: " << (int)(g_player.pitch * 180.0f / 3.14159f) << ")\n";
            ss << "Server: " << g_target_host << ":" << g_target_port << " | Status: " << g_client.get_status() << "\n";
            size_t ent_count = 0;
            {
                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                ent_count = g_client.entities.size();
            }
            ss << "Chunks loaded: " << g_client.chunksLoaded.load() << " | Entities: " << ent_count << " | Mode: " << (g_player.flying ? "Flying (F toggle)" : "Walking") << "\n";
            if (hit.hit) {
                std::string bname = (hit.state < g_blockdata.nStates) ? g_blockdata.names[g_blockdata.states[hit.state].name] : "unknown";
                ss << "Target Block: " << bname << " (state " << hit.state << ") at " << hit.bx << ", " << hit.by << ", " << hit.bz << "\n";
            }
            g_ui.draw_string(ss.str(), 10.0f, 10.0f, 1.50f, 1.0f, 1.0f, 1.0f, 1.0f, true);
        }

        // Vanilla 26.2 Chat Log (auto-hides after 10s, shows full scrollable history when open)
        if (!g_menu_open && (!g_hide_hud || g_chat_open)) {
            float hud_s = get_gui_scale();
            float chat_scale = (hud_s >= 4.0f) ? 3.0f : 2.0f;
            float chat_line_h = 9.0f * chat_scale;
            float chat_w = std::min((float)g_win_w * 0.55f, 320.0f * hud_s);
            float bar_ind_w = std::max(2.0f, std::round(1.5f * hud_s));
            double now_t = NetClient::monotonic_now_sec();

            struct VisChat { std::string text; float fade; bool is_sys; };
            std::vector<VisChat> vis;
            int total_chat = 0;
            int max_vis = g_chat_open ? 18 : (g_touch_mode ? 5 : 10);
            {
                std::lock_guard<std::mutex> l(g_client.chatMtx);
                total_chat = (int)g_client.chat.size();
                if (g_chat_open) {
                    g_chat_scroll_offset = std::clamp(g_chat_scroll_offset, 0, std::max(0, total_chat - max_vis));
                    int end_i = total_chat - g_chat_scroll_offset;
                    int start_i = std::max(0, end_i - max_vis);
                    for (int i = start_i; i < end_i; i++) {
                        vis.push_back({g_client.chat[i].text, 1.0f, g_client.chat[i].is_system});
                    }
                } else {
                    for (int i = total_chat - 1; i >= 0 && (int)vis.size() < max_vis; i--) {
                        const auto& cm = g_client.chat[i];
                        double age = now_t - cm.added_t;
                        if (age >= 10.0) break;
                        float fade = (age > 9.0) ? (float)std::clamp(10.0 - age, 0.0, 1.0) : 1.0f;
                        vis.push_back({cm.text, fade, cm.is_system});
                    }
                    std::reverse(vis.begin(), vis.end());
                }
            }
            if (!vis.empty()) {
                float chat_bottom = 0.0f, chat_top = 0.0f;
                float bar_h_ch = std::max(22.0f, 8.0f * chat_scale + 10.0f);
                float max_lift_ch = std::max(0.0f, (float)g_win_h - bar_h_ch - 8.0f);
                float ime_lift_ch = (g_touch_mode && g_chat_open) ? std::clamp((float)g_android_ime_inset.load(), 0.0f, max_lift_ch) : 0.0f;
                if (g_touch_mode && !g_chat_open) {
                    // Bedrock mobile style: passive chat anchored top-left so it never overlaps the virtual joystick
                    chat_top = g_show_f3 ? 165.0f : 12.0f;
                    chat_bottom = chat_top + (float)vis.size() * chat_line_h;
                } else {
                    chat_bottom = g_chat_open ? ((float)g_win_h - ime_lift_ch - bar_h_ch - 10.0f)
                                              : ((float)g_win_h - 40.0f * hud_s);
                    chat_top = chat_bottom - (float)vis.size() * chat_line_h;
                    if (g_chat_open && chat_top < 4.0f) chat_top = 4.0f;
                }
                float chat_y = chat_top;
                for (const auto& vm : vis) {
                    if (chat_y + chat_line_h > chat_bottom + 1.0f) break;
                    g_ui.draw_rect(0.0f, chat_y, chat_w, chat_line_h, 0.0f, 0.0f, 0.0f, 0.50f * vm.fade);
                    if (vm.is_sys) {
                        g_ui.draw_rect(0.0f, chat_y, bar_ind_w, chat_line_h, 0.85f, 0.85f, 0.85f, 0.90f * vm.fade);
                    }
                    g_ui.draw_string(vm.text, 6.0f, chat_y + 1.5f, chat_scale, 1.0f, 1.0f, 1.0f, vm.fade, true);
                    chat_y += chat_line_h;
                }
                if (g_chat_open && total_chat > max_vis) {
                    float panel_h = (float)vis.size() * chat_line_h;
                    float track_x = chat_w + 2.0f;
                    float thumb_h = std::max(12.0f, panel_h * ((float)max_vis / (float)total_chat));
                    float frac = (float)g_chat_scroll_offset / (float)std::max(1, total_chat - max_vis);
                    float thumb_y = chat_bottom - thumb_h - frac * (panel_h - thumb_h);
                    g_ui.draw_rect(track_x, chat_top, 3.0f, panel_h, 0.0f, 0.0f, 0.0f, 0.35f);
                    g_ui.draw_rect(track_x, thumb_y, 3.0f, thumb_h, 0.9f, 0.9f, 0.9f, 0.80f);
                }
            }
        }

        // Vanilla 26.2 Chat Input Bar + Syntax Coloring + Inline Ghost Text + Live Suggestion Popup
        if (g_chat_open) {
            poll_server_chat_suggestions();
            float hud_s = get_gui_scale();
            float cs = (hud_s >= 4.0f) ? 3.0f : 2.0f;
            float px_h = 8.0f * cs;
            float bar_h = std::max(22.0f, px_h + 10.0f);
            float max_lift = std::max(0.0f, (float)g_win_h - bar_h - 8.0f);
            float ime_lift = g_touch_mode ? std::clamp((float)g_android_ime_inset.load(), 0.0f, max_lift) : 0.0f;
            float bar_x = 4.0f;
            float bar_y = std::max(4.0f, std::floor((float)g_win_h - ime_lift - bar_h - 4.0f));
            float bar_w = (float)g_win_w - 8.0f;
            float text_x = bar_x + 6.0f;
            float text_y = std::floor(bar_y + (bar_h - px_h) * 0.5f);

            g_ui.draw_rect(bar_x, bar_y, bar_w, bar_h, 0.0f, 0.0f, 0.0f, 0.55f);

            bool is_cmd = (!g_chat_input.empty() && (g_chat_input[0] == '/' || g_chat_input[0] == '#'));
            size_t cursor = std::min(g_chat_cursor, g_chat_input.size());

            // Build colored segments (Vanilla Brigadier-style syntax colors for '/' and '#')
            struct Seg { size_t s, e; float r, g, b; };
            std::vector<Seg> segs;
            if (!is_cmd) {
                segs.push_back({0, g_chat_input.size(), 1.0f, 1.0f, 1.0f});
            } else {
                static const float kArgCols[5][3] = {
                    {0.33f, 1.00f, 1.00f}, // #55FFFF aqua
                    {1.00f, 1.00f, 0.33f}, // #FFFF55 yellow
                    {0.33f, 1.00f, 0.33f}, // #55FF55 green
                    {1.00f, 0.33f, 1.00f}, // #FF55FF light_purple
                    {1.00f, 0.67f, 0.00f}, // #FFAA00 gold
                };
                size_t p = 0;
                int arg_i = -1;
                while (p < g_chat_input.size()) {
                    if (g_chat_input[p] == ' ') {
                        size_t q = p;
                        while (q < g_chat_input.size() && g_chat_input[q] == ' ') q++;
                        segs.push_back({p, q, 0.85f, 0.85f, 0.85f});
                        p = q;
                    } else {
                        size_t q = p;
                        while (q < g_chat_input.size() && g_chat_input[q] != ' ') q++;
                        if (arg_i < 0) segs.push_back({p, q, 0.78f, 0.78f, 0.78f});
                        else {
                            const float* col = kArgCols[arg_i % 5];
                            segs.push_back({p, q, col[0], col[1], col[2]});
                        }
                        arg_i++;
                        p = q;
                    }
                }
            }

            float draw_x = text_x;
            float caret_x = text_x;
            bool caret_set = (cursor == 0);
            for (const auto& sg : segs) {
                std::string chunk = g_chat_input.substr(sg.s, sg.e - sg.s);
                if (!caret_set && cursor >= sg.s && cursor <= sg.e) {
                    caret_x = draw_x + g_ui.text_width(g_chat_input.substr(sg.s, cursor - sg.s), cs);
                    caret_set = true;
                }
                g_ui.draw_string(chunk, draw_x, text_y, cs, sg.r, sg.g, sg.b, 1.0f, true);
                draw_x += g_ui.text_width(chunk, cs);
            }
            if (!caret_set) caret_x = draw_x;

            // Inline grey ghost completion suffix when cursor is at the end
            if (g_chat_sug_popup_open && g_chat_sug_sel >= 0 && g_chat_sug_sel < (int)g_chat_sug_items.size() &&
                cursor == g_chat_input.size()) {
                size_t bs = std::clamp((size_t)g_chat_sug_start, (size_t)0, g_chat_input.size());
                size_t bl = std::min((size_t)std::max(0, g_chat_sug_len), g_chat_input.size() - bs);
                std::string cur_tok = g_chat_input.substr(bs, bl);
                const std::string& cand = g_chat_sug_items[g_chat_sug_sel].text;
                if (cand.size() > cur_tok.size()) {
                    bool pref_ok = true;
                    for (size_t k = 0; k < cur_tok.size(); k++) {
                        if (tolower((unsigned char)cand[k]) != tolower((unsigned char)cur_tok[k])) { pref_ok = false; break; }
                    }
                    if (pref_ok) {
                        std::string ghost = cand.substr(cur_tok.size());
                        g_ui.draw_string(ghost, draw_x, text_y, cs, 0.55f, 0.55f, 0.55f, 0.90f, true);
                    }
                }
            }

            // Blinking vertical caret
            if (((mc_plat::ticks_ms() / 350ULL) & 1ULL) == 0ULL) {
                g_ui.draw_rect(std::floor(caret_x), text_y - 1.0f, 1.5f, px_h + 2.0f, 0.92f, 0.92f, 0.92f, 1.0f);
            }

            // Vanilla Suggestion Popup Box aligned to token_x above chat bar
            g_chat_sug_vis_count = 0;
            g_chat_sug_box_w = 0.0f;
            g_chat_sug_box_h = 0.0f;
            if (g_chat_sug_popup_open) {
                size_t bs = std::clamp((size_t)g_chat_sug_start, (size_t)0, g_chat_input.size());
                float token_x = text_x + g_ui.text_width(g_chat_input.substr(0, bs), cs);
                float row_h = std::max(16.0f, px_h + 6.0f);
                g_chat_sug_row_h = row_h;

                if (!g_chat_sug_items.empty()) {
                    int total = (int)g_chat_sug_items.size();
                    int max_vis = std::min(10, total);
                    g_chat_sug_scroll = std::clamp(g_chat_sug_scroll, 0, std::max(0, total - max_vis));
                    float max_tw = 48.0f;
                    for (int i = 0; i < total; i++) {
                        max_tw = std::max(max_tw, g_ui.text_width(g_chat_sug_items[i].text, cs));
                    }
                    float bw = std::min((float)g_win_w - 16.0f, std::ceil(max_tw + 14.0f + (total > max_vis ? 8.0f : 0.0f)));
                    float bh = (float)max_vis * row_h;
                    float bx = std::clamp(token_x - 3.0f, 4.0f, std::max(4.0f, (float)g_win_w - bw - 4.0f));
                    float by = bar_y - bh - 1.0f;

                    g_chat_sug_box_x = bx;
                    g_chat_sug_box_y = by;
                    g_chat_sug_box_w = bw;
                    g_chat_sug_box_h = bh;
                    g_chat_sug_vis_count = max_vis;

                    g_ui.draw_rect(bx, by, bw, bh, 0.0f, 0.0f, 0.0f, 0.90f);
                    for (int vi = 0; vi < max_vis; vi++) {
                        int idx = g_chat_sug_scroll + vi;
                        float ry = by + (float)vi * row_h;
                        bool sel = (idx == g_chat_sug_sel);
                        if (sel) g_ui.draw_rect(bx, ry, bw, row_h, 0.24f, 0.24f, 0.26f, 0.92f);
                        g_ui.draw_string(g_chat_sug_items[idx].text, bx + 5.0f, std::floor(ry + (row_h - px_h) * 0.5f),
                                         cs, sel ? 1.0f : 0.72f, sel ? 1.0f : 0.72f, sel ? 0.33f : 0.72f, 1.0f, true);
                    }
                    if (total > max_vis) {
                        float track_x = bx + bw - 3.0f;
                        float thumb_h = std::max(10.0f, bh * ((float)max_vis / (float)total));
                        float thumb_y = by + (bh - thumb_h) * ((float)g_chat_sug_scroll / (float)(total - max_vis));
                        g_ui.draw_rect(track_x, by, 2.0f, bh, 0.25f, 0.25f, 0.25f, 0.65f);
                        g_ui.draw_rect(track_x, thumb_y, 2.0f, thumb_h, 0.85f, 0.85f, 0.85f, 0.90f);
                    }

                    // Tooltip or usage pill right above popup
                    std::string tip;
                    if (g_chat_sug_sel >= 0 && g_chat_sug_sel < total && !g_chat_sug_items[g_chat_sug_sel].tooltip.empty()) {
                        tip = g_chat_sug_items[g_chat_sug_sel].tooltip;
                    } else if (!g_chat_sug_usage.empty()) {
                        tip = g_chat_sug_usage;
                    }
                    if (!tip.empty()) {
                        float tw = std::min((float)g_win_w - 16.0f, g_ui.text_width(tip, cs) + 12.0f);
                        float tx = std::clamp(bx, 4.0f, std::max(4.0f, (float)g_win_w - tw - 4.0f));
                        float ty = by - row_h - 1.0f;
                        g_ui.draw_rect(tx, ty, tw, row_h, 0.0f, 0.0f, 0.0f, 0.90f);
                        g_ui.draw_string(tip, tx + 5.0f, std::floor(ty + (row_h - px_h) * 0.5f),
                                         cs, 0.72f, 0.72f, 0.72f, 1.0f, true);
                    }
                } else if (!g_chat_sug_usage.empty()) {
                    float tw = std::min((float)g_win_w - 16.0f, g_ui.text_width(g_chat_sug_usage, cs) + 12.0f);
                    float tx = std::clamp(token_x - 3.0f, 4.0f, std::max(4.0f, (float)g_win_w - tw - 4.0f));
                    float ty = bar_y - row_h - 1.0f;
                    g_ui.draw_rect(tx, ty, tw, row_h, 0.0f, 0.0f, 0.0f, 0.82f);
                    g_ui.draw_string(g_chat_sug_usage, tx + 5.0f, std::floor(ty + (row_h - px_h) * 0.5f),
                                     cs, 0.67f, 0.67f, 0.67f, 1.0f, true);
                }
            }
        }

        if (g_touch_mode && render_world && !is_player_dead() && !g_test_death_flag &&
            !g_menu_open && !g_inventory_open && !g_chat_open && !g_meteor.gui_open) {
            g_touch_controls.render(g_ui, g_win_w, g_win_h);
        }

}
void render_hud_overlays(const GameLoopState& gs, const Mat4& proj, const Mat4& view,
                                float ex, float ey, float ez, bool render_world) {
        // 2D Nametags (Meteor Nametags module)
        if (render_world && !g_menu_open && !g_inventory_open) {
            if (const auto* ntm = g_meteor.find("nametags")) {
                if (ntm->enabled) {
                    float ns = ntm->get_float("scale", 1.5f);
                    Mat4 clip = proj * view;
                    std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                    int self_id = g_client.entityId.load();
                    for (const auto& kv : g_client.entities) {
                        const Entity& e = kv.second;
                        if (e.id == self_id) continue;
                        EntKind ek = classify_entity(e);
                        if (ek != EntKind::PLAYER && ek != EntKind::HOSTILE) continue;
                        float px = (float)(e.render_inited ? e.render_x : e.x);
                        float py = (float)(e.render_inited ? e.render_y : e.y) + std::max(0.5f, e.height) + 0.45f;
                        float pz = (float)(e.render_inited ? e.render_z : e.z);
                        float cx = clip.m[0]*px + clip.m[4]*py + clip.m[8]*pz + clip.m[12];
                        float cy = clip.m[1]*px + clip.m[5]*py + clip.m[9]*pz + clip.m[13];
                        float cw = clip.m[3]*px + clip.m[7]*py + clip.m[11]*pz + clip.m[15];
                        if (cw <= 0.2f) continue;
                        float sx = (cx / cw * 0.5f + 0.5f) * (float)g_win_w;
                        float sy = (0.5f - cy / cw * 0.5f) * (float)g_win_h;
                        if (sx < 0 || sx > g_win_w || sy < 0 || sy > g_win_h) continue;
                        int dist = (int)std::round(std::sqrt((px - ex)*(px - ex) + (py - ey)*(py - ey) + (pz - ez)*(pz - ez)));
                        std::string ename = !e.name.empty() ? e.name :
                            ((e.type >= 0 && e.type < (int)g_entity_renderer.entity_type_names.size()) ? g_entity_renderer.entity_type_names[e.type] : "Mob");
                        std::string tag = ename + " [" + std::to_string(dist) + "m]";
                        float tw = g_ui.text_width(tag, ns);
                        g_ui.draw_rect(sx - tw * 0.5f - 4.0f, sy - 4.0f, tw + 8.0f, 10.0f * ns + 4.0f, 0.06f, 0.05f, 0.10f, 0.80f);
                        g_ui.draw_string(tag, sx - tw * 0.5f, sy - 1.0f, ns,
                                         ek == EntKind::PLAYER ? 0.78f : 1.0f, ek == EntKind::PLAYER ? 0.55f : 0.45f,
                                         ek == EntKind::PLAYER ? 1.0f : 0.45f, 1.0f, true);
                    }
                }
            }
        }

        // Right-Side Meteor HUD (active modules ArrayList + right-bottom coords/speed/FPS watermark)
        if (!g_hide_meteor_hud && !g_hide_hud && !g_menu_open && !g_inventory_open && !g_meteor.gui_open && render_world) {
            g_meteor.draw_hud(g_ui, g_win_w, g_win_h, g_player, g_freecam, g_baritone, (float)gs.cur_fps, g_horiz_bps, g_anim_time, g_touch_mode);
        }

        // F3+F4 Game Mode Switcher Overlay (Vanilla 26.2 125x75 panel)
        if (g_gm_switcher_open) ensure_inventory_ui_assets();
        if (g_gm_switcher_open && g_tex_gm_bg) {
            float gs_u = get_gui_scale();
            float gw = 125.0f * gs_u;
            float gh = 75.0f * gs_u;
            float gx = std::floor(((float)g_win_w - gw) * 0.5f);
            float gy = std::floor(((float)g_win_h - gh) * 0.5f);
            g_ui.draw_single_texture(g_tex_gm_bg, gx, gy, gw, gh, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
            static const int kOrder[4] = {1, 0, 2, 3}; // Creative, Survival, Adventure, Spectator
            static const char* kNames[4] = {
                (const char*)u8"生存模式", (const char*)u8"创造模式", (const char*)u8"冒险模式", (const char*)u8"旁观模式"
            };
            static const char* kIcons[4] = {"iron_sword", "grass_block", "map", "ender_eye"};
            static std::unordered_map<std::string, int> s_gm_ids;
            if (s_gm_ids.empty() && !g_item_names.empty()) {
                for (int i = 1; i < (int)g_item_names.size(); i++) s_gm_ids.emplace(g_item_names[i], i);
            }
            std::string cur_nm = kNames[std::clamp(g_gm_switcher_sel, 0, 3)];
            float ts_gm = std::max(0.9f, 0.85f * gs_u);
            float nw = g_ui.text_width(cur_nm, ts_gm);
            g_ui.draw_string(cur_nm, std::floor(gx + (gw - nw) * 0.5f), gy + 7.0f * gs_u, ts_gm, 1.0f, 1.0f, 1.0f, 1.0f, true);
            for (int i = 0; i < 4; i++) {
                int gm = kOrder[i];
                float sx = std::floor(gx + (6.0f + (float)i * 29.0f) * gs_u);
                float sy = std::floor(gy + 28.0f * gs_u);
                float ssz = 26.0f * gs_u;
                if (g_tex_gm_slot) {
                    g_ui.draw_single_texture(g_tex_gm_slot, sx, sy, ssz, ssz, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                }
                if (gm == g_gm_switcher_sel && g_tex_gm_sel) {
                    g_ui.draw_single_texture(g_tex_gm_sel, sx, sy, ssz, ssz, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                }
                auto it = s_gm_ids.find(kIcons[gm]);
                if (it != s_gm_ids.end()) {
                    draw_item_icon(sx + 5.0f * gs_u, sy + 5.0f * gs_u, 16.0f * gs_u, it->second, 1);
                }
            }
            std::string hint = (const char*)u8"[ F4 ] 下一个";
            float hw = g_ui.text_width(hint, ts_gm);
            g_ui.draw_string(hint, std::floor(gx + (gw - hw) * 0.5f), gy + 59.0f * gs_u, ts_gm, 0.85f, 0.85f, 0.85f, 1.0f, true);
        }

        // Meteor Client ("彗星端") Multi-Column ClickGUI & Right-Click Settings Inspector
        if (g_meteor.gui_open && !g_menu_open) {
            g_meteor.draw_clickgui(g_ui, g_win_w, g_win_h, g_mouse_cur_x, g_mouse_cur_y, g_baritone, g_freecam, g_touch_mode);

            // Creative-Style Item Picker Overlay for Meteor Tab 2
            if (g_meteor_picker.open) {
                ensure_inventory_ui_assets();
                g_meteor_picker.cr.init(g_item_names, g_item_to_state);
                g_meteor_picker.cr.clear_hitboxes();
                g_meteor_picker.close_btn_rect = {};
                g_meteor_picker.clear_confirm_hitboxes();

                auto get_picker_item_zh = [&](int iid) -> std::string {
                    if (iid <= 0 || iid >= (int)g_item_names.size()) return "item_" + std::to_string(iid);
                    const std::string& raw = g_item_names[iid];
                    std::string nm = translate_key("item.minecraft." + raw, {}, "");
                    if (nm.empty() || nm == "item.minecraft." + raw) {
                        nm = translate_key("block.minecraft." + raw, {}, raw);
                    }
                    return nm;
                };
                auto lookup_picker_id = [&](const char* name) -> int {
                    static std::unordered_map<std::string, int> s_m;
                    if (s_m.empty() && !g_item_names.empty()) {
                        for (int i = 1; i < (int)g_item_names.size(); i++) s_m.emplace(g_item_names[i], i);
                    }
                    auto it = s_m.find(name);
                    return (it != s_m.end()) ? it->second : 0;
                };

                float hx = (float)g_mouse_cur_x, hy = (float)g_mouse_cur_y;
                g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.0f, 0.0f, 0.0f, 0.58f);

                float c_scale = std::max(1.0f, std::min(get_gui_scale(), std::floor(std::min((float)g_win_w / 205.0f, (float)g_win_h / 200.0f))));
                float cw = 195.0f * c_scale;
                float ch = 136.0f * c_scale;
                float cx = std::floor(((float)g_win_w - cw) * 0.5f);
                float cy = std::floor(((float)g_win_h - ch) * 0.5f);
                float ctxt = c_scale;
                g_meteor_picker.cr.panel_rect = { cx, cy - 28.0f * c_scale, cw, ch + 56.0f * c_scale };

                static const char* kPTabNames[10] = {
                    (const char*)u8"建筑方块", (const char*)u8"染色方块", (const char*)u8"自然方块",
                    (const char*)u8"功能方块", (const char*)u8"红石方块", (const char*)u8"搜索物品",
                    (const char*)u8"工具与实用物品", (const char*)u8"战斗用品", (const char*)u8"食物与饮品",
                    (const char*)u8"原材料"
                };
                static const char* kPTabIcons[10] = {
                    "bricks", "cyan_wool", "grass_block", "oak_sign", "redstone", "compass",
                    "iron_pickaxe", "golden_sword", "apple", "iron_ingot"
                };
                if (g_meteor_picker.cr.active_tab < 0 || g_meteor_picker.cr.active_tab >= 10) {
                    g_meteor_picker.cr.active_tab = 0;
                }
                std::string p_tooltip;
                auto draw_p_tab = [&](int t, bool sel) {
                    bool top = (t < 6);
                    int col = top ? t : (t - 6);
                    float tx = (t == 5) ? (cx + 169.0f * c_scale) : (cx + (float)col * 27.0f * c_scale);
                    float ty = top ? (cy - 28.0f * c_scale) : (cy + 132.0f * c_scale);
                    float tw = 26.0f * c_scale, th = 32.0f * c_scale;
                    g_meteor_picker.cr.tab_rects[t] = { tx, ty, tw, th };
                    int variant = (col == 0) ? 0 : ((t == 5) ? 2 : 1);
                    GLuint tex = top ? (sel ? g_tex_cr_ts[variant] : g_tex_cr_tu[variant])
                                     : (sel ? g_tex_cr_bs[variant] : g_tex_cr_bu[variant]);
                    if (tex) g_ui.draw_single_texture(tex, tx, ty, tw, th, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    int icon_id = lookup_picker_id(kPTabIcons[t]);
                    if (icon_id > 0) draw_item_icon(tx + 5.0f * c_scale, ty + (top ? 8.0f : 6.0f) * c_scale, 16.0f * c_scale, icon_id, 1);
                    if (!g_meteor_picker.confirm_open && g_meteor_picker.cr.tab_rects[t].hit(hx, hy)) p_tooltip = kPTabNames[t];
                };

                for (int t = 0; t < 10; t++) {
                    if (t != g_meteor_picker.cr.active_tab) draw_p_tab(t, false);
                }
                GLuint bg_cr = (g_meteor_picker.cr.active_tab == CreativeInventoryState::TAB_SEARCH && g_tex_cr_tab_search)
                    ? g_tex_cr_tab_search : g_tex_cr_tab_items;
                if (bg_cr) {
                    g_ui.draw_single_texture(bg_cr, cx, cy, cw, ch, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                } else {
                    g_ui.draw_rect(cx, cy, cw, ch, 0.78f, 0.78f, 0.78f, 0.98f);
                }
                draw_p_tab(g_meteor_picker.cr.active_tab, true);

                // Header / Search bar
                if (g_meteor_picker.cr.active_tab == CreativeInventoryState::TAB_SEARCH) {
                    g_ui.draw_string((const char*)u8"搜索物品", cx + 8.0f * c_scale, cy + 6.0f * c_scale, ctxt, 0.25f, 0.25f, 0.25f, 1.0f, false);
                    float sbx = cx + 81.0f * c_scale, sby = cy + 5.0f * c_scale, sbw = 88.0f * c_scale, sbh = 11.0f * c_scale;
                    g_meteor_picker.cr.search_rect = { sbx, sby, sbw, sbh };
                    std::string disp = g_meteor_picker.cr.search_text;
                    float st_y = std::floor(sby + (sbh - 8.0f * ctxt) * 0.5f);
                    g_ui.draw_string(disp, sbx + 2.0f * c_scale, st_y, ctxt, 1.0f, 1.0f, 1.0f, 1.0f, true);
                    if (!g_meteor_picker.confirm_open && ((mc_plat::ticks_ms() / 350ULL) & 1ULL) == 0ULL) {
                        float car_x = sbx + 2.0f * c_scale + g_ui.text_width(disp, ctxt);
                        g_ui.draw_rect(std::floor(car_x), sby + 1.0f * c_scale, std::max(1.0f, std::floor(c_scale * 0.7f)), sbh - 2.0f * c_scale, 1.0f, 1.0f, 1.0f, 1.0f);
                    }
                } else {
                    g_ui.draw_string(kPTabNames[g_meteor_picker.cr.active_tab], cx + 8.0f * c_scale, cy + 6.0f * c_scale, ctxt, 0.25f, 0.25f, 0.25f, 1.0f, false);
                }

                // 9x5 Scrollable Item Grid
                auto list = g_meteor_picker.cr.get_visible_list(g_item_names, get_picker_item_zh);
                int total_rows = ((int)list.size() + 8) / 9;
                g_meteor_picker.cr.max_scroll_row = std::max(0, total_rows - 5);
                g_meteor_picker.cr.scroll_row = std::clamp(g_meteor_picker.cr.scroll_row, 0, g_meteor_picker.cr.max_scroll_row);
                int start_idx = g_meteor_picker.cr.scroll_row * 9;
                int cnt_vis = std::clamp((int)list.size() - start_idx, 0, 45);
                g_meteor_picker.cr.grid_count = cnt_vis;
                for (int i = 0; i < cnt_vis; i++) {
                    int r = i / 9, c = i % 9;
                    int iid = list[start_idx + i];
                    float ix = std::floor(cx + (9.0f + (float)c * 18.0f) * c_scale);
                    float iy = std::floor(cy + (18.0f + (float)r * 18.0f) * c_scale);
                    float isz = 16.0f * c_scale;
                    g_meteor_picker.cr.grid_rects[i] = { ix - c_scale, iy - c_scale, 18.0f * c_scale, 18.0f * c_scale };
                    g_meteor_picker.cr.grid_item_ids[i] = iid;
                    draw_item_icon(ix, iy, isz, iid, 1);
                    if (!g_meteor_picker.confirm_open && g_meteor_picker.cr.grid_rects[i].hit(hx, hy)) {
                        g_ui.draw_rect(ix, iy, isz, isz, 1.0f, 1.0f, 1.0f, 0.45f);
                        p_tooltip = get_picker_item_zh(iid);
                    }
                }

                // Scrollbar
                float stx = cx + 175.0f * c_scale, sty = cy + 18.0f * c_scale, stw = 12.0f * c_scale, sth = 112.0f * c_scale;
                g_meteor_picker.cr.scroll_track = { stx, sty, stw, sth };
                float sfrac = (g_meteor_picker.cr.max_scroll_row > 0) ? ((float)g_meteor_picker.cr.scroll_row / (float)g_meteor_picker.cr.max_scroll_row) : 0.0f;
                float thumb_y = sty + sfrac * (sth - 15.0f * c_scale);
                GLuint sc_tex = (g_meteor_picker.cr.max_scroll_row > 0) ? g_tex_cr_scroller : g_tex_cr_scroller_dis;
                if (sc_tex) g_ui.draw_single_texture(sc_tex, stx, thumb_y, stw, 15.0f * c_scale, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);

                // Bottom strip inside panel (replaces hotbar slots): hint + Back button
                float by_strip = std::floor(cy + 111.0f * c_scale);
                float bh_strip = 18.0f * c_scale;
                g_ui.draw_rect(cx + 8.0f * c_scale, by_strip, 162.0f * c_scale, bh_strip, 0.16f, 0.17f, 0.22f, 0.94f);
                g_ui.draw_string((const char*)u8"点击物品设定获取目标", cx + 13.0f * c_scale,
                                 std::floor(by_strip + (bh_strip - 8.0f * ctxt) * 0.5f), ctxt, 0.92f, 0.94f, 0.98f, 1.0f, true);
                float cl_w = 34.0f * c_scale;
                CrRect back_r = { cx + 8.0f * c_scale + 162.0f * c_scale - cl_w, by_strip, cl_w, bh_strip };
                g_meteor_picker.close_btn_rect = back_r;
                bool back_hov = !g_meteor_picker.confirm_open && back_r.hit(hx, hy);
                g_ui.draw_rect(back_r.x, back_r.y, back_r.w, back_r.h, back_hov ? 0.65f : 0.48f, back_hov ? 0.22f : 0.16f, back_hov ? 0.24f : 0.18f, 0.98f);
                float btw = g_ui.text_width((const char*)u8"返回", ctxt);
                g_ui.draw_string((const char*)u8"返回", std::floor(back_r.x + (back_r.w - btw) * 0.5f),
                                 std::floor(back_r.y + (back_r.h - 8.0f * ctxt) * 0.5f), ctxt, 1.0f, 1.0f, 1.0f, 1.0f, true);

                // Hover tooltip on item grid / tabs
                if (!g_meteor_picker.confirm_open && !p_tooltip.empty()) {
                    float tt_sc = std::max(1.0f, ctxt);
                    float ttw = g_ui.text_width(p_tooltip, tt_sc) + 10.0f;
                    float tth = 8.0f * tt_sc + 8.0f;
                    float ttx = std::clamp(hx + 10.0f, 4.0f, std::max(4.0f, (float)g_win_w - ttw - 4.0f));
                    float tty = std::clamp(hy - tth - 6.0f, 4.0f, std::max(4.0f, (float)g_win_h - tth - 4.0f));
                    g_ui.draw_rect(ttx - 1.0f, tty - 1.0f, ttw + 2.0f, tth + 2.0f, 0.25f, 0.10f, 0.45f, 0.95f);
                    g_ui.draw_rect(ttx, tty, ttw, tth, 0.06f, 0.01f, 0.09f, 0.94f);
                    g_ui.draw_string(p_tooltip, ttx + 5.0f, tty + 4.0f, tt_sc, 1.0f, 1.0f, 1.0f, 1.0f, true);
                }

                // Confirmation + Quantity Modal
                if (g_meteor_picker.confirm_open) {
                    float ar = 0.57f, ag = 0.30f, ab = 0.88f;
                    g_meteor.accent_rgb(ar, ag, ab);
                    g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.0f, 0.0f, 0.0f, 0.55f);

                    float mw = std::clamp((float)g_win_w * 0.48f, 380.0f, 520.0f);
                    float mh = std::clamp((float)g_win_h * 0.54f, 290.0f, 360.0f);
                    float mx0 = std::floor(((float)g_win_w - mw) * 0.5f);
                    float my0 = std::floor(((float)g_win_h - mh) * 0.5f);
                    g_meteor_picker.confirm_rect = { mx0, my0, mw, mh };

                    g_ui.draw_rect(mx0 - 2.0f, my0 - 2.0f, mw + 4.0f, mh + 4.0f, ar, ag, ab, 0.96f);
                    g_ui.draw_rect(mx0, my0, mw, mh, 0.08f, 0.09f, 0.13f, 0.98f);
                    g_ui.draw_rect(mx0, my0, mw, 38.0f, ar * 0.80f, ag * 0.80f, ab * 0.80f, 0.98f);
                    float mts = 2.0f;
                    std::string mtitle = (const char*)u8"是否设定获取该物品？";
                    float mtw = g_ui.text_width(mtitle, mts);
                    g_ui.draw_string(mtitle, std::floor(mx0 + (mw - mtw) * 0.5f), std::floor(my0 + (38.0f - 8.0f * mts) * 0.5f),
                                     mts, 1.0f, 1.0f, 1.0f, 1.0f, true);

                    // Item icon + Name + key
                    float icon_sz_m = 48.0f;
                    float pad_m = 18.0f;
                    float iy_m = my0 + 54.0f;
                    g_ui.draw_rect(mx0 + pad_m - 2.0f, iy_m - 2.0f, icon_sz_m + 4.0f, icon_sz_m + 4.0f, 0.25f, 0.27f, 0.34f, 0.95f);
                    g_ui.draw_rect(mx0 + pad_m, iy_m, icon_sz_m, icon_sz_m, 0.12f, 0.13f, 0.18f, 0.98f);
                    draw_item_icon(mx0 + pad_m + 4.0f, iy_m + 4.0f, icon_sz_m - 8.0f, g_meteor_picker.confirm_item_id, 1);
                    g_ui.draw_string(g_meteor_picker.confirm_item_zh, mx0 + pad_m + icon_sz_m + 14.0f, iy_m + 6.0f, 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, true);
                    g_ui.draw_string("minecraft:" + g_meteor_picker.confirm_item_key, mx0 + pad_m + icon_sz_m + 14.0f, iy_m + 30.0f, 1.5f, 0.68f, 0.72f, 0.80f, 1.0f, true);

                    // Quantity adjustment row: [-16] [-1] [ qty ] [+1] [+16]
                    float qy = iy_m + icon_sz_m + 20.0f;
                    float qh = 40.0f;
                    float qgap = 8.0f;
                    float adj_w = 60.0f;
                    float box_w = mw - pad_m * 2.0f - adj_w * 4.0f - qgap * 4.0f;
                    const char* adj_lbl[4] = { "-16", "-1", "+1", "+16" };
                    float cur_x = mx0 + pad_m;
                    for (int ai = 0; ai < 2; ai++) {
                        CrRect r = { cur_x, qy, adj_w, qh };
                        g_meteor_picker.adj_rects[ai] = r;
                        bool hov = r.hit(hx, hy);
                        g_ui.draw_rect(r.x, r.y, r.w, r.h, hov ? 0.28f : 0.16f, hov ? 0.30f : 0.18f, hov ? 0.38f : 0.24f, 0.96f);
                        float tw = g_ui.text_width(adj_lbl[ai], 2.0f);
                        g_ui.draw_string(adj_lbl[ai], std::floor(r.x + (r.w - tw) * 0.5f), std::floor(r.y + (r.h - 16.0f) * 0.5f), 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, true);
                        cur_x += adj_w + qgap;
                    }
                    CrRect qb = { cur_x, qy, box_w, qh };
                    g_meteor_picker.qty_box_rect = qb;
                    g_ui.draw_rect(qb.x - 1.0f, qb.y - 1.0f, qb.w + 2.0f, qb.h + 2.0f,
                                 g_meteor_picker.qty_focused ? ar : 0.34f,
                                 g_meteor_picker.qty_focused ? ag : 0.36f,
                                 g_meteor_picker.qty_focused ? ab : 0.44f, 0.98f);
                    g_ui.draw_rect(qb.x, qb.y, qb.w, qb.h, 0.03f, 0.04f, 0.06f, 0.98f);
                    std::string qdisp = g_meteor_picker.confirm_qty_str.empty() ? "1" : g_meteor_picker.confirm_qty_str;
                    if (g_meteor_picker.qty_focused && ((mc_plat::ticks_ms() / 400ULL) & 1ULL) == 0ULL) qdisp += "|";
                    float qtw = g_ui.text_width(qdisp, 2.0f);
                    g_ui.draw_string(qdisp, std::floor(qb.x + (qb.w - qtw) * 0.5f), std::floor(qb.y + (qb.h - 16.0f) * 0.5f), 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, true);
                    cur_x += box_w + qgap;
                    for (int ai = 2; ai < 4; ai++) {
                        CrRect r = { cur_x, qy, adj_w, qh };
                        g_meteor_picker.adj_rects[ai] = r;
                        bool hov = r.hit(hx, hy);
                        g_ui.draw_rect(r.x, r.y, r.w, r.h, hov ? 0.28f : 0.16f, hov ? 0.30f : 0.18f, hov ? 0.38f : 0.24f, 0.96f);
                        float tw = g_ui.text_width(adj_lbl[ai], 2.0f);
                        g_ui.draw_string(adj_lbl[ai], std::floor(r.x + (r.w - tw) * 0.5f), std::floor(r.y + (r.h - 16.0f) * 0.5f), 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, true);
                        cur_x += adj_w + qgap;
                    }

                    // Quick presets: x1, x8, x16, x32, x64
                    float py_p = qy + qh + 12.0f;
                    float ph_p = 34.0f;
                    float pgap = 8.0f;
                    float pw_p = std::floor((mw - pad_m * 2.0f - pgap * 4.0f) / 5.0f);
                    static const int kPre[5] = { 1, 8, 16, 32, 64 };
                    for (int pi = 0; pi < 5; pi++) {
                        float w_i = (pi == 4) ? (mw - pad_m * 2.0f - 4.0f * (pw_p + pgap)) : pw_p;
                        CrRect pr = { mx0 + pad_m + (float)pi * (pw_p + pgap), py_p, w_i, ph_p };
                        g_meteor_picker.preset_rects[pi] = pr;
                        bool act = (g_meteor_picker.confirm_qty == kPre[pi]);
                        bool hov = pr.hit(hx, hy);
                        g_ui.draw_rect(pr.x, pr.y, pr.w, pr.h,
                                     act ? ar * 0.72f : (hov ? 0.24f : 0.14f),
                                     act ? ag * 0.72f : (hov ? 0.26f : 0.16f),
                                     act ? ab * 0.72f : (hov ? 0.34f : 0.22f), 0.96f);
                        std::string pl = "x" + std::to_string(kPre[pi]);
                        float tw = g_ui.text_width(pl, 2.0f);
                        g_ui.draw_string(pl, std::floor(pr.x + (pr.w - tw) * 0.5f), std::floor(pr.y + (pr.h - 16.0f) * 0.5f), 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, true);
                    }

                    // OK / Cancel buttons
                    float by_m = my0 + mh - 56.0f;
                    float bh_m = 40.0f;
                    float ok_w = std::floor((mw - pad_m * 2.0f - 12.0f) * 0.62f);
                    float ca_w = mw - pad_m * 2.0f - 12.0f - ok_w;
                    CrRect okr = { mx0 + pad_m, by_m, ok_w, bh_m };
                    CrRect car = { mx0 + pad_m + ok_w + 12.0f, by_m, ca_w, bh_m };
                    g_meteor_picker.ok_rect = okr;
                    g_meteor_picker.cancel_rect = car;
                    bool ok_hov = okr.hit(hx, hy), ca_hov = car.hit(hx, hy);
                    g_ui.draw_rect(okr.x, okr.y, okr.w, okr.h, ok_hov ? 0.22f : 0.16f, ok_hov ? 0.68f : 0.54f, ok_hov ? 0.32f : 0.24f, 0.98f);
                    g_ui.draw_rect(car.x, car.y, car.w, car.h, ca_hov ? 0.48f : 0.26f, ca_hov ? 0.18f : 0.16f, ca_hov ? 0.20f : 0.20f, 0.98f);
                    float ok_tw = g_ui.text_width((const char*)u8"确认设定并获取", 2.0f);
                    float ca_tw = g_ui.text_width((const char*)u8"取消", 2.0f);
                    g_ui.draw_string((const char*)u8"确认设定并获取", std::floor(okr.x + (okr.w - ok_tw) * 0.5f), std::floor(okr.y + (okr.h - 16.0f) * 0.5f), 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, true);
                    g_ui.draw_string((const char*)u8"取消", std::floor(car.x + (car.w - ca_tw) * 0.5f), std::floor(car.y + (car.h - 16.0f) * 0.5f), 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, true);
                }
            }
        }

        // Minimalist top-center status pill (only when enabled & active)
        if (g_meteor.show_task_hud && (g_freecam.active || g_altoclef.active || g_baritone.is_running()) &&
            !g_menu_open && !g_meteor.gui_open && !g_inventory_open && render_world) {
            std::string label;
            float ar = 0.35f, ag = 0.85f, ab = 1.0f;
            if (g_freecam.active) {
                label = (const char*)u8"灵魂出窍中";
                if (g_freecam.hover_hit.hit) {
                    label += "  (" + std::to_string(g_freecam.hover_hit.bx) + "," +
                             std::to_string(g_freecam.hover_hit.by) + "," +
                             std::to_string(g_freecam.hover_hit.bz) + ")";
                }
            } else if (g_altoclef.active) {
                label = std::string((const char*)u8"正在进行 · ") + g_altoclef.get_hud_summary();
                ar = 0.45f; ag = 0.95f; ab = 0.55f;
            } else if (g_baritone.is_running()) {
                label = std::string((const char*)u8"正在进行 · ") +
                        (g_baritone.paused ? (const char*)u8"已暂停" : g_baritone.status_text);
                ar = 0.95f; ag = 0.78f; ab = 0.30f;
            }
            float sc = g_touch_mode ? 1.55f : 1.45f;
            float max_w = (float)g_win_w * 0.55f;
            float tw = g_ui.text_width(label, sc);
            if (tw > max_w - 28.0f) { sc *= (max_w - 28.0f) / tw; tw = g_ui.text_width(label, sc); }
            float bw = std::floor(tw + 26.0f);
            float bh = std::floor(8.0f * sc + 12.0f);
            float bx = std::floor(((float)g_win_w - bw) * 0.5f);
            float by = 8.0f;
            if (g_touch_mode) {
                auto TL = TouchControls::compute_layout(g_win_w, g_win_h);
                by = std::floor(TL.btn_inv.y + TL.btn_inv.h + 6.0f);
            }
            g_ui.draw_rect(bx, by, bw, bh, 0.04f, 0.05f, 0.08f, 0.60f);
            g_ui.draw_rect(bx + 6.0f, std::floor(by + (bh - 6.0f) * 0.5f), 6.0f, 6.0f, ar, ag, ab, 0.95f);
            g_ui.draw_string(label, std::floor(bx + 18.0f),
                             std::floor(by + (bh - 8.0f * sc) * 0.5f), sc, 0.95f, 0.97f, 1.0f, 1.0f, true);
        }

        if (g_touch_mode && g_chat_open && !g_menu_open && !g_meteor.gui_open) {
            draw_overlay_close_btn(g_ui, g_win_w, g_win_h, (float)g_mouse_cur_x, (float)g_mouse_cur_y);
        }

}
void render_inventory_screen() {
        // Authentic Vanilla 26.2 Container Screens:
        // Inventory / Crafting Table / Furnace (+Blast Furnace / Smoker) / Single & Double Chest / Shulker / Generic
        if (g_inventory_open && !g_menu_open) {
            ensure_inventory_ui_assets();
            // Authentic Vanilla 26.2 dark vertical gradient backdrop behind containers (no blur)
            g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.063f, 0.063f, 0.063f, 0.74f);

            int cur_cid = g_client.open_container_id.load();
            int ctype = g_client.open_container_type.load();
            int total_cslots = 0;
            int top_slots = 0;
            bool is_crafting = false;
            bool is_furnace = false;
            bool is_chest = false;
            int chest_row_cnt = 0;

            std::lock_guard<std::mutex> l(g_client.slotsMtx);
            total_cslots = (int)g_client.open_container_slots.size();
            top_slots = (cur_cid > 0 && total_cslots >= 36) ? (total_cslots - 36) : 0;
            is_crafting = (cur_cid > 0 && (ctype == mc_proto::menu_type::CRAFTING || top_slots == 10));
            is_furnace = (cur_cid > 0 && !is_crafting && (mc_proto::menu_type::is_furnace_menu(ctype) || top_slots == 3));
            chest_row_cnt = (cur_cid > 0) ? mc_proto::menu_type::chest_rows(ctype) : 0;
            if (chest_row_cnt == 0 && cur_cid > 0 && !is_crafting && !is_furnace && top_slots >= 9 && top_slots <= 54 && (top_slots % 9) == 0) {
                chest_row_cnt = top_slots / 9;
            }
            is_chest = (cur_cid > 0 && chest_row_cnt > 0);

            int rb_mode = -1;
            if (cur_cid == 0 && g_client.gameMode == 1 && g_tex_cr_tab_items) rb_mode = -1; // Creative Inventory
            else if (cur_cid == 0 && g_tex_inventory) rb_mode = 0;
            else if (is_crafting && g_tex_crafting) rb_mode = 1;
            else if (is_furnace && g_tex_furnace) {
                if (ctype == mc_proto::menu_type::BLAST_FURNACE) rb_mode = 3;
                else if (ctype == mc_proto::menu_type::SMOKER) rb_mode = 4;
                else rb_mode = 2;
            }
            if (rb_mode != g_recipe_book.last_mode) {
                g_recipe_book.active_tab = 0;
                g_recipe_book.page = 0;
                g_recipe_book.search_focused = false;
                g_recipe_book.close_overlay();
                g_recipe_book.last_mode = rb_mode;
            }
            g_recipe_book.clear_hitboxes();
            g_creative_inv.clear_hitboxes();
            g_inv_panel_rect = {};

            bool rb_showing = (rb_mode >= 0 && g_recipe_book.open);
            float panel_h_px = is_chest ? (float)(114 + chest_row_cnt * 18) : 166.0f;
            float need_w = rb_showing ? 360.0f : 186.0f;
            float max_fit = std::floor(std::min((float)g_win_w / need_w, (float)g_win_h / (panel_h_px + 16.0f)));
            float gui_scale = std::max(1.0f, std::min(get_gui_scale(), std::max(1.0f, max_fit)));
            float txt_sc = gui_scale;

            auto get_panel_wx = [&](float pw) -> float {
                float wx = std::floor((g_win_w - pw) * 0.5f + (rb_showing ? 77.0f * gui_scale : 0.0f));
                if (rb_showing) {
                    float min_wx = std::floor((150.0f + 32.0f) * gui_scale + 4.0f);
                    float max_wx = std::floor((float)g_win_w - pw - 4.0f);
                    if (min_wx <= max_wx) wx = std::clamp(wx, min_wx, max_wx);
                }
                return wx;
            };

            auto get_item_zh = [&](int iid) -> std::string {
                if (iid <= 0 || iid >= (int)g_item_names.size()) return "item_" + std::to_string(iid);
                const std::string& raw = g_item_names[iid];
                std::string nm = translate_key("item.minecraft." + raw, {}, "");
                if (nm.empty() || nm == "item.minecraft." + raw) {
                    nm = translate_key("block.minecraft." + raw, {}, raw);
                }
                return nm;
            };

            auto lookup_item_id = [&](const char* name) -> int {
                static std::unordered_map<std::string, int> s_name_to_id;
                if (s_name_to_id.empty() && !g_item_names.empty()) {
                    for (int i = 1; i < (int)g_item_names.size(); i++) {
                        s_name_to_id.emplace(g_item_names[i], i);
                    }
                }
                auto it = s_name_to_id.find(name);
                return (it != s_name_to_id.end()) ? it->second : 0;
            };

            g_ui_slots.clear();
            SlotItem hovered_item;
            int hovered_recipe_idx = -1;
            bool hovered_recipe_ok = false;
            int hovered_group_count = 1;
            std::string custom_tooltip;
            float hx = (float)g_mouse_cur_x, hy = (float)g_mouse_cur_y;
            float rb_anchor_wx = 0.0f, rb_anchor_wy = 0.0f;

            auto draw_slot = [&](float wx, float wy, int slot_id, int cid, int rx, int ry, const SlotItem& item, GLuint empty_icon_tex = 0) {
                float ix = std::floor(wx + (float)rx * gui_scale);
                float iy = std::floor(wy + (float)ry * gui_scale);
                float isz = 16.0f * gui_scale;
                float hit_x = ix - gui_scale;
                float hit_y = iy - gui_scale;
                float hit_sz = 18.0f * gui_scale;
                g_ui_slots.push_back({slot_id, hit_x, hit_y, hit_sz, hit_sz, cid});
                bool hover = (hx >= hit_x && hx < hit_x + hit_sz && hy >= hit_y && hy < hit_y + hit_sz);
                if (item.id > 0 && item.count > 0) {
                    draw_item_icon(ix, iy, isz, item.id, item.count);
                } else if (empty_icon_tex != 0) {
                    g_ui.draw_single_texture(empty_icon_tex, ix, iy, isz, isz, 0.0f, 0.0f, 1.0f, 1.0f,
                                             1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                }
                if (hover) {
                    g_ui.draw_rect(ix, iy, isz, isz, 1.0f, 1.0f, 1.0f, 0.50f);
                    if (item.id > 0 && item.count > 0) hovered_item = item;
                }
            };

            auto draw_player_inv_grid = [&](float wx, float wy, int cid, int inv_start_slot, int hb_start_slot, int inv_y, int hb_y) {
                const bool use_player = (cid == 0);
                for (int r = 0; r < 3; r++) {
                    for (int c = 0; c < 9; c++) {
                        int slot = inv_start_slot + r * 9 + c;
                        SlotItem it;
                        if (use_player) {
                            if (slot >= 0 && slot < (int)g_client.player_slots.size()) it = g_client.player_slots[slot];
                        } else {
                            if (slot >= 0 && slot < (int)g_client.open_container_slots.size()) it = g_client.open_container_slots[slot];
                        }
                        draw_slot(wx, wy, slot, cid, 8 + c * 18, inv_y + r * 18, it);
                    }
                }
                for (int c = 0; c < 9; c++) {
                    int slot = hb_start_slot + c;
                    SlotItem it;
                    if (use_player) {
                        if (slot >= 0 && slot < (int)g_client.player_slots.size()) it = g_client.player_slots[slot];
                    } else {
                        if (slot >= 0 && slot < (int)g_client.open_container_slots.size()) it = g_client.open_container_slots[slot];
                    }
                    draw_slot(wx, wy, slot, cid, 8 + c * 18, hb_y, it);
                }
            };

            if (cur_cid == 0 && g_client.gameMode == 1 && g_tex_cr_tab_items) {
                // Authentic Vanilla 26.2 Creative Mode Inventory (195x136 + top 6 tabs + bottom 5 tabs)
                float c_scale = std::max(1.0f, std::min(get_gui_scale(), std::floor(std::min((float)g_win_w / 205.0f, (float)g_win_h / 200.0f))));
                float cw = 195.0f * c_scale;
                float ch = 136.0f * c_scale;
                float cx = std::floor((g_win_w - cw) * 0.5f);
                float cy = std::floor((g_win_h - ch) * 0.5f);
                float ctxt = c_scale;
                g_inv_panel_rect = {cx, cy, cw, ch};
                g_creative_inv.panel_rect = {cx, cy - 28.0f * c_scale, cw, ch + 56.0f * c_scale};

                static const char* kTabNames[11] = {
                    (const char*)u8"建筑方块", (const char*)u8"染色方块", (const char*)u8"自然方块",
                    (const char*)u8"功能方块", (const char*)u8"红石方块", (const char*)u8"搜索物品",
                    (const char*)u8"工具与实用物品", (const char*)u8"战斗用品", (const char*)u8"食物与饮品",
                    (const char*)u8"原材料", (const char*)u8"生存模式物品栏"
                };
                static const char* kTabIcons[11] = {
                    "bricks", "cyan_wool", "grass_block", "oak_sign", "redstone", "compass",
                    "iron_pickaxe", "golden_sword", "apple", "iron_ingot", "chest"
                };
                auto draw_cr_tab = [&](int t, bool sel) {
                    bool top = (t < 6);
                    int col = top ? t : (t - 6);
                    float tx = (t == 5) ? (cx + 169.0f * c_scale) : (top ? (cx + (float)col * 27.0f * c_scale) : (t == 10 ? (cx + 169.0f * c_scale) : (cx + (float)col * 27.0f * c_scale)));
                    float ty = top ? (cy - 28.0f * c_scale) : (cy + 132.0f * c_scale);
                    float tw = 26.0f * c_scale, th = 32.0f * c_scale;
                    g_creative_inv.tab_rects[t] = {tx, ty, tw, th};
                    int variant = (col == 0) ? 0 : ((t == 5 || t == 10) ? 2 : 1);
                    GLuint tex = top ? (sel ? g_tex_cr_ts[variant] : g_tex_cr_tu[variant])
                                     : (sel ? g_tex_cr_bs[variant] : g_tex_cr_bu[variant]);
                    if (tex) g_ui.draw_single_texture(tex, tx, ty, tw, th, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    int icon_id = lookup_item_id(kTabIcons[t]);
                    if (icon_id > 0) draw_item_icon(tx + 5.0f * c_scale, ty + (top ? 8.0f : 6.0f) * c_scale, 16.0f * c_scale, icon_id, 1);
                    if (g_creative_inv.tab_rects[t].hit(hx, hy) && g_cursor_item.id == 0) custom_tooltip = kTabNames[t];
                };
                // Draw unselected tabs behind panel
                for (int t = 0; t < CreativeInventoryState::TAB_COUNT; t++) {
                    if (t != g_creative_inv.active_tab) draw_cr_tab(t, false);
                }

                // Panel background
                GLuint bg_cr = g_tex_cr_tab_items;
                if (g_creative_inv.active_tab == CreativeInventoryState::TAB_SEARCH && g_tex_cr_tab_search) bg_cr = g_tex_cr_tab_search;
                else if (g_creative_inv.active_tab == CreativeInventoryState::TAB_SURVIVAL && g_tex_cr_tab_inv) bg_cr = g_tex_cr_tab_inv;
                g_ui.draw_single_texture(bg_cr, cx, cy, cw, ch, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);

                // Draw active tab on top for seamless Vanilla seam merge
                draw_cr_tab(g_creative_inv.active_tab, true);

                if (g_creative_inv.active_tab == CreativeInventoryState::TAB_SURVIVAL) {
                    // Survival Inventory Tab inside Creative GUI (armor + 3D player + 3x9 inv + hotbar + trash)
                    draw_slot(cx, cy, 5, 0, 54, 6, g_client.player_slots[5], g_tex_slot_helmet);
                    draw_slot(cx, cy, 6, 0, 54, 33, g_client.player_slots[6], g_tex_slot_chestplate);
                    draw_slot(cx, cy, 7, 0, 108, 6, g_client.player_slots[7], g_tex_slot_leggings);
                    draw_slot(cx, cy, 8, 0, 108, 33, g_client.player_slots[8], g_tex_slot_boots);
                    draw_slot(cx, cy, 45, 0, 35, 20, g_client.player_slots[45], g_tex_slot_shield);
                    // Live 3D Player Portrait (73, 6, 32x43)
                    float pxl = cx + 73.0f * c_scale, pyt = cy + 6.0f * c_scale, pwb = 32.0f * c_scale, phb = 43.0f * c_scale;
                    g_ui.flush(g_win_w, g_win_h);
                    {
                        Entity pe; pe.id = g_client.entityId.load(); pe.is_player = true;
                        pe.body_yaw = -14.0f; pe.render_head_yaw = -20.0f; pe.render_pitch = 16.0f;
                        int hs = 36 + g_player.selected_slot;
                        if (hs >= 0 && hs < (int)g_client.player_slots.size()) pe.main_hand = g_client.player_slots[hs];
                        pe.off_hand = g_client.player_slots[45];
                        pe.armor[0] = g_client.player_slots[8]; pe.armor[1] = g_client.player_slots[7];
                        pe.armor[2] = g_client.player_slots[6]; pe.armor[3] = g_client.player_slots[5];
                        g_entity_renderer.render_player_portrait((int)pxl, g_win_h - (int)(pyt + phb), (int)pwb, (int)phb,
                                                                 g_win_w, g_win_h, pe, g_mesher.terrain_tex, g_item_uv,
                                                                 g_blockdata, g_item_to_state, g_item_names, &g_skin_mgr);
                    }
                    // Main 3x9 inv (9, 54) + Hotbar (9, 112)
                    for (int r = 0; r < 3; r++) {
                        for (int c = 0; c < 9; c++) {
                            int s = 9 + r * 9 + c;
                            draw_slot(cx, cy, s, 0, 9 + c * 18, 54 + r * 18, g_client.player_slots[s]);
                        }
                    }
                    for (int c = 0; c < 9; c++) {
                        draw_slot(cx, cy, 36 + c, 0, 9 + c * 18, 112, g_client.player_slots[36 + c]);
                    }
                    // Destroy Item trash slot (173, 112)
                    float tr_x = cx + 172.0f * c_scale, tr_y = cy + 111.0f * c_scale, tr_sz = 18.0f * c_scale;
                    g_creative_inv.trash_rect = {tr_x, tr_y, tr_sz, tr_sz};
                    if (g_creative_inv.trash_rect.hit(hx, hy)) {
                        g_ui.draw_rect(tr_x + c_scale, tr_y + c_scale, 16.0f * c_scale, 16.0f * c_scale, 1.0f, 1.0f, 1.0f, 0.45f);
                        custom_tooltip = (const char*)u8"摧毁物品（Shift+左键清空背包）";
                    }
                } else {
                    // Header or Search box
                    if (g_creative_inv.active_tab == CreativeInventoryState::TAB_SEARCH) {
                        g_ui.draw_string((const char*)u8"搜索物品", cx + 8.0f * c_scale, cy + 6.0f * c_scale, ctxt, 0.25f, 0.25f, 0.25f, 1.0f, false);
                        float sbx = cx + 81.0f * c_scale, sby = cy + 5.0f * c_scale, sbw = 88.0f * c_scale, sbh = 11.0f * c_scale;
                        g_creative_inv.search_rect = {sbx, sby, sbw, sbh};
                        std::string disp = g_creative_inv.search_text;
                        float st_y = std::floor(sby + (sbh - 8.0f * ctxt) * 0.5f);
                        g_ui.draw_string(disp, sbx + 2.0f * c_scale, st_y, ctxt, 1.0f, 1.0f, 1.0f, 1.0f, true);
                        if (((mc_plat::ticks_ms() / 350ULL) & 1ULL) == 0ULL) {
                            float car_x = sbx + 2.0f * c_scale + g_ui.text_width(disp, ctxt);
                            g_ui.draw_rect(std::floor(car_x), sby + 1.0f * c_scale, std::max(1.0f, std::floor(c_scale * 0.7f)), sbh - 2.0f * c_scale, 1.0f, 1.0f, 1.0f, 1.0f);
                        }
                    } else {
                        g_ui.draw_string(kTabNames[g_creative_inv.active_tab], cx + 8.0f * c_scale, cy + 6.0f * c_scale, ctxt, 0.25f, 0.25f, 0.25f, 1.0f, false);
                    }
                    // Build filtered item list & 9x5 grid
                    auto list = g_creative_inv.get_visible_list(g_item_names, get_item_zh);
                    int total_rows = ((int)list.size() + 8) / 9;
                    g_creative_inv.max_scroll_row = std::max(0, total_rows - 5);
                    g_creative_inv.scroll_row = std::clamp(g_creative_inv.scroll_row, 0, g_creative_inv.max_scroll_row);
                    int start_idx = g_creative_inv.scroll_row * 9;
                    int cnt_vis = std::clamp((int)list.size() - start_idx, 0, 45);
                    g_creative_inv.grid_count = cnt_vis;
                    for (int i = 0; i < cnt_vis; i++) {
                        int r = i / 9, c = i % 9;
                        int iid = list[start_idx + i];
                        float ix = std::floor(cx + (9.0f + (float)c * 18.0f) * c_scale);
                        float iy = std::floor(cy + (18.0f + (float)r * 18.0f) * c_scale);
                        float isz = 16.0f * c_scale;
                        g_creative_inv.grid_rects[i] = {ix - c_scale, iy - c_scale, 18.0f * c_scale, 18.0f * c_scale};
                        g_creative_inv.grid_item_ids[i] = iid;
                        draw_item_icon(ix, iy, isz, iid, 1);
                        if (g_creative_inv.grid_rects[i].hit(hx, hy)) {
                            g_ui.draw_rect(ix, iy, isz, isz, 1.0f, 1.0f, 1.0f, 0.45f);
                            if (g_cursor_item.id == 0) { hovered_item.id = iid; hovered_item.count = 1; }
                        }
                    }
                    // Scrollbar (175, 18, 12x112)
                    float stx = cx + 175.0f * c_scale, sty = cy + 18.0f * c_scale, stw = 12.0f * c_scale, sth = 112.0f * c_scale;
                    g_creative_inv.scroll_track = {stx, sty, stw, sth};
                    float sfrac = (g_creative_inv.max_scroll_row > 0) ? ((float)g_creative_inv.scroll_row / (float)g_creative_inv.max_scroll_row) : 0.0f;
                    float thumb_y = sty + sfrac * (sth - 15.0f * c_scale);
                    GLuint sc_tex = (g_creative_inv.max_scroll_row > 0) ? g_tex_cr_scroller : g_tex_cr_scroller_dis;
                    if (sc_tex) g_ui.draw_single_texture(sc_tex, stx, thumb_y, stw, 15.0f * c_scale, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    // Hotbar at bottom (9, 112)
                    for (int c = 0; c < 9; c++) {
                        draw_slot(cx, cy, 36 + c, 0, 9 + c * 18, 112, g_client.player_slots[36 + c]);
                    }
                }
            } else if (cur_cid == 0 && g_tex_inventory) {
                // Authentic Vanilla 26.2 Survival Inventory (176x166)
                float w = 176.0f * gui_scale;
                float h = 166.0f * gui_scale;
                float wx = get_panel_wx(w);
                float wy = std::floor((g_win_h - h) * 0.5f);
                rb_anchor_wx = wx; rb_anchor_wy = wy;
                g_inv_panel_rect = {wx, wy, w, h};
                g_ui.draw_single_texture(g_tex_inventory, wx, wy, w, h,
                                         0.0f, 0.0f, 176.0f / 256.0f, 166.0f / 256.0f,
                                         1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                g_ui.draw_string((const char*)u8"合成", wx + 97.0f * gui_scale, wy + 6.0f * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);

                // Live 3D Player Portrait inside the black box (26, 8) .. (75, 78)
                float px_l = wx + 26.0f * gui_scale;
                float py_t = wy + 8.0f * gui_scale;
                float pw_b = 49.0f * gui_scale;
                float ph_b = 70.0f * gui_scale;
                g_ui.flush(g_win_w, g_win_h);
                {
                    Entity pe;
                    pe.id = g_client.entityId.load();
                    pe.is_player = true;
                    pe.render_x = 0.0; pe.render_y = 0.0; pe.render_z = 0.0;
                    float rel_x = (px_l + pw_b * 0.5f) - hx;
                    float rel_y = (py_t + ph_b * 0.28f) - hy;
                    float norm_x = std::clamp(std::atan(rel_x / 40.0f), -1.0f, 1.0f);
                    float norm_y = std::clamp(std::atan(rel_y / 40.0f), -1.0f, 1.0f);
                    if (g_mouse_cur_x <= 1 && g_mouse_cur_y <= 1) {
                        pe.body_yaw = -16.0f;
                        pe.render_head_yaw = -24.0f;
                        pe.render_pitch = 26.0f;
                    } else {
                        // In EntityRenderer::render_humanoid, body_yaw=0 faces forward toward the camera at z=+3.88
                        pe.body_yaw = norm_x * 20.0f;
                        pe.render_head_yaw = norm_x * 40.0f;
                        pe.render_pitch = -norm_y * 22.0f;
                    }
                    pe.age = (float)(mc_plat::ticks_ms() % 100000) * 0.001f;
                    int hs = 36 + g_player.selected_slot;
                    if (hs >= 0 && hs < (int)g_client.player_slots.size()) pe.main_hand = g_client.player_slots[hs];
                    pe.off_hand = g_client.player_slots[45];
                    pe.armor[0] = g_client.player_slots[8];
                    pe.armor[1] = g_client.player_slots[7];
                    pe.armor[2] = g_client.player_slots[6];
                    pe.armor[3] = g_client.player_slots[5];
                    {
                        std::lock_guard<std::mutex> sl(g_client.skinsMtx);
                        if (g_client.player_skins.size() == 1) {
                            const auto& ps = g_client.player_skins.begin()->second;
                            pe.skin_url = ps.url;
                            pe.is_slim = ps.is_slim;
                        }
                    }
                    int gl_vx = (int)std::floor(px_l);
                    int gl_vy = g_win_h - (int)std::floor(py_t + ph_b);
                    g_entity_renderer.render_player_portrait(
                        gl_vx, gl_vy, (int)std::floor(pw_b), (int)std::floor(ph_b),
                        g_win_w, g_win_h, pe, g_mesher.terrain_tex, g_item_uv, g_blockdata,
                        g_item_to_state, g_item_names, &g_skin_mgr);
                }

                // 2x2 Crafting grid & output
                draw_slot(wx, wy, 1, 0, 98, 18, g_client.player_slots[1]);
                draw_slot(wx, wy, 2, 0, 116, 18, g_client.player_slots[2]);
                draw_slot(wx, wy, 3, 0, 98, 36, g_client.player_slots[3]);
                draw_slot(wx, wy, 4, 0, 116, 36, g_client.player_slots[4]);
                draw_slot(wx, wy, 0, 0, 154, 28, g_client.player_slots[0]);

                // Armor slots 5..8 + offhand 45 with Vanilla empty slot silhouettes
                draw_slot(wx, wy, 5, 0, 8, 8, g_client.player_slots[5], g_tex_slot_helmet);
                draw_slot(wx, wy, 6, 0, 8, 26, g_client.player_slots[6], g_tex_slot_chestplate);
                draw_slot(wx, wy, 7, 0, 8, 44, g_client.player_slots[7], g_tex_slot_leggings);
                draw_slot(wx, wy, 8, 0, 8, 62, g_client.player_slots[8], g_tex_slot_boots);
                draw_slot(wx, wy, 45, 0, 77, 62, g_client.player_slots[45], g_tex_slot_shield);

                // Recipe Book button (104, 61, 20x18)
                if (g_tex_recipe_book) {
                    float rbx = std::floor(wx + 104.0f * gui_scale);
                    float rby = std::floor(wy + 61.0f * gui_scale);
                    float rbw = 20.0f * gui_scale, rbh = 18.0f * gui_scale;
                    g_recipe_book.toggle_btn = {rbx, rby, rbw, rbh};
                    bool rb_hov = (hx >= rbx && hx < rbx + rbw && hy >= rby && hy < rby + rbh);
                    g_ui.draw_single_texture((rb_hov && g_tex_recipe_book_hl) ? g_tex_recipe_book_hl : g_tex_recipe_book,
                                             rbx, rby, rbw, rbh, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    if (rb_hov) custom_tooltip = g_recipe_book.open ? (const char*)u8"关闭配方书" : (const char*)u8"打开配方书";
                }

                draw_player_inv_grid(wx, wy, 0, 9, 36, 84, 142);
            } else if (is_crafting && g_tex_crafting) {
                // Authentic Vanilla 26.2 Crafting Table (176x166)
                float w = 176.0f * gui_scale;
                float h = 166.0f * gui_scale;
                float wx = get_panel_wx(w);
                float wy = std::floor((g_win_h - h) * 0.5f);
                rb_anchor_wx = wx; rb_anchor_wy = wy;
                g_inv_panel_rect = {wx, wy, w, h};
                g_ui.draw_single_texture(g_tex_crafting, wx, wy, w, h,
                                         0.0f, 0.0f, 176.0f / 256.0f, 166.0f / 256.0f,
                                         1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                g_ui.draw_string((const char*)u8"工作台", wx + 28.0f * gui_scale, wy + 6.0f * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);
                g_ui.draw_string((const char*)u8"物品栏", wx + 8.0f * gui_scale, wy + 72.0f * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);

                for (int r = 0; r < 3; r++) {
                    for (int c = 0; c < 3; c++) {
                        int slot = 1 + r * 3 + c;
                        SlotItem it = (slot < total_cslots) ? g_client.open_container_slots[slot] : SlotItem{};
                        draw_slot(wx, wy, slot, cur_cid, 30 + c * 18, 17 + r * 18, it);
                    }
                }
                SlotItem res_it = (total_cslots > 0) ? g_client.open_container_slots[0] : SlotItem{};
                draw_slot(wx, wy, 0, cur_cid, 124, 35, res_it);
                if (g_tex_recipe_book) {
                    float rbx = std::floor(wx + 5.0f * gui_scale);
                    float rby = std::floor(wy + 35.0f * gui_scale);
                    float rbw = 20.0f * gui_scale, rbh = 18.0f * gui_scale;
                    g_recipe_book.toggle_btn = {rbx, rby, rbw, rbh};
                    bool rb_hov = (hx >= rbx && hx < rbx + rbw && hy >= rby && hy < rby + rbh);
                    g_ui.draw_single_texture((rb_hov && g_tex_recipe_book_hl) ? g_tex_recipe_book_hl : g_tex_recipe_book,
                                             rbx, rby, rbw, rbh, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    if (rb_hov) custom_tooltip = g_recipe_book.open ? (const char*)u8"关闭配方书" : (const char*)u8"打开配方书";
                }
                draw_player_inv_grid(wx, wy, cur_cid, 10, 37, 84, 142);
            } else if (is_furnace && g_tex_furnace) {
                // Authentic Vanilla 26.2 Furnace / Blast Furnace / Smoker (176x166)
                GLuint bg_tex = g_tex_furnace;
                const char* def_title = (const char*)u8"熔炉";
                if (ctype == mc_proto::menu_type::BLAST_FURNACE && g_tex_blast_furnace) {
                    bg_tex = g_tex_blast_furnace;
                    def_title = (const char*)u8"高炉";
                } else if (ctype == mc_proto::menu_type::SMOKER && g_tex_smoker) {
                    bg_tex = g_tex_smoker;
                    def_title = (const char*)u8"烟熏炉";
                }
                float w = 176.0f * gui_scale;
                float h = 166.0f * gui_scale;
                float wx = get_panel_wx(w);
                float wy = std::floor((g_win_h - h) * 0.5f);
                rb_anchor_wx = wx; rb_anchor_wy = wy;
                g_inv_panel_rect = {wx, wy, w, h};
                g_ui.draw_single_texture(bg_tex, wx, wy, w, h,
                                         0.0f, 0.0f, 176.0f / 256.0f, 166.0f / 256.0f,
                                         1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                std::string ftitle = !g_client.open_container_title.empty() ? g_client.open_container_title : def_title;
                float ftw = g_ui.text_width(ftitle, txt_sc);
                g_ui.draw_string(ftitle, std::floor(wx + (w - ftw) * 0.5f), wy + 6.0f * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);
                g_ui.draw_string((const char*)u8"物品栏", wx + 8.0f * gui_scale, wy + 72.0f * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);

                // Animated flame (lit_progress 14x14 at 56,36, grows bottom-up)
                int lit_t = g_client.container_prop_lit_time.load();
                int lit_d = g_client.container_prop_lit_duration.load();
                if (lit_t > 0 && g_tex_furnace_lit) {
                    if (lit_d <= 0) lit_d = 200;
                    float frac = std::clamp((float)lit_t / (float)lit_d, 0.0f, 1.0f);
                    float fh_px = std::ceil(frac * 13.0f) + 1.0f;
                    fh_px = std::min(14.0f, fh_px);
                    float v0 = (14.0f - fh_px) / 14.0f;
                    g_ui.draw_single_texture(g_tex_furnace_lit,
                                             wx + 56.0f * gui_scale,
                                             wy + (36.0f + 14.0f - fh_px) * gui_scale,
                                             14.0f * gui_scale,
                                             fh_px * gui_scale,
                                             0.0f, v0, 1.0f, 1.0f,
                                             1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                }

                // Animated cooking progress arrow (burn_progress 24x16 at 79,34, grows left-to-right)
                int cook_t = g_client.container_prop_cook_time.load();
                int cook_tot = std::max(1, g_client.container_prop_cook_total.load());
                if (cook_t > 0 && g_tex_furnace_burn) {
                    float frac = std::clamp((float)cook_t / (float)cook_tot, 0.0f, 1.0f);
                    float aw_px = std::ceil(frac * 24.0f);
                    g_ui.draw_single_texture(g_tex_furnace_burn,
                                             wx + 79.0f * gui_scale,
                                             wy + 34.0f * gui_scale,
                                             aw_px * gui_scale,
                                             16.0f * gui_scale,
                                             0.0f, 0.0f, aw_px / 24.0f, 1.0f,
                                             1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                }

                SlotItem s0 = (total_cslots > 0) ? g_client.open_container_slots[0] : SlotItem{};
                SlotItem s1 = (total_cslots > 1) ? g_client.open_container_slots[1] : SlotItem{};
                SlotItem s2 = (total_cslots > 2) ? g_client.open_container_slots[2] : SlotItem{};
                draw_slot(wx, wy, 0, cur_cid, 56, 17, s0);
                draw_slot(wx, wy, 1, cur_cid, 56, 53, s1);
                draw_slot(wx, wy, 2, cur_cid, 116, 35, s2);
                if (g_tex_recipe_book) {
                    float rbx = std::floor(wx + 20.0f * gui_scale);
                    float rby = std::floor(wy + 35.0f * gui_scale);
                    float rbw = 20.0f * gui_scale, rbh = 18.0f * gui_scale;
                    g_recipe_book.toggle_btn = {rbx, rby, rbw, rbh};
                    bool rb_hov = (hx >= rbx && hx < rbx + rbw && hy >= rby && hy < rby + rbh);
                    g_ui.draw_single_texture((rb_hov && g_tex_recipe_book_hl) ? g_tex_recipe_book_hl : g_tex_recipe_book,
                                             rbx, rby, rbw, rbh, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    if (rb_hov) custom_tooltip = g_recipe_book.open ? (const char*)u8"关闭配方书" : (const char*)u8"打开配方书";
                }
                draw_player_inv_grid(wx, wy, cur_cid, 3, 30, 84, 142);
            } else if (is_chest && g_tex_generic_54) {
                // Authentic Vanilla 26.2 Chest / Double Chest / Shulker (generic_54.png sliced top + bottom)
                int rows = std::clamp(chest_row_cnt, 1, 6);
                int top_h_px = rows * 18 + 17;
                int bot_h_px = 96; // 222 - 126
                float w = 176.0f * gui_scale;
                float h = (float)(top_h_px + bot_h_px) * gui_scale;
                float wx = std::floor((g_win_w - w) * 0.5f);
                float wy = std::floor((g_win_h - h) * 0.5f);
                g_inv_panel_rect = {wx, wy, w, h};
                g_ui.draw_single_texture(g_tex_generic_54, wx, wy, w, (float)top_h_px * gui_scale,
                                         0.0f, 0.0f, 176.0f / 256.0f, (float)top_h_px / 256.0f,
                                         1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                g_ui.draw_single_texture(g_tex_generic_54, wx, wy + (float)top_h_px * gui_scale, w, (float)bot_h_px * gui_scale,
                                         0.0f, 126.0f / 256.0f, 176.0f / 256.0f, 222.0f / 256.0f,
                                         1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);

                std::string ctitle = !g_client.open_container_title.empty()
                    ? g_client.open_container_title
                    : (rows >= 6 ? (const char*)u8"大箱子" : (const char*)u8"箱子");
                g_ui.draw_string(ctitle, wx + 8.0f * gui_scale, wy + 6.0f * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);
                g_ui.draw_string((const char*)u8"物品栏", wx + 8.0f * gui_scale, wy + (float)(rows * 18 + 19) * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);

                for (int r = 0; r < rows; r++) {
                    for (int c = 0; c < 9; c++) {
                        int slot = r * 9 + c;
                        SlotItem it = (slot < total_cslots) ? g_client.open_container_slots[slot] : SlotItem{};
                        draw_slot(wx, wy, slot, cur_cid, 8 + c * 18, 18 + r * 18, it);
                    }
                }
                int p_off = rows * 9;
                draw_player_inv_grid(wx, wy, cur_cid, p_off, p_off + 27, rows * 18 + 31, rows * 18 + 89);
            } else {
                // Clean Vanilla-style grey beveled panel fallback for less common containers (dispenser/hopper/etc.)
                int c_rows = (top_slots > 0) ? ((top_slots + 8) / 9) : 0;
                float w = 176.0f * gui_scale;
                float h = (float)(114 + std::max(0, c_rows) * 18) * gui_scale;
                float wx = std::floor((g_win_w - w) * 0.5f);
                float wy = std::floor((g_win_h - h) * 0.5f);
                g_inv_panel_rect = {wx, wy, w, h};
                g_ui.draw_rect(wx, wy, w, h, 0.776f, 0.776f, 0.776f, 1.0f);
                g_ui.draw_rect(wx, wy, w, gui_scale, 1.0f, 1.0f, 1.0f, 1.0f);
                g_ui.draw_rect(wx, wy, gui_scale, h, 1.0f, 1.0f, 1.0f, 1.0f);
                g_ui.draw_rect(wx, wy + h - gui_scale, w, gui_scale, 0.33f, 0.33f, 0.33f, 1.0f);
                g_ui.draw_rect(wx + w - gui_scale, wy, gui_scale, h, 0.33f, 0.33f, 0.33f, 1.0f);
                std::string gtitle = (cur_cid > 0 && !g_client.open_container_title.empty()) ? g_client.open_container_title : (const char*)u8"容器";
                g_ui.draw_string(gtitle, wx + 8.0f * gui_scale, wy + 6.0f * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);
                g_ui.draw_string((const char*)u8"物品栏", wx + 8.0f * gui_scale, wy + (float)(c_rows * 18 + 19) * gui_scale, txt_sc, 0.25f, 0.25f, 0.25f, 1.0f, false);
                auto draw_bevel_slot = [&](int slot_id, int cid, int rx, int ry, const SlotItem& it) {
                    float bx = std::floor(wx + (float)(rx - 1) * gui_scale);
                    float by = std::floor(wy + (float)(ry - 1) * gui_scale);
                    float bsz = 18.0f * gui_scale;
                    g_ui.draw_rect(bx, by, bsz, bsz, 0.545f, 0.545f, 0.545f, 1.0f);
                    g_ui.draw_rect(bx, by, bsz - gui_scale, gui_scale, 0.215f, 0.215f, 0.215f, 1.0f);
                    g_ui.draw_rect(bx, by, gui_scale, bsz - gui_scale, 0.215f, 0.215f, 0.215f, 1.0f);
                    g_ui.draw_rect(bx + gui_scale, by + bsz - gui_scale, bsz - gui_scale, gui_scale, 1.0f, 1.0f, 1.0f, 1.0f);
                    g_ui.draw_rect(bx + bsz - gui_scale, by + gui_scale, gui_scale, bsz - gui_scale, 1.0f, 1.0f, 1.0f, 1.0f);
                    draw_slot(wx, wy, slot_id, cid, rx, ry, it);
                };
                for (int i = 0; i < top_slots; i++) {
                    int r = i / 9, c = i % 9;
                    SlotItem it = (i < total_cslots) ? g_client.open_container_slots[i] : SlotItem{};
                    draw_bevel_slot(i, cur_cid, 8 + c * 18, 18 + r * 18, it);
                }
                int base = top_slots;
                for (int r = 0; r < 3; r++) {
                    for (int c = 0; c < 9; c++) {
                        int s = (cur_cid == 0) ? (9 + r * 9 + c) : (base + r * 9 + c);
                        SlotItem it = (cur_cid == 0) ? g_client.player_slots[s] : ((s < total_cslots) ? g_client.open_container_slots[s] : SlotItem{});
                        draw_bevel_slot(s, cur_cid, 8 + c * 18, c_rows * 18 + 31 + r * 18, it);
                    }
                }
                for (int c = 0; c < 9; c++) {
                    int s = (cur_cid == 0) ? (36 + c) : (base + 27 + c);
                    SlotItem it = (cur_cid == 0) ? g_client.player_slots[s] : ((s < total_cslots) ? g_client.open_container_slots[s] : SlotItem{});
                    draw_bevel_slot(s, cur_cid, 8 + c * 18, c_rows * 18 + 89, it);
                }
            }

            // Authentic Vanilla 26.2 Recipe Book panel (147x166) flush to left of Inventory / Crafting Table / Furnace
            if (rb_showing && g_tex_rb_bg) {
                float rb_w = 147.0f * gui_scale;
                float rb_h = 166.0f * gui_scale;
                float rb_x = std::floor(rb_anchor_wx - 150.0f * gui_scale);
                float rb_y = rb_anchor_wy;
                g_recipe_book.panel_rect = {rb_x, rb_y, rb_w, rb_h};

                // Count available items (player inventory + items currently sitting in crafting/furnace input grid)
                std::unordered_map<int, int> inv_counts;
                auto add_cnt = [&](const SlotItem& it) {
                    if (it.id > 0 && it.count > 0) inv_counts[it.id] += it.count;
                };
                if (cur_cid == 0) {
                    for (int s = 1; s <= 4 && s < (int)g_client.player_slots.size(); s++) add_cnt(g_client.player_slots[s]);
                    for (int s = 9; s < 45 && s < (int)g_client.player_slots.size(); s++) add_cnt(g_client.player_slots[s]);
                } else {
                    if (is_crafting) {
                        for (int s = 1; s <= 9 && s < total_cslots; s++) add_cnt(g_client.open_container_slots[s]);
                    } else if (is_furnace && total_cslots > 0) {
                        add_cnt(g_client.open_container_slots[0]);
                    }
                    for (int s = top_slots; s < top_slots + 36 && s < total_cslots; s++) add_cnt(g_client.open_container_slots[s]);
                }

                static std::vector<RecipeGroup> s_filtered_groups;
                g_recipe_book.build_filtered_groups(rb_mode, inv_counts, g_item_names, get_item_zh, s_filtered_groups);

                // Left protruding category tabs
                const bool is_furn_rb = (rb_mode >= 2);
                static const char* kCraftTabIcons[5] = {"compass", "iron_axe", "bricks", "lava_bucket", "redstone"};
                static const char* kCraftTabNames[5] = {(const char*)u8"全部", (const char*)u8"装备", (const char*)u8"建筑", (const char*)u8"杂项", (const char*)u8"红石"};
                static const char* kFurnTabIcons[4]  = {"compass", "porkchop", "stone", "lava_bucket"};
                static const char* kFurnTabNames[4]  = {(const char*)u8"全部", (const char*)u8"食物", (const char*)u8"方块", (const char*)u8"杂项"};
                int ntabs = is_furn_rb ? 4 : 5;
                g_recipe_book.tab_count = ntabs;
                for (int t = 0; t < ntabs; t++) {
                    bool sel = (g_recipe_book.active_tab == t);
                    float tw = 35.0f * gui_scale;
                    float th = 27.0f * gui_scale;
                    float tx = std::floor(rb_x - (sel ? 32.0f : 30.0f) * gui_scale);
                    float ty = std::floor(rb_y + (3.0f + (float)t * 27.0f) * gui_scale);
                    g_recipe_book.tab_rects[t] = {tx, ty, tw, th};
                    GLuint tab_tex = (sel && g_tex_rb_tab_sel) ? g_tex_rb_tab_sel : g_tex_rb_tab;
                    if (tab_tex) {
                        g_ui.draw_single_texture(tab_tex, tx, ty, tw, th, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    }
                    int tiid = lookup_item_id(is_furn_rb ? kFurnTabIcons[t] : kCraftTabIcons[t]);
                    if (tiid > 0) {
                        draw_item_icon(tx + (sel ? 9.0f : 10.0f) * gui_scale, ty + 5.0f * gui_scale, 16.0f * gui_scale, tiid, 1);
                    }
                    if (g_recipe_book.tab_rects[t].hit(hx, hy) && g_cursor_item.id == 0) {
                        custom_tooltip = is_furn_rb ? kFurnTabNames[t] : kCraftTabNames[t];
                    }
                }

                // Main Recipe Book Panel Background (147x166)
                g_ui.draw_single_texture(g_tex_rb_bg, rb_x, rb_y, rb_w, rb_h,
                                         0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);

                // Search input box (25, 13, 81x14)
                float sbx = std::floor(rb_x + 25.0f * gui_scale);
                float sby = std::floor(rb_y + 13.0f * gui_scale);
                float sbw = 81.0f * gui_scale;
                float sbh = 14.0f * gui_scale;
                g_recipe_book.search_rect = {sbx, sby, sbw, sbh};
                float bdr_s = std::max(1.0f, std::floor(gui_scale));
                float bc_s = g_recipe_book.search_focused ? 1.0f : 0.627f;
                g_ui.draw_rect(sbx, sby, sbw, sbh, bc_s, bc_s, bc_s, 1.0f);
                g_ui.draw_rect(sbx + bdr_s, sby + bdr_s, sbw - bdr_s * 2.0f, sbh - bdr_s * 2.0f, 0.0f, 0.0f, 0.0f, 1.0f);

                float rb_txt_sc = gui_scale;
                float rb_txt_h = 8.0f * rb_txt_sc;
                float st_y = std::floor(sby + (sbh - rb_txt_h) * 0.5f);
                if (g_recipe_book.search_text.empty() && !g_recipe_book.search_focused) {
                    g_ui.draw_string((const char*)u8"搜索...", sbx + 3.0f * gui_scale, st_y, rb_txt_sc, 0.55f, 0.55f, 0.55f, 1.0f, true);
                } else {
                    std::string disp = g_recipe_book.search_text;
                    float max_tw = sbw - 8.0f * gui_scale;
                    size_t cut = 0;
                    while (cut < disp.size() && g_ui.text_width(disp.substr(cut), rb_txt_sc) > max_tw) {
                        cut++;
                        while (cut < disp.size() && (((unsigned char)disp[cut] & 0xC0) == 0x80)) cut++;
                    }
                    if (cut > 0 && cut < disp.size()) disp = disp.substr(cut);
                    g_ui.draw_string(disp, sbx + 3.0f * gui_scale, st_y, rb_txt_sc, 1.0f, 1.0f, 1.0f, 1.0f, true);
                    if (g_recipe_book.search_focused && ((mc_plat::ticks_ms() / 350ULL) & 1ULL) == 0ULL) {
                        float cx_s = sbx + 3.0f * gui_scale + g_ui.text_width(disp, rb_txt_sc);
                        g_ui.draw_rect(std::floor(cx_s), sby + 2.5f * gui_scale, std::max(1.0f, std::floor(gui_scale * 0.7f)), sbh - 5.0f * gui_scale, 0.95f, 0.95f, 0.95f, 1.0f);
                    }
                }

                // Craftable-Only Filter toggle button (110, 12, 26x16)
                float fx = std::floor(rb_x + 110.0f * gui_scale);
                float fy = std::floor(rb_y + 12.0f * gui_scale);
                float fw = 26.0f * gui_scale;
                float fh = 16.0f * gui_scale;
                g_recipe_book.filter_rect = {fx, fy, fw, fh};
                bool f_hov = g_recipe_book.filter_rect.hit(hx, hy);
                GLuint f_tex = 0;
                if (is_furn_rb) {
                    if (g_recipe_book.craftable_only) f_tex = f_hov ? g_tex_rb_furn_filter_on_hl : g_tex_rb_furn_filter_on;
                    else f_tex = f_hov ? g_tex_rb_furn_filter_off_hl : g_tex_rb_furn_filter_off;
                } else {
                    if (g_recipe_book.craftable_only) f_tex = f_hov ? g_tex_rb_filter_on_hl : g_tex_rb_filter_on;
                    else f_tex = f_hov ? g_tex_rb_filter_off_hl : g_tex_rb_filter_off;
                }
                if (f_tex) {
                    g_ui.draw_single_texture(f_tex, fx, fy, fw, fh, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                }
                if (f_hov && g_cursor_item.id == 0) {
                    custom_tooltip = g_recipe_book.craftable_only
                        ? (is_furn_rb ? (const char*)u8"仅显示可烧炼" : (const char*)u8"仅显示可合成")
                        : (const char*)u8"显示全部";
                }

                // 5x4 Recipe Grid (20 grouped slots per page)
                int start_i = g_recipe_book.page * 20;
                int vis_n = std::clamp((int)s_filtered_groups.size() - start_i, 0, 20);
                g_recipe_book.visible_slot_count = vis_n;
                uint64_t cycle_tick = mc_plat::ticks_ms() / 1200ULL;
                for (int i = 0; i < vis_n; i++) {
                    const RecipeGroup& grp = s_filtered_groups[start_i + i];
                    bool can_c = grp.any_craftable;
                    bool is_multi = (grp.members.size() > 1);
                    std::vector<int> cycle_list;
                    if (can_c) {
                        for (int mi : grp.members) {
                            if (g_recipe_book.can_craft(g_recipe_book.recipes[mi], inv_counts)) cycle_list.push_back(mi);
                        }
                    }
                    if (cycle_list.empty()) cycle_list = grp.members;
                    int r_idx = cycle_list[(size_t)(cycle_tick % cycle_list.size())];
                    const RecipeEntry& rec = g_recipe_book.recipes[r_idx];
                    int col = i % 5;
                    int row = i / 5;
                    float rx = std::floor(rb_x + (11.0f + (float)col * 25.0f) * gui_scale);
                    float ry = std::floor(rb_y + (31.0f + (float)row * 25.0f) * gui_scale);
                    float rsz = 25.0f * gui_scale;
                    g_recipe_book.slot_rects[i] = {rx, ry, rsz, rsz};
                    g_recipe_book.slot_groups[i] = grp;
                    g_recipe_book.slot_recipe_idx[i] = r_idx;
                    g_recipe_book.slot_craftable[i] = can_c;

                    GLuint stex = is_multi
                        ? (can_c ? g_tex_rb_slot_many_ok : g_tex_rb_slot_many_no)
                        : (can_c ? g_tex_rb_slot_ok : g_tex_rb_slot_no);
                    if (!stex) stex = can_c ? g_tex_rb_slot_ok : g_tex_rb_slot_no;
                    if (stex) {
                        g_ui.draw_single_texture(stex, rx, ry, rsz, rsz, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    }
                    draw_item_icon(rx + 4.0f * gui_scale, ry + 4.0f * gui_scale, 16.0f * gui_scale, (int)rec.result_id, (int)rec.result_count);
                    if (!g_recipe_book.overlay_open && g_recipe_book.slot_rects[i].hit(hx, hy)) {
                        g_ui.draw_rect(rx + 2.0f * gui_scale, ry + 2.0f * gui_scale, rsz - 4.0f * gui_scale, rsz - 4.0f * gui_scale, 1.0f, 1.0f, 1.0f, 0.35f);
                        hovered_recipe_idx = r_idx;
                        hovered_recipe_ok = can_c;
                        hovered_group_count = (int)grp.members.size();
                    }
                }

                // Right-click variant picker floating overlay
                if (g_recipe_book.overlay_open && !g_recipe_book.overlay_recipes.empty()) {
                    int n_ov = (int)g_recipe_book.overlay_recipes.size();
                    int cols = std::min(4, std::max(1, n_ov));
                    int rows = (n_ov + cols - 1) / cols;
                    float cell = 24.0f * gui_scale;
                    float pad = 4.0f * gui_scale;
                    float ow = cols * cell + pad * 2.0f;
                    float oh = rows * cell + pad * 2.0f;
                    float ox = std::clamp(g_recipe_book.overlay_anchor_x, 4.0f, std::max(4.0f, (float)g_win_w - ow - 4.0f));
                    float oy = std::clamp(g_recipe_book.overlay_anchor_y, 4.0f, std::max(4.0f, (float)g_win_h - oh - 4.0f));
                    g_recipe_book.overlay_rect = {ox, oy, ow, oh};
                    g_recipe_book.overlay_slot_rects.resize(n_ov);
                    g_ui.draw_rect(ox - gui_scale, oy - gui_scale, ow + gui_scale * 2.0f, oh + gui_scale * 2.0f, 0.05f, 0.05f, 0.05f, 0.85f);
                    if (g_tex_rb_overlay_bg) {
                        g_ui.draw_single_texture(g_tex_rb_overlay_bg, ox, oy, ow, oh, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    } else {
                        g_ui.draw_rect(ox, oy, ow, oh, 0.22f, 0.22f, 0.22f, 0.96f);
                    }
                    g_recipe_book.overlay_craftable.resize(n_ov);
                    for (int oi = 0; oi < n_ov; oi++) {
                        int ri = g_recipe_book.overlay_recipes[oi];
                        bool ok = (ri >= 0 && ri < (int)g_recipe_book.recipes.size()) && g_recipe_book.can_craft(g_recipe_book.recipes[ri], inv_counts);
                        g_recipe_book.overlay_craftable[oi] = ok;
                        int oc = oi % cols, orow = oi / cols;
                        float sx = std::floor(ox + pad + oc * cell);
                        float sy = std::floor(oy + pad + orow * cell);
                        g_recipe_book.overlay_slot_rects[oi] = {sx, sy, cell, cell};
                        GLuint ostex = ok ? g_tex_rb_slot_ok : g_tex_rb_slot_no;
                        if (ostex) g_ui.draw_single_texture(ostex, sx, sy, cell, cell, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                        if (ri >= 0 && ri < (int)g_recipe_book.recipes.size()) {
                            const RecipeEntry& orec = g_recipe_book.recipes[ri];
                            draw_item_icon(sx + 4.0f * gui_scale, sy + 4.0f * gui_scale, 16.0f * gui_scale, (int)orec.result_id, (int)orec.result_count);
                            if (g_recipe_book.overlay_slot_rects[oi].hit(hx, hy)) {
                                g_ui.draw_rect(sx + 2.0f * gui_scale, sy + 2.0f * gui_scale, cell - 4.0f * gui_scale, cell - 4.0f * gui_scale, 1.0f, 1.0f, 1.0f, 0.35f);
                                hovered_recipe_idx = ri;
                                hovered_recipe_ok = ok;
                                hovered_group_count = 1;
                            }
                        }
                    }
                }

                // Empty state hint when no matching recipes
                if (s_filtered_groups.empty()) {
                    std::string empty_msg = g_recipe_book.craftable_only ? (const char*)u8"没有可合成的配方" : (const char*)u8"未找到匹配配方";
                    float ew = g_ui.text_width(empty_msg, rb_txt_sc);
                    g_ui.draw_string(empty_msg, std::floor(rb_x + (rb_w - ew) * 0.5f), std::floor(rb_y + 76.0f * gui_scale), rb_txt_sc, 0.72f, 0.72f, 0.72f, 1.0f, true);
                }

                // Pagination arrows + page counter (1/N)
                if (g_recipe_book.total_pages > 1) {
                    float py = std::floor(rb_y + 137.0f * gui_scale);
                    float aw = 12.0f * gui_scale, ah = 17.0f * gui_scale;
                    if (g_recipe_book.page > 0) {
                        float px = std::floor(rb_x + 38.0f * gui_scale);
                        g_recipe_book.prev_rect = {px, py, aw, ah};
                        bool ph = g_recipe_book.prev_rect.hit(hx, hy);
                        GLuint pt = (ph && g_tex_rb_page_prev_hl) ? g_tex_rb_page_prev_hl : g_tex_rb_page_prev;
                        if (pt) g_ui.draw_single_texture(pt, px, py, aw, ah, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    }
                    if (g_recipe_book.page + 1 < g_recipe_book.total_pages) {
                        float nx = std::floor(rb_x + 93.0f * gui_scale);
                        g_recipe_book.next_rect = {nx, py, aw, ah};
                        bool nh = g_recipe_book.next_rect.hit(hx, hy);
                        GLuint nt = (nh && g_tex_rb_page_next_hl) ? g_tex_rb_page_next_hl : g_tex_rb_page_next;
                        if (nt) g_ui.draw_single_texture(nt, nx, py, aw, ah, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
                    }
                    std::string pg_txt = std::to_string(g_recipe_book.page + 1) + "/" + std::to_string(g_recipe_book.total_pages);
                    float pw_t = g_ui.text_width(pg_txt, rb_txt_sc);
                    g_ui.draw_string(pg_txt, std::floor(rb_x + (rb_w - pw_t) * 0.5f), std::floor(py + (ah - rb_txt_h) * 0.5f), rb_txt_sc, 1.0f, 1.0f, 1.0f, 1.0f, true);
                }
            }

            // Floating cursor item stack attached to mouse
            if (g_cursor_item.id > 0 && g_cursor_item.count > 0) {
                draw_item_icon(hx - 8.0f * gui_scale, hy - 8.0f * gui_scale, 16.0f * gui_scale, g_cursor_item.id, g_cursor_item.count);
            }

            // Authentic Vanilla 26.2 purple-bordered tooltip with localized Chinese item name
            auto draw_purple_tooltip = [&](const std::vector<std::string>& lines, float top_r, float top_g, float top_b) {
                if (lines.empty()) return;
                float tip_sc = gui_scale;
                float line_h = 10.0f * tip_sc;
                float max_w = 0.0f;
                for (const auto& ln : lines) max_w = std::max(max_w, g_ui.text_width(ln, tip_sc));
                float pad_x = 4.0f * std::max(1.0f, gui_scale * 0.5f);
                float pad_y = 3.0f * std::max(1.0f, gui_scale * 0.5f);
                float bw = max_w + pad_x * 2.0f;
                float bh = (float)lines.size() * line_h + pad_y * 2.0f - std::ceil(1.5f * tip_sc);
                float tx = std::clamp(hx + 12.0f, 6.0f, std::max(6.0f, (float)g_win_w - bw - 6.0f));
                float ty = std::clamp(hy - 12.0f - bh * 0.5f, 6.0f, std::max(6.0f, (float)g_win_h - bh - 6.0f));
                float bdr = std::max(1.0f, std::floor(gui_scale * 0.5f));
                g_ui.draw_rect(tx - bdr, ty, bw + bdr * 2.0f, bh, 0.063f, 0.0f, 0.063f, 0.94f);
                g_ui.draw_rect(tx, ty - bdr, bw, bh + bdr * 2.0f, 0.063f, 0.0f, 0.063f, 0.94f);
                g_ui.draw_rect(tx, ty, bw, bdr, 0.314f, 0.0f, 1.0f, 0.31f);
                g_ui.draw_rect(tx, ty + bh - bdr, bw, bdr, 0.157f, 0.0f, 0.498f, 0.31f);
                g_ui.draw_rect(tx, ty + bdr, bdr, bh - bdr * 2.0f, 0.235f, 0.0f, 0.75f, 0.31f);
                g_ui.draw_rect(tx + bw - bdr, ty + bdr, bdr, bh - bdr * 2.0f, 0.235f, 0.0f, 0.75f, 0.31f);
                for (size_t i = 0; i < lines.size(); i++) {
                    if (i == 0) g_ui.draw_string(lines[i], tx + pad_x, ty + pad_y, tip_sc, top_r, top_g, top_b, 1.0f, true);
                    else g_ui.draw_string(lines[i], tx + pad_x, ty + pad_y + (float)i * line_h, tip_sc, 0.72f, 0.72f, 0.72f, 1.0f, true);
                }
            };

            if (hovered_item.id > 0 && g_cursor_item.id == 0) {
                std::vector<std::string> lines = {get_item_zh(hovered_item.id)};
                if (g_advanced_tooltips && hovered_item.id < (int)g_item_names.size()) {
                    lines.push_back("minecraft:" + g_item_names[hovered_item.id]);
                }
                draw_purple_tooltip(lines, 1.0f, 1.0f, 1.0f);
            } else if (hovered_recipe_idx >= 0 && g_cursor_item.id == 0) {
                const RecipeEntry& rec = g_recipe_book.recipes[hovered_recipe_idx];
                std::vector<std::string> lines;
                std::string title = get_item_zh((int)rec.result_id);
                if (rec.result_count > 1) title += " ×" + std::to_string(rec.result_count);
                lines.push_back(title);
                std::unordered_map<int, int> need;
                for (int s = 0; s < 9; s++) {
                    if (!rec.slots[s].empty()) need[(int)rec.slots[s][0]]++;
                }
                for (const auto& kv : need) {
                    lines.push_back(get_item_zh(kv.first) + " ×" + std::to_string(kv.second));
                }
                if (hovered_recipe_ok) lines.push_back((const char*)u8"左键填入 1 组 · Shift+左键填满");
                else lines.push_back((const char*)u8"材料不足");
                if (g_advanced_tooltips && rec.result_id < g_item_names.size()) {
                    lines.push_back("minecraft:" + g_item_names[rec.result_id]);
                }
                if (!g_recipe_book.overlay_open && hovered_group_count > 1) {
                    lines.push_back(std::string((const char*)u8"右键查看同类变体 (") + std::to_string(hovered_group_count) + ")");
                }
                draw_purple_tooltip(lines, hovered_recipe_ok ? 1.0f : 1.0f, hovered_recipe_ok ? 1.0f : 0.65f, hovered_recipe_ok ? 1.0f : 0.65f);
            } else if (!custom_tooltip.empty() && g_cursor_item.id == 0) {
                draw_purple_tooltip({custom_tooltip}, 1.0f, 1.0f, 1.0f);
            }
            if (g_touch_mode) {
                draw_overlay_close_btn(g_ui, g_win_w, g_win_h, (float)g_mouse_cur_x, (float)g_mouse_cur_y);
            }
        }

}
