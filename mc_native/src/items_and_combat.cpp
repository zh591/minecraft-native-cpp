#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "automation_bridge.hpp"
#include "menu_ui.hpp"
#include "input_wndproc.hpp"
#include "game_tick.hpp"
#include "world_render.hpp"
#include "hud_and_inventory.hpp"

GLuint load_raw_texture_ex(const char* path, bool linear, bool repeat_x) {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> data;
    if (!read_rgba_asset(path, w, h, data)) return 0;

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat_x ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    return tex;
}
GLuint load_raw_texture(const char* path) {
    return load_raw_texture_ex(path, false, false);
}
EntityRaycastResult raycast_entity(const Player& player,
                                         const std::unordered_map<int, Entity>& entities,
                                         int my_eid,
                                         float max_dist) {
    EntityRaycastResult best;
    float ex, ey, ez;
    player.get_eye_pos(ex, ey, ez);
    float fdx, fdy, fdz;
    player.get_forward(fdx, fdy, fdz);

    double dx = fdx, dy = fdy, dz = fdz;
    double inv_dx = (std::abs(dx) > 1e-6) ? (1.0 / dx) : 1e9;
    double inv_dy = (std::abs(dy) > 1e-6) ? (1.0 / dy) : 1e9;
    double inv_dz = (std::abs(dz) > 1e-6) ? (1.0 / dz) : 1e9;

    for (const auto& kv : entities) {
        const Entity& e = kv.second;
        if (e.id == my_eid || !is_attackable_entity(e)) continue;
        double rx = e.render_inited ? e.render_x : e.x;
        double ry = e.render_inited ? e.render_y : e.y;
        double rz = e.render_inited ? e.render_z : e.z;
        constexpr double pick_r = 0.10; // Vanilla Entity.getPickRadius()
        double hw = (double)e.width * 0.5 + pick_r;
        double min_x = rx - hw;
        double max_x = rx + hw;
        double min_y = ry - pick_r;
        double max_y = ry + (double)e.height + pick_r;
        double min_z = rz - hw;
        double max_z = rz + hw;

        double tx1 = (min_x - (double)ex) * inv_dx;
        double tx2 = (max_x - (double)ex) * inv_dx;
        double tmin = std::min(tx1, tx2);
        double tmax = std::max(tx1, tx2);

        double ty1 = (min_y - (double)ey) * inv_dy;
        double ty2 = (max_y - (double)ey) * inv_dy;
        tmin = std::max(tmin, std::min(ty1, ty2));
        tmax = std::min(tmax, std::max(ty1, ty2));

        double tz1 = (min_z - (double)ez) * inv_dz;
        double tz2 = (max_z - (double)ez) * inv_dz;
        tmin = std::max(tmin, std::min(tz1, tz2));
        tmax = std::min(tmax, std::max(tz1, tz2));

        if (tmax >= tmin && tmax > 0.0) {
            double hit_t = (tmin > 0.0) ? tmin : 0.0;
            if (hit_t <= (double)max_dist && hit_t < best.dist) {
                best.hit = true;
                best.entity_id = e.id;
                best.dist = hit_t;
            }
        }
    }
    return best;
}
EntityRaycastResult raycast_interactable_entity(const Player& player,
                                              const std::unordered_map<int, Entity>& entities,
                                              int my_eid,
                                              const std::vector<std::string>& ent_names,
                                              float max_dist,
                                              double& out_hx, double& out_hy, double& out_hz) {
    EntityRaycastResult best;
    out_hx = out_hy = out_hz = 0.0;
    float ex, ey, ez;
    player.get_eye_pos(ex, ey, ez);
    float fdx, fdy, fdz;
    player.get_forward(fdx, fdy, fdz);
    double dx = fdx, dy = fdy, dz = fdz;
    double inv_dx = (std::abs(dx) > 1e-6) ? (1.0 / dx) : 1e9;
    double inv_dy = (std::abs(dy) > 1e-6) ? (1.0 / dy) : 1e9;
    double inv_dz = (std::abs(dz) > 1e-6) ? (1.0 / dz) : 1e9;

    auto is_interactable_ent = [&](const Entity& e, std::string& en) -> bool {
        if (e.is_item || e.is_projectile) return false;
        if (e.type == 73 || e.type == 60) { en = (e.type == 60) ? "glow_item_frame" : "item_frame"; return true; }
        if (e.type >= 0 && e.type < (int)ent_names.size()) en = ent_names[e.type];
        if (en == "villager" || en == "wandering_trader" || en == "armor_stand" ||
            en == "horse" || en == "donkey" || en == "mule" || en == "camel" || en == "camel_husk" ||
            en == "llama" || en == "trader_llama" || en == "wolf" || en == "cat" || en == "parrot" ||
            en == "sheep" || en == "cow" || en == "mooshroom" || en == "pig" || en == "allay" ||
            en == "iron_golem" || en == "strider" || en == "goat" || en == "happy_ghast" ||
            en.find("_boat") != std::string::npos || en.find("_raft") != std::string::npos ||
            en.find("minecart") != std::string::npos) {
            return true;
        }
        return false;
    };

    for (const auto& kv : entities) {
        const Entity& e = kv.second;
        if (e.id == my_eid) continue;
        std::string en;
        if (!is_interactable_ent(e, en)) continue;
        double rx = e.render_inited ? e.render_x : e.x;
        double ry = e.render_inited ? e.render_y : e.y;
        double rz = e.render_inited ? e.render_z : e.z;
        double min_x, max_x, min_y, max_y, min_z, max_z;
        if (e.type == 73 || e.type == 60) {
            double hw = 0.40, t = 0.08;
            int dir = e.data;
            if (dir == 0 || dir == 1) {
                min_x = rx - hw; max_x = rx + hw; min_y = ry - t; max_y = ry + t; min_z = rz - hw; max_z = rz + hw;
            } else if (dir == 4 || dir == 5) {
                min_x = rx - t; max_x = rx + t; min_y = ry - hw; max_y = ry + hw; min_z = rz - hw; max_z = rz + hw;
            } else {
                min_x = rx - hw; max_x = rx + hw; min_y = ry - hw; max_y = ry + hw; min_z = rz - t; max_z = rz + t;
            }
        } else {
            double hw = (double)e.width * 0.5 + 0.08;
            min_x = rx - hw; max_x = rx + hw;
            min_y = ry - 0.05; max_y = ry + (double)e.height + 0.08;
            min_z = rz - hw; max_z = rz + hw;
        }
        double tx1 = (min_x - (double)ex) * inv_dx;
        double tx2 = (max_x - (double)ex) * inv_dx;
        double tmin = std::min(tx1, tx2), tmax = std::max(tx1, tx2);
        double ty1 = (min_y - (double)ey) * inv_dy;
        double ty2 = (max_y - (double)ey) * inv_dy;
        tmin = std::max(tmin, std::min(ty1, ty2));
        tmax = std::min(tmax, std::max(ty1, ty2));
        double tz1 = (min_z - (double)ez) * inv_dz;
        double tz2 = (max_z - (double)ez) * inv_dz;
        tmin = std::max(tmin, std::min(tz1, tz2));
        tmax = std::min(tmax, std::max(tz1, tz2));
        if (tmax >= tmin && tmax > 0.0) {
            double hit_t = (tmin > 0.0) ? tmin : 0.0;
            if (hit_t <= (double)max_dist && hit_t < best.dist) {
                best.hit = true;
                best.entity_id = e.id;
                best.dist = hit_t;
                out_hx = ((double)ex + dx * hit_t) - rx;
                out_hy = ((double)ey + dy * hit_t) - ry;
                out_hz = ((double)ez + dz * hit_t) - rz;
            }
        }
    }
    return best;
}
bool is_food_item(int item_id) {
    if (item_id < 0 || item_id >= (int)g_item_names.size()) return false;
    const std::string& name = g_item_names[item_id];
    return g_food_names.find(name) != g_food_names.end();
}
void load_menu_ui_assets() {
    static bool s_loaded = false;
    if (s_loaded) return;
    s_loaded = true;

    {
        std::vector<uint8_t> vf_bytes;
        if (read_asset_file("mc_native/data/vanilla_font.bin", vf_bytes)) {
            g_ui.load_vanilla_font_bytes(std::move(vf_bytes));
        }
    }

    g_tex_btn = load_raw_texture("mc_native/data/ui_button.raw");
    g_tex_btn_hl = load_raw_texture("mc_native/data/ui_button_highlighted.raw");
    g_tex_btn_dis = load_raw_texture("mc_native/data/ui_button_disabled.raw");
    g_tex_slider = load_raw_texture("mc_native/data/ui_slider.raw");
    g_tex_slider_hl = load_raw_texture("mc_native/data/ui_slider_highlighted.raw");
    g_tex_handle = load_raw_texture("mc_native/data/ui_slider_handle.raw");
    g_tex_handle_hl = load_raw_texture("mc_native/data/ui_slider_handle_highlighted.raw");
    g_ui.set_widget_textures(g_tex_btn, g_tex_btn_hl, g_tex_btn_dis,
                             g_tex_slider, g_tex_slider_hl, g_tex_handle, g_tex_handle_hl);

    g_tex_header_sep = load_raw_texture_ex("mc_native/data/ui_header_sep.raw", false, true);
    g_tex_footer_sep = load_raw_texture_ex("mc_native/data/ui_footer_sep.raw", false, true);
    g_tex_title_logo = load_raw_texture_ex("mc_native/data/title_minecraft.raw", true, false);
    g_tex_title_edition = load_raw_texture_ex("mc_native/data/title_edition.raw", true, false);
    if (!g_panorama.init_and_load()) {
        g_tex_panorama = load_raw_texture_ex("mc_native/data/menu_panorama.raw", true, true);
    }
    {
        std::vector<std::string> splashes;
        read_text_lines_asset("mc_native/data/splashes.txt", splashes);
        std::vector<std::string> valid;
        valid.reserve(splashes.size());
        for (const auto& s : splashes) {
            std::string t = ClientConfig::trim(s);
            if (!t.empty()) valid.push_back(std::move(t));
        }
        if (g_test_title_flag) {
            g_title_splash = "100% pure!";
        } else if (!valid.empty()) {
            size_t idx = (size_t)((mc_plat::ticks_ms() * 2654435761ULL) ^ ((uint64_t)mc_plat::pid() * 40503ULL)) % valid.size();
            g_title_splash = valid[idx];
        }
    }
}
void ensure_server_list_assets() {
    static bool s_srv_loaded = false;
    if (s_srv_loaded) return;
    s_srv_loaded = true;
    g_tex_unknown_srv = load_raw_texture("mc_native/data/ui_unknown_server.raw");
    g_tex_srv_join = load_raw_texture("mc_native/data/ui_srv_join.raw");
    g_tex_srv_join_hl = load_raw_texture("mc_native/data/ui_srv_join_hl.raw");
    g_tex_ping_unreach = load_raw_texture("mc_native/data/ui_ping_unreachable.raw");
    for (int i = 0; i < 5; i++) {
        char p1[64], p2[64];
        snprintf(p1, sizeof(p1), "mc_native/data/ui_ping_%d.raw", i + 1);
        snprintf(p2, sizeof(p2), "mc_native/data/ui_pinging_%d.raw", i + 1);
        g_tex_ping[i] = load_raw_texture(p1);
        g_tex_pinging[i] = load_raw_texture(p2);
    }
}
void load_gameplay_item_data() {
    static bool s_loaded = false;
    if (s_loaded) return;
    s_loaded = true;

    read_text_lines_asset("mc_native/data/item_names.txt", g_item_names);
    std::vector<uint8_t> bin_buf;
    if (read_asset_file("mc_native/data/item_to_state.bin", bin_buf) && !bin_buf.empty()) {
        g_item_to_state.resize(bin_buf.size() / 2);
        std::memcpy(g_item_to_state.data(), bin_buf.data(), g_item_to_state.size() * 2);
    }
    if (read_asset_file("mc_native/data/item_uv.bin", bin_buf) && !bin_buf.empty()) {
        g_item_uv.resize(bin_buf.size() / sizeof(ItemUV));
        std::memcpy(g_item_uv.data(), bin_buf.data(), g_item_uv.size() * sizeof(ItemUV));
    }
    read_text_lines_asset("mc_native/data/entity_names.txt", g_entity_renderer.entity_type_names);

    g_tex_hotbar = load_raw_texture("mc_native/data/hotbar.raw");
    g_tex_hotbar_selection = load_raw_texture("mc_native/data/hotbar_selection.raw");
    g_tex_crosshair = load_raw_texture("mc_native/data/crosshair.raw");
    g_tex_heart_container = load_raw_texture("mc_native/data/heart_container.raw");
    g_tex_heart_full = load_raw_texture("mc_native/data/full.raw");
    g_tex_heart_half = load_raw_texture("mc_native/data/heart_half.raw");
    g_tex_food_empty = load_raw_texture("mc_native/data/food_empty.raw");
    g_tex_food_full = load_raw_texture("mc_native/data/food_full.raw");
    g_tex_food_half = load_raw_texture("mc_native/data/food_half.raw");
    g_tex_xp_bg = load_raw_texture("mc_native/data/xp_bg.raw");
    g_tex_xp_fill = load_raw_texture("mc_native/data/xp_fill.raw");
    g_tex_hud_armor_empty = load_raw_texture("mc_native/data/hud_armor_empty.raw");
    g_tex_hud_armor_half = load_raw_texture("mc_native/data/hud_armor_half.raw");
    g_tex_hud_armor_full = load_raw_texture("mc_native/data/hud_armor_full.raw");
    g_tex_hud_air = load_raw_texture("mc_native/data/hud_air.raw");
    g_tex_hud_air_bursting = load_raw_texture("mc_native/data/hud_air_bursting.raw");
    g_tex_hud_air_empty = load_raw_texture("mc_native/data/hud_air_empty.raw");
    g_tex_hud_offhand_left = load_raw_texture("mc_native/data/hud_offhand_left.raw");
    g_tex_item_shield = load_raw_texture("mc_native/data/item_shield.raw");
    g_tex_item_compass = load_raw_texture("mc_native/data/item_compass.raw");
    g_tex_item_crossbow = load_raw_texture("mc_native/data/item_crossbow.raw");
    g_tex_item_clock = load_raw_texture("mc_native/data/item_clock.raw");
    g_tex_item_recovery_compass = load_raw_texture("mc_native/data/item_recovery_compass.raw");
    g_tex_item_banner_cloth = load_raw_texture("mc_native/data/item_banner_cloth.raw");
}
void ensure_inventory_ui_assets() {
    static bool s_loaded = false;
    if (s_loaded) return;
    s_loaded = true;

    load_gameplay_item_data();

    g_tex_inventory = load_raw_texture("mc_native/data/inventory.raw");
    g_tex_crafting = load_raw_texture("mc_native/data/crafting_table.raw");
    g_tex_furnace = load_raw_texture("mc_native/data/furnace.raw");
    g_tex_blast_furnace = load_raw_texture("mc_native/data/blast_furnace.raw");
    g_tex_smoker = load_raw_texture("mc_native/data/smoker.raw");
    g_tex_generic_54 = load_raw_texture("mc_native/data/generic_54.raw");
    g_tex_furnace_lit = load_raw_texture("mc_native/data/furnace_lit.raw");
    g_tex_furnace_burn = load_raw_texture("mc_native/data/furnace_burn.raw");
    g_tex_slot_helmet = load_raw_texture("mc_native/data/slot_helmet.raw");
    g_tex_slot_chestplate = load_raw_texture("mc_native/data/slot_chestplate.raw");
    g_tex_slot_leggings = load_raw_texture("mc_native/data/slot_leggings.raw");
    g_tex_slot_boots = load_raw_texture("mc_native/data/slot_boots.raw");
    g_tex_slot_shield = load_raw_texture("mc_native/data/slot_shield.raw");

    g_tex_recipe_book = load_raw_texture("mc_native/data/ui_recipe_book.raw");
    g_tex_recipe_book_hl = load_raw_texture("mc_native/data/ui_recipe_book_hl.raw");
    g_tex_rb_bg = load_raw_texture("mc_native/data/recipe_book_bg.raw");
    g_tex_rb_tab = load_raw_texture("mc_native/data/rb_tab.raw");
    g_tex_rb_tab_sel = load_raw_texture("mc_native/data/rb_tab_sel.raw");
    g_tex_rb_filter_off = load_raw_texture("mc_native/data/rb_filter_off.raw");
    g_tex_rb_filter_off_hl = load_raw_texture("mc_native/data/rb_filter_off_hl.raw");
    g_tex_rb_filter_on = load_raw_texture("mc_native/data/rb_filter_on.raw");
    g_tex_rb_filter_on_hl = load_raw_texture("mc_native/data/rb_filter_on_hl.raw");
    g_tex_rb_furn_filter_off = load_raw_texture("mc_native/data/rb_furn_filter_off.raw");
    g_tex_rb_furn_filter_off_hl = load_raw_texture("mc_native/data/rb_furn_filter_off_hl.raw");
    g_tex_rb_furn_filter_on = load_raw_texture("mc_native/data/rb_furn_filter_on.raw");
    g_tex_rb_furn_filter_on_hl = load_raw_texture("mc_native/data/rb_furn_filter_on_hl.raw");
    g_tex_rb_slot_ok = load_raw_texture("mc_native/data/rb_slot_ok.raw");
    g_tex_rb_slot_no = load_raw_texture("mc_native/data/rb_slot_no.raw");
    g_tex_rb_slot_many_ok = load_raw_texture("mc_native/data/rb_slot_many_ok.raw");
    g_tex_rb_slot_many_no = load_raw_texture("mc_native/data/rb_slot_many_no.raw");
    g_tex_rb_overlay_bg = load_raw_texture("mc_native/data/rb_overlay_bg.raw");
    g_tex_rb_page_prev = load_raw_texture("mc_native/data/rb_page_prev.raw");
    g_tex_rb_page_prev_hl = load_raw_texture("mc_native/data/rb_page_prev_hl.raw");
    g_tex_rb_page_next = load_raw_texture("mc_native/data/rb_page_next.raw");
    g_tex_rb_page_next_hl = load_raw_texture("mc_native/data/rb_page_next_hl.raw");

    g_tex_cr_tab_items = load_raw_texture("mc_native/data/cr_tab_items.raw");
    g_tex_cr_tab_search = load_raw_texture("mc_native/data/cr_tab_search.raw");
    g_tex_cr_tab_inv = load_raw_texture("mc_native/data/cr_tab_inv.raw");
    g_tex_cr_scroller = load_raw_texture("mc_native/data/cr_scroller.raw");
    g_tex_cr_scroller_dis = load_raw_texture("mc_native/data/cr_scroller_dis.raw");
    g_tex_cr_ts[0] = load_raw_texture("mc_native/data/cr_tab_ts_1.raw");
    g_tex_cr_ts[1] = load_raw_texture("mc_native/data/cr_tab_ts_2.raw");
    g_tex_cr_ts[2] = load_raw_texture("mc_native/data/cr_tab_ts_7.raw");
    g_tex_cr_tu[0] = load_raw_texture("mc_native/data/cr_tab_tu_1.raw");
    g_tex_cr_tu[1] = load_raw_texture("mc_native/data/cr_tab_tu_2.raw");
    g_tex_cr_tu[2] = load_raw_texture("mc_native/data/cr_tab_tu_7.raw");
    g_tex_cr_bs[0] = load_raw_texture("mc_native/data/cr_tab_bs_1.raw");
    g_tex_cr_bs[1] = load_raw_texture("mc_native/data/cr_tab_bs_2.raw");
    g_tex_cr_bs[2] = load_raw_texture("mc_native/data/cr_tab_bs_7.raw");
    g_tex_cr_bu[0] = load_raw_texture("mc_native/data/cr_tab_bu_1.raw");
    g_tex_cr_bu[1] = load_raw_texture("mc_native/data/cr_tab_bu_2.raw");
    g_tex_cr_bu[2] = load_raw_texture("mc_native/data/cr_tab_bu_7.raw");
    g_tex_gm_bg = load_raw_texture("mc_native/data/gm_switcher_bg.raw");
    g_tex_gm_slot = load_raw_texture("mc_native/data/gm_slot.raw");
    g_tex_gm_sel = load_raw_texture("mc_native/data/gm_sel.raw");

    g_recipe_book.load("mc_native/data/recipes.bin");
    g_creative_inv.init(g_item_names, g_item_to_state);
}
void load_item_data() {
    load_menu_ui_assets();
    load_gameplay_item_data();
    ensure_inventory_ui_assets();
}
static bool is_flat_sprite_block_item(const std::string& name) {
    auto has = [&](const char* sub) { return name.find(sub) != std::string::npos; };
    if (name == "grass_block") return false;
    if (name == "bamboo") return true; // Keep bamboo_planks/mosaic/fence/stairs/block as 3D isometric blocks!
    if (has("mushroom") && !has("_block") && !has("_stem")) return true;
    static const char* kFlatTokens[] = {
        "torch", "lantern", "sign", "door", "rail", "sapling", "flower", "tulip",
        "orchid", "allium", "bluet", "daisy", "cornflower", "lily", "rose",
        "dandelion", "poppy", "peony", "lilac", "sunflower", "pitcher", "bush",
        "grass", "fern", "vine", "cobweb", "sugar_cane", "ladder",
        "pane", "iron_bars", "chain", "campfire", "lever", "redstone", "repeater",
        "comparator", "tripwire_hook", "flower_pot", "cake", "brewing_stand",
        "cauldron", "hopper", "banner", "bell", "candle", "cluster", "bud",
        "coral", "kelp", "seagrass", "fungus", "roots", "sprouts", "dripleaf",
        "lichen", "dripstone", "egg", "frogspawn", "bars", "string", "wheat",
        "carrots", "potatoes", "beetroots", "nether_wart", "cocoa", "spores",
        "resin_clump", "sculk_vein", "pale_hanging_moss", "eyeblossom",
        "wildflowers", "pink_petals", "leaf_litter", "cactus_flower",
        "short_dry_grass", "tall_dry_grass"
    };
    for (const char* tok : kFlatTokens) {
        if (has(tok)) return true;
    }
    return false;
}
static bool draw_block_icon_iso(float x, float y, float sz, uint16_t state_id) {
    const Model* m = g_blockdata.model_of(state_id);
    if (!m || m->quads.empty()) return false;

    // Vanilla GUI isometric camera: yaw = 225 deg, pitch = 30 deg, scale = 0.625 (block/block.json)
    const float cY = -0.70710678f, sY = -0.70710678f;
    const float cP = 0.86602540f, sP = 0.50000000f;
    float bdx = m->bb[3] - m->bb[0], bdy = m->bb[4] - m->bb[1], bdz = m->bb[5] - m->bb[2];
    bool is_full = (bdx > 0.90f && bdy > 0.90f && bdz > 0.90f);
    float mid_x = is_full ? 0.5f : (m->bb[0] + m->bb[3]) * 0.5f;
    float mid_y = is_full ? 0.5f : (m->bb[1] + m->bb[4]) * 0.5f;
    float mid_z = is_full ? 0.5f : (m->bb[2] + m->bb[5]) * 0.5f;
    float max_dim = std::max({bdx, bdy, bdz});
    float scale_mul = (max_dim > 0.05f && max_dim < 0.55f) ? std::min(1.45f, 0.72f / max_dim) : 1.0f;
    const float scale = sz * 0.625f * scale_mul;
    const float cx = x + sz * 0.5f;
    const float cy = y + sz * 0.5f;

    struct IsoQuad {
        size_t idx;
        float avg_pz;
        float sx[4], sy[4], u[4], v[4];
        float r, g, b;
    };
    std::vector<IsoQuad> drawn;
    drawn.reserve(m->quads.size());

    for (size_t qi = 0; qi < m->quads.size(); qi++) {
        const Quad& q = m->quads[qi];
        float rx[4], ry[4], rz[4], px[4], py[4], pz[4];
        float avg_pz = 0.0f;
        bool tinted_side = (q.cull >= 2 && q.cull <= 5 && (q.tint[0] != 255 || q.tint[1] != 255 || q.tint[2] != 255));
        float bnx = (q.cull == 5 ? 0.002f : (q.cull == 4 ? -0.002f : 0.0f));
        float bnz = (q.cull == 3 ? 0.002f : (q.cull == 2 ? -0.002f : 0.0f));
        for (int k = 0; k < 4; k++) {
            float vx = q.v[k][0] - mid_x + (tinted_side ? bnx : 0.0f);
            float vy = q.v[k][1] - mid_y;
            float vz = q.v[k][2] - mid_z + (tinted_side ? bnz : 0.0f);
            rx[k] = vx * cY - vz * sY;
            rz[k] = vx * sY + vz * cY;
            ry[k] = vy;
            px[k] = rx[k];
            py[k] = ry[k] * cP - rz[k] * sP;
            pz[k] = ry[k] * sP + rz[k] * cP;
            avg_pz += pz[k];
        }
        avg_pz *= 0.25f;

        // Rotated face normal in view space (larger pz faces camera)
        float e1x = px[1] - px[0], e1y = py[1] - py[0], e1z = pz[1] - pz[0];
        float e2x = px[2] - px[0], e2y = py[2] - py[0], e2z = pz[2] - pz[0];
        float nx = e1y * e2z - e1z * e2y;
        float nz = e1x * e2y - e1y * e2x;
        if (nz <= 0.001f) continue;

        // Unrotated world-space normal for directional GUI shading
        float u1x = q.v[1][0] - q.v[0][0], u1y = q.v[1][1] - q.v[0][1], u1z = q.v[1][2] - q.v[0][2];
        float u2x = q.v[2][0] - q.v[0][0], u2y = q.v[2][1] - q.v[0][1], u2z = q.v[2][2] - q.v[0][2];
        float unx = u1y * u2z - u1z * u2y;
        float uny = u1z * u2x - u1x * u2z;
        float unz = u1x * u2y - u1y * u2x;
        float ulen = std::sqrt(unx * unx + uny * uny + unz * unz);
        if (ulen > 1e-6f) uny /= ulen;

        float shade = 1.0f;
        if (q.pad0 <= 5) {
            if (q.pad0 == 1) shade = 1.00f;
            else if (q.pad0 == 0) shade = 0.50f;
            else if (nx < 0.0f) shade = 0.80f;
            else shade = 0.62f;
        } else {
            if (uny > 0.5f) shade = 1.00f;
            else if (uny < -0.5f) shade = 0.50f;
            else if (nx < 0.0f) shade = 0.80f;
            else shade = 0.62f;
        }

        IsoQuad iq;
        iq.idx = qi;
        iq.avg_pz = avg_pz;
        iq.r = shade * ((float)q.tint[0] / 255.0f);
        iq.g = shade * ((float)q.tint[1] / 255.0f);
        iq.b = shade * ((float)q.tint[2] / 255.0f);
        for (int k = 0; k < 4; k++) {
            iq.sx[k] = cx + px[k] * scale;
            iq.sy[k] = cy - py[k] * scale;
            iq.u[k] = q.v[k][3];
            iq.v[k] = q.v[k][4];
        }
        drawn.push_back(iq);
    }
    if (drawn.empty()) return false;

    std::stable_sort(drawn.begin(), drawn.end(), [](const IsoQuad& a, const IsoQuad& b) {
        if (std::abs(a.avg_pz - b.avg_pz) > 1e-4f) return a.avg_pz < b.avg_pz;
        return a.idx < b.idx;
    });

    for (const IsoQuad& iq : drawn) {
        g_ui.draw_atlas_quad(
            iq.sx[0], iq.sy[0], iq.u[0], iq.v[0],
            iq.sx[1], iq.sy[1], iq.u[1], iq.v[1],
            iq.sx[2], iq.sy[2], iq.u[2], iq.v[2],
            iq.sx[3], iq.sy[3], iq.u[3], iq.v[3],
            iq.r, iq.g, iq.b, 1.0f);
    }
    return true;
}

