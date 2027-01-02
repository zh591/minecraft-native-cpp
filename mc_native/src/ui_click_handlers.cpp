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

// UI click, recipe placement, inventory/container, menu, Meteor, and chat scroll handlers.

bool place_recipe_into_container(int recipe_idx, bool shift_max) {
    if (recipe_idx < 0 || recipe_idx >= (int)g_recipe_book.recipes.size()) return false;
    const RecipeEntry& rec = g_recipe_book.recipes[recipe_idx];

    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    int cid = g_client.open_container_id.load();
    int ctype = g_client.open_container_type.load();
    SlotItem* slots = (cid == 0) ? g_client.player_slots.data() : g_client.open_container_slots.data();
    int total_slots = (cid == 0) ? (int)g_client.player_slots.size() : (int)g_client.open_container_slots.size();
    int top_slots = (cid > 0 && total_slots >= 36) ? (total_slots - 36) : 0;
    bool is_crafting = (cid > 0 && (ctype == mc_proto::menu_type::CRAFTING || top_slots == 10));
    bool is_furnace = (cid > 0 && !is_crafting && (mc_proto::menu_type::is_furnace_menu(ctype) || top_slots == 3));
    if (cid == 0 && rec.kind != 0) return false;
    if (cid > 0 && is_crafting && rec.kind != 0 && rec.kind != 1) return false;
    if (cid > 0 && is_furnace && rec.kind < 2) return false;
    if (cid > 0 && !is_crafting && !is_furnace) return false;

    int inv_start = (cid == 0) ? 9 : top_slots;
    int inv_end = (cid == 0) ? 45 : (top_slots + 36);
    if (inv_end > total_slots) inv_end = total_slots;

    auto send_click = [&](int slot_idx, int button, int mode, const std::vector<std::pair<short, SlotItem>>& changed) {
        int sid = (cid == 0) ? g_client.player_state_id.load() : g_client.open_container_state_id.load();
        g_client.carried_item = g_cursor_item;
        if (cid > 0) g_client.sync_open_container_to_player_locked();
        g_client.send_container_click(cid, sid, slot_idx, button, mode, g_cursor_item, changed);
    };

    auto put_item_in_player_inv = [&](SlotItem it) -> std::vector<std::pair<short, SlotItem>> {
        std::vector<std::pair<short, SlotItem>> ch;
        for (int s = inv_start; s < inv_end && it.count > 0; s++) {
            if (slots[s].id == it.id && slots[s].count < 64) {
                int add = std::min(64 - slots[s].count, it.count);
                slots[s].count += add;
                it.count -= add;
                ch.push_back({(short)s, slots[s]});
            }
        }
        for (int s = inv_start; s < inv_end && it.count > 0; s++) {
            if (slots[s].id == 0 || slots[s].count == 0) {
                slots[s] = it;
                it.id = 0; it.count = 0;
                ch.push_back({(short)s, slots[s]});
                break;
            }
        }
        return ch;
    };

    // 1. If cursor holds an item, place it back into player inventory first
    if (g_cursor_item.id > 0 && g_cursor_item.count > 0) {
        for (int s = inv_start; s < inv_end && g_cursor_item.count > 0; s++) {
            if (slots[s].id == 0 || slots[s].count == 0) {
                slots[s] = g_cursor_item;
                g_cursor_item = {};
                send_click(s, 0, 0, {{(short)s, slots[s]}});
                break;
            }
        }
        if (g_cursor_item.id > 0 && g_cursor_item.count > 0) return false;
    }

    // 2. Clear existing items in the target crafting/furnace grid back into player inventory
    int grid_lo = (is_furnace ? 0 : 1);
    int grid_hi = (cid == 0 ? 4 : (is_crafting ? 9 : 0));
    for (int gs = grid_lo; gs <= grid_hi && gs < total_slots; gs++) {
        if (slots[gs].id > 0 && slots[gs].count > 0) {
            SlotItem old = slots[gs];
            auto ch = put_item_in_player_inv(old);
            if (!ch.empty()) {
                slots[gs] = {};
                ch.push_back({(short)gs, slots[gs]});
                send_click(gs, 0, 1, ch);
            }
        }
    }

    // 3. Map recipe ingredient slots -> target container slot indices
    struct Req { int target_slot; const std::vector<uint16_t>* allowed; };
    std::vector<Req> reqs;
    if (is_furnace) {
        if (!rec.slots[0].empty()) reqs.push_back({0, &rec.slots[0]});
    } else if (cid == 0) {
        int dst = 1;
        for (int s = 0; s < 9; s++) {
            if (rec.slots[s].empty()) continue;
            int tslot = rec.shapeless ? dst++ : (1 + (s / 3) * 2 + (s % 3));
            if (tslot >= 1 && tslot <= 4) reqs.push_back({tslot, &rec.slots[s]});
        }
    } else {
        for (int s = 0; s < 9; s++) {
            if (!rec.slots[s].empty()) reqs.push_back({1 + s, &rec.slots[s]});
        }
    }
    if (reqs.empty()) return false;

    // 4. Verify craftability with current inventory counts
    std::unordered_map<int, int> counts;
    for (int s = inv_start; s < inv_end; s++) {
        if (slots[s].id > 0 && slots[s].count > 0) counts[slots[s].id] += slots[s].count;
    }
    if (!g_recipe_book.can_craft(rec, counts)) return false;

    // Determine how many sets to place (1 for LMB, max up to 64 for Shift+LMB)
    int sets = 1;
    if (shift_max) {
        int try_max = 1;
        std::unordered_map<int, int> sim = counts;
        while (try_max < 64) {
            bool ok_round = true;
            for (const auto& rq : reqs) {
                bool found = false;
                for (uint16_t iid : *rq.allowed) {
                    if (sim[(int)iid] > 0) { sim[(int)iid]--; found = true; break; }
                }
                if (!found) { ok_round = false; break; }
            }
            if (!ok_round) break;
            try_max++;
        }
        // Account for the 1st set already counted when try_max starts at 1
        sets = std::max(1, try_max - 1);
    }

    auto find_src_slot = [&](const std::vector<uint16_t>& allowed) -> int {
        for (uint16_t iid : allowed) {
            for (int s = inv_start; s < inv_end; s++) {
                if (slots[s].id == (int)iid && slots[s].count > 0) return s;
            }
        }
        return -1;
    };

    // 5. Place ingredients into target slots via standard CONTAINER_CLICK pickup + place + return
    bool placed_any = false;
    for (int pass = 0; pass < sets; pass++) {
        for (const auto& rq : reqs) {
            int tslot = rq.target_slot;
            if (tslot < 0 || tslot >= total_slots) continue;
            if (slots[tslot].count >= 64) continue;
            int src = find_src_slot(*rq.allowed);
            if (src < 0) continue;
            if (slots[tslot].id != 0 && slots[tslot].id != slots[src].id) continue;

            // Pick up full stack from src
            SlotItem picked = slots[src];
            slots[src] = {};
            g_cursor_item = picked;
            send_click(src, 0, 0, {{(short)src, slots[src]}});

            // Place 1 item into target (right-click)
            if (slots[tslot].id == 0) {
                slots[tslot].id = g_cursor_item.id;
                slots[tslot].count = 1;
            } else {
                slots[tslot].count++;
            }
            g_cursor_item.count--;
            if (g_cursor_item.count <= 0) g_cursor_item = {};
            send_click(tslot, 1, 0, {{(short)tslot, slots[tslot]}});

            // Return remaining cursor stack to src
            if (g_cursor_item.id > 0 && g_cursor_item.count > 0) {
                slots[src] = g_cursor_item;
                g_cursor_item = {};
                send_click(src, 0, 0, {{(short)src, slots[src]}});
            }
            placed_any = true;
        }
    }
    return placed_any;
}

