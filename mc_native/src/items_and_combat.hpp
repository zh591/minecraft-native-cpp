#pragma once
// Item tables, icon rendering, raw UI textures, and combat target/weapon helpers

GLuint load_raw_texture_ex(const char* path, bool linear, bool repeat_x);

GLuint load_raw_texture(const char* path);

struct EntityRaycastResult {
    bool hit = false;
    int entity_id = -1;
    double dist = 999.0;
};

inline bool is_attackable_entity(const Entity& e) {
    if (e.is_item) return false;
    int t = e.type;
    // Disallow projectiles and non-attackables:
    // 6: arrow, 123: spectral_arrow, 136: trident, 49: experience_orb, 48: experience_bottle,
    // 39: egg, 120: snowball, 52: fireball, 118: small_fireball, 37: dragon_fireball, 148: wither_skull,
    // 79: llama_spit, 113: shulker_bullet, 144: wind_charge, 18: breeze_wind_charge,
    // 3: area_effect_cloud, 15: block_display, 72: item_display, 132: text_display, 73: item_frame,
    // 60: glow_item_frame, 84: marker, 93: painting, 76: leash_knot
    if (t == 6 || t == 123 || t == 136 || t == 49 || t == 48 || t == 39 || t == 120 ||
        t == 52 || t == 118 || t == 37 || t == 148 || t == 79 || t == 113 || t == 144 ||
        t == 18 || t == 3 || t == 15 || t == 72 || t == 132 || t == 73 || t == 60 ||
        t == 84 || t == 93 || t == 76 || t == 71) {
        return false;
    }
    return true;
}

EntityRaycastResult raycast_entity(const Player& player,
                                         const std::unordered_map<int, Entity>& entities,
                                         int my_eid,
                                         float max_dist = 3.0f);

EntityRaycastResult raycast_interactable_entity(const Player& player,
                                              const std::unordered_map<int, Entity>& entities,
                                              int my_eid,
                                              const std::vector<std::string>& ent_names,
                                              float max_dist,
                                              double& out_hx, double& out_hy, double& out_hz);

inline std::vector<std::string> g_item_names;
inline std::vector<uint16_t> g_item_to_state;
inline std::vector<ItemUV> g_item_uv;
inline std::unordered_set<std::string> g_food_names = {
    "apple", "baked_potato", "beef", "beetroot", "beetroot_soup", "bread", "carrot", "chicken",
    "chorus_fruit", "cod", "cooked_beef", "cooked_chicken", "cooked_cod", "cooked_mutton",
    "cooked_porkchop", "cooked_rabbit", "cooked_salmon", "cookie", "dried_kelp",
    "enchanted_golden_apple", "golden_apple", "golden_carrot", "honey_bottle", "melon_slice",
    "mushroom_stew", "mutton", "poisonous_potato", "porkchop", "potato", "pufferfish",
    "pumpkin_pie", "rabbit", "rabbit_stew", "rotten_flesh", "salmon", "spider_eye",
    "suspicious_stew", "sweet_berries", "glow_berries", "tropical_fish", "milk_bucket",
    "potion", "ominous_bottle"
};

bool is_food_item(int item_id);


void load_menu_ui_assets();
void ensure_server_list_assets();
void load_gameplay_item_data();
void ensure_inventory_ui_assets();
void load_item_data();



int get_default_item_max_damage(const std::string& rname);
void draw_item_icon(float x, float y, float sz, int item_id, int count, int damage = 0, int max_damage = 0);


float get_attack_cooldown_sec(int item_id);

