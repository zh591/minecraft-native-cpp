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
                    draw_item_icon(ix, iy, isz, item.id, item.count, item.damage, item.max_damage);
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
                draw_item_icon(hx - 8.0f * gui_scale, hy - 8.0f * gui_scale, 16.0f * gui_scale, g_cursor_item.id, g_cursor_item.count, g_cursor_item.damage, g_cursor_item.max_damage);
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
                int eff_max_dmg = hovered_item.max_damage;
                if (eff_max_dmg <= 0 && hovered_item.damage > 0 && hovered_item.id < (int)g_item_names.size()) {
                    eff_max_dmg = get_default_item_max_damage(g_item_names[hovered_item.id]);
                }
                if (hovered_item.damage > 0 && eff_max_dmg > 0) {
                    int rem_d = std::max(0, eff_max_dmg - hovered_item.damage);
                    lines.push_back(std::string((const char*)u8"耐久：") + std::to_string(rem_d) + " / " + std::to_string(eff_max_dmg));
                }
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