void submit_meteor_picker_queue() {
    if (g_meteor_picker.queue.empty()) return;
    g_meteor.picked_item_label = g_meteor_picker.build_summary_zh_from_queue();
    g_meteor.cmd_text = g_meteor_picker.build_get_command_from_queue();
    g_meteor_picker.queue.clear();
    g_meteor_picker.close_all();
    set_ime_enabled(false);
    if (!g_meteor.cmd_text.empty() && g_meteor.on_run_command) {
        g_meteor.on_run_command(g_meteor.cmd_text);
    }
}

void submit_meteor_picker_confirm() {
    int qty = g_meteor_picker.confirm_qty;
    if (!g_meteor_picker.confirm_qty_str.empty()) {
        try { qty = std::stoi(g_meteor_picker.confirm_qty_str); } catch (...) {}
    }
    qty = std::clamp(qty, 1, 9999);
    g_meteor_picker.add_or_update_queue(g_meteor_picker.confirm_item_id,
                                        g_meteor_picker.confirm_item_key,
                                        g_meteor_picker.confirm_item_zh,
                                        qty,
                                        g_meteor_picker.confirm_is_food_sat);
    submit_meteor_picker_queue();
}

bool handle_overlay_close_click(int mx, int my) {
                if (get_overlay_close_rect(g_win_w, g_win_h).contains((float)mx, (float)my)) {
                    if (g_meteor.gui_open) {
                        g_meteor.gui_open = false;
                        g_meteor.settings_mod_idx = -1;
                        g_meteor.search_focused = false;
                        g_meteor.cmd_focused = false;
                        g_meteor.bar_focus = 0;
                        g_meteor.binding_key = false;
                        g_meteor_picker.close_all();
                        set_ime_enabled(false);
                        if (!has_active_session() && !g_client.sync.has_spawned) {
                            g_menu_open = true;
                            lock_mouse(false);
                        } else {
                            lock_mouse(!g_chat_open && !g_menu_open && !g_inventory_open);
                        }
                    } else if (g_inventory_open) {
                        g_inventory_open = false;
                        g_recipe_book.search_focused = false;
                        set_ime_enabled(false);
                        int ocid = g_client.open_container_id.load();
                        g_client.send_close_container(ocid > 0 ? ocid : 0);
                        g_client.open_container_id = 0;
                        lock_mouse(true);
                    } else if (g_chat_open) {
                        g_chat_open = false;
                        g_chat_scroll_offset = 0;
                        g_chat_sug_popup_open = false;
                        set_ime_enabled(false);
                        lock_mouse(true);
                    }
                    return true;
                }
    return false;
}

void handle_death_screen_lbutton_down(int mx, int my) {
                DeathScreenRects R = get_death_screen_rects();
                float fmx = (float)mx, fmy = (float)my;
                if (g_death_screen.confirm_quit) {
                    if (g_test_death_flag || g_death_screen.confirm_elapsed_sec >= 1.0) {
                        if (rect_hit(fmx, fmy, R.btn_confirm_quit)) {
                            disconnect_to_title_screen();
                        } else if (rect_hit(fmx, fmy, R.btn_confirm_respawn)) {
                            g_death_screen.confirm_quit = false;
                            g_death_screen.confirm_elapsed_sec = 0.0;
                            if (!g_test_death_flag) g_client.send_respawn();
                        }
                    }
                    return;
                }
                if (g_test_death_flag || g_death_screen.elapsed_sec >= 1.0) {
                    if (rect_hit(fmx, fmy, R.btn_respawn)) {
                        if (!g_test_death_flag) g_client.send_respawn();
                    } else if (rect_hit(fmx, fmy, R.btn_title)) {
                        if (g_client.is_hardcore.load()) {
                            disconnect_to_title_screen();
                        } else {
                            g_death_screen.confirm_quit = true;
                            g_death_screen.confirm_elapsed_sec = 0.0;
                        }
                    }
                }
                return;
}

void handle_chat_lbutton_down(int mx, int my) {
                if (g_chat_sug_popup_open && g_chat_sug_vis_count > 0) {
                    if (g_mouse_cur_x >= g_chat_sug_box_x && g_mouse_cur_x <= g_chat_sug_box_x + g_chat_sug_box_w &&
                        g_mouse_cur_y >= g_chat_sug_box_y && g_mouse_cur_y <= g_chat_sug_box_y + g_chat_sug_box_h) {
                        int vi = (int)((g_mouse_cur_y - g_chat_sug_box_y) / g_chat_sug_row_h);
                        int idx = g_chat_sug_scroll + std::clamp(vi, 0, g_chat_sug_vis_count - 1);
                        apply_chat_suggestion(idx);
                        return;
                    }
                }
                float hud_s = get_gui_scale();
                float cs = (hud_s >= 4.0f) ? 3.0f : 2.0f;
                float px_h = 8.0f * cs;
                float bar_h = std::max(22.0f, px_h + 10.0f);
                float bar_x = 4.0f;
                float bar_y = (float)g_win_h - bar_h - 4.0f;
                float bar_w = (float)g_win_w - 8.0f;
                if ((float)mx >= bar_x && (float)mx <= bar_x + bar_w && (float)my >= bar_y && (float)my <= bar_y + bar_h) {
                    float rel = (float)mx - (bar_x + 6.0f);
                    size_t best_pos = 0;
                    if (rel > 0.0f) {
                        float best_dist = rel;
                        size_t pos = 0;
                        while (pos < g_chat_input.size()) {
                            size_t nxt = chat_next_utf8(g_chat_input, pos);
                            float w = g_ui.text_width(g_chat_input.substr(0, nxt), cs);
                            float dist = std::fabs(w - rel);
                            if (dist <= best_dist) { best_dist = dist; best_pos = nxt; }
                            else break;
                            pos = nxt;
                        }
                    }
                    g_chat_cursor = best_pos;
                    refresh_chat_suggestions(true, false);
                    return;
                }
}