// Vanilla block/fence_inventory.json: 2 vertical posts + 2 horizontal rails rendered isometrically
static bool draw_fence_icon_iso(float x, float y, float sz, uint16_t state_id) {
    const Model* m = g_blockdata.model_of(state_id);
    if (!m || m->quads.empty()) return false;
    // Sample base wood/brick tile UV from first quad
    float umin = 1e9f, vmin = 1e9f, umax = -1e9f, vmax = -1e9f;
    for (int k = 0; k < 4; k++) {
        umin = std::min(umin, m->quads[0].v[k][3]); umax = std::max(umax, m->quads[0].v[k][3]);
        vmin = std::min(vmin, m->quads[0].v[k][4]); vmax = std::max(vmax, m->quads[0].v[k][4]);
    }
    if (umax <= umin || vmax <= vmin) return false;
    // Expand partial UV back to a full 16x16 tile rect when sampled from a narrow post face
    float tu = 16.0f / (float)g_blockdata.atlasW;
    float tv = 16.0f / (float)g_blockdata.atlasH;
    int col = std::clamp((int)std::floor(((umin + umax) * 0.5f) / tu), 0, (int)g_blockdata.cols - 1);
    int row = std::max(0, (int)std::floor(((vmin + vmax) * 0.5f) / tv));
    float u0 = col * tu + 1.5e-4f, u1 = (col + 1) * tu - 1.5e-4f;
    float v0 = row * tv + 1.5e-4f, v1 = (row + 1) * tv - 1.5e-4f;

    const float cY = -0.70710678f, sY = -0.70710678f;
    const float cP = 0.86602540f, sP = 0.50000000f;
    const float scale = sz * 0.625f;
    const float cx = x + sz * 0.5f, cy = y + sz * 0.5f;
    struct IsoQuad { float avg_pz; float sx[4], sy[4], u[4], v[4]; float sh; };
    std::vector<IsoQuad> drawn;
    auto push_box = [&](float x0, float y0, float z0, float x1, float y1, float z1) {
        auto emit = [&](float p[4][3], float uu[4], float vv[4], float sh) {
            float px[4], py[4], pz[4], apz = 0.0f;
            for (int k = 0; k < 4; k++) {
                float vx = p[k][0] - 0.5f, vy = p[k][1] - 0.5f, vz = p[k][2] - 0.5f;
                float rx = vx * cY - vz * sY, rz = vx * sY + vz * cY;
                px[k] = rx; py[k] = vy * cP - rz * sP; pz[k] = vy * sP + rz * cP;
                apz += pz[k];
            }
            float e1x = px[1] - px[0], e1y = py[1] - py[0];
            float e2x = px[2] - px[0], e2y = py[2] - py[0];
            if (e1x * e2y - e1y * e2x <= 0.001f) return;
            IsoQuad iq; iq.avg_pz = apz * 0.25f; iq.sh = sh;
            for (int k = 0; k < 4; k++) {
                iq.sx[k] = cx + px[k] * scale; iq.sy[k] = cy - py[k] * scale;
                iq.u[k] = uu[k]; iq.v[k] = vv[k];
            }
            drawn.push_back(iq);
        };
        float u_f[4] = { u0, u0, u1, u1 }, v_f[4] = { v0, v1, v1, v0 };
        float up[4][3] = {{x0,y1,z0},{x0,y1,z1},{x1,y1,z1},{x1,y1,z0}};
        float dn[4][3] = {{x0,y0,z1},{x0,y0,z0},{x1,y0,z0},{x1,y0,z1}};
        float nn[4][3] = {{x1,y1,z0},{x1,y0,z0},{x0,y0,z0},{x0,y1,z0}};
        float ss[4][3] = {{x0,y1,z1},{x0,y0,z1},{x1,y0,z1},{x1,y1,z1}};
        float ww[4][3] = {{x0,y1,z0},{x0,y0,z0},{x0,y0,z1},{x0,y1,z1}};
        float ee[4][3] = {{x1,y1,z1},{x1,y0,z1},{x1,y0,z0},{x1,y1,z0}};
        emit(up, u_f, v_f, 1.00f);
        emit(dn, u_f, v_f, 0.50f);
        emit(nn, u_f, v_f, 0.80f);
        emit(ss, u_f, v_f, 0.80f);
        emit(ww, u_f, v_f, 0.62f);
        emit(ee, u_f, v_f, 0.62f);
    };
    push_box(0.0f, 0.0f, 0.375f, 0.25f, 1.0f, 0.625f);
    push_box(0.75f, 0.0f, 0.375f, 1.0f, 1.0f, 0.625f);
    push_box(0.0f, 0.375f, 0.4375f, 1.0f, 0.5625f, 0.5625f);
    push_box(0.0f, 0.75f, 0.4375f, 1.0f, 0.9375f, 0.5625f);
    std::stable_sort(drawn.begin(), drawn.end(), [](const IsoQuad& a, const IsoQuad& b) {
        return a.avg_pz < b.avg_pz;
    });
    for (const auto& iq : drawn) {
        g_ui.draw_atlas_quad(iq.sx[0], iq.sy[0], iq.u[0], iq.v[0],
                             iq.sx[1], iq.sy[1], iq.u[1], iq.v[1],
                             iq.sx[2], iq.sy[2], iq.u[2], iq.v[2],
                             iq.sx[3], iq.sy[3], iq.u[3], iq.v[3],
                             iq.sh, iq.sh, iq.sh, 1.0f);
    }
    return true;
}

