#pragma once
#include "assets_vfs.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct RecipeEntry {
    uint8_t kind = 0;         // 0=2x2 craft, 1=3x3 craft, 2=smelting, 3=blasting, 4=smoking
    uint8_t category = 2;     // crafting: 0=equipment,1=building,2=misc,3=redstone; furnace: 0=food,1=blocks,2=misc
    uint8_t shapeless = 0;
    uint8_t w = 1;
    uint8_t h = 1;
    uint8_t result_count = 1;
    uint16_t result_id = 0;
    uint16_t group_id = 0;
    std::vector<uint16_t> slots[9];
};

struct RecipeGroup {
    uint16_t group_id = 0;
    std::vector<int> members;
    bool any_craftable = false;
};

struct RbRect {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    bool hit(float mx, float my) const {
        return w > 0.0f && h > 0.0f && mx >= x && mx < x + w && my >= y && my < y + h;
    }
};

struct RecipeBookState {
    std::vector<RecipeEntry> recipes;
    bool loaded = false;

    bool open = false;
    int active_tab = 0;       // 0=all/search, 1..4 for crafting, 1..3 for furnace
    bool craftable_only = false;
    std::string search_text;
    bool search_focused = false;
    int page = 0;
    int last_mode = -1;       // -1=none, 0=inv2x2, 1=craft3x3, 2=furnace, 3=blast, 4=smoker

    // Right-click variant picker overlay
    bool overlay_open = false;
    std::vector<int> overlay_recipes;
    std::vector<bool> overlay_craftable;
    RbRect overlay_rect;
    std::vector<RbRect> overlay_slot_rects;
    float overlay_anchor_x = 0.0f, overlay_anchor_y = 0.0f;

    // Per-frame interactive hitboxes updated during render_inventory_screen()
    RbRect toggle_btn;
    RbRect panel_rect;
    RbRect search_rect;
    RbRect filter_rect;
    RbRect prev_rect;
    RbRect next_rect;
    RbRect tab_rects[5];
    int tab_count = 0;
    RbRect slot_rects[20];
    RecipeGroup slot_groups[20];
    int slot_recipe_idx[20] = {0};
    bool slot_craftable[20] = {false};
    int visible_slot_count = 0;
    int total_pages = 1;
    int last_filtered_count = 0;
    int last_craftable_count = 0;

    void clear_hitboxes() {
        toggle_btn = {};
        panel_rect = {};
        search_rect = {};
        filter_rect = {};
        prev_rect = {};
        next_rect = {};
        for (int i = 0; i < 5; i++) tab_rects[i] = {};
        tab_count = 0;
        for (int i = 0; i < 20; i++) {
            slot_rects[i] = {};
            slot_groups[i] = {};
            slot_recipe_idx[i] = -1;
            slot_craftable[i] = false;
        }
        visible_slot_count = 0;
        overlay_rect = {};
        overlay_slot_rects.clear();
    }

    void close_overlay() {
        overlay_open = false;
        overlay_recipes.clear();
        overlay_craftable.clear();
        overlay_rect = {};
        overlay_slot_rects.clear();
    }

    bool load(const char* path = "mc_native/data/recipes.bin") {
        recipes.clear();
        loaded = false;
        std::vector<uint8_t> buf;
        if (!read_asset_file(path, buf) || buf.size() < 8) return false;
        bool is_v2 = (std::memcmp(buf.data(), "MCR2", 4) == 0);
        bool is_v1 = (std::memcmp(buf.data(), "MCRC", 4) == 0);
        if (!is_v1 && !is_v2) return false;
        uint32_t count = 0;
        std::memcpy(&count, buf.data() + 4, 4);
        size_t pos = 8;
        size_t hdr_sz = is_v2 ? 10 : 8;
        recipes.reserve(count);
        for (uint32_t i = 0; i < count; i++) {
            if (pos + hdr_sz > buf.size()) break;
            RecipeEntry r;
            r.kind = buf[pos + 0];
            r.category = buf[pos + 1];
            r.shapeless = buf[pos + 2];
            r.w = buf[pos + 3];
            r.h = buf[pos + 4];
            r.result_count = buf[pos + 5];
            std::memcpy(&r.result_id, buf.data() + pos + 6, 2);
            if (is_v2) std::memcpy(&r.group_id, buf.data() + pos + 8, 2);
            else r.group_id = (uint16_t)(i + 1);
            pos += hdr_sz;
            bool ok = true;
            for (int s = 0; s < 9; s++) {
                if (pos + 2 > buf.size()) { ok = false; break; }
                uint16_t n_ids = 0;
                std::memcpy(&n_ids, buf.data() + pos, 2);
                pos += 2;
                if (pos + (size_t)n_ids * 2 > buf.size()) { ok = false; break; }
                if (n_ids > 0) {
                    r.slots[s].resize(n_ids);
                    std::memcpy(r.slots[s].data(), buf.data() + pos, (size_t)n_ids * 2);
                }
                pos += (size_t)n_ids * 2;
            }
            if (!ok) break;
            recipes.push_back(std::move(r));
        }
        loaded = !recipes.empty();
        return loaded;
    }