void handle_meteor_lbutton_down(int mx, int my) {
                if (g_meteor_picker.open) {
                    float fmx = (float)mx, fmy = (float)my;
                    if (g_meteor_picker.confirm_open) {
                        if (!g_meteor_picker.confirm_rect.hit(fmx, fmy)) {
                            g_meteor_picker.confirm_open = false;
                            g_meteor_picker.qty_focused = false;
                            set_ime_enabled(false);
                            return;
                        }
                        if (g_meteor_picker.add_queue_rect.hit(fmx, fmy)) {
                            int qty = g_meteor_picker.confirm_qty;
                            if (!g_meteor_picker.confirm_qty_str.empty()) {
                                try { qty = std::stoi(g_meteor_picker.confirm_qty_str); } catch (...) {}
                            }
                            g_meteor_picker.add_or_update_queue(g_meteor_picker.confirm_item_id,
                                                                g_meteor_picker.confirm_item_key,
                                                                g_meteor_picker.confirm_item_zh,
                                                                std::clamp(qty, 1, 9999),
                                                                g_meteor_picker.confirm_is_food_sat);
                            g_meteor_picker.confirm_open = false;
                            g_meteor_picker.qty_focused = false;
                            set_ime_enabled(false);
                            return;
                        }
                        if (g_meteor_picker.ok_rect.hit(fmx, fmy)) {
                            submit_meteor_picker_confirm();
                            return;
                        }
                        if (g_meteor_picker.cancel_rect.hit(fmx, fmy)) {
                            g_meteor_picker.confirm_open = false;
                            g_meteor_picker.qty_focused = false;
                            set_ime_enabled(false);
                            return;
                        }
                        static const int kItemAdjDelta[4] = { -16, -1, 1, 16 };
                        static const int kFoodAdjDelta[4] = { -20, -5, 5, 20 };
                        const int* kAdjDelta = g_meteor_picker.confirm_is_food_sat ? kFoodAdjDelta : kItemAdjDelta;
                        for (int ai = 0; ai < 4; ai++) {
                            if (g_meteor_picker.adj_rects[ai].hit(fmx, fmy)) {
                                g_meteor_picker.qty_focused = false;
                                set_ime_enabled(false);
                                g_meteor_picker.set_qty(g_meteor_picker.confirm_qty + kAdjDelta[ai]);
                                return;
                            }
                        }
                        static const int kItemPreQty[5] = { 1, 8, 16, 32, 64 };
                        static const int kFoodPreQty[5] = { 10, 20, 40, 80, 120 };
                        const int* kPreQty = g_meteor_picker.confirm_is_food_sat ? kFoodPreQty : kItemPreQty;
                        for (int pi = 0; pi < 5; pi++) {
                            if (g_meteor_picker.preset_rects[pi].hit(fmx, fmy)) {
                                g_meteor_picker.qty_focused = false;
                                set_ime_enabled(false);
                                g_meteor_picker.set_qty(kPreQty[pi]);
                                return;
                            }
                        }
                        bool hit_qb = g_meteor_picker.qty_box_rect.hit(fmx, fmy);
                        g_meteor_picker.qty_focused = hit_qb;
                        set_ime_enabled(hit_qb);
                        return;
                    }
                    // Queue chip removal clicks
                    for (int qi = 0; qi < g_meteor_picker.queue_chip_count; qi++) {
                        if (g_meteor_picker.queue_chip_rects[qi].hit(fmx, fmy)) {
                            if (qi < (int)g_meteor_picker.queue.size()) {
                                g_meteor_picker.queue.erase(g_meteor_picker.queue.begin() + qi);
                            }
                            return;
                        }
                    }
                    if (!g_meteor_picker.queue.empty()) {
                        if (g_meteor_picker.queue_clear_rect.hit(fmx, fmy)) {
                            g_meteor_picker.queue.clear();
                            return;
                        }
                        if (g_meteor_picker.queue_run_rect.hit(fmx, fmy)) {
                            submit_meteor_picker_queue();
                            return;
                        }
                    }
                    // Item picker grid interactions
                    for (int t = 0; t < 10; t++) {
                        if (g_meteor_picker.cr.tab_rects[t].hit(fmx, fmy)) {
                            g_meteor_picker.cr.active_tab = t;
                            g_meteor_picker.cr.scroll_row = 0;
                            set_ime_enabled(t == CreativeInventoryState::TAB_SEARCH);
                            return;
                        }
                    }
                    if (g_meteor_picker.close_btn_rect.hit(fmx, fmy)) {
                        g_meteor_picker.close_all();
                        set_ime_enabled(false);
                        return;
                    }
                    if (g_meteor_picker.cr.max_scroll_row > 0 && g_meteor_picker.cr.scroll_track.hit(fmx, fmy)) {
                        g_meteor_picker.cr.dragging_scroll = true;
                        float frac = std::clamp((fmy - g_meteor_picker.cr.scroll_track.y) / g_meteor_picker.cr.scroll_track.h, 0.0f, 1.0f);
                        g_meteor_picker.cr.scroll_row = (int)std::round(frac * (float)g_meteor_picker.cr.max_scroll_row);
                        return;
                    }
                    for (int i = 0; i < g_meteor_picker.cr.grid_count; i++) {
                        if (g_meteor_picker.cr.grid_rects[i].hit(fmx, fmy)) {
                            int iid = g_meteor_picker.cr.grid_item_ids[i];
                            if (iid == MeteorItemPickerState::SPECIAL_FOOD_SAT_ID) {
                                set_ime_enabled(false);
                                g_meteor_picker.open_confirm(iid, "food_pts", (const char*)u8"饱和度选项", true);
                            } else if (iid > 0 && iid < (int)g_item_names.size()) {
                                const std::string& raw = g_item_names[iid];
                                std::string zh = translate_key("item.minecraft." + raw, {}, "");
                                if (zh.empty() || zh == "item.minecraft." + raw) {
                                    zh = translate_key("block.minecraft." + raw, {}, raw);
                                }
                                set_ime_enabled(false);
                                g_meteor_picker.open_confirm(iid, raw, zh, false);
                            }
                            return;
                        }
                    }
                    if (!g_meteor_picker.cr.panel_rect.hit(fmx, fmy) &&
                        !g_meteor_picker.queue_bar_rect.hit(fmx, fmy)) {
                        g_meteor_picker.close_all();
                        set_ime_enabled(false);
                    }
                    return;
                }
                if (g_meteor.handle_lmb_down(g_mouse_cur_x, g_mouse_cur_y, g_win_w, g_win_h, g_freecam, g_touch_mode)) {
                    g_meteor.sync_to_settings(g_settings);
                    g_settings.save();
                    sync_xray_from_meteor();
                    if (!g_meteor.gui_open) {
                        if (!has_active_session() && !g_client.sync.has_spawned) {
                            g_menu_open = true;
                            lock_mouse(false);
                        } else {
                            lock_mouse(!g_chat_open && !g_menu_open && !g_inventory_open);
                        }
                    }
                }
                return;
}

