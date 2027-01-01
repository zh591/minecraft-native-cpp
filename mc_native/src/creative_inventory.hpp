#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct CrRect {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    bool hit(float mx, float my) const {
        return w > 0.0f && h > 0.0f && mx >= x && mx < x + w && my >= y && my < y + h;
    }
};

struct CreativeInventoryState {
    // 0..5 top row: building, colored, natural, functional, redstone, search
    // 6..10 bottom row: tools, combat, food, ingredients, survival_inv
    static constexpr int TAB_COUNT = 11;
    static constexpr int TAB_SEARCH = 5;
    static constexpr int TAB_SURVIVAL = 10;

    std::vector<int> tab_items[10]; // tabs 0..9
    bool initialized = false;

    int active_tab = 0;
    int scroll_row = 0;
    int max_scroll_row = 0;
    std::string search_text;
    bool dragging_scroll = false;

    // Per-frame interactive hitboxes
    CrRect panel_rect;
    CrRect tab_rects[TAB_COUNT];
    CrRect grid_rects[45];
    int grid_item_ids[45] = {0};
    int grid_count = 0;
    CrRect scroll_track;
    CrRect trash_rect;
    CrRect search_rect;

    void clear_hitboxes() {
        panel_rect = {};
        for (int i = 0; i < TAB_COUNT; i++) tab_rects[i] = {};
        for (int i = 0; i < 45; i++) { grid_rects[i] = {}; grid_item_ids[i] = 0; }
        grid_count = 0;
        scroll_track = {};
        trash_rect = {};
        search_rect = {};
    }

    static std::string lower_ascii(const std::string& s) {
        std::string o = s;
        for (char& c : o) c = (char)std::tolower((unsigned char)c);
        return o;
    }

    static bool has(const std::string& s, const char* sub) {
        return s.find(sub) != std::string::npos;
    }