static bool draw_banner_icon(float x, float y, float sz, const std::string& rname) {
    struct DyeCol { const char* pre; float r, g, b; };
    static const DyeCol kDyes[] = {
        { "white_",      0.976f, 1.000f, 0.996f },
        { "orange_",     0.976f, 0.502f, 0.114f },
        { "magenta_",    0.780f, 0.306f, 0.741f },
        { "light_blue_", 0.227f, 0.702f, 0.855f },
        { "yellow_",     0.996f, 0.847f, 0.239f },
        { "lime_",       0.502f, 0.780f, 0.122f },
        { "pink_",       0.953f, 0.545f, 0.667f },
        { "light_gray_", 0.616f, 0.616f, 0.592f },
        { "gray_",       0.278f, 0.310f, 0.322f },
        { "cyan_",       0.086f, 0.612f, 0.612f },
        { "purple_",     0.537f, 0.196f, 0.722f },
        { "blue_",       0.235f, 0.267f, 0.667f },
        { "brown_",      0.514f, 0.329f, 0.196f },
        { "green_",      0.369f, 0.486f, 0.086f },
        { "red_",        0.690f, 0.180f, 0.149f },
        { "black_",      0.114f, 0.114f, 0.129f },
    };
    float dr = 0.95f, dg = 0.95f, db = 0.95f;
    for (const auto& d : kDyes) {
        size_t l = std::strlen(d.pre);
        if (rname.size() > l && rname.compare(0, l, d.pre) == 0) {
            dr = d.r; dg = d.g; db = d.b; break;
        }
    }
    // Wooden vertical post + top crossbar
    float px = x + sz * 0.44f, pw = std::max(1.5f, sz * 0.12f);
    g_ui.draw_rect(px - 0.5f, y + sz * 0.08f, pw + 1.0f, sz * 0.86f, 0.18f, 0.12f, 0.06f, 1.0f);
    g_ui.draw_rect(px, y + sz * 0.10f, pw, sz * 0.82f, 0.55f, 0.40f, 0.22f, 1.0f);
    float bx = x + sz * 0.24f, by = y + sz * 0.11f, bw = sz * 0.52f, bh = sz * 0.60f;
    g_ui.draw_rect(bx - 1.0f, y + sz * 0.06f, bw + 2.0f, std::max(2.0f, sz * 0.10f), 0.18f, 0.12f, 0.06f, 1.0f);
    g_ui.draw_rect(bx, y + sz * 0.07f, bw, std::max(1.5f, sz * 0.08f), 0.62f, 0.46f, 0.26f, 1.0f);
    // Banner cloth tinted by exact Vanilla dye color
    g_ui.draw_rect(bx - 1.0f, by + sz * 0.02f - 1.0f, bw + 2.0f, bh + 2.0f, 0.12f, 0.12f, 0.12f, 0.9f);
    if (g_tex_item_banner_cloth) {
        g_ui.draw_single_texture(g_tex_item_banner_cloth, bx, by + sz * 0.02f, bw, bh,
                                 0.0f, 0.0f, 1.0f, 1.0f, dr, dg, db, 1.0f, g_win_w, g_win_h);
    } else {
        g_ui.draw_rect(bx, by + sz * 0.02f, bw, bh, dr, dg, db, 1.0f);
    }
    return true;
}