void handle_inventory_lbutton_down(int mx, int my) {
                float fmx = (float)mx, fmy = (float)my;

                // 0. Creative Inventory interactions when in Creative Mode (cid == 0)
                if (g_client.gameMode == 1 && g_client.open_container_id.load() == 0 && g_tex_cr_tab_items) {
                    for (int t = 0; t < CreativeInventoryState::TAB_COUNT; t++) {
                        if (g_creative_inv.tab_rects[t].hit(fmx, fmy)) {
                            g_creative_inv.active_tab = t;
                            g_creative_inv.scroll_row = 0;
                            set_ime_enabled(t == CreativeInventoryState::TAB_SEARCH);
                            return;
                        }
                    }
                    if (g_creative_inv.trash_rect.hit(fmx, fmy)) {
                        bool shift = mc_plat::is_mod_down(VK_SHIFT) != 0;
                        std::lock_guard<std::mutex> l(g_client.slotsMtx);
                        g_cursor_item = {};
                        g_client.carried_item = {};
                        if (shift) {
                            for (int s = 0; s < 46; s++) {
                                g_client.player_slots[s] = {};
                                g_client.send_set_creative_slot(s, {});
                            }
                        }
                        return;
                    }
                    if (g_creative_inv.scroll_track.hit(fmx, fmy) && g_creative_inv.max_scroll_row > 0) {
                        g_creative_inv.dragging_scroll = true;
                        float frac = std::clamp((fmy - g_creative_inv.scroll_track.y) / g_creative_inv.scroll_track.h, 0.0f, 1.0f);
                        g_creative_inv.scroll_row = (int)std::round(frac * (float)g_creative_inv.max_scroll_row);
                        return;
                    }
                    for (int i = 0; i < g_creative_inv.grid_count; i++) {
                        if (g_creative_inv.grid_rects[i].hit(fmx, fmy)) {
                            int iid = g_creative_inv.grid_item_ids[i];
                            bool shift = mc_plat::is_mod_down(VK_SHIFT) != 0;
                            if (g_cursor_item.id == iid) {
                                g_cursor_item.count = std::min(64, g_cursor_item.count + (shift ? 64 : 1));
                            } else {
                                g_cursor_item.id = iid;
                                g_cursor_item.count = shift ? 64 : 1;
                            }
                            g_client.carried_item = g_cursor_item;
                            return;
                        }
                    }
                }

                // 0b. Recipe Book right-click variant overlay (highest priority when open)
                if (g_recipe_book.overlay_open) {
                    for (size_t oi = 0; oi < g_recipe_book.overlay_slot_rects.size(); oi++) {
                        if (g_recipe_book.overlay_slot_rects[oi].hit(fmx, fmy)) {
                            bool shift_max = mc_plat::is_mod_down(VK_SHIFT) != 0;
                            place_recipe_into_container(g_recipe_book.overlay_recipes[oi], shift_max);
                            g_recipe_book.close_overlay();
                            return;
                        }
                    }
                    g_recipe_book.close_overlay();
                    return;
                }

                // 1. Recipe Book toggle button on Inventory / Crafting Table / Furnace
                if (g_recipe_book.toggle_btn.hit(fmx, fmy)) {
                    g_recipe_book.open = !g_recipe_book.open;
                    g_recipe_book.close_overlay();
                    if (!g_recipe_book.open && g_recipe_book.search_focused) {
                        g_recipe_book.search_focused = false;
                        set_ime_enabled(false);
                    }
                    return;
                }

                // 2. Interactive Recipe Book panel controls
                if (g_recipe_book.open && g_recipe_book.last_mode >= 0) {
                    if (g_recipe_book.search_rect.hit(fmx, fmy)) {
                        g_recipe_book.search_focused = true;
                        set_ime_enabled(true);
                        return;
                    }
                    if (g_recipe_book.search_focused) {
                        g_recipe_book.search_focused = false;
                        set_ime_enabled(false);
                    }
                    for (int t = 0; t < g_recipe_book.tab_count; t++) {
                        if (g_recipe_book.tab_rects[t].hit(fmx, fmy)) {
                            g_recipe_book.active_tab = t;
                            g_recipe_book.page = 0;
                            return;
                        }
                    }
                    if (g_recipe_book.filter_rect.hit(fmx, fmy)) {
                        g_recipe_book.craftable_only = !g_recipe_book.craftable_only;
                        g_recipe_book.page = 0;
                        return;
                    }
                    if (g_recipe_book.prev_rect.hit(fmx, fmy)) {
                        g_recipe_book.page = std::max(0, g_recipe_book.page - 1);
                        return;
                    }
                    if (g_recipe_book.next_rect.hit(fmx, fmy)) {
                        g_recipe_book.page = std::min(std::max(0, g_recipe_book.total_pages - 1), g_recipe_book.page + 1);
                        return;
                    }
                    for (int i = 0; i < g_recipe_book.visible_slot_count; i++) {
                        if (g_recipe_book.slot_rects[i].hit(fmx, fmy)) {
                            bool shift_max = mc_plat::is_mod_down(VK_SHIFT) != 0;
                            place_recipe_into_container(g_recipe_book.slot_recipe_idx[i], shift_max);
                            return;
                        }
                    }
                    if (g_recipe_book.panel_rect.hit(fmx, fmy)) {
                        return;
                    }
                }

                int clicked_idx = -1;
                for (size_t i = 0; i < g_ui_slots.size(); i++) {
                    const auto& s = g_ui_slots[i];
                    if (mx >= s.x && mx <= s.x + s.w && my >= s.y && my <= s.y + s.h) {
                        clicked_idx = (int)i;
                        break;
                    }
                }
                if (clicked_idx >= 0) {
                    const auto& us = g_ui_slots[clicked_idx];
                    int cid = us.container_id;
                    int slot = us.slot_id;
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    SlotItem* target_slot = nullptr;
                    if (cid == 0) {
                        if (slot >= 0 && slot < (int)g_client.player_slots.size()) {
                            target_slot = &g_client.player_slots[slot];
                        }
                    } else if (cid == g_client.open_container_id.load()) {
                        if (slot >= 0) {
                            if (slot >= (int)g_client.open_container_slots.size()) {
                                g_client.open_container_slots.resize(slot + 1);
                            }
                            target_slot = &g_client.open_container_slots[slot];
                        }
                    }

                    if (target_slot) {
                        bool shift = mc_plat::is_mod_down(VK_SHIFT) != 0;
                        int mode = shift ? 1 : 0;
                        int button = 0;
                        int stateId = (cid == 0) ? g_client.player_state_id.load() : g_client.open_container_state_id.load();
                        std::vector<std::pair<short, SlotItem>> changed;

                        if (!shift) {
                            int ctype = g_client.open_container_type.load();
                            int top_slots = (cid > 0 && g_client.open_container_slots.size() >= 36)
                                                ? ((int)g_client.open_container_slots.size() - 36)
                                                : 0;
                            bool is_crafting_output = (slot == 0) &&
                                (cid == 0 || (cid > 0 && (ctype == mc_proto::menu_type::CRAFTING || top_slots == 10)));
                            if (is_crafting_output) {
                                if (target_slot->id > 0 && target_slot->count > 0) {
                                    if (g_cursor_item.id == 0) {
                                        g_cursor_item = *target_slot;
                                        target_slot->id = 0; target_slot->count = 0;
                                    } else if (g_cursor_item.id == target_slot->id && g_cursor_item.count + target_slot->count <= 64) {
                                        g_cursor_item.count += target_slot->count;
                                        target_slot->id = 0; target_slot->count = 0;
                                    }
                                    changed.push_back({(short)0, *target_slot});
                                    if (cid == 0) {
                                        for (int cs = 1; cs <= 4 && cs < (int)g_client.player_slots.size(); cs++) {
                                            if (g_client.player_slots[cs].count > 0) {
                                                g_client.player_slots[cs].count--;
                                                if (g_client.player_slots[cs].count == 0) g_client.player_slots[cs].id = 0;
                                                changed.push_back({(short)cs, g_client.player_slots[cs]});
                                            }
                                        }
                                    } else {
                                        for (int cs = 1; cs <= 9 && cs < (int)g_client.open_container_slots.size(); cs++) {
                                            if (g_client.open_container_slots[cs].count > 0) {
                                                g_client.open_container_slots[cs].count--;
                                                if (g_client.open_container_slots[cs].count == 0) g_client.open_container_slots[cs].id = 0;
                                                changed.push_back({(short)cs, g_client.open_container_slots[cs]});
                                            }
                                        }
                                    }
                                }
                            } else if (g_cursor_item.id == 0) {
                                if (target_slot->id > 0 && target_slot->count > 0) {
                                    g_cursor_item = *target_slot;
                                    target_slot->id = 0; target_slot->count = 0;
                                    changed.push_back({(short)slot, *target_slot});
                                }
                            } else {
                                if (target_slot->id == 0 || target_slot->count == 0) {
                                    *target_slot = g_cursor_item;
                                    g_cursor_item.id = 0; g_cursor_item.count = 0;
                                    changed.push_back({(short)slot, *target_slot});
                                } else if (target_slot->id == g_cursor_item.id) {
                                    int space = 64 - target_slot->count;
                                    int to_add = std::min(space, g_cursor_item.count);
                                    target_slot->count += to_add;
                                    g_cursor_item.count -= to_add;
                                    if (g_cursor_item.count <= 0) { g_cursor_item.id = 0; g_cursor_item.count = 0; }
                                    changed.push_back({(short)slot, *target_slot});
                                } else {
                                    SlotItem tmp = *target_slot;
                                    *target_slot = g_cursor_item;
                                    g_cursor_item = tmp;
                                    changed.push_back({(short)slot, *target_slot});
                                }
                            }
                        }

                        g_client.carried_item = g_cursor_item;
                        if (cid > 0) g_client.sync_open_container_to_player_locked();
                        if (g_client.gameMode == 1 && cid == 0) {
                            g_client.send_set_creative_slot(slot, *target_slot);
                        } else {
                            g_client.send_container_click(cid, stateId, slot, button, mode, g_cursor_item, changed);
                        }
                    }
                } else if (g_cursor_item.id > 0 && g_cursor_item.count > 0 &&
                           !g_inv_panel_rect.hit(fmx, fmy) &&
                           !(g_recipe_book.open && g_recipe_book.panel_rect.hit(fmx, fmy)) &&
                           !(g_client.gameMode == 1 && g_creative_inv.panel_rect.hit(fmx, fmy))) {
                    // Vanilla drop item outside inventory/container window (slot -999, button 0 = full stack)
                    int cid = g_client.open_container_id.load();
                    int sid = (cid == 0) ? g_client.player_state_id.load() : g_client.open_container_state_id.load();
                    SlotItem dropped = g_cursor_item;
                    g_cursor_item = {};
                    g_client.carried_item = {};
                    if (g_client.gameMode == 1 && cid == 0) {
                        g_client.send_set_creative_slot(-1, dropped);
                    } else {
                        g_client.send_container_click(cid, sid, -999, 0, 0, {}, {});
                    }
                }
                return;
}