    void init(const std::vector<std::string>& item_names, const std::vector<uint16_t>& item_to_state) {
        if (initialized || item_names.empty()) return;
        for (int t = 0; t < 10; t++) tab_items[t].clear();

        auto is_colored = [&](const std::string& n) {
            return has(n, "_wool") || has(n, "_carpet") || has(n, "terracotta") ||
                   has(n, "concrete") || has(n, "stained_glass") || has(n, "shulker_box") ||
                   has(n, "_candle") || has(n, "_banner") || has(n, "_bed");
        };
        auto is_redstone = [&](const std::string& n) {
            return has(n, "redstone") || has(n, "repeater") || has(n, "comparator") ||
                   has(n, "piston") || has(n, "observer") || has(n, "hopper") ||
                   has(n, "dropper") || has(n, "dispenser") || has(n, "lever") ||
                   has(n, "_button") || has(n, "pressure_plate") || has(n, "daylight_detector") ||
                   has(n, "target") || has(n, "tripwire") || has(n, "note_block") ||
                   has(n, "jukebox") || has(n, "rail") || has(n, "tnt") || has(n, "sculk_sensor") ||
                   has(n, "lightning_rod") || has(n, "crafter") || has(n, "copper_bulb") ||
                   has(n, "_door") || has(n, "_trapdoor") || has(n, "_fence_gate") || has(n, "minecart");
        };
        auto is_combat = [&](const std::string& n) {
            return has(n, "_sword") || has(n, "_helmet") || has(n, "_chestplate") ||
                   has(n, "_leggings") || has(n, "_boots") || n == "shield" ||
                   n == "bow" || n == "crossbow" || n == "arrow" || has(n, "_arrow") ||
                   n == "trident" || n == "mace" || n == "totem_of_undying" ||
                   n == "wind_charge" || n == "snowball" || n == "egg" || n == "end_crystal" ||
                   has(n, "horse_armor");
        };
        auto is_tool = [&](const std::string& n) {
            return has(n, "_pickaxe") || has(n, "_axe") || has(n, "_shovel") || has(n, "_hoe") ||
                   n == "shears" || n == "flint_and_steel" || n == "fishing_rod" ||
                   n == "compass" || n == "clock" || n == "spyglass" || n == "brush" ||
                   n == "lead" || n == "name_tag" || n == "bucket" || has(n, "_bucket") ||
                   has(n, "_boat") || has(n, "_raft") || n == "elytra" || n == "ender_pearl" ||
                   n == "firework_rocket" || n == "saddle" || n == "map" || n == "filled_map" ||
                   n == "writable_book" || n == "recovery_compass" || n == "bundle";
        };
        auto is_food = [&](const std::string& n) {
            static const char* kFoods[] = {
                "apple", "golden_apple", "enchanted_golden_apple", "bread", "carrot", "golden_carrot",
                "potato", "baked_potato", "beetroot", "beetroot_soup", "mushroom_stew", "rabbit_stew",
                "suspicious_stew", "beef", "cooked_beef", "porkchop", "cooked_porkchop",
                "chicken", "cooked_chicken", "mutton", "cooked_mutton", "rabbit", "cooked_rabbit",
                "cod", "cooked_cod", "salmon", "cooked_salmon", "tropical_fish", "pufferfish",
                "cookie", "cake", "pumpkin_pie", "melon_slice", "sweet_berries", "glow_berries",
                "honey_bottle", "milk_bucket", "dried_kelp", "chorus_fruit", "potion", "splash_potion",
                "lingering_potion", "ominous_bottle", "rotten_flesh", "spider_eye"
            };
            for (const char* f : kFoods) {
                if (n == f) return true;
            }
            return false;
        };
        auto is_functional = [&](const std::string& n) {
            return has(n, "crafting_table") || has(n, "furnace") || has(n, "smoker") ||
                   has(n, "chest") || has(n, "barrel") || has(n, "anvil") ||
                   has(n, "enchanting_table") || has(n, "brewing_stand") || has(n, "cauldron") ||
                   has(n, "loom") || has(n, "stonecutter") || has(n, "grindstone") ||
                   has(n, "cartography_table") || has(n, "smithing_table") || has(n, "fletching_table") ||
                   has(n, "lectern") || has(n, "composter") || has(n, "bell") ||
                   has(n, "torch") || has(n, "lantern") || has(n, "campfire") ||
                   has(n, "ladder") || has(n, "bookshelf") || has(n, "beehive") ||
                   has(n, "sign") || has(n, "armor_stand") || has(n, "painting") ||
                   has(n, "item_frame") || has(n, "flower_pot") || has(n, "beacon") ||
                   has(n, "conduit") || has(n, "lodestone") || has(n, "respawn_anchor") ||
                   has(n, "end_portal_frame") || has(n, "scaffolding");
        };
        auto is_natural = [&](const std::string& n) {
            return n == "grass_block" || n == "dirt" || n == "coarse_dirt" || n == "podzol" ||
                   n == "mycelium" || n == "sand" || n == "red_sand" || n == "gravel" ||
                   n == "clay" || n == "mud" || n == "ice" || n == "packed_ice" || n == "blue_ice" ||
                   n == "snow" || n == "snow_block" || n == "moss_block" || has(n, "_log") ||
                   has(n, "_leaves") || has(n, "_sapling") || has(n, "_ore") || has(n, "mushroom") ||
                   has(n, "grass") || has(n, "fern") || has(n, "tulip") || has(n, "orchid") ||
                   has(n, "flower") || n == "dandelion" || n == "poppy" || n == "allium" ||
                   n == "oxeye_daisy" || n == "cornflower" || n == "lily_of_the_valley" ||
                   n == "sunflower" || n == "rose_bush" || n == "peony" || n == "lilac" ||
                   n == "cactus" || n == "sugar_cane" || n == "bamboo" || n == "kelp" ||
                   n == "vine" || n == "pumpkin" || n == "melon" || n == "hay_block" ||
                   n == "obsidian" || n == "bedrock" || n == "netherrack" || n == "soul_sand" ||
                   n == "end_stone" || n == "sponge" || has(n, "coral") || has(n, "dripstone") ||
                   has(n, "amethyst") || has(n, "sculk");
        };

        for (int i = 1; i < (int)item_names.size(); i++) {
            const std::string& n = item_names[i];
            if (n.empty() || n == "air") continue;
            if (n == "debug_stick" || n == "knowledge_book" || n == "structure_void") continue;

            // Search tab holds every item
            tab_items[TAB_SEARCH].push_back(i);

            bool has_block = (i < (int)item_to_state.size() && item_to_state[i] > 0);
            if (is_combat(n)) tab_items[7].push_back(i);
            else if (is_tool(n)) tab_items[6].push_back(i);
            else if (is_food(n)) tab_items[8].push_back(i);
            else if (is_redstone(n)) tab_items[4].push_back(i);
            else if (is_colored(n)) tab_items[1].push_back(i);
            else if (is_functional(n)) tab_items[3].push_back(i);
            else if (is_natural(n)) tab_items[2].push_back(i);
            else if (has_block) tab_items[0].push_back(i);
            else tab_items[9].push_back(i);
        }
        initialized = true;
    }

    std::vector<int> get_visible_list(const std::vector<std::string>& item_names,
                                      const std::function<std::string(int)>& get_zh_name) {
        if (active_tab < 0 || active_tab >= 10) return {};
        if (active_tab != TAB_SEARCH || search_text.empty()) {
            return tab_items[active_tab];
        }
        std::string ql = lower_ascii(search_text);
        std::vector<int> out;
        for (int iid : tab_items[TAB_SEARCH]) {
            if (iid >= 0 && iid < (int)item_names.size()) {
                if (lower_ascii(item_names[iid]).find(ql) != std::string::npos) {
                    out.push_back(iid);
                    continue;
                }
            }
            if (lower_ascii(get_zh_name(iid)).find(ql) != std::string::npos) {
                out.push_back(iid);
            }
        }
        return out;
    }
};