int get_default_item_max_damage(const std::string& rname) {
    auto ends = [&](const char* s) {
        size_t l = std::strlen(s);
        return rname.size() >= l && rname.compare(rname.size() - l, l, s) == 0;
    };
    auto starts = [&](const char* p) {
        size_t l = std::strlen(p);
        return rname.size() >= l && rname.compare(0, l, p) == 0;
    };
    if (ends("_pickaxe") || ends("_axe") || ends("_shovel") || ends("_hoe") || ends("_sword")) {
        if (starts("wooden_")) return 59;
        if (starts("golden_")) return 32;
        if (starts("stone_")) return 131;
        if (starts("copper_")) return 190;
        if (starts("iron_")) return 250;
        if (starts("diamond_")) return 1561;
        if (starts("netherite_")) return 2031;
    }
    if (ends("_helmet")) {
        if (starts("leather_")) return 55;
        if (starts("golden_")) return 77;
        if (starts("chainmail_") || starts("iron_")) return 165;
        if (starts("copper_")) return 121;
        if (starts("diamond_")) return 363;
        if (starts("netherite_")) return 407;
        if (rname == "turtle_helmet") return 275;
    }
    if (ends("_chestplate")) {
        if (starts("leather_")) return 80;
        if (starts("golden_")) return 112;
        if (starts("chainmail_") || starts("iron_")) return 240;
        if (starts("copper_")) return 176;
        if (starts("diamond_")) return 528;
        if (starts("netherite_")) return 592;
    }
    if (ends("_leggings")) {
        if (starts("leather_")) return 75;
        if (starts("golden_")) return 105;
        if (starts("chainmail_") || starts("iron_")) return 225;
        if (starts("copper_")) return 165;
        if (starts("diamond_")) return 495;
        if (starts("netherite_")) return 555;
    }
    if (ends("_boots")) {
        if (starts("leather_")) return 65;
        if (starts("golden_")) return 91;
        if (starts("chainmail_") || starts("iron_")) return 195;
        if (starts("copper_")) return 143;
        if (starts("diamond_")) return 429;
        if (starts("netherite_")) return 481;
    }
    if (rname == "flint_and_steel" || rname == "fishing_rod" || rname == "wolf_armor" || rname == "brush") return 64;
    if (rname == "shears") return 238;
    if (rname == "carrot_on_a_stick") return 25;
    if (rname == "warped_fungus_on_a_stick") return 100;
    if (rname == "bow") return 384;
    if (rname == "crossbow") return 465;
    if (rname == "shield") return 336;
    if (rname == "trident") return 250;
    if (rname == "elytra") return 432;
    if (rname == "mace") return 500;
    return 0;
}