void handle_menu_lbutton_down(int mx, int my) {
                MenuLayout L = get_menu_layout();

                if (g_menu_page == MenuPage::TITLE) {
                    TitleMenuRects T = get_title_menu_rects();
                    if (EmbeddedServerManager::is_available() && rect_hit((float)mx, (float)my, T.singleplayer)) {
                        g_sp_return_page = MenuPage::TITLE;
                        open_singleplayer_page();
                        return;
                    }
                    if (rect_hit((float)mx, (float)my, T.multiplayer)) {
                        g_server_return_page = MenuPage::TITLE;
                        g_menu_page = MenuPage::SERVER_LIST;
                        g_focused_field = 0;
                        return;
                    }
                    if (rect_hit((float)mx, (float)my, T.config)) {
                        g_config_return_page = MenuPage::TITLE;
                        sync_config_form_from_cfg();
                        g_menu_page = MenuPage::CONFIG;
                        g_focused_field = 0;
                        return;
                    }
                    if (rect_hit((float)mx, (float)my, T.options)) {
                        g_options_return_page = MenuPage::TITLE;
                        g_menu_page = MenuPage::OPTIONS;
                        g_focused_field = 0;
                        return;
                    }
                    if (rect_hit((float)mx, (float)my, T.quit)) {
                        g_allow_app_exit = true;
                        mc_plat::request_quit();
                        return;
                    }
                    return;
                }

                if (g_menu_page == MenuPage::PAUSE) {
                    PauseMenuRects P = get_pause_menu_rects(L);
                    if (rect_hit((float)mx, (float)my, P.resume)) {
                        g_menu_open = false; g_focused_field = 0; lock_mouse(true); return;
                    }
                    if (rect_hit((float)mx, (float)my, P.options)) {
                        g_options_return_page = MenuPage::PAUSE; g_menu_page = MenuPage::OPTIONS; g_focused_field = 0; return;
                    }
                    if (rect_hit((float)mx, (float)my, P.servers)) {
                        g_server_return_page = MenuPage::PAUSE; g_menu_page = MenuPage::SERVER_LIST; g_focused_field = 0; return;
                    }
                    if (rect_hit((float)mx, (float)my, P.disconnect)) {
                        disconnect_to_title_screen();
                        return;
                    }
                    return;
                }

                if (g_menu_page == MenuPage::OPTIONS) {
                    OptionsMenuRects O = get_options_menu_rects(L);
                    if (rect_hit((float)mx, (float)my, O.fov)) {
                        g_dragging_slider = 3; plat_set_capture(); update_slider_from_mouse(3, mx); return;
                    }
                    if (rect_hit((float)mx, (float)my, O.fps)) {
                        g_dragging_slider = 1; plat_set_capture(); update_slider_from_mouse(1, mx); return;
                    }
                    if (rect_hit((float)mx, (float)my, O.video)) {
                        g_menu_page = MenuPage::VIDEO; g_focused_field = 0; return;
                    }
                    if (rect_hit((float)mx, (float)my, O.config)) {
                        g_config_return_page = MenuPage::OPTIONS;
                        sync_config_form_from_cfg();
                        g_menu_page = MenuPage::CONFIG; g_focused_field = 0; return;
                    }
                    if (rect_hit((float)mx, (float)my, O.f3)) {
                        g_show_f3 = !g_show_f3; return;
                    }
                    if (rect_hit((float)mx, (float)my, O.fs)) {
                        toggle_fullscreen(); return;
                    }
                    if (rect_hit((float)mx, (float)my, O.meteor)) {
                        g_menu_open = false; g_focused_field = 0;
                        if (!g_meteor.gui_open) toggle_util_ui();
                        return;
                    }
                    if (rect_hit((float)mx, (float)my, O.done)) {
                        g_menu_page = g_options_return_page; g_focused_field = 0;
                        if (g_menu_page == MenuPage::PAUSE && !has_active_session()) g_menu_page = MenuPage::TITLE;
                        return;
                    }
                    return;
                }

                if (g_menu_page == MenuPage::SERVER_LIST) {
                    if (rect_hit((float)mx, (float)my, get_server_options_rect(L))) {
                        g_options_return_page = MenuPage::SERVER_LIST;
                        g_menu_page = MenuPage::OPTIONS;
                        g_focused_field = 0;
                        return;
                    }
                    int total = (int)g_client_cfg.servers.size();
                    int max_vis = std::max(1, (int)(L.list_h / get_server_row_stride(L)));
                    g_server_scroll = std::max(0, std::min(g_server_scroll, std::max(0, total - max_vis)));
                    for (int vis = 0; vis < max_vis && (g_server_scroll + vis) < total; vis++) {
                        int idx = g_server_scroll + vis;
                        MenuRect rr = server_row_rect(L, vis);
                        if (rr.y + rr.h > L.list_y + L.list_h) break;
                        if (rect_hit((float)mx, (float)my, rr)) {
                            float icon_sz = std::floor(rr.h - 10.0f * L.s);
                            MenuRect icon_r = { rr.x + 8.0f * L.s, rr.y + 5.0f * L.s, icon_sz, icon_sz };
                            uint64_t now_ms = mc_plat::ticks_ms();
                            if (rect_hit((float)mx, (float)my, icon_r) ||
                                (g_last_srv_click_idx == idx && (now_ms - g_last_srv_click_ms) <= 450)) {
                                g_selected_server = idx;
                                join_selected_server();
                                return;
                            }
                            g_selected_server = idx;
                            g_last_srv_click_idx = idx;
                            g_last_srv_click_ms = now_ms;
                            return;
                        }
                    }

                    MenuRect r1[3], r2[4];
                    get_server_footer_rects(L, r1, r2);
                    bool has_sel = (g_selected_server >= 0 && g_selected_server < total);
                    if (rect_hit((float)mx, (float)my, r1[0]) && has_sel) { join_selected_server(); return; }
                    if (rect_hit((float)mx, (float)my, r1[1])) { open_direct_connect_page(); return; }
                    if (rect_hit((float)mx, (float)my, r1[2])) { open_add_server_page(-1); return; }

                    if (rect_hit((float)mx, (float)my, r2[0]) && has_sel) { open_add_server_page(g_selected_server); return; }
                    if (rect_hit((float)mx, (float)my, r2[1]) && has_sel) {
                        g_client_cfg.servers.erase(g_client_cfg.servers.begin() + g_selected_server);
                        if (g_selected_server >= (int)g_client_cfg.servers.size()) {
                            g_selected_server = std::max(0, (int)g_client_cfg.servers.size() - 1);
                        }
                        g_client_cfg.save_servers(exe_dir());
                        return;
                    }
                    if (rect_hit((float)mx, (float)my, r2[2])) { g_pinger.refresh_all(g_client_cfg.servers); return; }
                    if (rect_hit((float)mx, (float)my, r2[3])) {
                        g_menu_page = has_active_session() ? g_server_return_page : MenuPage::TITLE;
                        g_focused_field = 0;
                        return;
                    }
                    return;
                }

                if (g_menu_page == MenuPage::SINGLEPLAYER) {
                    int total = (int)g_sp_worlds.size();
                    if (g_sp_delete_modal_open && g_sp_selected >= 0 && g_sp_selected < total) {
                        MenuRect del_b, can_b;
                        float mgs = 1.0f;
                        get_sp_delete_modal_rects(del_b, can_b, mgs);
                        if (rect_hit((float)mx, (float)my, del_b)) {
                            std::string del_name = g_sp_worlds[g_sp_selected].name;
                            g_embedded_srv.delete_world(del_name);
                            g_sp_worlds = g_embedded_srv.scan_worlds(exe_dir());
                            refresh_sp_world_icons();
                            g_sp_selected = std::max(0, std::min(g_sp_selected, (int)g_sp_worlds.size() - 1));
                            g_sp_delete_modal_open = false;
                        } else if (rect_hit((float)mx, (float)my, can_b)) {
                            g_sp_delete_modal_open = false;
                        }
                        return;
                    }
                    int max_vis = std::max(1, (int)(L.list_h / get_server_row_stride(L)));
                    g_sp_scroll = std::max(0, std::min(g_sp_scroll, std::max(0, total - max_vis)));
                    for (int vis = 0; vis < max_vis && (g_sp_scroll + vis) < total; vis++) {
                        int idx = g_sp_scroll + vis;
                        MenuRect rr = server_row_rect(L, vis);
                        if (rr.y + rr.h > L.list_y + L.list_h) break;
                        if (rect_hit((float)mx, (float)my, rr)) {
                            float icon_sz = std::floor(rr.h - 10.0f * L.s);
                            MenuRect icon_r = { rr.x + 8.0f * L.s, rr.y + 5.0f * L.s, icon_sz, icon_sz };
                            uint64_t now_ms = mc_plat::ticks_ms();
                            if (rect_hit((float)mx, (float)my, icon_r) ||
                                (g_last_sp_click_idx == idx && (now_ms - g_last_sp_click_ms) <= 450)) {
                                g_sp_selected = idx;
                                join_selected_world();
                                return;
                            }
                            g_sp_selected = idx;
                            g_last_sp_click_idx = idx;
                            g_last_sp_click_ms = now_ms;
                            return;
                        }
                    }
                    MenuRect sr1[2], sr2[3];
                    get_sp_footer_rects(L, sr1, sr2);
                    bool has_sel = (g_sp_selected >= 0 && g_sp_selected < total);
                    if (rect_hit((float)mx, (float)my, sr1[0]) && has_sel) { join_selected_world(); return; }
                    if (rect_hit((float)mx, (float)my, sr1[1])) { open_create_world_page(); return; }
                    if (rect_hit((float)mx, (float)my, sr2[0]) && has_sel) { g_sp_delete_modal_open = true; return; }
                    if (rect_hit((float)mx, (float)my, sr2[1])) {
                        g_sp_worlds = g_embedded_srv.scan_worlds(exe_dir());
                        refresh_sp_world_icons();
                        return;
                    }
                    if (rect_hit((float)mx, (float)my, sr2[2])) {
                        g_sp_delete_modal_open = false;
                        g_menu_page = g_sp_return_page;
                        g_focused_field = 0;
                        return;
                    }
                    return;
                }

                if (g_menu_page == MenuPage::CREATE_WORLD) {
                    MenuRect tabs[3];
                    get_create_world_tab_rects(L, tabs);
                    for (int i = 0; i < 3; i++) {
                        if (rect_hit((float)mx, (float)my, tabs[i])) {
                            g_sp_create_tab = i;
                            g_focused_field = (i == 0) ? 1 : ((i == 1) ? 2 : 0);
                            return;
                        }
                    }

                    MenuRect nr, sr, grid[8];
                    get_create_world_rects(L, nr, sr, grid);
                    auto& O = g_sp_new_opts;
                    int prev_f = g_focused_field;
                    g_focused_field = 0;
                    if (g_sp_create_tab == 0) {
                        if (rect_hit((float)mx, (float)my, nr)) {
                            g_focused_field = 1;
                            if (prev_f != 1) g_field_scroll = 0;
                            g_field_cursor = hit_test_text_input_cursor(nr, L.s, L.txt_s, g_sp_new_name, (float)mx, g_field_scroll);
                            return;
                        }
                        if (rect_hit((float)mx, (float)my, grid[0])) {
                            // Cycle: Survival -> Creative -> Hardcore -> Adventure -> Spectator -> Survival
                            if (O.hardcore) { O.hardcore = 0; O.gamemode = 2; }
                            else if (O.gamemode == 0) { O.gamemode = 1; O.allow_cheats = 1; }
                            else if (O.gamemode == 1) { O.hardcore = 1; O.gamemode = 0; O.difficulty = 3; O.allow_cheats = 0; }
                            else if (O.gamemode == 2) { O.gamemode = 3; }
                            else { O.gamemode = 0; }
                            return;
                        }
                        if (rect_hit((float)mx, (float)my, grid[1]) && !O.hardcore) { O.difficulty = (O.difficulty + 1) % 4; return; }
                        if (rect_hit((float)mx, (float)my, grid[2])) { O.allow_cheats = O.allow_cheats ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[3])) { O = SingleplayerWorldOptions{}; return; }
                    } else if (g_sp_create_tab == 1) {
                        float cp_w = std::floor(78.0f * L.s);
                        float cp_gap = std::floor(8.0f * L.s);
                        MenuRect sr_in = { sr.x, sr.y, sr.w - cp_w - cp_gap, sr.h };
                        MenuRect cp_btn = { sr_in.x + sr_in.w + cp_gap, sr.y, cp_w, sr.h };
                        if (rect_hit((float)mx, (float)my, cp_btn)) {
                            mc_plat::set_clipboard_utf8(g_sp_new_seed);
                            g_sp_seed_copied_until_ms = mc_plat::ticks_ms() + 1500ULL;
                            return;
                        }
                        if (rect_hit((float)mx, (float)my, sr_in)) {
                            g_focused_field = 2;
                            if (prev_f != 2) g_field_scroll = 0;
                            g_field_cursor = hit_test_text_input_cursor(sr_in, L.s, L.txt_s, g_sp_new_seed, (float)mx, g_field_scroll);
                            return;
                        }
                        if (rect_hit((float)mx, (float)my, grid[0])) { O.world_type = (O.world_type + 1) % 3; return; }
                        if (rect_hit((float)mx, (float)my, grid[1])) { O.allow_nether = O.allow_nether ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[2])) { O.allow_end = O.allow_end ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[3])) { O.random_tick_speed = sp_cycle_random_tick_speed(O.random_tick_speed); return; }
                    } else {
                        if (rect_hit((float)mx, (float)my, grid[0])) { O.keep_inventory = O.keep_inventory ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[1])) { O.advance_time = O.advance_time ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[2])) { O.advance_weather = O.advance_weather ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[3])) { O.spawn_mobs = O.spawn_mobs ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[4])) { O.mob_griefing = O.mob_griefing ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[5])) { O.natural_regen = O.natural_regen ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[6])) { O.immediate_respawn = O.immediate_respawn ? 0 : 1; return; }
                        if (rect_hit((float)mx, (float)my, grid[7])) { O.random_tick_speed = sp_cycle_random_tick_speed(O.random_tick_speed); return; }
                    }
                    MenuRect pri, can;
                    get_modal_footer_rects(L, pri, can);
                    if (rect_hit((float)mx, (float)my, pri)) { create_and_join_world(); return; }
                    if (rect_hit((float)mx, (float)my, can)) { g_menu_page = MenuPage::SINGLEPLAYER; g_focused_field = 0; return; }
                    return;
                }

                if (g_menu_page == MenuPage::DIRECT_CONNECT || g_menu_page == MenuPage::ADD_EDIT_SERVER) {
                    int fc = get_form_field_count(g_menu_page);
                    MenuRect frects[4];
                    get_form_field_rects(L, g_menu_page, frects);
                    int prev_f = g_focused_field;
                    g_focused_field = 0;
                    for (int i = 0; i < fc; i++) {
                        if (rect_hit((float)mx, (float)my, frects[i])) {
                            g_focused_field = i + 1;
                            if (prev_f != g_focused_field) g_field_scroll = 0;
                            if (std::string* fld = active_input_field()) {
                                g_field_cursor = hit_test_text_input_cursor(frects[i], L.s, L.txt_s, *fld, (float)mx, g_field_scroll);
                            }
                            break;
                        }
                    }
                    MenuRect pri, can;
                    get_modal_footer_rects(L, pri, can);
                    if (rect_hit((float)mx, (float)my, pri)) { submit_server_form(); return; }
                    if (rect_hit((float)mx, (float)my, can)) { g_menu_page = MenuPage::SERVER_LIST; g_focused_field = 0; return; }
                    return;
                }

                if (g_menu_page == MenuPage::CONFIG) {
                    MenuRect mode_btn = { L.left_x, L.sec1_y + std::floor(12.0f * L.s), L.col_w, L.btn_h };
                    MenuRect proto_btn = { L.right_x, L.sec1_y + std::floor(12.0f * L.s), L.col_w, L.btn_h };
                    if (rect_hit((float)mx, (float)my, mode_btn)) {
                        g_client_cfg.connect_last_on_start = !g_client_cfg.connect_last_on_start;
                        g_client_cfg.save_config(exe_dir());
                        g_cfg_save_msg = (const char*)u8"已切换启动模式";
                        g_cfg_save_msg_timer = 2.0f;
                        return;
                    }
                    if (rect_hit((float)mx, (float)my, proto_btn)) {
                        constexpr size_t kProfCount = sizeof(mc_proto::ALL_PROFILES) / sizeof(mc_proto::ALL_PROFILES[0]);
                        int cur = g_client_cfg.protocol_override;
                        int next = 0;
                        if (kProfCount > 0) {
                            if (cur == 0) {
                                next = mc_proto::ALL_PROFILES[0]->protocol_version;
                            } else {
                                for (size_t i = 0; i < kProfCount; i++) {
                                    if (mc_proto::ALL_PROFILES[i]->protocol_version == cur) {
                                        next = (i + 1 < kProfCount) ? mc_proto::ALL_PROFILES[i + 1]->protocol_version : 0;
                                        break;
                                    }
                                }
                            }
                        }
                        g_client_cfg.protocol_override = next;
                        g_client_cfg.save_config(exe_dir());
                        g_cfg_save_msg = (const char*)u8"已切换协议版本";
                        g_cfg_save_msg_timer = 2.0f;
                        return;
                    }
                    MenuRect frects[4];
                    get_form_field_rects(L, MenuPage::CONFIG, frects);
                    int prev_f = g_focused_field;
                    g_focused_field = 0;
                    for (int i = 0; i < 3; i++) {
                        if (rect_hit((float)mx, (float)my, frects[i])) {
                            g_focused_field = i + 1;
                            if (prev_f != g_focused_field) g_field_scroll = 0;
                            if (std::string* fld = active_input_field()) {
                                g_field_cursor = hit_test_text_input_cursor(frects[i], L.s, L.txt_s, *fld, (float)mx, g_field_scroll);
                            }
                            return;
                        }
                    }
                    float act_y = frects[2].y + L.btn_h + std::floor(14.0f * L.s);
                    MenuRect save_btn = { L.left_x, act_y, L.col_w, L.btn_h };
                    MenuRect conn_btn = { L.right_x, act_y, L.col_w, L.btn_h };
                    if (rect_hit((float)mx, (float)my, save_btn)) { save_config_form(); return; }
                    if (rect_hit((float)mx, (float)my, conn_btn)) {
                        save_config_form();
                        connect_to_server(g_client_cfg.last_server, g_client_cfg.last_user, g_client_cfg.last_login_cmd, false);
                        return;
                    }
                    MenuRect done_btn = { L.done_x, L.done_y, L.done_w, L.btn_h };
                    if (rect_hit((float)mx, (float)my, done_btn)) {
                        g_menu_page = g_config_return_page; g_focused_field = 0;
                    }
                    return;
                }

                // MenuPage::VIDEO
                if (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row1_y && my <= L.row1_y + L.btn_h) {
                    g_dragging_slider = 1;
                    plat_set_capture();
                    update_slider_from_mouse(1, mx);
                    return;
                }
                if (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row1_y && my <= L.row1_y + L.btn_h) {
                    g_settings.vsync = !g_settings.vsync;
                    g_settings.save();
                    apply_vsync();
                    return;
                }
                if (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row2_y && my <= L.row2_y + L.btn_h) {
                    g_dragging_slider = 3;
                    plat_set_capture();
                    update_slider_from_mouse(3, mx);
                    return;
                }
                if (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row2_y && my <= L.row2_y + L.btn_h) {
                    toggle_fullscreen();
                    return;
                }
                if (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row3_y && my <= L.row3_y + L.btn_h) {
                    g_dragging_slider = 2;
                    plat_set_capture();
                    update_slider_from_mouse(2, mx);
                    return;
                }
                if (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row3_y && my <= L.row3_y + L.btn_h) {
                    g_show_f3 = !g_show_f3;
                    return;
                }
                if (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row4_y && my <= L.row4_y + L.btn_h) {
                    g_settings.shadows = !g_settings.shadows;
                    g_settings.save();
                    return;
                }
                if (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row4_y && my <= L.row4_y + L.btn_h) {
                    g_settings.show_sun_moon = !g_settings.show_sun_moon;
                    g_settings.save();
                    return;
                }
                if (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row5_y && my <= L.row5_y + L.btn_h) {
                    g_settings.bright_lighting = !g_settings.bright_lighting;
                    g_settings.save();
                    g_meteor.sync_from_settings(g_settings);
                    g_meteor.save_config();
                    return;
                }
                if (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row5_y && my <= L.row5_y + L.btn_h) {
                    g_settings.cycle_gui_scale();
                    g_settings.save();
                    return;
                }
                if (mx >= L.done_x && mx <= L.done_x + L.done_w && my >= L.done_y && my <= L.done_y + L.btn_h) {
                    g_focused_field = 0;
                    g_menu_page = MenuPage::OPTIONS;
                }
                return;
}