    static std::string to_lower_ascii(const std::string& s) {
        std::string o = s;
        for (char& c : o) c = (char)std::tolower((unsigned char)c);
        return o;
    }

    bool can_craft(const RecipeEntry& r, const std::unordered_map<int, int>& counts) const {
        if (counts.empty()) return false;
        std::vector<std::pair<int, int>> used;
        used.reserve(9);
        auto avail = [&](int iid) -> int {
            auto it = counts.find(iid);
            if (it == counts.end() || it->second <= 0) return 0;
            int rem = it->second;
            for (const auto& u : used) {
                if (u.first == iid) rem -= u.second;
            }
            return rem;
        };
        auto consume = [&](int iid) {
            for (auto& u : used) {
                if (u.first == iid) { u.second++; return; }
            }
            used.push_back({iid, 1});
        };
        for (int s = 0; s < 9; s++) {
            if (r.slots[s].empty()) continue;
            bool found = false;
            for (uint16_t iid : r.slots[s]) {
                if (avail((int)iid) > 0) {
                    consume((int)iid);
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
        return true;
    }

    bool matches_mode(const RecipeEntry& r, int mode) const {
        if (mode == 0) return r.kind == 0;
        if (mode == 1) return r.kind == 0 || r.kind == 1;
        if (mode == 2) return r.kind == 2;
        if (mode == 3) return r.kind == 3;
        if (mode == 4) return r.kind == 4;
        return false;
    }

    void build_filtered_groups(int mode,
                               const std::unordered_map<int, int>& counts,
                               const std::vector<std::string>& item_names,
                               const std::function<std::string(int)>& get_zh_name,
                               std::vector<RecipeGroup>& out_groups) {
        out_groups.clear();
        std::vector<RecipeGroup> all_groups;
        std::unordered_map<uint32_t, size_t> grp_idx;
        std::string q_low = to_lower_ascii(search_text);
        bool has_q = !q_low.empty();

        for (int i = 0; i < (int)recipes.size(); i++) {
            const RecipeEntry& r = recipes[i];
            if (!matches_mode(r, mode)) continue;
            if (active_tab > 0 && (int)r.category != active_tab - 1) continue;
            if (has_q) {
                bool hit_q = false;
                if (r.result_id < item_names.size()) {
                    if (to_lower_ascii(item_names[r.result_id]).find(q_low) != std::string::npos) hit_q = true;
                }
                if (!hit_q) {
                    std::string zh = get_zh_name((int)r.result_id);
                    if (to_lower_ascii(zh).find(q_low) != std::string::npos) hit_q = true;
                }
                if (!hit_q) continue;
            }
            bool ok = can_craft(r, counts);
            if (craftable_only && !ok) continue;

            uint32_t bucket = (r.kind >= 2) ? (uint32_t)r.kind : 0u;
            uint32_t gkey = (bucket << 16) | (uint32_t)r.group_id;
            auto it = grp_idx.find(gkey);
            if (it == grp_idx.end()) {
                size_t ni = all_groups.size();
                grp_idx[gkey] = ni;
                RecipeGroup g;
                g.group_id = r.group_id;
                g.members.push_back(i);
                g.any_craftable = ok;
                all_groups.push_back(std::move(g));
            } else {
                RecipeGroup& g = all_groups[it->second];
                if (ok) {
                    // Place craftable members ahead of uncraftable members inside the group
                    g.members.insert(g.members.begin(), i);
                    g.any_craftable = true;
                } else {
                    g.members.push_back(i);
                }
            }
        }

        std::vector<RecipeGroup> craft_g, uncraft_g;
        for (auto& g : all_groups) {
            if (g.any_craftable) craft_g.push_back(std::move(g));
            else uncraft_g.push_back(std::move(g));
        }
        last_craftable_count = (int)craft_g.size();
        out_groups.reserve(craft_g.size() + uncraft_g.size());
        for (auto& g : craft_g) out_groups.push_back(std::move(g));
        for (auto& g : uncraft_g) out_groups.push_back(std::move(g));
        last_filtered_count = (int)out_groups.size();
        total_pages = std::max(1, ((int)out_groups.size() + 19) / 20);
        if (page >= total_pages) page = total_pages - 1;
        if (page < 0) page = 0;
    }

    int find_recipe_by_result(int mode, const std::string& result_name,
                              const std::vector<std::string>& item_names,
                              const std::unordered_map<int, int>* prefer_craftable_counts = nullptr) const {
        int fallback = -1;
        for (int i = 0; i < (int)recipes.size(); i++) {
            const RecipeEntry& r = recipes[i];
            if (!matches_mode(r, mode)) continue;
            if (r.result_id < item_names.size() && item_names[r.result_id] == result_name) {
                if (prefer_craftable_counts && can_craft(r, *prefer_craftable_counts)) return i;
                if (fallback < 0) fallback = i;
            }
        }
        return fallback;
    }
};