static void hsv_to_rgb_bar(float h, float& r, float& g, float& b) {
    float hp = h * 6.0f;
    int i = (int)std::floor(hp);
    float f = hp - (float)i;
    float q = 1.0f - f;
    switch (i % 6) {
        case 0: r = 1.0f; g = f;    b = 0.0f; break;
        case 1: r = q;    g = 1.0f; b = 0.0f; break;
        case 2: r = 0.0f; g = 1.0f; b = f;    break;
        case 3: r = 0.0f; g = q;    b = 1.0f; break;
        case 4: r = f;    g = 0.0f; b = 1.0f; break;
        default: r = 1.0f; g = 0.0f; b = q;   break;
    }
}

void draw_item_icon(float x, float y, float sz, int item_id, int count, int damage, int max_damage) {
    if (item_id <= 0) return;
    bool drew_tex = false;
    std::string rname = (item_id < (int)g_item_names.size()) ? g_item_names[item_id] : std::to_string(item_id);

    uint16_t state_id = 0;
    if (item_id < (int)g_item_to_state.size()) state_id = g_item_to_state[item_id];
    if (state_id == 0 && item_id < (int)g_item_names.size()) {
        static std::unordered_map<std::string, uint16_t> s_name_to_state;
        if (s_name_to_state.empty()) {
            for (uint32_t i = 1; i < g_blockdata.nStates; i++) {
                uint32_t nid = g_blockdata.states[i].name;
                if (nid < g_blockdata.nNames) {
                    const std::string& bn = g_blockdata.names[nid];
                    if (s_name_to_state.find(bn) == s_name_to_state.end()) {
                        s_name_to_state[bn] = (uint16_t)i;
                    }
                }
            }
        }
        auto it = s_name_to_state.find(rname);
        if (it != s_name_to_state.end()) state_id = it->second;
    }

    if (rname == "shield" && g_tex_item_shield != 0) {
        g_ui.draw_single_texture(g_tex_item_shield, x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f,
                                 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
        drew_tex = true;
    } else if (rname == "compass" && g_tex_item_compass != 0) {
        g_ui.draw_single_texture(g_tex_item_compass, x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f,
                                 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
        drew_tex = true;
    } else if (rname == "crossbow" && g_tex_item_crossbow != 0) {
        g_ui.draw_single_texture(g_tex_item_crossbow, x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f,
                                 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
        drew_tex = true;
    } else if (rname == "clock" && g_tex_item_clock != 0) {
        g_ui.draw_single_texture(g_tex_item_clock, x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f,
                                 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
        drew_tex = true;
    } else if (rname == "recovery_compass" && g_tex_item_recovery_compass != 0) {
        g_ui.draw_single_texture(g_tex_item_recovery_compass, x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f,
                                 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, g_win_w, g_win_h);
        drew_tex = true;
    } else if (rname.size() > 7 && rname.compare(rname.size() - 7, 7, "_banner") == 0) {
        drew_tex = draw_banner_icon(x, y, sz, rname);
    } else if (state_id > 0 && rname.size() > 6 && rname.compare(rname.size() - 6, 6, "_fence") == 0) {
        drew_tex = draw_fence_icon_iso(x, y, sz, state_id);
    }

    if (!drew_tex && state_id > 0 && state_id < g_blockdata.nStates && !is_flat_sprite_block_item(rname)) {
        const Model* m = g_blockdata.model_of(state_id);
        if (m && !m->quads.empty()) {
            float dx = m->bb[3] - m->bb[0];
            float dy = m->bb[4] - m->bb[1];
            float dz = m->bb[5] - m->bb[2];
            if (m->occl != 0 || (dx > 0.02f && dy > 0.02f && dz > 0.02f)) {
                drew_tex = draw_block_icon_iso(x, y, sz, state_id);
            }
        }
    }

    if (!drew_tex && item_id < (int)g_item_uv.size()) {
        const auto& uv = g_item_uv[item_id];
        if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
            g_ui.draw_texture(x + 1, y + 1, sz - 2, sz - 2, uv.u1, uv.v1, uv.u2, uv.v2);
            drew_tex = true;
        }
    }
    if (!drew_tex && state_id > 0 && state_id < g_blockdata.nStates) {
        const Model* m = g_blockdata.model_of(state_id);
        if (m && !m->quads.empty()) {
            const Quad& q = m->quads[0];
            float u1 = q.v[0][3], v1 = q.v[0][4];
            float u2 = q.v[2][3], v2 = q.v[2][4];
            if (u1 > u2) std::swap(u1, u2);
            if (v1 > v2) std::swap(v1, v2);
            g_ui.draw_texture(x + 1, y + 1, sz - 2, sz - 2, u1, v1, u2, v2);
            drew_tex = true;
        }
    }
    if (!drew_tex) {
        float br = 0.45f, bg = 0.50f, bb = 0.55f;
        if (rname.find("diamond") != std::string::npos) { br = 0.2f; bg = 0.75f; bb = 0.9f; }
        else if (rname.find("gold") != std::string::npos) { br = 0.9f; bg = 0.8f; bb = 0.2f; }
        else if (rname.find("iron") != std::string::npos) { br = 0.75f; bg = 0.75f; bb = 0.8f; }
        else if (rname.find("apple") != std::string::npos || rname.find("beef") != std::string::npos ||
                 rname.find("bread") != std::string::npos || rname.find("food") != std::string::npos) { br = 0.85f; bg = 0.35f; bb = 0.2f; }

        g_ui.draw_rect(x + 2, y + 2, sz - 4, sz - 4, br * 0.35f, bg * 0.35f, bb * 0.35f, 0.95f);
        // Highlight borders
        g_ui.draw_rect(x + 2, y + 2, sz - 4, 1.0f, br, bg, bb, 1.0f);
        g_ui.draw_rect(x + 2, y + sz - 3, sz - 4, 1.0f, br, bg, bb, 1.0f);
        g_ui.draw_rect(x + 2, y + 2, 1.0f, sz - 4, br, bg, bb, 1.0f);
        g_ui.draw_rect(x + sz - 3, y + 2, 1.0f, sz - 4, br, bg, bb, 1.0f);

        std::string tag = rname;
        size_t underscore = tag.find_last_of('_');
        if (underscore != std::string::npos && underscore + 1 < tag.size()) tag = tag.substr(underscore + 1);
        if (tag.size() > 4) tag = tag.substr(0, 4);
        g_ui.draw_string(tag, x + 3.0f, y + 4.0f, 0.85f, 1.0f, 1.0f, 1.0f, 1.0f, false);
    }
    if (damage > 0) {
        int md = (max_damage > 0) ? max_damage : get_default_item_max_damage(rname);
        if (md > 0) {
            float u = sz / 16.0f;
            float frac = std::clamp(1.0f - (float)damage / (float)md, 0.0f, 1.0f);
            float bx = std::floor(x + 2.0f * u);
            float by = std::floor(y + 13.0f * u);
            float bw = std::max(2.0f, std::floor(13.0f * u));
            float bh = std::max(2.0f, std::floor(2.0f * u));
            float fh = std::max(1.0f, std::floor(1.0f * u));
            float fw = std::floor(std::round(13.0f * frac) * u);
            if (frac > 0.0f && fw < 1.0f) fw = 1.0f;
            if (fw > bw) fw = bw;
            float dr = 0.0f, dg = 1.0f, db = 0.0f;
            hsv_to_rgb_bar(frac / 3.0f, dr, dg, db);
            g_ui.draw_rect(bx, by, bw, bh, 0.0f, 0.0f, 0.0f, 1.0f);
            if (fw > 0.0f) {
                g_ui.draw_rect(bx, by, fw, fh, dr, dg, db, 1.0f);
            }
        }
    }
    if (count > 1) {
        float num_scale = std::max(1.0f, std::round(sz / 16.0f));
        std::string cnt_str = std::to_string(count);
        float tw = g_ui.text_width(cnt_str, num_scale);
        float nx = std::floor(x + sz + num_scale - tw);
        float ny = std::floor(y + sz - 7.0f * num_scale);
        g_ui.draw_string(cnt_str, nx, ny, num_scale, 1.0f, 1.0f, 1.0f, 1.0f, true);
    }
}
float get_attack_cooldown_sec(int item_id) {
    if (item_id <= 0 || item_id >= (int)g_item_names.size()) return 0.25f;
    const std::string& n = g_item_names[item_id];
    auto ends = [&](const char* s) {
        size_t l = strlen(s);
        return n.size() >= l && n.compare(n.size() - l, l, s) == 0;
    };
    if (ends("_sword")) return 0.625f;   // 1.6 attack speed
    if (n == "trident") return 0.909f;   // 1.1
    if (n == "mace") return 1.667f;      // 0.6
    if (n == "wooden_axe" || n == "stone_axe") return 1.25f; // 0.8
    if (n == "iron_axe") return 1.111f;  // 0.9
    if (ends("_axe")) return 1.0f;       // 1.0 (diamond/netherite/golden/copper)
    if (ends("_pickaxe")) return 0.833f; // 1.2
    if (ends("_shovel")) return 1.0f;    // 1.0
    if (n == "wooden_hoe" || n == "golden_hoe") return 1.0f;
    if (n == "stone_hoe") return 0.5f;
    if (n == "iron_hoe") return 0.333f;
    return 0.25f;
}