void handle_inventory_rbutton_down(int mx, int my) {
        float fmx = (float)mx, fmy = (float)my;
                if (g_recipe_book.open && g_recipe_book.last_mode >= 0) {
                    if (g_recipe_book.overlay_open) {
                        g_recipe_book.close_overlay();
                        return;
                    }
                    for (int i = 0; i < g_recipe_book.visible_slot_count; i++) {
                        if (g_recipe_book.slot_rects[i].hit(fmx, fmy) && g_recipe_book.slot_groups[i].members.size() > 1) {
                            g_recipe_book.overlay_open = true;
                            g_recipe_book.overlay_recipes = g_recipe_book.slot_groups[i].members;
                            g_recipe_book.overlay_anchor_x = g_recipe_book.slot_rects[i].x + g_recipe_book.slot_rects[i].w + 2.0f;
                            g_recipe_book.overlay_anchor_y = g_recipe_book.slot_rects[i].y;
                            return;
                        }
                    }
                    if (g_recipe_book.panel_rect.hit(fmx, fmy)) return;
                }
                int clicked_idx = -1;
                for (size_t i = 0; i < g_ui_slots.size(); i++) {
                    const auto& s = g_ui_slots[i];
                    if (mx >= s.x && mx <= s.x + s.w && my >= s.y && my <= s.y + s.h) {
                        clicked_idx = (int)i;
                        break;
                    }
                }
                if (clicked_idx >= 0) {
                    const auto& us = g_ui_slots[clicked_idx];
                    int cid = us.container_id;
                    int slot = us.slot_id;
                    std::lock_guard<std::mutex> l(g_client.slotsMtx);
                    SlotItem* target_slot = nullptr;
                    if (cid == 0) {
                        if (slot >= 0 && slot < (int)g_client.player_slots.size()) {
                            target_slot = &g_client.player_slots[slot];
                        }
                    } else if (cid == g_client.open_container_id.load()) {
                        if (slot >= 0) {
                            if (slot >= (int)g_client.open_container_slots.size()) {
                                g_client.open_container_slots.resize(slot + 1);
                            }
                            target_slot = &g_client.open_container_slots[slot];
                        }
                    }

                    if (target_slot) {
                        int stateId = (cid == 0) ? g_client.player_state_id.load() : g_client.open_container_state_id.load();
                        std::vector<std::pair<short, SlotItem>> changed;

                        if (slot == 0 && (cid == 0 || (cid == g_client.open_container_id.load() && cid > 0))) {
                            if (target_slot->id > 0 && target_slot->count > 0) {
                                if (g_cursor_item.id == 0) {
                                    g_cursor_item = *target_slot;
                                    target_slot->id = 0; target_slot->count = 0;
                                } else if (g_cursor_item.id == target_slot->id && g_cursor_item.count + target_slot->count <= 64) {
                                    g_cursor_item.count += target_slot->count;
                                    target_slot->id = 0; target_slot->count = 0;
                                }
                                changed.push_back({(short)0, *target_slot});
                                if (cid == 0) {
                                    for (int cs = 1; cs <= 4 && cs < (int)g_client.player_slots.size(); cs++) {
                                        if (g_client.player_slots[cs].count > 0) {
                                            g_client.player_slots[cs].count--;
                                            if (g_client.player_slots[cs].count == 0) g_client.player_slots[cs].id = 0;
                                            changed.push_back({(short)cs, g_client.player_slots[cs]});
                                        }
                                    }
                                } else {
                                    for (int cs = 1; cs <= 9 && cs < (int)g_client.open_container_slots.size(); cs++) {
                                        if (g_client.open_container_slots[cs].count > 0) {
                                            g_client.open_container_slots[cs].count--;
                                            if (g_client.open_container_slots[cs].count == 0) g_client.open_container_slots[cs].id = 0;
                                            changed.push_back({(short)cs, g_client.open_container_slots[cs]});
                                        }
                                    }
                                }
                            }
                        } else if (g_cursor_item.id == 0) {
                            if (target_slot->id > 0 && target_slot->count > 0) {
                                int half = (target_slot->count + 1) / 2;
                                g_cursor_item.id = target_slot->id;
                                g_cursor_item.count = half;
                                target_slot->count -= half;
                                if (target_slot->count <= 0) { target_slot->id = 0; target_slot->count = 0; }
                                changed.push_back({(short)slot, *target_slot});
                            }
                        } else {
                            if (target_slot->id == 0 || target_slot->count == 0) {
                                target_slot->id = g_cursor_item.id;
                                target_slot->count = 1;
                                g_cursor_item.count--;
                                if (g_cursor_item.count <= 0) { g_cursor_item.id = 0; g_cursor_item.count = 0; }
                                changed.push_back({(short)slot, *target_slot});
                            } else if (target_slot->id == g_cursor_item.id && target_slot->count < 64) {
                                target_slot->count++;
                                g_cursor_item.count--;
                                if (g_cursor_item.count <= 0) { g_cursor_item.id = 0; g_cursor_item.count = 0; }
                                changed.push_back({(short)slot, *target_slot});
                            }
                        }

                        g_client.carried_item = g_cursor_item;
                        if (cid > 0) g_client.sync_open_container_to_player_locked();
                        if (g_client.gameMode == 1 && cid == 0) {
                            g_client.send_set_creative_slot(slot, *target_slot);
                        } else {
                            g_client.send_container_click(cid, stateId, slot, 1, 0, g_cursor_item, changed);
                        }
                    }
                } else if (g_cursor_item.id > 0 && g_cursor_item.count > 0 &&
                           !g_inv_panel_rect.hit((float)mx, (float)my) &&
                           !(g_recipe_book.open && g_recipe_book.panel_rect.hit((float)mx, (float)my)) &&
                           !(g_client.gameMode == 1 && g_creative_inv.panel_rect.hit((float)mx, (float)my))) {
                    // Right-click outside inventory window: drop 1 item
                    int cid = g_client.open_container_id.load();
                    int sid = (cid == 0) ? g_client.player_state_id.load() : g_client.open_container_state_id.load();
                    SlotItem one = { g_cursor_item.id, 1 };
                    g_cursor_item.count--;
                    if (g_cursor_item.count <= 0) g_cursor_item = {};
                    g_client.carried_item = g_cursor_item;
                    if (g_client.gameMode == 1 && cid == 0) {
                        g_client.send_set_creative_slot(-1, one);
                    } else {
                        g_client.send_container_click(cid, sid, -999, 1, 0, g_cursor_item, {});
                    }
                }
                return;
}

