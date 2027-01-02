#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include <zlib.h>
#include "automation_bridge.hpp"
#include "menu_ui.hpp"
#include "input_wndproc.hpp"
#include "game_tick.hpp"
#include "world_render.hpp"
#include "hud_and_inventory.hpp"

#ifdef _WIN32
static void* g_default_himc = nullptr;
static bool g_ime_disabled = false;
typedef void* (WINAPI *PFN_ImmGetContext)(HWND);
typedef BOOL  (WINAPI *PFN_ImmReleaseContext)(HWND, void*);
typedef BOOL  (WINAPI *PFN_ImmSetOpenStatus)(void*, BOOL);
typedef BOOL  (WINAPI *PFN_ImmSetConversionStatus)(void*, DWORD, DWORD);
typedef BOOL  (WINAPI *PFN_ImmNotifyIME)(void*, DWORD, DWORD, DWORD);
typedef void* (WINAPI *PFN_ImmAssociateContext)(HWND, void*);
typedef BOOL  (WINAPI *PFN_ImmAssociateContextEx)(HWND, void*, DWORD);
struct ImmApi {
    bool loaded = false;
    PFN_ImmGetContext get_ctx = nullptr;
    PFN_ImmReleaseContext rel_ctx = nullptr;
    PFN_ImmSetOpenStatus set_open = nullptr;
    PFN_ImmSetConversionStatus set_conv = nullptr;
    PFN_ImmNotifyIME notify_ime = nullptr;
    PFN_ImmAssociateContext assoc = nullptr;
    PFN_ImmAssociateContextEx assoc_ex = nullptr;
    void ensure() {
        if (loaded) return;
        loaded = true;
        HMODULE h = LoadLibraryA("imm32.dll");
        if (!h) return;
        get_ctx    = (PFN_ImmGetContext)GetProcAddress(h, "ImmGetContext");
        rel_ctx    = (PFN_ImmReleaseContext)GetProcAddress(h, "ImmReleaseContext");
        set_open   = (PFN_ImmSetOpenStatus)GetProcAddress(h, "ImmSetOpenStatus");
        set_conv   = (PFN_ImmSetConversionStatus)GetProcAddress(h, "ImmSetConversionStatus");
        notify_ime = (PFN_ImmNotifyIME)GetProcAddress(h, "ImmNotifyIME");
        assoc      = (PFN_ImmAssociateContext)GetProcAddress(h, "ImmAssociateContext");
        assoc_ex   = (PFN_ImmAssociateContextEx)GetProcAddress(h, "ImmAssociateContextEx");
    }
};
static ImmApi g_imm;
void switch_to_english_ime(HWND hwnd) {
    // Intentionally no-op: never force-switch the user's keyboard layout or Chinese/English IME state.
    (void)hwnd;
}
void set_ime_enabled(bool enable) {
    if (g_headless_mode || !g_hwnd) return;
    g_imm.ensure();
    if (!enable) {
        if (!g_ime_disabled) {
            // Cancel any uncommitted composition buffer on our own window ONLY,
            // without changing keyboard layout or open/conversion status.
            if (g_imm.get_ctx) {
                void* himc = g_imm.get_ctx(g_hwnd);
                if (himc) {
                    if (g_imm.notify_ime) g_imm.notify_ime(himc, MC_NI_COMPOSITIONSTR, MC_CPS_CANCEL, 0);
                    if (g_imm.rel_ctx) g_imm.rel_ctx(g_hwnd, himc);
                }
            }
            if (g_imm.assoc) {
                void* prev = g_imm.assoc(g_hwnd, nullptr);
                if (prev) g_default_himc = prev;
            } else if (g_imm.assoc_ex) {
                g_imm.assoc_ex(g_hwnd, nullptr, 0);
            }
            g_ime_disabled = true;
        }
    } else if (g_ime_disabled) {
        if (g_default_himc && g_imm.assoc) g_imm.assoc(g_hwnd, g_default_himc);
        else if (g_imm.assoc_ex) g_imm.assoc_ex(g_hwnd, nullptr, MC_IACE_DEFAULT);
        g_ime_disabled = false;
    }
}
#elif defined(__ANDROID__)
void set_ime_enabled(bool enable) {
    mc_plat::android_show_soft_keyboard(enable);
}
#else
void set_ime_enabled(bool enable) {
    (void)enable;
}
#endif
void BlockBreakRenderer::init() {
    const char* vs = R"(#version 330 core
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
uniform mat4 u_proj;
uniform mat4 u_view;
out vec2 v_uv;
void main() {
v_uv = in_uv;
gl_Position = u_proj * (u_view * vec4(in_pos, 1.0));
})";
    const char* fs = R"(#version 330 core