bool handle_ui_mouse_wheel(int delta) {
                if (g_meteor.gui_open) {
                    if (g_meteor_picker.open) {
                        if (!g_meteor_picker.confirm_open && g_meteor_picker.cr.max_scroll_row > 0) {
                            g_meteor_picker.cr.scroll_row = std::clamp(
                                g_meteor_picker.cr.scroll_row + (delta > 0 ? -1 : 1),
                                0, g_meteor_picker.cr.max_scroll_row);
                        }
                        return true;
                    }
                    float step = (delta > 0) ? -48.0f : 48.0f;
                    if (g_meteor.active_tab == MeteorTab::MODULES) {
                        g_meteor.modules_scroll = std::max(0.0f, g_meteor.modules_scroll + step);
                    } else {
                        g_meteor.tree_scroll = std::max(0.0f, g_meteor.tree_scroll + step);
                    }
                    return true;
                }
                if (g_inventory_open && g_client.gameMode == 1 && g_client.open_container_id.load() == 0 && g_creative_inv.max_scroll_row > 0) {
                    g_creative_inv.scroll_row = std::clamp(g_creative_inv.scroll_row + (delta > 0 ? -1 : 1), 0, g_creative_inv.max_scroll_row);
                    return true;
                }
                if (g_chat_open) {
                    if (g_chat_sug_popup_open && (int)g_chat_sug_items.size() > 10) {
                        int total = (int)g_chat_sug_items.size();
                        if (delta > 0) g_chat_sug_scroll = std::max(0, g_chat_sug_scroll - 1);
                        else if (delta < 0) g_chat_sug_scroll = std::min(std::max(0, total - 10), g_chat_sug_scroll + 1);
                    } else {
                        std::lock_guard<std::mutex> l(g_client.chatMtx);
                        int max_off = std::max(0, (int)g_client.chat.size() - 18);
                        if (delta > 0) g_chat_scroll_offset = std::min(max_off, g_chat_scroll_offset + 3);
                        else if (delta < 0) g_chat_scroll_offset = std::max(0, g_chat_scroll_offset - 3);
                    }
                    return true;
                }
                if (g_menu_open && g_menu_page == MenuPage::SERVER_LIST) {
                    MenuLayout L = get_menu_layout();
                    int total = (int)g_client_cfg.servers.size();
                    int max_vis = std::max(1, (int)(L.list_h / get_server_row_stride(L)));
                    if (delta > 0) g_server_scroll = std::max(0, g_server_scroll - 1);
                    else if (delta < 0) g_server_scroll = std::min(std::max(0, total - max_vis), g_server_scroll + 1);
                    return true;
                }
                if (g_menu_open && g_menu_page == MenuPage::SINGLEPLAYER) {
                    MenuLayout L = get_menu_layout();
                    int total = (int)g_sp_worlds.size();
                    int max_vis = std::max(1, (int)(L.list_h / get_server_row_stride(L)));
                    if (delta > 0) g_sp_scroll = std::max(0, g_sp_scroll - 1);
                    else if (delta < 0) g_sp_scroll = std::min(std::max(0, total - max_vis), g_sp_scroll + 1);
                    return true;
                }
    return false;
}