in vec2 v_uv;
uniform sampler2D u_tex;
out vec4 out_col;
void main() {
vec4 texel = texture(u_tex, v_uv);
if (texel.a < 0.1) discard;
out_col = vec4(texel.rgb, 1.0);
})";
    prog = create_program(vs, fs);
    u_proj = glGetUniformLocation(prog, "u_proj");
    u_view = glGetUniformLocation(prog, "u_view");
    u_tex = glGetUniformLocation(prog, "u_tex");

    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    dyn_vbo.ensure_created();
    glBindBuffer(GL_ARRAY_BUFFER, dyn_vbo.id);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glBindVertexArray(0);

    uint32_t dw = 0, dh = 0;
    std::vector<uint8_t> buf;
    if (read_rgba_asset("mc_native/data/destroy_stages.rgba", dw, dh, buf, 1024)) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)dw, (GLsizei)dh, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
    }
}

void BlockBreakRenderer::render_stage(const Mat4& proj, const Mat4& view, int bx, int by, int bz, const Model* m, int stage) {
    if (!prog || !tex || stage < 0 || stage > 9) return;

    std::vector<float> v;
    double ox = 0.0, oz = 0.0;
    if (m) Player::block_xz_offset(m->flags, bx, bz, ox, oz);

    float su0 = (float)stage * 0.1f + 0.0005f;
    float su1 = (float)(stage + 1) * 0.1f - 0.0005f;
    const float eps = 0.0025f;

    auto emit_quad = [&](float x0, float y0, float z0, float u0, float v0,
                         float x1, float y1, float z1, float u1, float v1,
                         float x2, float y2, float z2, float u2, float v2,
                         float x3, float y3, float z3, float u3, float v3) {
        float pts[6][5] = {
            {x0, y0, z0, u0, v0}, {x1, y1, z1, u1, v1}, {x2, y2, z2, u2, v2},
            {x0, y0, z0, u0, v0}, {x2, y2, z2, u2, v2}, {x3, y3, z3, u3, v3}
        };
        for (int i = 0; i < 6; i++) v.insert(v.end(), pts[i], pts[i] + 5);
    };

    auto emit_box = [&](float cx1, float cy1, float cz1, float cx2, float cy2, float cz2) {
        float x1 = (float)bx + (float)ox + cx1 - eps;
        float y1 = (float)by + cy1 - eps;
        float z1 = (float)bz + (float)oz + cz1 - eps;
        float x2 = (float)bx + (float)ox + cx2 + eps;
        float y2 = (float)by + cy2 + eps;
        float z2 = (float)bz + (float)oz + cz2 + eps;
        emit_quad(x1, y1, z2, su0, 1.0f, x2, y1, z2, su1, 1.0f, x2, y2, z2, su1, 0.0f, x1, y2, z2, su0, 0.0f); // +Z
        emit_quad(x2, y1, z1, su0, 1.0f, x1, y1, z1, su1, 1.0f, x1, y2, z1, su1, 0.0f, x2, y2, z1, su0, 0.0f); // -Z
        emit_quad(x2, y1, z2, su0, 1.0f, x2, y1, z1, su1, 1.0f, x2, y2, z1, su1, 0.0f, x2, y2, z2, su0, 0.0f); // +X
        emit_quad(x1, y1, z1, su0, 1.0f, x1, y1, z2, su1, 1.0f, x1, y2, z2, su1, 0.0f, x1, y2, z1, su0, 0.0f); // -X
        emit_quad(x1, y2, z2, su0, 1.0f, x2, y2, z2, su1, 1.0f, x2, y2, z1, su1, 0.0f, x1, y2, z1, su0, 0.0f); // +Y
        emit_quad(x1, y1, z1, su0, 1.0f, x2, y1, z1, su1, 1.0f, x2, y1, z2, su1, 0.0f, x1, y1, z2, su0, 0.0f); // -Y
    };

    if (m && !m->boxes.empty()) {
        for (const auto& cb : m->boxes) {
            float cy2 = (m->flags & 2) ? std::min(cb.y2, 1.0f) : cb.y2;
            emit_box(cb.x1, cb.y1, cb.z1, cb.x2, cy2, cb.z2);
        }
    } else {
        emit_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
    }

    if (v.empty()) return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_DST_COLOR, GL_ZERO);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -1.0f);

    glUseProgram(prog);
    glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
    glUniformMatrix4fv(u_view, 1, GL_FALSE, view.m);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glUniform1i(u_tex, 0);

    glBindVertexArray(vao);
    dyn_vbo.upload(v.data(), v.size() * sizeof(float), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(v.size() / 5));
    glBindVertexArray(0);

    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
}
std::string get_held_item_name() {
    std::lock_guard<std::mutex> l(g_client.slotsMtx);
    int hslot = 36 + g_player.selected_slot;
    if (hslot >= 0 && hslot < (int)g_client.player_slots.size()) {
        int iid = g_client.player_slots[hslot].id;
        if (iid > 0 && iid < (int)g_item_names.size()) return g_item_names[iid];
    }
    return "";
}
float calc_break_progress_per_tick(const std::string& bn, const std::string& item_name,
                                          bool on_ground, bool in_water) {
    if (bn.empty()) return 0.0f;
    auto ends = [&](const std::string& s, const char* sfx) {
        size_t l = strlen(sfx);
        return s.size() >= l && s.compare(s.size() - l, l, sfx) == 0;
    };
    auto has = [&](const std::string& s, const char* sub) {
        return s.find(sub) != std::string::npos;
    };

    // Unbreakable
    if (bn == "bedrock" || bn == "barrier" || bn == "end_portal_frame" || bn == "end_portal" ||
        bn == "end_gateway" || bn == "reinforced_deepslate" || bn == "light" ||
        has(bn, "command_block")) {
        return 0.0f;
    }

    // Instant break (hardness == 0)
    if (bn == "short_grass" || bn == "tall_grass" || bn == "fern" || bn == "large_fern" ||
        bn == "dead_bush" || bn == "dandelion" || bn == "poppy" || bn == "blue_orchid" ||
        bn == "allium" || bn == "azure_bluet" || bn == "oxeye_daisy" || bn == "cornflower" ||
        bn == "lily_of_the_valley" || bn == "wither_rose" || bn == "sunflower" || bn == "lilac" ||
        bn == "rose_bush" || bn == "peony" || bn == "wheat" || bn == "carrots" ||
        bn == "potatoes" || bn == "beetroots" || bn == "sugar_cane" || bn == "tnt" ||
        bn == "slime_block" || bn == "honey_block" || bn == "scaffolding" || bn == "lily_pad" ||
        bn == "redstone_wire" || bn == "repeater" || bn == "comparator" ||
        bn == "azalea" || bn == "flowering_azalea" || bn == "moss_carpet" || bn == "pink_petals" ||
        bn == "leaf_litter" || bn == "wildflowers" || bn == "bush" || bn == "firefly_bush" ||
        bn == "cactus_flower" || bn == "vine" || bn == "glow_lichen" || bn == "brown_mushroom" ||
        bn == "red_mushroom" || bn == "sweet_berry_bush" || bn == "seagrass" ||
        bn == "tall_seagrass" || bn == "kelp" || bn == "kelp_plant" ||
        ends(bn, "_sapling") || ends(bn, "_tulip") || has(bn, "torch") || bn == "decorated_pot") {
        return 1.0f;
    }

    // Tool properties
    enum ToolKind { TOOL_NONE, TOOL_PICKAXE, TOOL_AXE, TOOL_SHOVEL, TOOL_HOE, TOOL_SHEARS, TOOL_SWORD };
    ToolKind tk = TOOL_NONE;
    int tier = 0; // 0:wood/gold, 1:stone, 2:iron, 3:diamond, 4:netherite
    float base_speed = 1.0f;
    if (ends(item_name, "_pickaxe"))      tk = TOOL_PICKAXE;
    else if (ends(item_name, "_axe"))     tk = TOOL_AXE;
    else if (ends(item_name, "_shovel"))  tk = TOOL_SHOVEL;
    else if (ends(item_name, "_hoe"))     tk = TOOL_HOE;
    else if (ends(item_name, "_sword"))   tk = TOOL_SWORD;
    else if (item_name == "shears")       tk = TOOL_SHEARS;

    if (tk == TOOL_SHEARS) {
        tier = 2; base_speed = 5.0f;
    } else if (tk != TOOL_NONE) {
        if (item_name.rfind("wooden_", 0) == 0)         { tier = 0; base_speed = 2.0f; }
        else if (item_name.rfind("golden_", 0) == 0)    { tier = 0; base_speed = 12.0f; }
        else if (item_name.rfind("stone_", 0) == 0)     { tier = 1; base_speed = 4.0f; }
        else if (item_name.rfind("copper_", 0) == 0)    { tier = 1; base_speed = 5.0f; }
        else if (item_name.rfind("iron_", 0) == 0)      { tier = 2; base_speed = 6.0f; }
        else if (item_name.rfind("diamond_", 0) == 0)   { tier = 3; base_speed = 8.0f; }
        else if (item_name.rfind("netherite_", 0) == 0) { tier = 4; base_speed = 9.0f; }
    }

    float hardness = 1.5f;
    ToolKind pref = TOOL_NONE;
    int req_tier = -1; // >=0 means wrong/under-tiered tool uses /100 instead of /30

    if (bn == "obsidian" || bn == "crying_obsidian" || bn == "respawn_anchor" || bn == "netherite_block") {
        hardness = 50.0f; pref = TOOL_PICKAXE; req_tier = 3;
    } else if (bn == "ancient_debris") {
        hardness = 30.0f; pref = TOOL_PICKAXE; req_tier = 3;
    } else if (bn == "ender_chest") {
        hardness = 22.5f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "iron_block" || bn == "raw_iron_block" || bn == "raw_gold_block" ||
               bn == "raw_copper_block" || bn == "coal_block" || bn == "diamond_block" ||
               bn == "emerald_block" || bn == "gold_block" || bn == "lapis_block" ||
               bn == "redstone_block" || bn == "copper_block") {
        hardness = (bn == "diamond_block" || bn == "emerald_block" || bn == "iron_block" ||
                    bn == "raw_iron_block" || bn == "raw_gold_block" || bn == "raw_copper_block" ||
                    bn == "coal_block" || bn == "redstone_block") ? 5.0f : 3.0f;
        pref = TOOL_PICKAXE;
        req_tier = (bn == "diamond_block" || bn == "emerald_block" || bn == "gold_block" || bn == "raw_gold_block") ? 2 :
                   ((bn == "coal_block" || bn == "redstone_block") ? 0 : 1);
    } else if (bn == "bone_block") {
        hardness = 2.0f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "magma_block") {
        hardness = 0.5f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (has(bn, "_ore")) {
        hardness = (bn.rfind("deepslate_", 0) == 0) ? 4.5f : 3.0f;
        pref = TOOL_PICKAXE;
        if (has(bn, "diamond") || has(bn, "emerald") || has(bn, "gold") || has(bn, "redstone")) req_tier = 2;
        else if (has(bn, "iron") || has(bn, "lapis") || has(bn, "copper")) req_tier = 1;
        else req_tier = 0;
    } else if (bn == "deepslate" || bn == "cobbled_deepslate") {
        hardness = (bn == "deepslate") ? 3.0f : 3.5f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "iron_door" || bn == "iron_trapdoor" || bn == "iron_bars" || bn == "chain" ||
               bn == "iron_chain" || bn == "anvil" || bn == "chipped_anvil" || bn == "damaged_anvil" ||
               bn == "hopper" || bn == "cauldron" || bn == "water_cauldron" || bn == "lava_cauldron" ||
               bn == "powder_snow_cauldron" || bn == "spawner") {
        hardness = (bn == "hopper" || bn == "cauldron" || bn.find("cauldron") != std::string::npos) ? 3.0f : 5.0f;
        pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "lantern" || bn == "soul_lantern" || bn == "furnace" || bn == "smoker" ||
               bn == "blast_furnace" || bn == "dispenser" || bn == "dropper" || bn == "observer" ||
               bn == "stonecutter" || bn == "grindstone") {
        hardness = 3.5f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "cobblestone" || bn == "mossy_cobblestone" || ends(bn, "_cobblestone") ||
               bn == "bricks" || bn == "brick_stairs" || bn == "brick_slab" || bn == "brick_wall" ||
               bn == "nether_bricks" || bn == "red_nether_bricks" ||
               has(bn, "cobblestone_") || has(bn, "blackstone_") || has(bn, "deepslate_")) {
        hardness = 2.0f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "stone" || bn == "andesite" || bn == "diorite" || bn == "granite" ||
               bn == "tuff" || bn == "calcite" || bn == "dripstone_block" ||
               has(bn, "stone_") || has(bn, "andesite_") || has(bn, "diorite_") || has(bn, "granite_") ||
               has(bn, "tuff_") || has(bn, "prismarine") || has(bn, "quartz") || has(bn, "purpur") ||
               has(bn, "_bricks") || has(bn, "terracotta") || has(bn, "concrete") ||
               has(bn, "smooth_stone") || bn == "basalt" || bn == "blackstone" || has(bn, "amethyst")) {
        hardness = 1.5f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "sandstone" || bn == "red_sandstone" || has(bn, "sandstone_")) {
        hardness = 0.8f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "rail" || bn == "powered_rail" || bn == "detector_rail" || bn == "activator_rail") {
        hardness = 0.7f; pref = TOOL_PICKAXE;
    } else if (bn == "netherrack") {
        hardness = 0.4f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (bn == "ice" || bn == "packed_ice" || bn == "blue_ice") {
        hardness = (bn == "blue_ice") ? 2.8f : 0.5f; pref = TOOL_PICKAXE;
    } else if (bn == "end_stone") {
        hardness = 3.0f; pref = TOOL_PICKAXE; req_tier = 0;
    } else if (has(bn, "concrete_powder")) {
        hardness = 0.5f; pref = TOOL_SHOVEL;
    } else if (bn == "moss_block" || bn == "pale_moss_block" || bn == "hay_block" ||
               bn == "nether_wart_block" || bn == "warped_wart_block" || bn == "sculk") {
        hardness = (bn == "moss_block" || bn == "pale_moss_block") ? 0.1f : (bn == "sculk" ? 0.2f : (bn == "hay_block" ? 0.5f : 1.0f));
        pref = TOOL_HOE;
    } else if (bn == "pumpkin" || bn == "carved_pumpkin" || bn == "jack_o_lantern" || bn == "melon" ||
               bn == "bamboo" || bn == "brown_mushroom_block" || bn == "red_mushroom_block" || bn == "mushroom_stem") {
        hardness = (bn == "brown_mushroom_block" || bn == "red_mushroom_block" || bn == "mushroom_stem") ? 0.2f : 1.0f;
        pref = TOOL_AXE;
    } else if (bn == "cactus") {
        hardness = 0.4f;
    } else if ((ends(bn, "_stairs") || ends(bn, "_slab") || ends(bn, "_fence") ||
                ends(bn, "_door") || ends(bn, "_trapdoor") || ends(bn, "_wall")) &&
               (has(bn, "copper") || has(bn, "iron") || has(bn, "mud_brick") || has(bn, "nether_brick") ||
                has(bn, "stone") || has(bn, "cobble") || has(bn, "brick") || has(bn, "quartz") ||
                has(bn, "prismarine") || has(bn, "purpur") || has(bn, "sandstone") || has(bn, "deepslate") ||
                has(bn, "blackstone") || has(bn, "tuff") || has(bn, "andesite") || has(bn, "granite") ||
                has(bn, "diorite") || has(bn, "basalt") || has(bn, "end_stone") ||
                has(bn, "oxidized") || has(bn, "weathered") || has(bn, "exposed") || has(bn, "waxed"))) {
        hardness = (has(bn, "copper") || has(bn, "iron")) ? 3.0f : 2.0f;
        pref = TOOL_PICKAXE;
        req_tier = has(bn, "copper") ? 1 : 0;
    } else if (ends(bn, "_log") || ends(bn, "_wood") || ends(bn, "_stem") || ends(bn, "_hyphae") ||
               ends(bn, "_planks") || ends(bn, "_stairs") || ends(bn, "_slab") || ends(bn, "_fence") ||
               ends(bn, "_fence_gate") || ends(bn, "_door") || ends(bn, "_trapdoor") || ends(bn, "_sign") ||
               bn == "crafting_table" || bn == "chest" || bn == "trapped_chest" || bn == "barrel" || bn == "bookshelf") {
        hardness = (bn == "chest" || bn == "trapped_chest" || bn == "crafting_table" || bn == "barrel") ? 2.5f :
                   (bn == "bookshelf" ? 1.5f : 2.0f);
        pref = TOOL_AXE;
    } else if (bn == "grass_block") {
        hardness = 0.6f; pref = TOOL_SHOVEL;
    } else if (bn == "dirt" || bn == "coarse_dirt" || bn == "rooted_dirt" || bn == "podzol" ||
               bn == "mycelium" || bn == "sand" || bn == "red_sand" || bn == "gravel" ||
               bn == "clay" || bn == "mud" || bn == "soul_sand" || bn == "soul_soil" ||
               bn == "farmland" || bn == "dirt_path") {
        hardness = (bn == "clay" || bn == "gravel" || bn == "farmland" || bn == "dirt_path") ? 0.6f : 0.5f;
        pref = TOOL_SHOVEL;
    } else if (bn == "snow_block" || bn == "snow") {
        hardness = (bn == "snow") ? 0.1f : 0.2f; pref = TOOL_SHOVEL; req_tier = 0;
    } else if (ends(bn, "_leaves")) {
        hardness = 0.2f; pref = (tk == TOOL_SHEARS) ? TOOL_SHEARS : TOOL_HOE;
    } else if (ends(bn, "_wool")) {
        hardness = 0.8f; pref = TOOL_SHEARS;
    } else if (has(bn, "glass")) {
        hardness = 0.3f;
    } else if (bn == "glowstone" || bn == "sea_lantern") {
        hardness = 0.3f;
    } else if (bn == "cobweb") {
        hardness = 4.0f; pref = (tk == TOOL_SHEARS) ? TOOL_SHEARS : TOOL_SWORD; req_tier = 0;
    }

    bool right_tool = (pref != TOOL_NONE && tk == pref);
    float speed = 1.0f;
    if (right_tool) {
        if (tk == TOOL_SHEARS && ends(bn, "_leaves")) speed = 15.0f;
        else if (tk == TOOL_SHEARS && ends(bn, "_wool")) speed = 5.0f;
        else if (tk == TOOL_SWORD && bn == "cobweb") speed = 15.0f;
        else speed = base_speed;
    }
    bool can_harvest = (req_tier < 0) || (right_tool && tier >= req_tier);

    // Vanilla Haste (id=2) and Mining Fatigue (id=3) mob effects
    int ha = g_client.hasteAmp.load();
    if (ha >= 0) speed *= 1.0f + 0.2f * (float)(ha + 1);
    int mf = g_client.miningFatigueAmp.load();
    if (mf >= 0) {
        static constexpr float kMF[4] = { 0.3f, 0.09f, 0.0027f, 0.00081f };
        speed *= kMF[std::min(mf, 3)];
    }

    if (!on_ground) speed *= 0.2f;
    if (in_water) speed *= 0.2f;
    return speed / hardness / (can_harvest ? 30.0f : 100.0f);
}
void lock_mouse(bool lock) {
    if (g_headless_mode) {
        g_mouse_locked = false;
        g_lmb_down = false;
        return;
    }
    g_mouse_locked = lock;
#ifdef _WIN32
    if (lock) {
        while (ShowCursor(FALSE) >= 0) {}
        SetCursor(NULL);
        if (g_hwnd) {
            RECT rc;
            GetClientRect(g_hwnd, &rc);
            MapWindowPoints(g_hwnd, NULL, (POINT*)&rc, 2);
            ClipCursor(&rc);
        }
    } else {
        g_lmb_down = false;
        ClipCursor(NULL);
        while (ShowCursor(TRUE) < 0) {}
        SetCursor(LoadCursor(NULL, IDC_ARROW));
    }
#elif defined(__ANDROID__)
    if (!lock) g_lmb_down = false;
#else
    if (!lock) g_lmb_down = false;
    mc_plat::linux_lock_mouse(lock);
#endif
}
void start_mining_block(const RaycastResult& block_res) {
    std::string bn;
    if (const std::string* pbn = g_blockdata.name_of(block_res.state)) bn = *pbn;
    if (g_meteor.is_on("autotool") && !g_baritone.is_running() && g_client.gameMode != 1) {
        int bslot = find_best_tool_slot(bn);
        if (bslot >= 0 && bslot < 9 && bslot != g_player.selected_slot) {
            g_player.selected_slot = bslot;
            g_client.send_held_slot(bslot);
            g_attack_cd_elapsed = 0.0f;
        }
    }
    std::string iname = get_held_item_name();
    float inc = calc_break_progress_per_tick(bn, iname, g_player.on_ground, g_player.is_eye_in_water(g_world, g_blockdata));
    bool sm_no_delay = false;
    if (const auto* sm = g_meteor.find("speedmine")) {
        if (sm->enabled) {
            inc *= std::max(1.0f, sm->get_float("multiplier", 1.4f));
            sm_no_delay = sm->get_bool("no_delay", true);
        }
    }
    g_client.send_block_action(0, block_res.bx, block_res.by, block_res.bz, block_res.face);
    if (g_debug_log_enabled) {
        log_debug("[SURV_MINE_START] block=" + bn + " item=" + iname + " inc=" + std::to_string(inc) +
                  " pos=(" + std::to_string(block_res.bx) + "," + std::to_string(block_res.by) + "," + std::to_string(block_res.bz) + ")");
    }
    if (inc >= 1.0f) {
        g_client.push_break_fx(block_res.bx, block_res.by, block_res.bz, g_world.get(block_res.bx, block_res.by, block_res.bz));
        g_world.set(block_res.bx, block_res.by, block_res.bz, 0);
        g_mining.active = false;
        g_mining.progress = 0.0f;
        g_mining.slot = -1;
        g_mining.finish_cooldown = sm_no_delay ? 0 : 5;
        if (g_debug_log_enabled) {
            log_debug("[SURV_MINE_DONE] instant=1 block=" + bn +
                      " pos=(" + std::to_string(block_res.bx) + "," + std::to_string(block_res.by) + "," + std::to_string(block_res.bz) + ")");
        }
    } else if (inc > 0.0f) {
        g_mining.active = true;
        g_mining.bx = block_res.bx; g_mining.by = block_res.by; g_mining.bz = block_res.bz;
        g_mining.face = block_res.face;
        g_mining.slot = g_player.selected_slot;
        g_mining.progress = 0.0f;
        g_mining.swing_tick = 1;
    } else {
        g_mining.active = false;
        g_mining.progress = 0.0f;
        g_mining.slot = -1;
    }
}
void tick_survival_mining(bool hold_mine, bool started_this_tick) {
    if (started_this_tick) return;
    // Match Vanilla MultiPlayerGameMode::continueDestroyBlock exact 6-tick (300ms) inter-break delay
    // so GrimAC FastBreak (delay < 275ms) never accumulates blockDelayBalance.
    bool cooling = (g_mining.finish_cooldown > 0);
    if (cooling) g_mining.finish_cooldown--;
    if (!hold_mine || g_client.gameMode == 1) {
        if (g_mining.active) {
            g_client.send_block_action(1, g_mining.bx, g_mining.by, g_mining.bz, 0);
            g_mining.active = false;
            g_mining.progress = 0.0f;
            g_mining.slot = -1;
        }
        return;
    }
    if (g_mining.active && g_mining.slot != g_player.selected_slot) {
        g_client.send_block_action(1, g_mining.bx, g_mining.by, g_mining.bz, 0);
        g_mining.active = false;
        g_mining.progress = 0.0f;
        g_mining.slot = -1;
    }
    RaycastResult hit = g_player.raycast(g_world, g_blockdata, current_block_reach());
    if (!hit.hit) {
        if (g_mining.active) {
            if (g_world.get(g_mining.bx, g_mining.by, g_mining.bz) != 0) {
                g_client.send_block_action(1, g_mining.bx, g_mining.by, g_mining.bz, 0);
            }
            g_mining.active = false;
            g_mining.progress = 0.0f;
            g_mining.slot = -1;
        }
        return;
    }
    if (g_mining.active && (hit.bx != g_mining.bx || hit.by != g_mining.by || hit.bz != g_mining.bz)) {
        if (g_world.get(g_mining.bx, g_mining.by, g_mining.bz) == 0) {
            // Block was already replaced by air on the server; avoid bogus ABORT and enforce Vanilla delay.
            bool sm_no_delay = false;
            if (const auto* sm = g_meteor.find("speedmine")) {
                if (sm->enabled) sm_no_delay = sm->get_bool("no_delay", true);
            }
            g_mining.active = false;
            g_mining.progress = 0.0f;
            g_mining.slot = -1;
            g_mining.finish_cooldown = sm_no_delay ? 0 : 5;
            return;
        }
        g_client.send_block_action(1, g_mining.bx, g_mining.by, g_mining.bz, 0);
        g_mining.active = false;
        g_mining.progress = 0.0f;
        g_mining.slot = -1;
    }
    if (!g_mining.active) {
        if (!cooling) {
            g_client.send_swing();
            g_hand_swing = 0.001f;
            start_mining_block(hit);
        }
        return;
    }
    g_mining.face = hit.face;
    if ((g_mining.swing_tick % 5) == 0) {
        g_client.send_swing();
        if (g_hand_swing == 0.0f || g_hand_swing > 0.85f) g_hand_swing = 0.001f;
    }
    g_mining.swing_tick++;

    std::string bn;
    if (const std::string* pbn = g_blockdata.name_of(hit.state)) bn = *pbn;
    std::string iname = get_held_item_name();
    float inc = calc_break_progress_per_tick(bn, iname, g_player.on_ground, g_player.is_eye_in_water(g_world, g_blockdata));
    bool sm_no_delay = false;
    if (const auto* sm = g_meteor.find("speedmine")) {
        if (sm->enabled) {
            inc *= std::max(1.0f, sm->get_float("multiplier", 1.4f));
            sm_no_delay = sm->get_bool("no_delay", true);
        }
    }
    if (inc <= 0.0f) {
        g_client.send_block_action(1, g_mining.bx, g_mining.by, g_mining.bz, 0);
        g_mining.active = false;
        g_mining.progress = 0.0f;
        g_mining.slot = -1;
        return;
    }
    g_mining.progress += inc;
    if (g_mining.progress >= 1.0f) {
        g_client.send_block_action(2, g_mining.bx, g_mining.by, g_mining.bz, g_mining.face);
        if (g_debug_log_enabled) {
            log_debug("[SURV_MINE_DONE] instant=0 block=" + bn + " ticks=" + std::to_string(g_mining.swing_tick) +
                      " pos=(" + std::to_string(g_mining.bx) + "," + std::to_string(g_mining.by) + "," + std::to_string(g_mining.bz) + ")");
        }
        g_client.push_break_fx(g_mining.bx, g_mining.by, g_mining.bz, g_world.get(g_mining.bx, g_mining.by, g_mining.bz));
        g_world.set(g_mining.bx, g_mining.by, g_mining.bz, 0);
        g_mining.active = false;
        g_mining.progress = 0.0f;
        g_mining.slot = -1;
        g_mining.finish_cooldown = sm_no_delay ? 0 : 5;
    }
}
void save_screenshot_bmp(const char* filename) {
    if (g_headless_mode && g_headless_fbo && glBindFramebuffer) {
        glBindFramebuffer(GL_FRAMEBUFFER, g_headless_fbo);
        glFinish();
    }
    std::vector<uint8_t> pixels(g_win_w * g_win_h * 4);
    glReadPixels(0, 0, g_win_w, g_win_h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    FILE* f = fopen(filename, "wb");
    if (!f) return;
    uint32_t file_size = 54 + g_win_w * g_win_h * 4;
    uint8_t bmp[54] = {
        'B', 'M',
        (uint8_t)(file_size & 0xFF), (uint8_t)((file_size >> 8) & 0xFF), (uint8_t)((file_size >> 16) & 0xFF), (uint8_t)((file_size >> 24) & 0xFF),
        0, 0, 0, 0,
        54, 0, 0, 0,
        40, 0, 0, 0,
        (uint8_t)(g_win_w & 0xFF), (uint8_t)((g_win_w >> 8) & 0xFF), (uint8_t)((g_win_w >> 16) & 0xFF), (uint8_t)((g_win_w >> 24) & 0xFF),
        (uint8_t)(g_win_h & 0xFF), (uint8_t)((g_win_h >> 8) & 0xFF), (uint8_t)((g_win_h >> 16) & 0xFF), (uint8_t)((g_win_h >> 24) & 0xFF),
        1, 0, 32, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0
    };
    fwrite(bmp, 1, 54, f);
    for (size_t i = 0; i < (size_t)g_win_w * g_win_h; i++) {
        uint8_t bgra[4] = { pixels[i * 4 + 2], pixels[i * 4 + 1], pixels[i * 4], 255 };
        fwrite(bgra, 1, 4, f);
    }
    fclose(f);
}

static void png_write_chunk(std::vector<uint8_t>& out, const char tag[4], const uint8_t* data, uint32_t len) {
    uint8_t be[4] = {
        (uint8_t)((len >> 24) & 0xFF), (uint8_t)((len >> 16) & 0xFF),
        (uint8_t)((len >> 8) & 0xFF),  (uint8_t)(len & 0xFF)
    };
    out.insert(out.end(), be, be + 4);
    out.insert(out.end(), (const uint8_t*)tag, (const uint8_t*)tag + 4);
    if (len > 0 && data) out.insert(out.end(), data, data + len);
    uLong c = crc32(0L, Z_NULL, 0);
    c = crc32(c, (const Bytef*)tag, 4);
    if (len > 0 && data) c = crc32(c, (const Bytef*)data, len);
    uint8_t cbe[4] = {
        (uint8_t)((c >> 24) & 0xFF), (uint8_t)((c >> 16) & 0xFF),
        (uint8_t)((c >> 8) & 0xFF),  (uint8_t)(c & 0xFF)
    };
    out.insert(out.end(), cbe, cbe + 4);
}

bool save_rgba_to_png_file(const std::filesystem::path& out_path, int w, int h, const uint8_t* rgba) {
    if (w <= 0 || h <= 0 || !rgba) return false;
    size_t row_bytes = (size_t)w * 4;
    std::vector<uint8_t> raw((size_t)h * (row_bytes + 1));
    for (int y = 0; y < h; y++) {
        uint8_t* dst = raw.data() + (size_t)y * (row_bytes + 1);
        dst[0] = 0; // filter None
        std::memcpy(dst + 1, rgba + (size_t)y * row_bytes, row_bytes);
    }
    uLongf comp_cap = compressBound((uLong)raw.size());
    std::vector<uint8_t> comp(comp_cap);
    if (compress2(comp.data(), &comp_cap, raw.data(), (uLong)raw.size(), Z_DEFAULT_COMPRESSION) != Z_OK) {
        return false;
    }
    std::vector<uint8_t> png;
    png.reserve(64 + comp_cap);
    static const uint8_t kSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    png.insert(png.end(), kSig, kSig + 8);
    uint8_t ihdr[13] = {
        (uint8_t)((w >> 24) & 0xFF), (uint8_t)((w >> 16) & 0xFF), (uint8_t)((w >> 8) & 0xFF), (uint8_t)(w & 0xFF),
        (uint8_t)((h >> 24) & 0xFF), (uint8_t)((h >> 16) & 0xFF), (uint8_t)((h >> 8) & 0xFF), (uint8_t)(h & 0xFF),
        8, 6, 0, 0, 0
    };
    png_write_chunk(png, "IHDR", ihdr, 13);
    png_write_chunk(png, "IDAT", comp.data(), (uint32_t)comp_cap);
    png_write_chunk(png, "IEND", nullptr, 0);
    std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write((const char*)png.data(), (std::streamsize)png.size());
    return ofs.good();
}

void capture_world_thumbnail_64x64() {
    if (g_win_w <= 0 || g_win_h <= 0) return;
    if (g_headless_mode && g_headless_fbo && glBindFramebuffer) {
        glBindFramebuffer(GL_FRAMEBUFFER, g_headless_fbo);
        glFinish();
    }
    int side = std::min(g_win_w, g_win_h);
    int x0 = (g_win_w - side) / 2;
    int y0 = (g_win_h - side) / 2;
    std::vector<uint8_t> sq((size_t)side * (size_t)side * 4);
    glReadPixels(x0, y0, side, side, GL_RGBA, GL_UNSIGNED_BYTE, sq.data());
    constexpr int OUT_S = 64;
    g_sp_pending_icon_rgba.assign((size_t)OUT_S * (size_t)OUT_S * 4, 255);
    for (int dy = 0; dy < OUT_S; dy++) {
        // Flip Y from OpenGL bottom-up to PNG top-down
        int sy0 = side - 1 - ((dy + 1) * side) / OUT_S + 1;
        int sy1 = side - 1 - (dy * side) / OUT_S + 1;
        sy0 = std::clamp(sy0, 0, side - 1);
        sy1 = std::clamp(sy1, sy0 + 1, side);
        for (int dx = 0; dx < OUT_S; dx++) {
            int sx0 = (dx * side) / OUT_S;
            int sx1 = std::max(sx0 + 1, ((dx + 1) * side) / OUT_S);
            sx1 = std::min(sx1, side);
            uint64_t r = 0, g = 0, b = 0, cnt = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                const uint8_t* row = sq.data() + (size_t)sy * (size_t)side * 4;
                for (int sx = sx0; sx < sx1; sx++) {
                    r += row[(size_t)sx * 4 + 0];
                    g += row[(size_t)sx * 4 + 1];
                    b += row[(size_t)sx * 4 + 2];
                    cnt++;
                }
            }
            if (cnt > 0) {
                uint8_t* out = g_sp_pending_icon_rgba.data() + ((size_t)dy * OUT_S + (size_t)dx) * 4;
                out[0] = (uint8_t)(r / cnt);
                out[1] = (uint8_t)(g / cnt);
                out[2] = (uint8_t)(b / cnt);
                out[3] = 255;
            }
        }
    }
    g_sp_icon_captured_once = true;
}
void append_utf8(std::string& s, uint32_t cp) {
    if (cp < 0x80) s += (char)cp;
    else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
    else { s += (char)(0xF0 | (cp >> 18)); s += (char)(0x80 | ((cp >> 12) & 0x3F)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
}
void pop_utf8(std::string& s) {
    while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}
