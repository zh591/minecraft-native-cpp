#pragma once
// Chunk meshing engine using baked 26.2 BlockData
#include "gl.hpp"
#include "blockdata.hpp"
#include "client.hpp"
#include <vector>
#include <unordered_set>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <thread>
#include <algorithm>
#include <cstddef>

#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

struct BlockVertex {
    float x, y, z;
    float u, v;
    uint8_t r, g, b, a_pad;
    uint8_t sky, blk, ao, pad2;
};
static_assert(sizeof(BlockVertex) == 28, "BlockVertex must be 28 bytes");

static inline uint8_t pack_unorm8(float v) {
    int iv = (int)(v * 255.0f + 0.5f);
    if (iv < 0) iv = 0;
    else if (iv > 255) iv = 255;
    return (uint8_t)iv;
}

static inline BlockVertex make_bvert(float x, float y, float z, float u, float v,
                                     float r, float g, float b,
                                     float sky, float blk, float ao) {
    return BlockVertex{
        x, y, z,
        u, v,
        pack_unorm8(r), pack_unorm8(g), pack_unorm8(b), 255,
        pack_unorm8(sky), pack_unorm8(blk), pack_unorm8(ao), 0
    };
}

struct DayNightParams {
    float sun_x, sun_y, sun_z;
    float day_frac;
    float horizon_glow;
    float sky_factor;
    float min_light;
    float gamma;
    float sky_tint_r, sky_tint_g, sky_tint_b;
    float fog_r, fog_g, fog_b;
};

class ChunkMesher {
public:
    GLuint terrain_tex = 0;
    GLuint prog = 0;
    GLint u_proj = -1, u_view = -1;
    GLint u_fogColor = -1, u_fogStart = -1, u_fogEnd = -1, u_alphaCutoff = -1;
    GLint u_skyFactor = -1, u_minLight = -1, u_gamma = -1, u_useAO = -1, u_skyTint = -1;
    // Dedicated zero-discard shader for solid terrain blocks (restores mobile TBDR Early-Z / LRZ!)
    GLuint prog_solid = 0;
    GLint u_s_proj = -1, u_s_view = -1;
    GLint u_s_fogColor = -1, u_s_fogStart = -1, u_s_fogEnd = -1;
    GLint u_s_skyFactor = -1, u_s_minLight = -1, u_s_gamma = -1, u_s_useAO = -1, u_s_skyTint = -1;
    GLuint vao = 0;
    GLuint quad_ebo = 0;
    size_t quad_ebo_quads = 0;

    GLuint sky_prog = 0;
    GLuint end_sky_tex = 0;
    GLint u_sky_fwd = -1, u_sky_right = -1, u_sky_up = -1;
    GLint u_sky_aspect = -1, u_sky_tanHalfFov = -1;
    GLint u_sky_sunDir = -1, u_sky_dayFrac = -1, u_sky_horizonGlow = -1;
    GLint u_sky_fogColor = -1, u_sky_showSunMoon = -1;
    GLint u_sky_dim = -1, u_endSkyTex = -1;
    GLuint sky_vao = 0, sky_vbo = 0;

    // Vanilla 3D extruded blocky clouds
    GLuint cloud_prog = 0;
    GLint u_cloud_proj = -1, u_cloud_view = -1;
    GLint u_cloud_color = -1, u_cloud_fogColor = -1, u_cloud_camPos = -1;
    GLint u_cloud_start = -1, u_cloud_end = -1, u_cloud_alpha = -1;
    GLuint cloud_vao = 0, cloud_vbo = 0;
    int cloud_vert_count_ = 0;
    int cloud_w_ = 0, cloud_h_ = 0;
    std::vector<uint8_t> cloud_mask_;
    int last_cloud_cx_ = -999999, last_cloud_cz_ = -999999;

    // Biome colormaps (256x256 RGBA) & biome registry lookup
    std::vector<uint8_t> cm_grass_, cm_foliage_, cm_dry_foliage_;
    struct BiomeColorInfo {
        float temp = 0.8f;
        float down = 0.4f;
        uint8_t mod = 0; // 0=normal, 1=dark_forest, 2=swamp, 3=badlands, 4=pale_garden, 5=mangrove
        float wr = 63.0f / 255.0f, wg = 118.0f / 255.0f, wb = 228.0f / 255.0f;
        float gr = 145.0f / 255.0f, gg = 189.0f / 255.0f, gb = 89.0f / 255.0f;
        float fr = 119.0f / 255.0f, fg = 171.0f / 255.0f, fb = 47.0f / 255.0f;
        float dr = 166.0f / 255.0f, dg = 132.0f / 255.0f, db = 82.0f / 255.0f;
    };
    mutable std::mutex biome_cache_mtx_;
    std::vector<BiomeColorInfo> biome_colors_;
    uint32_t biome_reg_ver_ = 0;
    uint32_t atlas_cols_ = 1, atlas_w_ = 1, atlas_h_ = 1;

    // Animated block/fluid tiles (from anim_tiles.bin)
    struct AnimTile {
        uint32_t tile_idx = 0;
        uint16_t nframes = 0;
        uint16_t frametime = 1;
        uint8_t interpolate = 0;
        std::vector<uint16_t> seq_frame;
        std::vector<uint16_t> seq_time;
        std::vector<uint8_t> frames_rgba; // nframes * 16 * 16 * 4
        uint32_t total_ticks = 1;
        int last_tick_state = -1;
    };
    std::vector<AnimTile> anim_tiles_;
    double anim_clock_ticks_ = 0.0;
    std::unordered_set<uint16_t> lit_furnace_states_;
    std::unordered_set<uint32_t> lit_furnace_quads_;

    struct PreloadedData {
        struct MipLevel {
            int w = 0, h = 0;
            std::vector<uint8_t> rgba;
        };
        int cloud_w = 0, cloud_h = 0;
        std::vector<uint8_t> cloud_mask;
        std::vector<uint8_t> cm_grass, cm_foliage, cm_dry_foliage;
        int end_sky_w = 0, end_sky_h = 0;
        std::vector<uint8_t> end_sky_rgba;
        std::vector<AnimTile> anim_tiles;
        std::unordered_set<uint16_t> lit_furnace_states;
        std::unordered_set<uint32_t> lit_furnace_quads;
        MipLevel mips[3];
    };

    static void preload_cpu_data(const BlockData& bd, PreloadedData& out) {
        out = PreloadedData{};
        {
            uint32_t cw = 0, ch = 0;
            std::vector<uint8_t> crgba;
            if (read_rgba_asset("mc_native/data/clouds.raw", cw, ch, crgba, 1024) && cw > 0 && ch > 0) {
                out.cloud_w = (int)cw;
                out.cloud_h = (int)ch;
                out.cloud_mask.resize((size_t)out.cloud_w * out.cloud_h);
                for (int i = 0; i < out.cloud_w * out.cloud_h; i++) {
                    out.cloud_mask[i] = (crgba[i * 4 + 3] >= 128) ? 1 : 0;
                }
            }
        }
        {
            uint32_t cw = 0, ch = 0;
            read_rgba_asset("mc_native/data/colormap_grass.raw", cw, ch, out.cm_grass, 512);
            read_rgba_asset("mc_native/data/colormap_foliage.raw", cw, ch, out.cm_foliage, 512);
            read_rgba_asset("mc_native/data/colormap_dry_foliage.raw", cw, ch, out.cm_dry_foliage, 512);
            uint32_t esw = 0, esh = 0;
            if (read_rgba_asset("mc_native/data/env_end_sky.raw", esw, esh, out.end_sky_rgba, 512)) {
                out.end_sky_w = (int)esw;
                out.end_sky_h = (int)esh;
            }
        }
        {
            std::vector<uint8_t> abuf;
            if (read_asset_file("mc_native/data/anim_tiles.bin", abuf) && abuf.size() >= 8 &&
                std::memcmp(abuf.data(), "ANM1", 4) == 0) {
                size_t o = 4;
                uint32_t cnt = 0;
                std::memcpy(&cnt, abuf.data() + o, 4); o += 4;
                out.anim_tiles.reserve(cnt);
                for (uint32_t i = 0; i < cnt && o + 12 <= abuf.size(); i++) {
                    AnimTile at;
                    uint8_t nseq = 0, pad = 0;
                    std::memcpy(&at.tile_idx, abuf.data() + o, 4); o += 4;
                    std::memcpy(&at.nframes, abuf.data() + o, 2); o += 2;
                    std::memcpy(&at.frametime, abuf.data() + o, 2); o += 2;
                    at.interpolate = abuf[o++];
                    nseq = abuf[o++];
                    std::memcpy(&pad, abuf.data() + o, 1); o += 2;
                    if (o + (size_t)nseq * 4 > abuf.size()) break;
                    at.seq_frame.resize(nseq);
                    at.seq_time.resize(nseq);
                    for (uint8_t j = 0; j < nseq; j++) { std::memcpy(&at.seq_frame[j], abuf.data() + o, 2); o += 2; }
                    at.total_ticks = 0;
                    for (uint8_t j = 0; j < nseq; j++) {
                        std::memcpy(&at.seq_time[j], abuf.data() + o, 2); o += 2;
                        if (at.seq_time[j] == 0) at.seq_time[j] = 1;
                        at.total_ticks += at.seq_time[j];
                    }
                    size_t fbytes = (size_t)at.nframes * 16 * 16 * 4;
                    if (o + fbytes > abuf.size()) break;
                    at.frames_rgba.assign(abuf.data() + o, abuf.data() + o + fbytes);
                    o += fbytes;
                    out.anim_tiles.push_back(std::move(at));
                }
            }
        }
        // Detect lit furnace/blast_furnace/smoker states & front flame quads directly from baked atlas pixels
        if (!bd.atlas.empty() && bd.atlasW > 0 && bd.atlasH > 0) {
            int aw = (int)bd.atlasW, ah = (int)bd.atlasH;
            for (uint32_t st = 1; st < bd.nStates; st++) {
                const std::string* bn = bd.name_of((uint16_t)st);
                if (!bn || (*bn != "furnace" && *bn != "blast_furnace" && *bn != "smoker")) continue;
                const Model* m = bd.model_of((uint16_t)st);
                if (!m) continue;
                for (size_t qi = 0; qi < m->quads.size() && qi < 256; qi++) {
                    const Quad& q = m->quads[qi];
                    float u1 = q.v[0][3], u2 = q.v[0][3], v1 = q.v[0][4], v2 = q.v[0][4];
                    for (int k = 1; k < 4; k++) {
                        u1 = std::min(u1, q.v[k][3]); u2 = std::max(u2, q.v[k][3]);
                        v1 = std::min(v1, q.v[k][4]); v2 = std::max(v2, q.v[k][4]);
                    }
                    int px0 = std::clamp((int)std::floor(u1 * aw), 0, aw);
                    int px1 = std::clamp((int)std::ceil(u2 * aw), 0, aw);
                    int py0 = std::clamp((int)std::floor(v1 * ah), 0, ah);
                    int py1 = std::clamp((int)std::ceil(v2 * ah), 0, ah);
                    int fire_px = 0;
                    for (int py = py0; py < py1; py++) {
                        for (int px = px0; px < px1; px++) {
                            size_t o = ((size_t)py * aw + px) * 4;
                            if (o + 3 < bd.atlas.size() && bd.atlas[o + 3] >= 200 &&
                                bd.atlas[o + 0] >= 220 && bd.atlas[o + 1] >= 100 && bd.atlas[o + 2] <= 60) {
                                fire_px++;
                            }
                        }
                    }
                    if (fire_px >= 4) {
                        out.lit_furnace_states.insert((uint16_t)st);
                        out.lit_furnace_quads.insert((st << 8) | (uint32_t)qi);
                    }
                }
            }

            // Build custom alpha-weighted mip levels 1..3: preserve binary alpha ONLY for true cutout tiles,
            // keep smooth averaged alpha for translucent tiles like water & stained glass!
            const std::vector<uint8_t>* prev_ptr = &bd.atlas;
            int mw = (int)bd.atlasW, mh = (int)bd.atlasH;
            for (int lvl = 1; lvl <= 3; lvl++) {
                int nw = std::max(1, mw / 2);
                int nh = std::max(1, mh / 2);
                std::vector<uint8_t>& next_mip = out.mips[lvl - 1].rgba;
                out.mips[lvl - 1].w = nw;
                out.mips[lvl - 1].h = nh;
                next_mip.assign((size_t)nw * nh * 4, 0);
                const std::vector<uint8_t>& prev_mip = *prev_ptr;
                for (int y = 0; y < nh; y++) {
                    for (int x = 0; x < nw; x++) {
                        int sr_a = 0, sg_a = 0, sb_a = 0, sw_a = 0;
                        int sr_all = 0, sg_all = 0, sb_all = 0;
                        int sa = 0, max_a = 0, min_nz_a = 255, cnt_opaque = 0;
                        for (int dy = 0; dy < 2; dy++) {
                            int py = std::min(mh - 1, y * 2 + dy);
                            for (int dx = 0; dx < 2; dx++) {
                                int px = std::min(mw - 1, x * 2 + dx);
                                const uint8_t* p = &prev_mip[((size_t)py * mw + px) * 4];
                                int r = p[0], g = p[1], b = p[2], a = p[3];
                                sr_all += r; sg_all += g; sb_all += b;
                                sa += a;
                                if (a > max_a) max_a = a;
                                if (a == 255) cnt_opaque++;
                                if (a > 0) {
                                    if (a < min_nz_a) min_nz_a = a;
                                    sr_a += r * a;
                                    sg_a += g * a;
                                    sb_a += b * a;
                                    sw_a += a;
                                }
                            }
                        }
                        uint8_t* dst = &next_mip[((size_t)y * nw + x) * 4];
                        if (sw_a > 0) {
                            dst[0] = (uint8_t)((sr_a + sw_a / 2) / sw_a);
                            dst[1] = (uint8_t)((sg_a + sw_a / 2) / sw_a);
                            dst[2] = (uint8_t)((sb_a + sw_a / 2) / sw_a);
                        } else {
                            dst[0] = (uint8_t)(sr_all / 4);
                            dst[1] = (uint8_t)(sg_all / 4);
                            dst[2] = (uint8_t)(sb_all / 4);
                        }
                        bool is_cutout = (max_a == 255 && min_nz_a >= 250);
                        if (is_cutout) {
                            if (cnt_opaque >= 2) dst[3] = 255;
                            else if (cnt_opaque == 1) dst[3] = 140;
                            else dst[3] = 0;
                        } else {
                            dst[3] = (uint8_t)((sa + 2) / 4);
                        }
                    }
                }
                prev_ptr = &next_mip;
                mw = nw;
                mh = nh;
            }
        }
    }

    bool is_lit_furnace_state(uint16_t st) const {
        return lit_furnace_states_.count(st) != 0;
    }

    int get_block_emission_ex(const BlockData& bd, uint16_t st) const {
        int e = get_block_emission(bd, st);
        if (e == 0 && lit_furnace_states_.count(st)) return 13;
        return e;
    }

    static void sample_colormap(const std::vector<uint8_t>& cm, float temp, float down,
                                float& r, float& g, float& b, float fr, float fg, float fb) {
        if (cm.size() < 256 * 256 * 4) { r = fr; g = fg; b = fb; return; }
        float t = std::clamp(temp, 0.0f, 1.0f);
        float d = std::clamp(down, 0.0f, 1.0f) * t;
        int ix = std::clamp((int)((1.0f - t) * 255.0f), 0, 255);
        int iy = std::clamp((int)((1.0f - d) * 255.0f), 0, 255);
        size_t o = ((size_t)iy * 256 + ix) * 4;
        r = cm[o + 0] / 255.0f;
        g = cm[o + 1] / 255.0f;
        b = cm[o + 2] / 255.0f;
    }

    BiomeColorInfo build_biome_color(const std::string& name) const {
        BiomeColorInfo bi;
        auto hex_w = [&](uint32_t c) {
            bi.wr = ((c >> 16) & 0xFF) / 255.0f;
            bi.wg = ((c >> 8) & 0xFF) / 255.0f;
            bi.wb = (c & 0xFF) / 255.0f;
        };
        hex_w(0x3F76E4);
        if (name == "plains" || name == "sunflower_plains") { bi.temp = 0.8f; bi.down = 0.4f; }
        else if (name == "meadow") { bi.temp = 0.5f; bi.down = 0.8f; hex_w(0x0E4ECF); }
        else if (name == "cherry_grove") { bi.temp = 0.5f; bi.down = 0.8f; hex_w(0x5DB7EF); }
        else if (name == "forest" || name == "flower_forest") { bi.temp = 0.7f; bi.down = 0.8f; }
        else if (name == "birch_forest" || name == "old_growth_birch_forest") { bi.temp = 0.6f; bi.down = 0.6f; }
        else if (name == "dark_forest") { bi.temp = 0.7f; bi.down = 0.8f; bi.mod = 1; }
        else if (name == "pale_garden") { bi.temp = 0.7f; bi.down = 0.8f; bi.mod = 4; hex_w(0x76889D); }
        else if (name == "taiga" || name == "old_growth_spruce_taiga") { bi.temp = 0.25f; bi.down = 0.8f; }
        else if (name == "old_growth_pine_taiga") { bi.temp = 0.3f; bi.down = 0.8f; }
        else if (name == "snowy_taiga") { bi.temp = -0.5f; bi.down = 0.4f; hex_w(0x3D57D6); }
        else if (name == "snowy_plains" || name == "ice_spikes" || name == "snowy_slopes" || name == "frozen_peaks" || name == "jagged_peaks" || name == "grove") {
            bi.temp = 0.0f; bi.down = 0.5f; hex_w(0x3938C9);
        } else if (name == "windswept_hills" || name == "windswept_gravelly_hills" || name == "windswept_forest") {
            bi.temp = 0.2f; bi.down = 0.3f;
        } else if (name == "savanna" || name == "savanna_plateau" || name == "windswept_savanna") {
            bi.temp = 2.0f; bi.down = 0.0f;
        } else if (name == "jungle" || name == "sparse_jungle" || name == "bamboo_jungle") {
            bi.temp = 0.95f; bi.down = (name == "sparse_jungle" ? 0.8f : 0.9f);
        } else if (name == "desert") {
            bi.temp = 2.0f; bi.down = 0.0f;
        } else if (name == "badlands" || name == "eroded_badlands" || name == "wooded_badlands") {
            bi.temp = 2.0f; bi.down = 0.0f; bi.mod = 3;
        } else if (name == "swamp") {
            bi.temp = 0.8f; bi.down = 0.9f; bi.mod = 2; hex_w(0x617B64);
        } else if (name == "mangrove_swamp") {
            bi.temp = 0.8f; bi.down = 0.9f; bi.mod = 5; hex_w(0x3A7A6A);
        } else if (name == "river") { bi.temp = 0.5f; bi.down = 0.5f; }
        else if (name == "frozen_river") { bi.temp = 0.0f; bi.down = 0.5f; hex_w(0x3938C9); }
        else if (name == "beach" || name == "mushroom_fields") { bi.temp = 0.8f; bi.down = 0.4f; }
        else if (name == "snowy_beach") { bi.temp = 0.05f; bi.down = 0.3f; hex_w(0x3D57D6); }
        else if (name == "stony_shore" || name == "stony_peaks") { bi.temp = (name == "stony_peaks" ? 1.0f : 0.2f); bi.down = 0.3f; }
        else if (name == "warm_ocean") { bi.temp = 0.5f; bi.down = 0.5f; hex_w(0x43D5EE); }
        else if (name == "lukewarm_ocean" || name == "deep_lukewarm_ocean") { bi.temp = 0.5f; bi.down = 0.5f; hex_w(0x45ADF2); }
        else if (name == "cold_ocean" || name == "deep_cold_ocean") { bi.temp = 0.5f; bi.down = 0.5f; hex_w(0x3D57D6); }
        else if (name == "frozen_ocean" || name == "deep_frozen_ocean") { bi.temp = 0.0f; bi.down = 0.5f; hex_w(0x3938C9); }
        else if (name == "lush_caves") { bi.temp = 0.5f; bi.down = 0.5f; }
        else if (name == "dripstone_caves") { bi.temp = 0.8f; bi.down = 0.4f; }
        else if (name == "deep_dark") { bi.temp = 0.8f; bi.down = 0.4f; }

        sample_colormap(cm_grass_, bi.temp, bi.down, bi.gr, bi.gg, bi.gb, 145.0f/255.0f, 189.0f/255.0f, 89.0f/255.0f);
        sample_colormap(cm_foliage_, bi.temp, bi.down, bi.fr, bi.fg, bi.fb, 119.0f/255.0f, 171.0f/255.0f, 47.0f/255.0f);
        sample_colormap(cm_dry_foliage_, bi.temp, bi.down, bi.dr, bi.dg, bi.db, 166.0f/255.0f, 132.0f/255.0f, 82.0f/255.0f);

        if (bi.mod == 1) { // dark_forest: ((color & 0xFEFEFE) + 0x28340A) >> 1
            int gr = ((int)(bi.gr * 255) & 0xFE) + 0x28;
            int gg = ((int)(bi.gg * 255) & 0xFE) + 0x34;
            int gb = ((int)(bi.gb * 255) & 0xFE) + 0x0A;
            bi.gr = (gr >> 1) / 255.0f; bi.gg = (gg >> 1) / 255.0f; bi.gb = (gb >> 1) / 255.0f;
        } else if (bi.mod == 2) { // swamp
            bi.gr = 0x6A / 255.0f; bi.gg = 0x70 / 255.0f; bi.gb = 0x39 / 255.0f;
            bi.fr = 0x6A / 255.0f; bi.fg = 0x70 / 255.0f; bi.fb = 0x39 / 255.0f;
        } else if (bi.mod == 3) { // badlands
            bi.gr = 0x90 / 255.0f; bi.gg = 0x81 / 255.0f; bi.gb = 0x4D / 255.0f;
            bi.fr = 0x9E / 255.0f; bi.fg = 0x81 / 255.0f; bi.fb = 0x4D / 255.0f;
        } else if (bi.mod == 4) { // pale_garden
            bi.gr = 0x77 / 255.0f; bi.gg = 0x82 / 255.0f; bi.gb = 0x72 / 255.0f;
            bi.fr = 0x87 / 255.0f; bi.fg = 0x8D / 255.0f; bi.fb = 0x76 / 255.0f;
            bi.dr = 0xA0 / 255.0f; bi.dg = 0xA6 / 255.0f; bi.db = 0x9C / 255.0f;
        } else if (bi.mod == 5) { // mangrove_swamp
            bi.gr = 0x6A / 255.0f; bi.gg = 0x70 / 255.0f; bi.gb = 0x39 / 255.0f;
            bi.fr = 0x8D / 255.0f; bi.fg = 0xB1 / 255.0f; bi.fb = 0x27 / 255.0f;
        }
        return bi;
    }

    void sync_biomes_from_client(NetClient& client) {
        uint32_t v = client.biome_reg_ver.load();
        if (v == biome_reg_ver_ && !biome_colors_.empty()) return;
        std::vector<std::string> reg;
        {
            std::lock_guard<std::mutex> l(client.biomeMtx);
            reg = client.biome_registry;
        }
        if (reg.empty()) return;
        std::vector<BiomeColorInfo> table;
        table.reserve(reg.size());
        for (const auto& n : reg) table.push_back(build_biome_color(n));
        std::lock_guard<std::mutex> bl(biome_cache_mtx_);
        biome_colors_ = std::move(table);
        biome_reg_ver_ = v;
    }

    BiomeColorInfo lookup_biome_color(uint16_t bid) const {
        if (bid < biome_colors_.size()) return biome_colors_[bid];
        return BiomeColorInfo{};
    }

    void tick_animations(double dt, bool enabled = true) {
        if (!enabled || terrain_tex == 0 || anim_tiles_.empty() || atlas_cols_ == 0) return;
        anim_clock_ticks_ += dt * 20.0;
        int cur_tick = (int)std::floor(anim_clock_ticks_);
        double frac_tick = anim_clock_ticks_ - (double)cur_tick;

        glBindTexture(GL_TEXTURE_2D, terrain_tex);
        static uint8_t m0[16 * 16 * 4], m1[8 * 8 * 4], m2[4 * 4 * 4], m3[2 * 2 * 4];
#ifdef __ANDROID__
        int updated_this_frame = 0;
#endif
        for (auto& at : anim_tiles_) {
            if (at.nframes == 0 || at.seq_frame.empty() || at.total_ticks == 0) continue;
            uint32_t t = (uint32_t)cur_tick % at.total_ticks;
#ifdef __ANDROID__
            int state_key = (int)(t / 4); // 5 Hz throttle on mobile to prevent Adreno texture ghosting
#else
            int state_key = at.interpolate ? (int)(anim_clock_ticks_ * 4.0) : (int)t;
#endif
            if (state_key == at.last_tick_state) continue;
#ifdef __ANDROID__
            if (updated_this_frame >= 4) continue;
            updated_this_frame++;
#endif
            at.last_tick_state = state_key;

            uint32_t acc = 0;
            size_t si = 0;
            for (; si < at.seq_time.size(); si++) {
                if (t < acc + at.seq_time[si]) break;
                acc += at.seq_time[si];
            }
            if (si >= at.seq_frame.size()) si = 0;
            uint16_t fa = at.seq_frame[si];
            const uint8_t* pa = at.frames_rgba.data() + (size_t)fa * 16 * 16 * 4;
            if (at.interpolate && at.seq_frame.size() > 1 && at.seq_time[si] > 0) {
                uint16_t fb = at.seq_frame[(si + 1) % at.seq_frame.size()];
                const uint8_t* pb = at.frames_rgba.data() + (size_t)fb * 16 * 16 * 4;
                float alpha = std::clamp((float)((double)(t - acc) + frac_tick) / (float)at.seq_time[si], 0.0f, 1.0f);
                for (int i = 0; i < 16 * 16 * 4; i++) {
                    m0[i] = (uint8_t)std::lround((1.0f - alpha) * pa[i] + alpha * pb[i]);
                }
            } else {
                std::memcpy(m0, pa, sizeof(m0));
            }

            int tx = (int)(at.tile_idx % atlas_cols_) * 16;
            int ty = (int)(at.tile_idx / atlas_cols_) * 16;
            glTexSubImage2D(GL_TEXTURE_2D, 0, tx, ty, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, m0);

            auto down_mip = [](const uint8_t* src, int sw, int sh, uint8_t* dst) {
                int dw = sw / 2, dh = sh / 2;
                for (int y = 0; y < dh; y++) {
                    for (int x = 0; x < dw; x++) {
                        int sra = 0, sga = 0, sba = 0, swa = 0, sa = 0, sr = 0, sg = 0, sb = 0, cnt255 = 0, min_nz = 255, max_a = 0;
                        for (int dy = 0; dy < 2; dy++) {
                            for (int dx = 0; dx < 2; dx++) {
                                const uint8_t* p = src + ((size_t)(y * 2 + dy) * sw + (x * 2 + dx)) * 4;
                                int a = p[3];
                                sr += p[0]; sg += p[1]; sb += p[2]; sa += a;
                                if (a > max_a) max_a = a;
                                if (a == 255) cnt255++;
                                if (a > 0) {
                                    if (a < min_nz) min_nz = a;
                                    sra += p[0] * a; sga += p[1] * a; sba += p[2] * a; swa += a;
                                }
                            }
                        }
                        uint8_t* o = dst + ((size_t)y * dw + x) * 4;
                        if (swa > 0) {
                            o[0] = (uint8_t)((sra + swa / 2) / swa);
                            o[1] = (uint8_t)((sga + swa / 2) / swa);
                            o[2] = (uint8_t)((sba + swa / 2) / swa);
                        } else {
                            o[0] = (uint8_t)(sr / 4); o[1] = (uint8_t)(sg / 4); o[2] = (uint8_t)(sb / 4);
                        }
                        bool is_cutout = (max_a == 255 && min_nz >= 250);
                        if (is_cutout) o[3] = (cnt255 >= 2) ? 255 : (cnt255 == 1 ? 140 : 0);
                        else o[3] = (uint8_t)((sa + 2) / 4);
                    }
                }
            };
            down_mip(m0, 16, 16, m1);
            glTexSubImage2D(GL_TEXTURE_2D, 1, tx >> 1, ty >> 1, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, m1);
            down_mip(m1, 8, 8, m2);
            glTexSubImage2D(GL_TEXTURE_2D, 2, tx >> 2, ty >> 2, 4, 4, GL_RGBA, GL_UNSIGNED_BYTE, m2);
            down_mip(m2, 4, 4, m3);
            glTexSubImage2D(GL_TEXTURE_2D, 3, tx >> 3, ty >> 3, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, m3);
        }
    }

    static void eval_lightmap_rgb(float sky_01, float blk_01, const DayNightParams& dn,
                                  float& out_r, float& out_g, float& out_b) {
        auto gb = [](float lvl) {
            lvl = std::clamp(lvl, 0.0f, 1.0f);
            return lvl / (4.0f - 3.0f * lvl);
        };
        auto not_gamma = [](float v) {
            float iv = 1.0f - std::clamp(v, 0.0f, 1.0f);
            float iv2 = iv * iv;
            return 1.0f - iv2 * iv2;
        };
        float sb = gb(sky_01) * dn.sky_factor;
        float blk = std::clamp(blk_01, 0.0f, 1.0f);
        float bb = gb(blk) * 1.45f;
        float t = 2.0f * blk - 1.0f;
        float mix_w = 0.85f * (t * t);
        float bl_r = 1.00f * bb;
        float bl_g = (0.72f + 0.24f * mix_w) * bb;
        float bl_b = (0.44f + 0.44f * mix_w) * bb;
        float cr = std::clamp(dn.min_light + dn.sky_tint_r * sb + bl_r, 0.0f, 1.0f);
        float cg = std::clamp(dn.min_light + dn.sky_tint_g * sb + bl_g, 0.0f, 1.0f);
        float cb = std::clamp(dn.min_light + dn.sky_tint_b * sb + bl_b, 0.0f, 1.0f);
        cr = cr + (not_gamma(cr) - cr) * dn.gamma;
        cg = cg + (not_gamma(cg) - cg) * dn.gamma;
        cb = cb + (not_gamma(cb) - cb) * dn.gamma;
        out_r = std::clamp(cr, 0.0f, 1.0f);
        out_g = std::clamp(cg, 0.0f, 1.0f);
        out_b = std::clamp(cb, 0.0f, 1.0f);
    }

    // XRay module state
    struct XRayConfig {
        bool enabled = false;
        bool ores = true;
        bool storage = true;
        bool fluids = false;
    };
    bool xray_enabled = false;
    bool xray_ores = true;
    bool xray_storage = true;
    bool xray_fluids = false;

    XRayConfig get_xray_config() const {
        return XRayConfig{xray_enabled, xray_ores, xray_storage, xray_fluids};
    }

    static bool is_xray_target(const BlockData& bd, uint16_t st, const XRayConfig& xr) {
        if (st == 0 || bd.is_air(st)) return false;
        const std::string* pbn = bd.name_of(st);
        if (!pbn) return false;
        const std::string& bn = *pbn;
        if (xr.ores) {
            if (bn.find("_ore") != std::string::npos || bn == "ancient_debris" ||
                bn == "diamond_block" || bn == "emerald_block" || bn == "gold_block" ||
                bn == "iron_block" || bn == "raw_iron_block" || bn == "raw_gold_block" ||
                bn == "obsidian" || bn == "crying_obsidian" || bn == "spawner" ||
                bn == "gilded_blackstone") {
                return true;
            }
        }
        if (xr.storage) {
            if (bn == "chest" || bn == "trapped_chest" || bn == "ender_chest" ||
                bn == "barrel" || bn.find("shulker_box") != std::string::npos ||
                bn == "hopper" || bn == "furnace" || bn == "blast_furnace" ||
                bn == "smoker" || bn == "crafting_table") {
                return true;
            }
        }
        if (xr.fluids) {
            if (bn == "lava" || bn == "water") return true;
        }
        return false;
    }

    bool is_xray_target(const BlockData& bd, uint16_t st) const {
        return is_xray_target(bd, st, get_xray_config());
    }

    static DayNightParams compute_day_night_params(int64_t day_time, bool bright_lighting, int dim_kind = 0) {
        DayNightParams p{};
        if (dim_kind == 1) { // The Nether
            p.sun_x = 0.0f; p.sun_y = -1.0f; p.sun_z = 0.0f;
            p.day_frac = 0.0f;
            p.horizon_glow = 0.0f;
            p.sky_factor = 0.0f;
            p.min_light = bright_lighting ? 0.28f : 0.155f;
            p.gamma = bright_lighting ? 0.72f : 0.56f;
            p.sky_tint_r = 1.0f; p.sky_tint_g = 0.88f; p.sky_tint_b = 0.78f;
            p.fog_r = 0.20f; p.fog_g = 0.032f; p.fog_b = 0.032f;
            return p;
        }
        if (dim_kind == 2) { // The End
            p.sun_x = 0.0f; p.sun_y = -1.0f; p.sun_z = 0.0f;
            p.day_frac = 0.0f;
            p.horizon_glow = 0.0f;
            p.sky_factor = 0.0f;
            p.min_light = bright_lighting ? 0.34f : 0.25f;
            p.gamma = bright_lighting ? 0.70f : 0.54f;
            p.sky_tint_r = 0.92f; p.sky_tint_g = 0.88f; p.sky_tint_b = 1.00f;
            p.fog_r = 0.065f; p.fog_g = 0.052f; p.fog_b = 0.098f;
            return p;
        }
        const float PI = 3.14159265f;
        int64_t abs_t = (day_time < 0) ? -day_time : day_time;
        int64_t tod = abs_t % 24000;
        double d = (double)tod / 24000.0 - 0.25;
        d -= std::floor(d);
        double e = 0.5 - std::cos(d * (double)PI) * 0.5;
        float tod_f = (float)((d * 2.0 + e) / 3.0);
        float c_ang = tod_f * 2.0f * PI;
        p.sun_x = -std::sin(c_ang);
        p.sun_y =  std::cos(c_ang);
        p.sun_z =  0.0f;

        p.day_frac = std::clamp(p.sun_y * 2.0f + 0.22f, 0.0f, 1.0f);
        float sun_hor = std::max(0.0f, 1.0f - std::abs(p.sun_y - 0.04f) / 0.28f);
        p.horizon_glow = sun_hor * sun_hor;

        float v_sky_factor = 0.16f + 0.84f * p.day_frac;
        if (bright_lighting) {
            p.sky_factor = std::max(0.95f, v_sky_factor);
            p.min_light = 0.16f;
            p.gamma = 0.72f;
            p.sky_tint_r = 1.0f; p.sky_tint_g = 1.0f; p.sky_tint_b = 1.0f;
        } else {
            p.sky_factor = v_sky_factor;
            p.min_light = 0.015f + 0.025f * p.day_frac;
            p.gamma = 0.50f;
            // Cool blue-violet twilight shift matching Vanilla 26.2 (strong B > G > R at dusk)
            float twi = 4.0f * p.day_frac * (1.0f - p.day_frac);
            float r0 = std::clamp(0.42f + 0.58f * p.day_frac - 0.10f * twi, 0.30f, 1.0f);
            float g0 = std::clamp(0.45f + 0.55f * p.day_frac - 0.11f * twi, 0.33f, 1.0f);
            float b0 = 1.00f;
            float sw = p.horizon_glow * 0.03f;
            p.sky_tint_r = r0 + (0.88f - r0) * sw;
            p.sky_tint_g = g0 + (0.76f - g0) * sw;
            p.sky_tint_b = b0;
        }

        float nf_r = 0.045f, nf_g = 0.065f, nf_b = 0.145f;
        float df_r = 0.760f, df_g = 0.855f, df_b = 1.000f;
        float twi = 4.0f * p.day_frac * (1.0f - p.day_frac);
        float fr = nf_r + (df_r - nf_r) * p.day_frac + 0.03f * twi;
        float fg = nf_g + (df_g - nf_g) * p.day_frac + 0.04f * twi;
        float fb = nf_b + (df_b - nf_b) * p.day_frac + 0.09f * twi;
        float fglow = p.horizon_glow * 0.16f;
        p.fog_r = std::clamp(fr + (0.82f - fr) * fglow, 0.0f, 1.0f);
        p.fog_g = std::clamp(fg + (0.56f - fg) * fglow, 0.0f, 1.0f);
        p.fog_b = std::clamp(fb + (0.48f - fb) * fglow, 0.0f, 1.0f);
        return p;
    }

    void init(const BlockData& bd, PreloadedData* preloaded = nullptr) {
        PreloadedData local_pre;
        if (!preloaded) {
            preload_cpu_data(bd, local_pre);
            preloaded = &local_pre;
        }
        // Compile terrain block shader with real-time dynamic lightmap & toggleable AO
        const char* vs = R"(#version 330 core
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec3 in_col;
layout(location = 3) in vec3 in_light;
uniform mat4 u_proj;
uniform mat4 u_view;
uniform float u_skyFactor;
uniform float u_minLight;
uniform float u_gamma;
uniform float u_useAO;
uniform vec3 u_skyTint;
out vec2 v_uv;
out vec3 v_col;
out float v_dist;

float get_brightness(float lvl) {
    lvl = clamp(lvl, 0.0, 1.0);
    return lvl / (4.0 - 3.0 * lvl);
}

void main() {
    v_uv = in_uv;
    float ao_val = mix(1.0, in_light.z, u_useAO);
    float sb = get_brightness(in_light.x) * u_skyFactor;
    float blk = clamp(in_light.y, 0.0, 1.0);
    float bb = get_brightness(blk) * 1.45;
    float t = 2.0 * blk - 1.0;
    float mix_w = 0.85 * (t * t);
    vec3 bl_col = vec3(1.00, 0.72 + 0.24 * mix_w, 0.44 + 0.44 * mix_w) * bb;
    vec3 sk_col = u_skyTint * sb;
    vec3 c = clamp(vec3(u_minLight) + sk_col + bl_col, 0.0, 1.0);
    vec3 iv = vec3(1.0) - c;
    vec3 iv2 = iv * iv;
    vec3 ng = vec3(1.0) - iv2 * iv2;
    c = mix(c, ng, u_gamma);
    v_col = in_col * clamp(c, 0.0, 1.0) * ao_val;
    vec4 view_pos = u_view * vec4(in_pos, 1.0);
    v_dist = length(view_pos.xyz);
    gl_Position = u_proj * view_pos;
}
)";
        const char* fs = R"(#version 330 core
in highp vec2 v_uv;
in vec3 v_col;
in float v_dist;
uniform sampler2D u_tex;
uniform vec3 u_fogColor;
uniform float u_fogStart;
uniform float u_fogEnd;
uniform float u_alphaCutoff;
out vec4 out_col;
void main() {
    vec4 tex = texture(u_tex, v_uv);
    if (tex.a < u_alphaCutoff) discard;
    vec3 col = tex.rgb * v_col;
    float fog = clamp((v_dist - u_fogStart) / max(u_fogEnd - u_fogStart, 0.001), 0.0, 1.0);
    fog = fog * fog * (3.0 - 2.0 * fog);
    out_col = vec4(mix(col, u_fogColor, fog), tex.a);
}
)";
        const char* fs_solid = R"(#version 330 core
in highp vec2 v_uv;
in vec3 v_col;
in float v_dist;
uniform sampler2D u_tex;
uniform vec3 u_fogColor;
uniform float u_fogStart;
uniform float u_fogEnd;
out vec4 out_col;
void main() {
    vec3 tex = texture(u_tex, v_uv).rgb;
    vec3 col = tex * v_col;
    float fog = clamp((v_dist - u_fogStart) / max(u_fogEnd - u_fogStart, 0.001), 0.0, 1.0);
    fog = fog * fog * (3.0 - 2.0 * fog);
    out_col = vec4(mix(col, u_fogColor, fog), 1.0);
}
)";
        prog = create_program(vs, fs);
        u_proj = glGetUniformLocation(prog, "u_proj");
        u_view = glGetUniformLocation(prog, "u_view");
        u_fogColor = glGetUniformLocation(prog, "u_fogColor");
        u_fogStart = glGetUniformLocation(prog, "u_fogStart");
        u_fogEnd = glGetUniformLocation(prog, "u_fogEnd");
        u_alphaCutoff = glGetUniformLocation(prog, "u_alphaCutoff");
        u_skyFactor = glGetUniformLocation(prog, "u_skyFactor");
        u_minLight = glGetUniformLocation(prog, "u_minLight");
        u_gamma = glGetUniformLocation(prog, "u_gamma");
        u_useAO = glGetUniformLocation(prog, "u_useAO");
        u_skyTint = glGetUniformLocation(prog, "u_skyTint");

        prog_solid = create_program(vs, fs_solid);
        u_s_proj = glGetUniformLocation(prog_solid, "u_proj");
        u_s_view = glGetUniformLocation(prog_solid, "u_view");
        u_s_fogColor = glGetUniformLocation(prog_solid, "u_fogColor");
        u_s_fogStart = glGetUniformLocation(prog_solid, "u_fogStart");
        u_s_fogEnd = glGetUniformLocation(prog_solid, "u_fogEnd");
        u_s_skyFactor = glGetUniformLocation(prog_solid, "u_skyFactor");
        u_s_minLight = glGetUniformLocation(prog_solid, "u_minLight");
        u_s_gamma = glGetUniformLocation(prog_solid, "u_gamma");
        u_s_useAO = glGetUniformLocation(prog_solid, "u_useAO");
        u_s_skyTint = glGetUniformLocation(prog_solid, "u_skyTint");

        glGenVertexArrays(1, &vao);
        ensure_quad_ebo(16384);

        // Compile Vanilla Overworld dynamic sky dome shader (day/night/sunset + square sun/moon/stars)
        const char* sky_vs = R"(#version 330 core
layout(location = 0) in vec2 in_ndc;
out highp vec2 v_ndc;
void main() {
    v_ndc = in_ndc;
    gl_Position = vec4(in_ndc, 0.99999, 1.0);
}
)";
        const char* sky_fs = R"(#version 330 core
in highp vec2 v_ndc;
uniform highp vec3 u_sky_fwd;
uniform highp vec3 u_sky_right;
uniform highp vec3 u_sky_up;
uniform highp float u_sky_aspect;
uniform highp float u_sky_tanHalfFov;
uniform highp vec3 u_sky_sunDir;
uniform float u_sky_dayFrac;
uniform float u_sky_horizonGlow;
uniform vec3 u_sky_fogColor;
uniform float u_sky_showSunMoon;
uniform int u_sky_dim;
uniform sampler2D u_endSkyTex;
out vec4 out_col;
void main() {
    highp vec3 rd = normalize(u_sky_fwd + (v_ndc.x * u_sky_aspect * u_sky_tanHalfFov) * u_sky_right + (v_ndc.y * u_sky_tanHalfFov) * u_sky_up);
    if (u_sky_dim == 1) {
        out_col = vec4(u_sky_fogColor, 1.0);
        return;
    }
    if (u_sky_dim == 2) {
        highp vec3 ar = abs(rd);
        highp vec2 suv;
        if (ar.y >= ar.x && ar.y >= ar.z) suv = rd.xz / max(ar.y, 0.001);
        else if (ar.x >= ar.z) suv = rd.zy / max(ar.x, 0.001);
        else suv = rd.xy / max(ar.z, 0.001);
        vec3 es = texture(u_endSkyTex, suv * 2.5).rgb * vec3(0.22, 0.16, 0.28);
        float hor = smoothstep(-0.25, 0.25, abs(rd.y));
        vec3 col_end = mix(u_sky_fogColor, es, 0.55 + 0.45 * hor);
        out_col = vec4(clamp(col_end, 0.0, 1.0), 1.0);
        return;
    }
    vec3 zenith_day   = vec3(0.405, 0.578, 0.940);
    vec3 zenith_night = vec3(0.012, 0.018, 0.055);
    float twi = 4.0 * u_sky_dayFrac * (1.0 - u_sky_dayFrac);
    vec3 zenith  = mix(zenith_night, zenith_day, u_sky_dayFrac) + vec3(0.14, 0.14, 0.14) * twi;
    vec3 horizon = u_sky_fogColor;
    vec3 voidCol = mix(vec3(0.02, 0.025, 0.055), vec3(0.540, 0.680, 0.910), u_sky_dayFrac);

    vec3 col;
    if (rd.y >= 0.0) {
        float t = pow(clamp(rd.y, 0.0, 1.0), 0.58);
        col = mix(horizon, zenith, t);
    } else {
        float t = clamp(-rd.y * 2.5, 0.0, 1.0);
        col = mix(horizon, voidCol, t);
    }

    if (u_sky_horizonGlow > 0.001 && rd.y > -0.10 && rd.y < 0.48) {
        vec2 h_rd  = normalize(vec2(rd.x, rd.z) + vec2(1e-5));
        vec2 h_sun = normalize(vec2(u_sky_sunDir.x, u_sky_sunDir.z) + vec2(1e-5));
        float sun_side = clamp(dot(h_rd, h_sun) * 0.65 + 0.35, 0.0, 1.0);
        float elev = pow(clamp(1.0 - max(0.0, rd.y) / 0.45, 0.0, 1.0), 1.35);
        float fan = pow(sun_side, 1.10) * elev * u_sky_horizonGlow;
        vec3 glow_col = mix(vec3(0.84, 0.36, 0.16), vec3(0.98, 0.58, 0.22), pow(sun_side, 1.6) * elev);
        col = mix(col, glow_col, clamp(fan * 0.96, 0.0, 0.96));
    }

    if (u_sky_showSunMoon > 0.5) {
        float horizon_vis = smoothstep(-0.04, 0.01, rd.y);
        if (u_sky_dayFrac < 0.32 && rd.y > 0.0) {
            highp vec3 gp = floor(rd * 180.0);
            highp vec3 gf = fract(rd * 180.0) - 0.5;
            highp vec3 star_k = vec3(12.9898, 78.233, 37.719);
            highp float h = fract(sin(dot(gp, star_k)) * 43758.5453);
            if (h > 0.9962 && max(max(abs(gf.x), abs(gf.y)), abs(gf.z)) < 0.34) {
                float star_fade = (1.0 - u_sky_dayFrac / 0.32) * smoothstep(0.0, 0.20, rd.y);
                float tint = fract(h * 97.3);
                col += mix(vec3(0.82, 0.88, 1.0), vec3(1.0, 0.98, 0.90), tint) * (star_fade * 0.88);
            }
        }

        vec3 t_z  = vec3(0.0, 0.0, 1.0);
        vec3 t_xy = normalize(cross(t_z, u_sky_sunDir));

        if (dot(rd, u_sky_sunDir) > 0.0) {
            float su = abs(dot(rd, t_xy));
            float sv = abs(dot(rd, t_z));
            float sb = max(su, sv);
            float r2 = sqrt(su * su + sv * sv);
            float halo = smoothstep(0.16, 0.065, r2) * 0.24 * horizon_vis;
            col += vec3(1.00, 0.72, 0.30) * halo;
            if (sb < 0.075) {
                vec3 sun_outer = vec3(1.00, 0.92, 0.42);
                vec3 sun_core  = vec3(1.00, 1.00, 0.84);
                vec3 sc = (sb < 0.056) ? sun_core : sun_outer;
                col = mix(col, sc, horizon_vis);
            }
        }

        if (dot(rd, -u_sky_sunDir) > 0.0) {
            float mu = dot(rd, t_xy);
            float mv = dot(rd, t_z);
            float mb = max(abs(mu), abs(mv));
            float halo = smoothstep(0.11, 0.064, mb) * 0.16 * horizon_vis;
            col += vec3(0.68, 0.76, 0.95) * halo;
            if (mb < 0.064) {
                highp vec2 mpx = floor((vec2(mu, mv) / 0.064 * 0.5 + 0.5) * 8.0);
                highp vec2 moon_k = vec2(12.9898, 78.233);
                highp float mh = fract(sin(dot(mpx, moon_k)) * 43758.5453);
                vec3 moon_col = mix(vec3(0.76, 0.80, 0.90), vec3(0.96, 0.98, 1.00), mh > 0.35 ? 1.0 : 0.25);
                col = mix(col, moon_col, horizon_vis);
            }
        }
    }

    out_col = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)";
        sky_prog = create_program(sky_vs, sky_fs);
        u_sky_fwd = glGetUniformLocation(sky_prog, "u_sky_fwd");
        u_sky_right = glGetUniformLocation(sky_prog, "u_sky_right");
        u_sky_up = glGetUniformLocation(sky_prog, "u_sky_up");
        u_sky_aspect = glGetUniformLocation(sky_prog, "u_sky_aspect");
        u_sky_tanHalfFov = glGetUniformLocation(sky_prog, "u_sky_tanHalfFov");
        u_sky_sunDir = glGetUniformLocation(sky_prog, "u_sky_sunDir");
        u_sky_dayFrac = glGetUniformLocation(sky_prog, "u_sky_dayFrac");
        u_sky_horizonGlow = glGetUniformLocation(sky_prog, "u_sky_horizonGlow");
        u_sky_fogColor = glGetUniformLocation(sky_prog, "u_sky_fogColor");
        u_sky_showSunMoon = glGetUniformLocation(sky_prog, "u_sky_showSunMoon");
        u_sky_dim = glGetUniformLocation(sky_prog, "u_sky_dim");
        u_endSkyTex = glGetUniformLocation(sky_prog, "u_endSkyTex");
        if (preloaded->end_sky_w > 0 && preloaded->end_sky_h > 0 && !preloaded->end_sky_rgba.empty()) {
            glGenTextures(1, &end_sky_tex);
            glBindTexture(GL_TEXTURE_2D, end_sky_tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, preloaded->end_sky_w, preloaded->end_sky_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, preloaded->end_sky_rgba.data());
        }
        glGenVertexArrays(1, &sky_vao);
        glGenBuffers(1, &sky_vbo);
        const float quad_ndc[12] = {
            -1.0f, -1.0f,  1.0f, -1.0f,  1.0f,  1.0f,
            -1.0f, -1.0f,  1.0f,  1.0f, -1.0f,  1.0f
        };
        glBindBuffer(GL_ARRAY_BUFFER, sky_vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(quad_ndc), quad_ndc, GL_STATIC_DRAW);

        // Compile Vanilla 3D extruded blocky cloud shader and load clouds.raw mask
        const char* cloud_vs = R"(#version 330 core
layout(location = 0) in vec3 in_pos;
layout(location = 1) in float in_shade;
uniform mat4 u_proj;
uniform mat4 u_view;
out float v_shade;
out float v_dist;
uniform vec3 u_camPos;
void main() {
    v_shade = in_shade;
    vec3 d = in_pos - u_camPos;
    v_dist = length(vec2(d.x, d.z));
    gl_Position = u_proj * u_view * vec4(in_pos, 1.0);
}
)";
        const char* cloud_fs = R"(#version 330 core
in float v_shade;
in float v_dist;
uniform vec3 u_cloudColor;
uniform vec3 u_fogColor;
uniform float u_cloudStart;
uniform float u_cloudEnd;
uniform float u_alpha;
out vec4 out_col;
void main() {
    float t = clamp((v_dist - u_cloudStart) / max(u_cloudEnd - u_cloudStart, 1.0), 0.0, 1.0);
    float fade = 1.0 - t * t * (3.0 - 2.0 * t);
    vec3 col = mix(u_fogColor, u_cloudColor * v_shade, 0.72 + 0.28 * fade);
    out_col = vec4(col, u_alpha * fade);
}
)";
        cloud_prog = create_program(cloud_vs, cloud_fs);
        u_cloud_proj = glGetUniformLocation(cloud_prog, "u_proj");
        u_cloud_view = glGetUniformLocation(cloud_prog, "u_view");
        u_cloud_color = glGetUniformLocation(cloud_prog, "u_cloudColor");
        u_cloud_fogColor = glGetUniformLocation(cloud_prog, "u_fogColor");
        u_cloud_camPos = glGetUniformLocation(cloud_prog, "u_camPos");
        u_cloud_start = glGetUniformLocation(cloud_prog, "u_cloudStart");
        u_cloud_end = glGetUniformLocation(cloud_prog, "u_cloudEnd");
        u_cloud_alpha = glGetUniformLocation(cloud_prog, "u_alpha");
        glGenVertexArrays(1, &cloud_vao);
        glGenBuffers(1, &cloud_vbo);
        cloud_w_ = preloaded->cloud_w;
        cloud_h_ = preloaded->cloud_h;
        cloud_mask_ = std::move(preloaded->cloud_mask);

        // Upload atlas texture with precomputed alpha-preserving mipmaps (levels 0..3)
        atlas_cols_ = bd.cols;
        atlas_w_ = bd.atlasW;
        atlas_h_ = bd.atlasH;
        cm_grass_ = std::move(preloaded->cm_grass);
        cm_foliage_ = std::move(preloaded->cm_foliage);
        cm_dry_foliage_ = std::move(preloaded->cm_dry_foliage);
        anim_tiles_ = std::move(preloaded->anim_tiles);
        lit_furnace_states_ = std::move(preloaded->lit_furnace_states);
        lit_furnace_quads_ = std::move(preloaded->lit_furnace_quads);

        glGenTextures(1, &terrain_tex);
        glBindTexture(GL_TEXTURE_2D, terrain_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 2);
        // Keep isotropic sampling (1.0x) so grazing-angle atlas tiles (snow/ice) never bleed neighbors!

        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, bd.atlasW, bd.atlasH, 0, GL_RGBA, GL_UNSIGNED_BYTE, bd.atlas.data());
        for (int lvl = 1; lvl <= 3; lvl++) {
            const auto& m = preloaded->mips[lvl - 1];
            if (m.w > 0 && m.h > 0 && !m.rgba.empty()) {
                glTexImage2D(GL_TEXTURE_2D, lvl, GL_RGBA, m.w, m.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, m.rgba.data());
            }
        }
    }

    void render_sky(float yaw_rad, float pitch_rad, float fov_deg, float aspect, bool underwater,
                    int64_t day_time, bool show_sun_moon, bool bright_lighting, int dim_kind = 0) {
        if (underwater || sky_prog == 0) return;
        DayNightParams dn = compute_day_night_params(day_time, bright_lighting, dim_kind);
        float cos_p = std::cos(pitch_rad), sin_p = std::sin(pitch_rad);
        float cos_y = std::cos(yaw_rad),   sin_y = std::sin(yaw_rad);
        float fx = -sin_y * cos_p;
        float fy =  sin_p;
        float fz = -cos_y * cos_p;
        float rx =  cos_y;
        float ry =  0.0f;
        float rz = -sin_y;
        // Up = cross(right, fwd) matching Mat4::look_at in gl.hpp
        float ux = ry * fz - rz * fy;
        float uy = rz * fx - rx * fz;
        float uz = rx * fy - ry * fx;

        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        glUseProgram(sky_prog);
        glUniform3f(u_sky_fwd, fx, fy, fz);
        glUniform3f(u_sky_right, rx, ry, rz);
        glUniform3f(u_sky_up, ux, uy, uz);
        glUniform1f(u_sky_aspect, aspect);
        glUniform1f(u_sky_tanHalfFov, std::tan(fov_deg * 0.5f * (3.14159265f / 180.0f)));
        glUniform3f(u_sky_sunDir, dn.sun_x, dn.sun_y, dn.sun_z);
        glUniform1f(u_sky_dayFrac, dn.day_frac);
        glUniform1f(u_sky_horizonGlow, dn.horizon_glow);
        glUniform3f(u_sky_fogColor, dn.fog_r, dn.fog_g, dn.fog_b);
        glUniform1f(u_sky_showSunMoon, (show_sun_moon && dim_kind == 0) ? 1.0f : 0.0f);
        if (u_sky_dim >= 0) glUniform1i(u_sky_dim, dim_kind);
        if (u_endSkyTex >= 0) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, end_sky_tex ? end_sky_tex : terrain_tex);
            glUniform1i(u_endSkyTex, 0);
        }

        glBindVertexArray(sky_vao);
        glBindBuffer(GL_ARRAY_BUFFER, sky_vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glDisableVertexAttribArray(0);
        glBindVertexArray(0);
        glDepthMask(GL_TRUE);
    }

    void render_clouds(const Mat4& proj, const Mat4& view, float ex, float ey, float ez,
                       int64_t day_time, bool bright_lighting, int dim_kind = 0) {
        if (dim_kind != 0) return;
        if (cloud_prog == 0 || cloud_w_ <= 0 || cloud_h_ <= 0 || cloud_mask_.empty()) return;
        const float cell_sz = 12.0f;
        const float cloud_y0 = 192.0f;
        const float cloud_y1 = 196.0f;
#ifdef __ANDROID__
        const int radius = 18;
#else
        const int radius = 44;
#endif

        double scroll_x = (double)((day_time >= 0 ? day_time : -day_time) % 1024000LL) * 0.03;
        float base_shift_x = -(float)std::fmod(scroll_x, (double)(cloud_w_ * cell_sz));
        int scroll_cx = (int)std::floor((ex - base_shift_x) / cell_sz);
        int scroll_cz = (int)std::floor(ez / cell_sz);

        auto cloud_solid = [&](int ix, int iz) -> bool {
            int mx = ((ix % cloud_w_) + cloud_w_) % cloud_w_;
            int mz = ((iz % cloud_h_) + cloud_h_) % cloud_h_;
            return cloud_mask_[(size_t)mz * cloud_w_ + mx] != 0;
        };

        if (scroll_cx != last_cloud_cx_ || scroll_cz != last_cloud_cz_ || cloud_vert_count_ == 0) {
            last_cloud_cx_ = scroll_cx;
            last_cloud_cz_ = scroll_cz;
            std::vector<float> verts;
            verts.reserve(radius * radius * 24);
            auto emit_quad = [&](float x0, float y0, float z0, float x1, float y1, float z1,
                                 float x2, float y2, float z2, float x3, float y3, float z3, float sh) {
                verts.push_back(x0); verts.push_back(y0); verts.push_back(z0); verts.push_back(sh);
                verts.push_back(x1); verts.push_back(y1); verts.push_back(z1); verts.push_back(sh);
                verts.push_back(x2); verts.push_back(y2); verts.push_back(z2); verts.push_back(sh);
                verts.push_back(x0); verts.push_back(y0); verts.push_back(z0); verts.push_back(sh);
                verts.push_back(x2); verts.push_back(y2); verts.push_back(z2); verts.push_back(sh);
                verts.push_back(x3); verts.push_back(y3); verts.push_back(z3); verts.push_back(sh);
            };
            for (int dz = -radius; dz <= radius; dz++) {
                int iz = scroll_cz + dz;
                float z0 = (float)iz * cell_sz;
                float z1 = z0 + cell_sz;
                for (int dx = -radius; dx <= radius; dx++) {
                    int ix = scroll_cx + dx;
                    if (!cloud_solid(ix, iz)) continue;
                    float x0 = (float)ix * cell_sz;
                    float x1 = x0 + cell_sz;
                    emit_quad(x0, cloud_y1, z0, x0, cloud_y1, z1, x1, cloud_y1, z1, x1, cloud_y1, z0, 1.00f);
                    emit_quad(x0, cloud_y0, z1, x0, cloud_y0, z0, x1, cloud_y0, z0, x1, cloud_y0, z1, 0.70f);
                    if (!cloud_solid(ix - 1, iz)) emit_quad(x0, cloud_y0, z0, x0, cloud_y0, z1, x0, cloud_y1, z1, x0, cloud_y1, z0, 0.90f);
                    if (!cloud_solid(ix + 1, iz)) emit_quad(x1, cloud_y0, z1, x1, cloud_y0, z0, x1, cloud_y1, z0, x1, cloud_y1, z1, 0.90f);
                    if (!cloud_solid(ix, iz - 1)) emit_quad(x1, cloud_y0, z0, x0, cloud_y0, z0, x0, cloud_y1, z0, x1, cloud_y1, z0, 0.80f);
                    if (!cloud_solid(ix, iz + 1)) emit_quad(x0, cloud_y0, z1, x1, cloud_y0, z1, x1, cloud_y1, z1, x0, cloud_y1, z1, 0.80f);
                }
            }
            cloud_vert_count_ = (int)(verts.size() / 4);
            glBindBuffer(GL_ARRAY_BUFFER, cloud_vbo);
            glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_DYNAMIC_DRAW);
        }
        if (cloud_vert_count_ <= 0) return;

        DayNightParams dn = compute_day_night_params(day_time, bright_lighting);
        float cr = 0.14f + (0.88f - 0.14f) * dn.day_frac;
        float cg = 0.16f + (0.90f - 0.16f) * dn.day_frac;
        float cb = 0.24f + (0.94f - 0.24f) * dn.day_frac;
        float twi_c = 4.0f * dn.day_frac * (1.0f - dn.day_frac);
        cr += 0.03f * twi_c; cg += 0.02f * twi_c; cb += 0.06f * twi_c;
        float sw = dn.horizon_glow * 0.45f;
        cr = cr + (0.96f - cr) * sw;
        cg = cg + (0.64f - cg) * sw;
        cb = cb + (0.48f - cb) * sw;

        Mat4 model_view = view;
        // Shift cloud mesh along -X by base_shift_x
        model_view.m[12] += view.m[0] * base_shift_x;
        model_view.m[13] += view.m[1] * base_shift_x;
        model_view.m[14] += view.m[2] * base_shift_x;

        glEnable(GL_DEPTH_TEST);
        bool inside_cloud = (ey >= cloud_y0 - 0.25f && ey <= cloud_y1 + 0.25f);
        if (!inside_cloud) {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
        } else {
            glDisable(GL_CULL_FACE);
        }

        glUseProgram(cloud_prog);
        glUniformMatrix4fv(u_cloud_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_cloud_view, 1, GL_FALSE, model_view.m);
        glUniform3f(u_cloud_color, cr, cg, cb);
        glUniform3f(u_cloud_fogColor, dn.fog_r, dn.fog_g, dn.fog_b);
        glUniform3f(u_cloud_camPos, ex - base_shift_x, ey, ez);
        glUniform1f(u_cloud_start, 280.0f);
        glUniform1f(u_cloud_end, 540.0f);
        glUniform1f(u_cloud_alpha, 0.82f);

        glBindVertexArray(cloud_vao);
        glBindBuffer(GL_ARRAY_BUFFER, cloud_vbo);
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
        glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(3 * sizeof(float)));

#ifdef __ANDROID__
        // Single blended pass on mobile (halves cloud overdraw & geometry bandwidth)
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDrawArrays(GL_TRIANGLES, 0, cloud_vert_count_);
#else
        // Pass 1: depth pre-pass so back/top cloud faces never blend through bottom faces
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDisable(GL_BLEND);
        glDrawArrays(GL_TRIANGLES, 0, cloud_vert_count_);

        // Pass 2: shaded translucent color pass on front-most cloud surface only
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_LEQUAL);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDrawArrays(GL_TRIANGLES, 0, cloud_vert_count_);
#endif

        glDisableVertexAttribArray(0);
        glDisableVertexAttribArray(1);
        glBindVertexArray(0);

        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glEnable(GL_CULL_FACE);
        glDisable(GL_BLEND);
    }

    // Direction vectors: 0 down, 1 up, 2 north, 3 south, 4 west, 5 east
    static void get_dir_delta(int d, int& dx, int& dy, int& dz) {
        dx = (d == 5) ? 1 : ((d == 4) ? -1 : 0);
        dy = (d == 1) ? 1 : ((d == 0) ? -1 : 0);
        dz = (d == 3) ? 1 : ((d == 2) ? -1 : 0);
    }

    static int get_block_emission(const BlockData& bd, uint16_t st) {
        if (st == 0 || st >= bd.nStates) return 0;
        if (bd.states[st].fluid == 2) return 15; // lava
        uint16_t nid = bd.states[st].name;
        if (nid >= bd.nNames) return 0;
        const std::string& n = bd.names[nid];
        if (n == "lantern" || n == "glowstone" || n == "sea_lantern" || n == "shroomlight" ||
            n == "jack_o_lantern" || n == "beacon" || n == "conduit" || n == "campfire" ||
            n == "fire" || n == "end_gateway" || n == "end_portal" ||
            n.find("froglight") != std::string::npos || n.find("copper_lantern") != std::string::npos) {
            return 15;
        }
        if (n == "torch" || n == "wall_torch" || n == "end_rod" || n == "copper_torch" || n == "copper_wall_torch") {
            return 14;
        }
        if (n == "soul_lantern" || n == "soul_torch" || n == "soul_wall_torch" ||
            n == "soul_campfire" || n == "soul_fire" || n == "crying_obsidian" || n == "glow_berries") {
            return 10;
        }
        if (n == "redstone_torch" || n == "redstone_wall_torch" || n == "enchanting_table" ||
            n == "ender_chest" || n == "glow_lichen" || n == "sculk_catalyst" || n == "amethyst_cluster") {
            return 7;
        }
        return 0;
    }

    // Corner-aware Ambient Occlusion weight (0.0 .. 1.0) of block `st` relative to point `(px, py, pz)` in that block's [0..1]^3 space
    static float get_ao_occlusion(const BlockData& bd, uint16_t st, float px, float py, float pz) {
        if (st == 0 || st >= bd.nStates || bd.is_air(st)) return 0.0f;
        const Model* m = bd.model_of(st);
        if (!m || (m->flags & 1)) return 0.0f; // no collision (flowers, tall grass, torches, rails, signs)
        if (m->occl == 0x3F) return 1.0f;      // full opaque cube

        const std::string& n = bd.names[bd.states[st].name];
        if (bd.states[st].fluid != 0 && (n == "water" || n == "lava" || n == "bubble_column")) return 0.0f;
        if (n == "glass" || n == "glass_pane" || n == "iron_bars" || n == "chain" || n == "iron_chain" ||
            n == "spawner" || n == "trial_spawner" || n == "vault" || n == "beacon" || n == "conduit" ||
            n == "end_rod" || n == "ladder" || n == "scaffolding" || n == "slime_block" || n == "honey_block" ||
            n.find("stained_glass") != std::string::npos || n.find("copper_bars") != std::string::npos ||
            n.find("copper_chain") != std::string::npos || n.find("lantern") != std::string::npos ||
            n.find("amethyst") != std::string::npos || n.find("candle") != std::string::npos) {
            return 0.0f;
        }
        if (n.find("leaves") != std::string::npos) return 0.72f;
        if (m->boxes.empty()) return 0.0f;

        // Evaluate tight contact proximity and size of collision boxes relative to the vertex corner (px, py, pz)
        float best = 0.0f;
        for (const CollisionBox& cb : m->boxes) {
            float y2 = std::min(1.0f, cb.y2);
            if (y2 <= cb.y1) continue;
            float vol = (cb.x2 - cb.x1) * (y2 - cb.y1) * (cb.z2 - cb.z1);
            float dx = (px < cb.x1) ? (cb.x1 - px) : ((px > cb.x2) ? (px - cb.x2) : 0.0f);
            float dy = (py < cb.y1) ? (cb.y1 - py) : ((py > y2)    ? (py - y2)    : 0.0f);
            float dz = (pz < cb.z1) ? (cb.z1 - pz) : ((pz > cb.z2) ? (pz - cb.z2) : 0.0f);
            float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist < 0.22f) {
                float prox = 1.0f - (dist / 0.22f);
                // Scale by box cross-section so full steps/slabs/chests cast crisp contact shadows
                float strength = std::min(1.0f, 0.35f + 0.55f * std::pow(std::min(1.0f, vol), 0.35f));
                best = std::max(best, prox * strength);
            }
        }
        return std::min(0.65f, best);
    }

    void mesh_section(World& world, const BlockData& bd, Chunk& chunk, int sy,
                      std::vector<BlockVertex>& opaque,
                      std::vector<BlockVertex>& cutout,
                      std::vector<BlockVertex>& trans,
                      const XRayConfig* xray_override = nullptr) {
        opaque.clear();
        cutout.clear();
        trans.clear();
        const XRayConfig xr = xray_override ? *xray_override : get_xray_config();

        int cx = chunk.cx;
        int cz = chunk.cz;
        int base_y = chunk.minY + sy * 16;

        // Fetch local + 3x3 chunk neighborhood block, biome, & light snapshots under a single shared lock
        std::shared_ptr<const std::vector<uint16_t>> self_blocks;
        std::shared_ptr<const std::vector<uint16_t>> self_biomes;
        std::shared_ptr<const std::vector<uint8_t>> self_light;
        std::shared_ptr<Chunk> nb[3][3];
        std::shared_ptr<const std::vector<uint16_t>> nb_blocks[3][3];
        std::shared_ptr<const std::vector<uint16_t>> nb_biomes[3][3];
        std::shared_ptr<const std::vector<uint8_t>> nb_light[3][3];
        {
            std::shared_lock<std::shared_mutex> l(world.mtx);
            self_blocks = chunk.blocks;
            self_biomes = chunk.biomes;
            self_light = chunk.light;
            auto find_nb = [&](int ncx, int ncz) -> std::shared_ptr<Chunk> {
                auto it = world.chunks.find(World::key(ncx, ncz));
                return it == world.chunks.end() ? nullptr : it->second;
            };
            for (int dx = -1; dx <= 1; dx++) {
                for (int dz = -1; dz <= 1; dz++) {
                    if (dx != 0 || dz != 0) {
                        nb[dx + 1][dz + 1] = find_nb(cx + dx, cz + dz);
                        if (nb[dx + 1][dz + 1]) {
                            nb_blocks[dx + 1][dz + 1] = nb[dx + 1][dz + 1]->blocks;
                            nb_biomes[dx + 1][dz + 1] = nb[dx + 1][dz + 1]->biomes;
                            nb_light[dx + 1][dz + 1] = nb[dx + 1][dz + 1]->light;
                        }
                    }
                }
            }
        }
        if (!self_blocks) return;

        auto get_biome_or_nb = [&](int lx, int wy, int lz) -> uint16_t {
            int dcx = 0, dcz = 0;
            int qlx = lx, qlz = lz;
            if (qlx < 0) { dcx = -1; qlx += 16; } else if (qlx >= 16) { dcx = 1; qlx -= 16; }
            if (qlz < 0) { dcz = -1; qlz += 16; } else if (qlz >= 16) { dcz = 1; qlz -= 16; }
            const auto& b_ptr = (dcx == 0 && dcz == 0) ? self_biomes : nb_biomes[dcx + 1][dcz + 1];
            const auto& c_ptr = (dcx == 0 && dcz == 0) ? nullptr : nb[dcx + 1][dcz + 1];
            int miny_u = c_ptr ? c_ptr->minY : chunk.minY;
            int nsec_u = c_ptr ? c_ptr->nsec : chunk.nsec;
            if (!b_ptr) return 0;
            int ry = std::clamp(wy - miny_u, 0, nsec_u * 16 - 1);
            size_t idx = (size_t)(((ry >> 2) * 4 + ((qlz >> 2) & 3)) * 4 + ((qlx >> 2) & 3));
            return (idx < b_ptr->size()) ? (*b_ptr)[idx] : 0;
        };

        // Precompute 5x5-smoothed biome colors per 4x4 column in this section (fast, silky biome transitions!)
        BiomeColorInfo sec_bio[16];
        bool has_biomes = false;
        {
            std::lock_guard<std::mutex> bl(biome_cache_mtx_);
            has_biomes = !biome_colors_.empty();
            if (has_biomes) {
                int mid_y = base_y + 8;
                for (int bz = 0; bz < 4; bz++) {
                    for (int bx = 0; bx < 4; bx++) {
                        int cx0 = bx * 4 + 2, cz0 = bz * 4 + 2;
                        float sgr = 0, sgg = 0, sgb = 0, sfr = 0, sfg = 0, sfb = 0;
                        float sdr = 0, sdg = 0, sdb = 0, swr = 0, swg = 0, swb = 0;
                        for (int dz = -2; dz <= 2; dz++) {
                            for (int dx = -2; dx <= 2; dx++) {
                                uint16_t bid = get_biome_or_nb(cx0 + dx * 2, mid_y, cz0 + dz * 2);
                                BiomeColorInfo bc = lookup_biome_color(bid);
                                sgr += bc.gr; sgg += bc.gg; sgb += bc.gb;
                                sfr += bc.fr; sfg += bc.fg; sfb += bc.fb;
                                sdr += bc.dr; sdg += bc.dg; sdb += bc.db;
                                swr += bc.wr; swg += bc.wg; swb += bc.wb;
                            }
                        }
                        BiomeColorInfo avg;
                        avg.gr = sgr / 25.0f; avg.gg = sgg / 25.0f; avg.gb = sgb / 25.0f;
                        avg.fr = sfr / 25.0f; avg.fg = sfg / 25.0f; avg.fb = sfb / 25.0f;
                        avg.dr = sdr / 25.0f; avg.dg = sdg / 25.0f; avg.db = sdb / 25.0f;
                        avg.wr = swr / 25.0f; avg.wg = swg / 25.0f; avg.wb = swb / 25.0f;
                        sec_bio[bz * 4 + bx] = avg;
                    }
                }
            }
        }

        // Quick check if the entire 16x16x16 section is empty (air)
        const uint16_t* sec_ptr = self_blocks->data() + (size_t)sy * 4096;
        bool all_air = true;
        for (int i = 0; i < 4096; i++) {
            uint16_t st = sec_ptr[i];
            if (st != 0 && !bd.is_air(st)) { all_air = false; break; }
        }
        if (all_air) return;

        auto get_local_or_nb = [&](int lx, int wy, int lz) -> uint16_t {
            if (lx >= 0 && lx < 16 && lz >= 0 && lz < 16) {
                int ry = wy - chunk.minY;
                if (ry < 0 || ry >= chunk.nsec * 16) return 0;
                return (*self_blocks)[((size_t)ry * 16 + lz) * 16 + lx];
            }
            int dcx = (lx < 0) ? -1 : ((lx >= 16) ? 1 : 0);
            int dcz = (lz < 0) ? -1 : ((lz >= 16) ? 1 : 0);
            const auto& c_ptr = nb[dcx + 1][dcz + 1];
            const auto& b_ptr = nb_blocks[dcx + 1][dcz + 1];
            if (!c_ptr || !b_ptr) return 0;
            int ry = wy - c_ptr->minY;
            if (ry < 0 || ry >= c_ptr->nsec * 16) return 0;
            return (*b_ptr)[((size_t)ry * 16 + (lz - dcz * 16)) * 16 + (lx - dcx * 16)];
        };

        auto get_light_or_nb = [&](int lx, int wy, int lz) -> uint8_t {
            uint8_t raw = 0xF0;
            if (lx >= 0 && lx < 16 && lz >= 0 && lz < 16) {
                if (self_light) {
                    int ry = wy - chunk.minY;
                    if (ry < 0) raw = 0x00;
                    else if (ry >= chunk.nsec * 16) raw = 0xF0;
                    else raw = (*self_light)[((size_t)ry * 16 + lz) * 16 + lx];
                }
            } else {
                int dcx = (lx < 0) ? -1 : ((lx >= 16) ? 1 : 0);
                int dcz = (lz < 0) ? -1 : ((lz >= 16) ? 1 : 0);
                const auto& c_ptr = nb[dcx + 1][dcz + 1];
                const auto& l_ptr = nb_light[dcx + 1][dcz + 1];
                if (c_ptr && l_ptr) {
                    int ry = wy - c_ptr->minY;
                    if (ry < 0) raw = 0x00;
                    else if (ry >= c_ptr->nsec * 16) raw = 0xF0;
                    else raw = (*l_ptr)[((size_t)ry * 16 + (lz - dcz * 16)) * 16 + (lx - dcx * 16)];
                }
            }
            uint16_t st = get_local_or_nb(lx, wy, lz);
            int em = get_block_emission_ex(bd, st);
            if (em > (raw & 0x0F)) {
                raw = (uint8_t)((raw & 0xF0) | (em & 0x0F));
            }
            return raw;
        };

        // Compute per-vertex Smooth Lighting attributes (Vanilla AO + Sky/Block Light + Sub-Block Self-AO)
        // Outputs material color (base * directional shade) plus dynamic (sky, blk, ao)
        auto is_pure_fluid_state = [&](uint16_t st) -> bool {
            if (st == 0 || st >= bd.nStates || bd.states[st].fluid == 0) return false;
            const std::string& nm = bd.names[bd.states[st].name];
            return nm == "water" || nm == "lava" || nm == "bubble_column";
        };

        auto compute_vertex_lighting = [&](int lx, int wy, int lz, const Model* cur_model, int self_em,
                                           int d, float vx, float vy, float vz,
                                           float base_r, float base_g, float base_b,
                                           float& out_r, float& out_g, float& out_b,
                                           float& out_sky, float& out_blk, float& out_ao) -> float {
            // Normal axis and two tangent axes for face direction d (0:DOWN, 1:UP, 2:NORTH, 3:SOUTH, 4:WEST, 5:EAST)
            int n_axis = (d <= 1) ? 1 : ((d <= 3) ? 2 : 0);
            int n_sign = (d & 1) ? 1 : -1;
            int t1_axis = (d <= 1) ? 0 : ((d <= 3) ? 0 : 2);
            int t2_axis = (d <= 1) ? 2 : 1;

            float v_arr[3] = {vx, vy, vz};
            float vn = v_arr[n_axis];
            float v1 = v_arr[t1_axis];
            float v2 = v_arr[t2_axis];

            // Determine whether the face is on the outer block boundary or recessed inside [0..1]^3
            bool on_outer_face = (n_sign > 0) ? (vn > 0.96f) : (vn < 0.04f);
            int fn = on_outer_face ? n_sign : 0;

            int s1_dir = (v1 >= 0.5f) ? 1 : -1;
            int s2_dir = (v2 >= 0.5f) ? 1 : -1;

            // How close the vertex is to the block's tangent borders (tight falloff so center-of-block models don't pull far neighbor AO)
            float dist1 = (s1_dir > 0) ? std::max(0.0f, 1.0f - v1) : std::max(0.0f, v1);
            float dist2 = (s2_dir > 0) ? std::max(0.0f, 1.0f - v2) : std::max(0.0f, v2);
            float w1 = std::max(0.0f, 1.0f - dist1 * 3.5f);
            float w2 = std::max(0.0f, 1.0f - dist2 * 3.5f);

            auto make_offset = [&](int dn, int dt1, int dt2, int& ox, int& oy, int& oz) {
                int o[3] = {0, 0, 0};
                o[n_axis] = dn;
                o[t1_axis] = dt1;
                o[t2_axis] = dt2;
                ox = o[0]; oy = o[1]; oz = o[2];
            };

            auto eval_sample_ao = [&](int dn, int dt1, int dt2) -> float {
                if (dn == 0 && dt1 == 0 && dt2 == 0) {
                    // Self-occlusion for recessed faces inside a multi-box block (e.g. stairs inner step crease, walls, cauldrons, hoppers)
                    if (!cur_model || cur_model->boxes.size() <= 1) return 0.0f;
                    int hits = 0;
                    for (int p1 = -1; p1 <= 1; p1 += 2) {
                        for (int p2 = -1; p2 <= 1; p2 += 2) {
                            float probe[3] = {vx, vy, vz};
                            probe[n_axis] += n_sign * 0.04f;
                            probe[t1_axis] += p1 * 0.07f;
                            probe[t2_axis] += p2 * 0.07f;
                            for (const CollisionBox& cb : cur_model->boxes) {
                                if (probe[0] > cb.x1 + 0.005f && probe[0] < cb.x2 - 0.005f &&
                                    probe[1] > cb.y1 + 0.005f && probe[1] < cb.y2 - 0.005f &&
                                    probe[2] > cb.z1 + 0.005f && probe[2] < cb.z2 - 0.005f) {
                                    hits++;
                                    break;
                                }
                            }
                        }
                    }
                    return (hits > 0) ? std::min(0.75f, 0.28f * hits) : 0.0f;
                }
                int ox, oy, oz;
                make_offset(dn, dt1, dt2, ox, oy, oz);
                uint16_t st = get_local_or_nb(lx + ox, wy + oy, lz + oz);
                return get_ao_occlusion(bd, st, vx - (float)ox, vy - (float)oy, vz - (float)oz);
            };

            float occ_c  = eval_sample_ao(fn, 0, 0);
            float occ_s1 = eval_sample_ao(fn, s1_dir, 0) * w1;
            float occ_s2 = eval_sample_ao(fn, 0, s2_dir) * w2;
            float occ_cr = eval_sample_ao(fn, s1_dir, s2_dir) * (w1 * w2);

            float total_occ;
            if (occ_s1 >= 0.98f && occ_s2 >= 0.98f) {
                total_occ = 3.0f;
            } else {
                total_occ = std::min(3.0f, occ_c + occ_s1 + occ_s2 + occ_cr);
            }
            float ao = 1.0f - total_occ * 0.22f; // Vanilla-like soft ambient occlusion (0.34..1.0)

            // Sample Sky Light & Block Light across the 4 front-plane neighbors (C, S1, S2, CR)
            auto sample_light = [&](int dn, int dt1, int dt2, float& sum_sky, float& sum_blk, float& sum_w, float wt) {
                if (wt <= 0.01f) return;
                int ox, oy, oz;
                make_offset(dn, dt1, dt2, ox, oy, oz);
                uint16_t st = get_local_or_nb(lx + ox, wy + oy, lz + oz);
                const Model* m = bd.model_of(st);
                bool pure_fluid = is_pure_fluid_state(st);
                bool full_opaque = (m && m->occl == 0x3F && !pure_fluid);
                // Always allow center sample (or partially weight if occluded); skip opaque side/corner samples so light doesn't leak
                if (full_opaque && (dt1 != 0 || dt2 != 0)) return;
                uint8_t L = get_light_or_nb(lx + ox, wy + oy, lz + oz);
                float sky = (float)((L >> 4) & 15);
                float blk = (st < bd.nStates && bd.states[st].fluid == 2) ? 15.0f : (float)(L & 15);
                if (self_em > blk) blk = (float)self_em;
                sum_sky += sky * wt;
                sum_blk += blk * wt;
                sum_w   += wt;
            };

            float sum_sky = 0.0f, sum_blk = 0.0f, sum_w = 0.0f;
            sample_light(fn, 0, 0, sum_sky, sum_blk, sum_w, 1.0f);
            sample_light(fn, s1_dir, 0, sum_sky, sum_blk, sum_w, w1);
            sample_light(fn, 0, s2_dir, sum_sky, sum_blk, sum_w, w2);
            if (!(occ_s1 >= 0.98f && occ_s2 >= 0.98f)) {
                sample_light(fn, s1_dir, s2_dir, sum_sky, sum_blk, sum_w, w1 * w2);
            }
            if (sum_w <= 0.001f) {
                uint8_t L = get_light_or_nb(lx, wy, lz);
                sum_sky = (float)((L >> 4) & 15);
                sum_blk = std::max((float)(L & 15), (float)self_em);
                sum_w = 1.0f;
            }

            float avg_sky = (sum_sky / sum_w) / 15.0f;
            float avg_blk = (sum_blk / sum_w) / 15.0f;

            // Emissive blocks (lanterns, torches, glowstone, lava, fire) don't self-shadow via AO
            if (self_em >= 10) {
                ao = std::max(ao, 0.92f);
            }

            out_r = base_r;
            out_g = base_g;
            out_b = base_b;
            out_sky = avg_sky;
            out_blk = avg_blk;
            out_ao = ao;
            return (0.5f * avg_sky + 0.5f * avg_blk) * ao;
        };

        for (int ly = 0; ly < 16; ly++) {
            int wy = base_y + ly;
            for (int lz = 0; lz < 16; lz++) {
                int wz = cz * 16 + lz;
                for (int lx = 0; lx < 16; lx++) {
                    int wx = cx * 16 + lx;
                    uint16_t state = (*self_blocks)[((size_t)(wy - chunk.minY) * 16 + lz) * 16 + lx];
                    if (state == 0 || bd.is_air(state)) continue;
                    if (xr.enabled && !is_xray_target(bd, state, xr)) continue;

                    const std::string& bname = (state < bd.nStates && bd.states[state].name < bd.nNames)
                        ? bd.names[bd.states[state].name] : std::string();
                    int self_em = xr.enabled ? 15 : get_block_emission_ex(bd, state);

                    // 1. Handle fluids (water, lava, bubble_column, and waterlogged blocks) FIRST!
                    if (state < bd.nStates && bd.states[state].fluid != 0) {
                        bool is_pure_fluid = (bname == "water" || bname == "lava" || bname == "bubble_column");
                        uint8_t fluid_type = bd.states[state].fluid;
                        uint32_t tile = (fluid_type == 1) ? bd.waterTile : bd.lavaTile;
                        constexpr float uv_eps = 2.6e-4f;
                        float tile_u = ((tile % bd.cols) * 16.0f) / (float)bd.atlasW + uv_eps;
                        float tile_v = ((tile / bd.cols) * 16.0f) / (float)bd.atlasH + uv_eps;
                        float du = 16.0f / (float)bd.atlasW - 2.0f * uv_eps;
                        float dv = 16.0f / (float)bd.atlasH - 2.0f * uv_eps;

                        const BiomeColorInfo& bio_c = sec_bio[((lz >> 2) & 3) * 4 + ((lx >> 2) & 3)];
                        float r = (fluid_type == 1) ? (has_biomes ? bio_c.wr : (63.0f / 255.0f)) : 1.0f;
                        float g = (fluid_type == 1) ? (has_biomes ? bio_c.wg : (118.0f / 255.0f)) : 1.0f;
                        float b = (fluid_type == 1) ? (has_biomes ? bio_c.wb : (228.0f / 255.0f)) : 1.0f;

                        uint16_t up_st = get_local_or_nb(lx, wy + 1, lz);
                        bool up_same_fluid = (up_st < bd.nStates && bd.states[up_st].fluid == fluid_type);
                        auto get_corner_h = [&](int cx_off, int cz_off) -> float {
                            float sum = 0.0f, w = 0.0f;
                            for (int ox = cx_off - 1; ox <= cx_off; ox++) {
                                for (int oz = cz_off - 1; oz <= cz_off; oz++) {
                                    uint16_t upn = get_local_or_nb(lx + ox, wy + 1, lz + oz);
                                    if (upn < bd.nStates && bd.states[upn].fluid == fluid_type) return 1.0f;
                                    uint16_t nst = get_local_or_nb(lx + ox, wy, lz + oz);
                                    if (nst < bd.nStates && bd.states[nst].fluid == fluid_type) {
                                        uint8_t nlv = bd.states[nst].level;
                                        if (nlv == 0) { sum += (8.0f / 9.0f) * 10.0f; w += 10.0f; }
                                        else if (nlv >= 8) { sum += 1.0f * 10.0f; w += 10.0f; }
                                        else { sum += (8.0f - (float)nlv) / 9.0f; w += 1.0f; }
                                    } else if (bd.is_air(nst)) {
                                        w += 1.0f;
                                    } else {
                                        const Model* nm = bd.model_of(nst);
                                        if (nm && (nm->flags & 1)) {
                                            w += 1.0f;
                                        }
                                    }
                                }
                            }
                            return (w > 0.0f) ? std::clamp(sum / w, 0.05f, 1.0f) : (8.0f / 9.0f);
                        };
                        float h00 = up_same_fluid ? 1.0f : get_corner_h(0, 0);
                        float h01 = up_same_fluid ? 1.0f : get_corner_h(0, 1);
                        float h11 = up_same_fluid ? 1.0f : get_corner_h(1, 1);
                        float h10 = up_same_fluid ? 1.0f : get_corner_h(1, 0);
                        float feps = is_pure_fluid ? 0.0f : 0.002f;
                        float fx0 = (float)wx + feps, fx1 = wx + 1.0f - feps;
                        float fy0 = (float)wy + feps;
                        float fz0 = (float)wz + feps, fz1 = wz + 1.0f - feps;

                        // Smooth per-corner fluid light & subtle shoreline AO (eliminates blocky flat water steps!)
                        auto sample_fluid_corner = [&](int cx_off, int cz_off, int y_off, float& out_s, float& out_b, float& out_ao) {
                            float s_sum = 0.0f, b_sum = 0.0f, w_sum = 0.0f;
                            int solid_cnt = 0;
                            for (int ox = cx_off - 1; ox <= cx_off; ox++) {
                                for (int oz = cz_off - 1; oz <= cz_off; oz++) {
                                    uint16_t nst = get_local_or_nb(lx + ox, wy + y_off, lz + oz);
                                    const Model* nm = bd.model_of(nst);
                                    bool full_op = (nm && nm->occl == 0x3F && !is_pure_fluid_state(nst));
                                    if (full_op) { solid_cnt++; continue; }
                                    uint8_t L = get_light_or_nb(lx + ox, wy + y_off, lz + oz);
                                    int sk = (L >> 4) & 15;
                                    int bk = (fluid_type == 2) ? 15 : (L & 15);
                                    if (y_off == 0) {
                                        uint16_t upn = get_local_or_nb(lx + ox, wy + 1, lz + oz);
                                        const Model* upm = bd.model_of(upn);
                                        if (!(upm && upm->occl == 0x3F && !is_pure_fluid_state(upn))) {
                                            uint8_t Lu = get_light_or_nb(lx + ox, wy + 1, lz + oz);
                                            sk = std::max(sk, (Lu >> 4) & 15);
                                            bk = std::max(bk, (Lu & 15));
                                        }
                                    }
                                    s_sum += (float)sk;
                                    b_sum += (float)bk;
                                    w_sum += 1.0f;
                                }
                            }
                            if (w_sum <= 0.01f) {
                                uint8_t L0 = get_light_or_nb(lx, wy, lz);
                                out_s = ((L0 >> 4) & 15) / 15.0f;
                                out_b = (fluid_type == 2) ? 1.0f : ((L0 & 15) / 15.0f);
                            } else {
                                out_s = (s_sum / w_sum) / 15.0f;
                                out_b = (fluid_type == 2) ? 1.0f : ((b_sum / w_sum) / 15.0f);
                            }
                            out_ao = 1.0f - 0.08f * (float)std::min(2, solid_cnt);
                        };
                        float ts00, tb00, ta00, ts01, tb01, ta01, ts11, tb11, ta11, ts10, tb10, ta10;
                        sample_fluid_corner(0, 0, 0, ts00, tb00, ta00);
                        sample_fluid_corner(0, 1, 0, ts01, tb01, ta01);
                        sample_fluid_corner(1, 1, 0, ts11, tb11, ta11);
                        sample_fluid_corner(1, 0, 0, ts10, tb10, ta10);
                        float bs00, bb00, ba00, bs01, bb01, ba01, bs11, bb11, ba11, bs10, bb10, ba10;
                        sample_fluid_corner(0, 0, -1, bs00, bb00, ba00);
                        sample_fluid_corner(0, 1, -1, bs01, bb01, ba01);
                        sample_fluid_corner(1, 1, -1, bs11, bb11, ba11);
                        sample_fluid_corner(1, 0, -1, bs10, bb10, ba10);

                        // Faces: 0 down, 1 up, 2 north, 3 south, 4 west, 5 east
                        for (int d = 0; d < 6; d++) {
                            int dx = 0, dy = 0, dz = 0;
                            get_dir_delta(d, dx, dy, dz);
                            uint16_t n_st = get_local_or_nb(lx + dx, wy + dy, lz + dz);
                            if (xr.enabled && !is_xray_target(bd, n_st, xr)) n_st = 0;
                            if (n_st < bd.nStates && bd.states[n_st].fluid == fluid_type) continue;
                            if (!bd.is_air(n_st)) {
                                const Model* nm = bd.model_of(n_st);
                                if (nm && (nm->occl & (1 << (d ^ 1))) && !is_pure_fluid_state(n_st)) continue;
                                // Also cull top & horizontal water faces directly against ice blocks
                                if (fluid_type == 1 && (d == 1 || d >= 2) && n_st < bd.nStates) {
                                    const std::string& nn = bd.names[bd.states[n_st].name];
                                    if (nn == "ice" || nn == "packed_ice" || nn == "blue_ice" || nn == "frosted_ice") continue;
                                }
                            }

                            float shade = (fluid_type == 2) ? 1.0f : ((d == 1) ? 1.0f : ((d == 0) ? 0.5f : (d >= 4 ? 0.6f : 0.8f)));
                            float fr = r * shade;
                            float fg = g * shade;
                            float fb = b * shade;

                            auto& out = (fluid_type == 1) ? trans : opaque;
                            if (d == 1) { // up with Vanilla 4-corner smooth slopes + smooth light (4 verts/quad via shared EBO)
                                out.push_back(make_bvert(fx0, wy + h00, fz0, tile_u, tile_v, fr, fg, fb, ts00, tb00, ta00));
                                out.push_back(make_bvert(fx0, wy + h01, fz1, tile_u, tile_v + dv, fr, fg, fb, ts01, tb01, ta01));
                                out.push_back(make_bvert(fx1, wy + h11, fz1, tile_u + du, tile_v + dv, fr, fg, fb, ts11, tb11, ta11));
                                out.push_back(make_bvert(fx1, wy + h10, fz0, tile_u + du, tile_v, fr, fg, fb, ts10, tb10, ta10));
                                if (fluid_type == 1) { // Underside of water surface for underwater view
                                    out.push_back(make_bvert(fx0, wy + h01, fz1, tile_u, tile_v + dv, fr, fg, fb, ts01, tb01, ta01));
                                    out.push_back(make_bvert(fx0, wy + h00, fz0, tile_u, tile_v, fr, fg, fb, ts00, tb00, ta00));
                                    out.push_back(make_bvert(fx1, wy + h10, fz0, tile_u + du, tile_v, fr, fg, fb, ts10, tb10, ta10));
                                    out.push_back(make_bvert(fx1, wy + h11, fz1, tile_u + du, tile_v + dv, fr, fg, fb, ts11, tb11, ta11));
                                }
                            } else if (d == 0) { // down
                                out.push_back(make_bvert(fx0, fy0, fz1, tile_u, tile_v + dv, fr, fg, fb, bs01, bb01, ba01));
                                out.push_back(make_bvert(fx0, fy0, fz0, tile_u, tile_v, fr, fg, fb, bs00, bb00, ba00));
                                out.push_back(make_bvert(fx1, fy0, fz0, tile_u + du, tile_v, fr, fg, fb, bs10, bb10, ba10));
                                out.push_back(make_bvert(fx1, fy0, fz1, tile_u + du, tile_v + dv, fr, fg, fb, bs11, bb11, ba11));
                            } else if (d == 2) { // north (h10 -> h00)
                                float v_l = tile_v + dv * (1.0f - h10), v_r = tile_v + dv * (1.0f - h00);
                                out.push_back(make_bvert(fx1, wy + h10, fz0, tile_u, v_l, fr, fg, fb, ts10, tb10, ta10));
                                out.push_back(make_bvert(fx1, fy0, fz0, tile_u, tile_v + dv, fr, fg, fb, bs10, bb10, ba10));
                                out.push_back(make_bvert(fx0, fy0, fz0, tile_u + du, tile_v + dv, fr, fg, fb, bs00, bb00, ba00));
                                out.push_back(make_bvert(fx0, wy + h00, fz0, tile_u + du, v_r, fr, fg, fb, ts00, tb00, ta00));
                            } else if (d == 3) { // south (h01 -> h11)
                                float v_l = tile_v + dv * (1.0f - h01), v_r = tile_v + dv * (1.0f - h11);
                                out.push_back(make_bvert(fx0, wy + h01, fz1, tile_u, v_l, fr, fg, fb, ts01, tb01, ta01));
                                out.push_back(make_bvert(fx0, fy0, fz1, tile_u, tile_v + dv, fr, fg, fb, bs01, bb01, ba01));
                                out.push_back(make_bvert(fx1, fy0, fz1, tile_u + du, tile_v + dv, fr, fg, fb, bs11, bb11, ba11));
                                out.push_back(make_bvert(fx1, wy + h11, fz1, tile_u + du, v_r, fr, fg, fb, ts11, tb11, ta11));
                            } else if (d == 4) { // west (h00 -> h01)
                                float v_l = tile_v + dv * (1.0f - h00), v_r = tile_v + dv * (1.0f - h01);
                                out.push_back(make_bvert(fx0, wy + h00, fz0, tile_u, v_l, fr, fg, fb, ts00, tb00, ta00));
                                out.push_back(make_bvert(fx0, fy0, fz0, tile_u, tile_v + dv, fr, fg, fb, bs00, bb00, ba00));
                                out.push_back(make_bvert(fx0, fy0, fz1, tile_u + du, tile_v + dv, fr, fg, fb, bs01, bb01, ba01));
                                out.push_back(make_bvert(fx0, wy + h01, fz1, tile_u + du, v_r, fr, fg, fb, ts01, tb01, ta01));
                            } else if (d == 5) { // east (h11 -> h10)
                                float v_l = tile_v + dv * (1.0f - h11), v_r = tile_v + dv * (1.0f - h10);
                                out.push_back(make_bvert(fx1, wy + h11, fz1, tile_u, v_l, fr, fg, fb, ts11, tb11, ta11));
                                out.push_back(make_bvert(fx1, fy0, fz1, tile_u, tile_v + dv, fr, fg, fb, bs11, bb11, ba11));
                                out.push_back(make_bvert(fx1, fy0, fz0, tile_u + du, tile_v + dv, fr, fg, fb, bs10, bb10, ba10));
                                out.push_back(make_bvert(fx1, wy + h10, fz0, tile_u + du, v_r, fr, fg, fb, ts10, tb10, ta10));
                            }
                        }

                        // Pure fluid blocks (water, lava, bubble_column) only render fluid, not their fallback cube model
                        if (is_pure_fluid) {
                            continue;
                        }
                    }

                    const Model* model = bd.model_of(state);
                    if (!model) continue;

                    bool is_glass_cull = (bname == "glass" || bname == "glass_pane" || bname == "tinted_glass" ||
                                          bname.find("stained_glass") != std::string::npos ||
                                          bname == "iron_bars" || bname.find("_copper_bars") != std::string::npos);

                    // 2. Model quads
                    for (size_t qi = 0; qi < model->quads.size(); qi++) {
                        const Quad& q = model->quads[qi];
                        if (q.cull != 255) {
                            int dx = 0, dy = 0, dz = 0;
                            get_dir_delta(q.cull, dx, dy, dz);
                            uint16_t n_st = get_local_or_nb(lx + dx, wy + dy, lz + dz);
                            if (xr.enabled && !is_xray_target(bd, n_st, xr)) n_st = 0;
                            const Model* nm = bd.model_of(n_st);
                            if (nm && (nm->occl & (1 << (q.cull ^ 1))) && !is_pure_fluid_state(n_st)) {
                                // Face is hidden by adjacent solid block face (never cull next to pure lava/water!)
                                continue;
                            }
                            if (q.cull >= 2 && q.cull <= 5 &&
                                (bname == "snow" || bname == "farmland" || bname == "dirt_path") &&
                                n_st < bd.nStates && bd.states[n_st].name == bd.states[state].name &&
                                nm && nm->bb[4] >= model->bb[4] - 0.001f) {
                                // Cull coplanar internal side faces between adjacent snow/farmland/dirt_path blocks
                                continue;
                            }
                            if ((q.cls == 2 || (q.cls == 1 && is_glass_cull)) && n_st < bd.nStates) {
                                // Cull shared face between identical translucent / glass / pane / bars neighbors
                                if (bd.states[n_st].name == bd.states[state].name) {
                                    continue;
                                }
                                // Cull bottom face of translucent ice when resting directly on water
                                if (q.cls == 2 && q.cull == 0 && bd.states[n_st].fluid != 0) {
                                    continue;
                                }
                            }
                        }

                        auto& out = (q.cls == 2) ? trans : ((q.cls == 1) ? cutout : opaque);
                        bool is_non_solid_plant = (model->flags & 1) != 0 && self_em == 0;
                        bool is_torch_unshaded = (bname == "torch" || bname == "wall_torch" || bname == "soul_torch" || bname == "soul_wall_torch");
                        bool is_leaf_litter = (bname == "leaf_litter");
                        const BiomeColorInfo& bio_c = sec_bio[((lz >> 2) & 3) * 4 + ((lx >> 2) & 3)];
                        float sh = (is_non_solid_plant || is_torch_unshaded) ? 1.0f : (q.shade / 255.0f);
                        float tr = q.tint[0] / 255.0f;
                        float tg = q.tint[1] / 255.0f;
                        float tb = q.tint[2] / 255.0f;
                        if (has_biomes) {
                            if (q.tint[0] == 145 && q.tint[1] == 189 && q.tint[2] == 89 && !is_leaf_litter) {
                                tr = bio_c.gr; tg = bio_c.gg; tb = bio_c.gb;
                            } else if (q.tint[0] == 119 && q.tint[1] == 171 && q.tint[2] == 47) {
                                tr = bio_c.fr; tg = bio_c.fg; tb = bio_c.fb;
                            } else if (is_leaf_litter) {
                                tr = bio_c.dr; tg = bio_c.dg; tb = bio_c.db;
                            }
                        } else if (is_leaf_litter) {
                            tr = 0.68f; tg = 0.48f; tb = 0.28f;
                        }
                        float base_r = tr * sh;
                        float base_g = tg * sh;
                        float base_b = tb * sh;
                        float y_lift = is_leaf_litter ? 0.012f : 0.0f;

                        int q_dir = (q.pad0 <= 5) ? (int)q.pad0 : ((q.cull <= 5) ? (int)q.cull : 1);
                        float vr[4], vg[4], vb[4], vsky[4], vblk[4], vao_v[4], vbr[4];
                        int q_self_em = self_em;
                        bool is_furn_front_fire = (lit_furnace_quads_.count(((uint32_t)state << 8) | (uint32_t)qi) != 0);
                        if (is_furn_front_fire) q_self_em = 15;
                        if (is_non_solid_plant) {
                            uint8_t lp = get_light_or_nb(lx, wy, lz);
                            int p_sky = (lp >> 4) & 15;
                            int p_blk = lp & 15;
                            uint16_t up_st_p = get_local_or_nb(lx, wy + 1, lz);
                            const Model* up_m_p = bd.model_of(up_st_p);
                            if (!(up_m_p && up_m_p->occl == 0x3F)) {
                                uint8_t lu = get_light_or_nb(lx, wy + 1, lz);
                                p_sky = std::max(p_sky, (lu >> 4) & 15);
                                p_blk = std::max(p_blk, lu & 15);
                            }
                            float p_sky_f = p_sky / 15.0f;
                            float p_blk_f = p_blk / 15.0f;
                            float p_br = 0.5f * p_sky_f + 0.5f * p_blk_f;
                            for (int i = 0; i < 4; i++) {
                                vr[i] = base_r; vg[i] = base_g; vb[i] = base_b;
                                vsky[i] = p_sky_f; vblk[i] = p_blk_f; vao_v[i] = 1.0f;
                                vbr[i] = p_br;
                            }
                        } else {
                            for (int i = 0; i < 4; i++) {
                                vbr[i] = compute_vertex_lighting(lx, wy, lz, model, q_self_em,
                                                                 q_dir, q.v[i][0], q.v[i][1], q.v[i][2],
                                                                 base_r, base_g, base_b,
                                                                 vr[i], vg[i], vb[i],
                                                                 vsky[i], vblk[i], vao_v[i]);
                            }
                        }

                        // Vanilla diagonal flip to prevent AO interpolation artifacts across quad diagonals
                        float ox_b = 0.0f, oy_b = y_lift, oz_b = 0.0f;
                        if (bname == "grass_block" && q.cls == 1) {
                            int bdx = 0, bdy = 0, bdz = 0;
                            get_dir_delta(q_dir, bdx, bdy, bdz);
                            ox_b = (float)bdx * 0.0006f;
                            oy_b += (float)bdy * 0.0006f;
                            oz_b = (float)bdz * 0.0006f;
                        }
                        const int idxs_norm[4] = {0, 1, 2, 3};
                        const int idxs_flip[4] = {1, 2, 3, 0};
                        const int* idxs = (vbr[0] + vbr[2] < vbr[1] + vbr[3] - 0.001f) ? idxs_flip : idxs_norm;
                        float qu_mid = 0.25f * (q.v[0][3] + q.v[1][3] + q.v[2][3] + q.v[3][3]);
                        float qv_mid = 0.25f * (q.v[0][4] + q.v[1][4] + q.v[2][4] + q.v[3][4]);
                        float q_uv_eps_u = 0.16f / std::max(1.0f, (float)bd.atlasW);
                        float q_uv_eps_v = 0.16f / std::max(1.0f, (float)bd.atlasH);
                        for (int k = 0; k < 4; k++) {
                            int i = idxs[k];
                            float qu = q.v[i][3], qv = q.v[i][4];
                            if (std::abs(qu - qu_mid) > 0.0004f) qu += (qu < qu_mid ? q_uv_eps_u : -q_uv_eps_u);
                            if (std::abs(qv - qv_mid) > 0.0004f) qv += (qv < qv_mid ? q_uv_eps_v : -q_uv_eps_v);
                            out.push_back(make_bvert(
                                wx + q.v[i][0] + ox_b,
                                wy + q.v[i][1] + oy_b,
                                wz + q.v[i][2] + oz_b,
                                qu, qv,
                                vr[i], vg[i], vb[i],
                                vsky[i], vblk[i], vao_v[i]
                            ));
                        }
                    }
                }
            }
        }
    }

    void ensure_quad_ebo(size_t needed_quads) {
        if (quad_ebo != 0 && needed_quads <= quad_ebo_quads) return;
        size_t cap = std::max<size_t>(16384, std::max(needed_quads, quad_ebo_quads * 2));
        std::vector<uint32_t> idx;
        idx.resize(cap * 6);
        for (size_t q = 0; q < cap; q++) {
            uint32_t b = (uint32_t)(q * 4);
            size_t o = q * 6;
            idx[o + 0] = b + 0;
            idx[o + 1] = b + 1;
            idx[o + 2] = b + 2;
            idx[o + 3] = b + 0;
            idx[o + 4] = b + 2;
            idx[o + 5] = b + 3;
        }
        glBindVertexArray(vao);
        if (quad_ebo == 0) glGenBuffers(1, &quad_ebo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quad_ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)(idx.size() * sizeof(uint32_t)), idx.data(), GL_STATIC_DRAW);
        glBindVertexArray(0);
        quad_ebo_quads = cap;
    }

    void upload_layer(uint32_t& vbo, uint32_t& vao_id, int& cnt, uint32_t& mask, int sy,
                      const std::vector<BlockVertex>& verts) {
        uint32_t bit = (sy >= 0 && sy < 32) ? (1u << sy) : 0u;
        if (verts.empty()) {
            cnt = 0;
            mask &= ~bit;
            return;
        }
        size_t nq = verts.size() / 4;
        ensure_quad_ebo(nq);
        if (vbo == 0) glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)(verts.size() * sizeof(BlockVertex)), verts.data(), GL_STATIC_DRAW);
        if (vao_id == 0) {
            glGenVertexArrays(1, &vao_id);
            glBindVertexArray(vao_id);
            glBindBuffer(GL_ARRAY_BUFFER, vbo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quad_ebo);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(BlockVertex), (void*)offsetof(BlockVertex, x));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(BlockVertex), (void*)offsetof(BlockVertex, u));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 3, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(BlockVertex), (void*)offsetof(BlockVertex, r));
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 3, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(BlockVertex), (void*)offsetof(BlockVertex, sky));
            glBindVertexArray(0);
        }
        cnt = (int)(nq * 6);
        mask |= bit;
    }

    void upload_buffers(Chunk& chunk, int sy,
                        const std::vector<BlockVertex>& opaque,
                        const std::vector<BlockVertex>& cutout,
                        const std::vector<BlockVertex>& trans) {
        upload_layer(chunk.meshOpaque[sy], chunk.vaoOpaque[sy], chunk.cntOpaque[sy], chunk.maskOpaque, sy, opaque);
        upload_layer(chunk.meshCutout[sy], chunk.vaoCutout[sy], chunk.cntCutout[sy], chunk.maskCutout, sy, cutout);
        upload_layer(chunk.meshTrans[sy],  chunk.vaoTrans[sy],  chunk.cntTrans[sy],  chunk.maskTrans,  sy, trans);
        chunk.dirty[sy] = 0;
    }

    void setup_render_solid(const Mat4& proj, const Mat4& view, float fog_dist, bool underwater,
                            int64_t day_time, bool shadows, bool bright_lighting, int dim_kind = 0) {
        glUseProgram(prog_solid);
        glUniformMatrix4fv(u_s_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_s_view, 1, GL_FALSE, view.m);

        DayNightParams dn = compute_day_night_params(day_time, bright_lighting, dim_kind);
        glUniform1f(u_s_skyFactor, dn.sky_factor);
        glUniform1f(u_s_minLight, dn.min_light);
        glUniform1f(u_s_gamma, dn.gamma);
        glUniform1f(u_s_useAO, shadows ? 1.0f : 0.0f);
        glUniform3f(u_s_skyTint, dn.sky_tint_r, dn.sky_tint_g, dn.sky_tint_b);

        if (underwater) {
            glUniform3f(u_s_fogColor, 0.06f, 0.22f, 0.52f);
            glUniform1f(u_s_fogStart, 4.0f);
            glUniform1f(u_s_fogEnd, std::min(fog_dist, 64.0f));
        } else if (dim_kind == 1) {
            glUniform3f(u_s_fogColor, dn.fog_r, dn.fog_g, dn.fog_b);
            glUniform1f(u_s_fogStart, std::min(10.0f, fog_dist * 0.10f));
            glUniform1f(u_s_fogEnd, std::min(96.0f, fog_dist * 0.55f));
        } else if (dim_kind == 2) {
            glUniform3f(u_s_fogColor, dn.fog_r, dn.fog_g, dn.fog_b);
            glUniform1f(u_s_fogStart, fog_dist * 0.35f);
            glUniform1f(u_s_fogEnd, fog_dist * 0.92f);
        } else {
            glUniform3f(u_s_fogColor, dn.fog_r, dn.fog_g, dn.fog_b);
            glUniform1f(u_s_fogStart, fog_dist * 0.50f);
            glUniform1f(u_s_fogEnd, fog_dist * 0.94f);
        }

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, terrain_tex);
    }

    void setup_render(const Mat4& proj, const Mat4& view, float fog_dist, bool underwater,
                      int64_t day_time, bool shadows, bool bright_lighting, int dim_kind = 0) {
        glUseProgram(prog);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_view, 1, GL_FALSE, view.m);
        glUniform1f(u_alphaCutoff, 0.5f);

        DayNightParams dn = compute_day_night_params(day_time, bright_lighting, dim_kind);
        glUniform1f(u_skyFactor, dn.sky_factor);
        glUniform1f(u_minLight, dn.min_light);
        glUniform1f(u_gamma, dn.gamma);
        glUniform1f(u_useAO, shadows ? 1.0f : 0.0f);
        glUniform3f(u_skyTint, dn.sky_tint_r, dn.sky_tint_g, dn.sky_tint_b);

        if (underwater) {
            glUniform3f(u_fogColor, 0.06f, 0.22f, 0.52f);
            glUniform1f(u_fogStart, 4.0f);
            glUniform1f(u_fogEnd, std::min(fog_dist, 64.0f));
        } else if (dim_kind == 1) {
            glUniform3f(u_fogColor, dn.fog_r, dn.fog_g, dn.fog_b);
            glUniform1f(u_fogStart, std::min(10.0f, fog_dist * 0.10f));
            glUniform1f(u_fogEnd, std::min(96.0f, fog_dist * 0.55f));
        } else if (dim_kind == 2) {
            glUniform3f(u_fogColor, dn.fog_r, dn.fog_g, dn.fog_b);
            glUniform1f(u_fogStart, fog_dist * 0.35f);
            glUniform1f(u_fogEnd, fog_dist * 0.92f);
        } else {
            glUniform3f(u_fogColor, dn.fog_r, dn.fog_g, dn.fog_b);
            glUniform1f(u_fogStart, fog_dist * 0.50f);
            glUniform1f(u_fogEnd, fog_dist * 0.94f);
        }

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, terrain_tex);
    }

    void set_alpha_cutoff(float cutoff) {
        glUniform1f(u_alphaCutoff, cutoff);
    }

    static inline void render_vao(GLuint section_vao, int index_count) {
        if (index_count <= 0 || section_vao == 0) return;
        glBindVertexArray(section_vao);
        glDrawElements(GL_TRIANGLES, index_count, GL_UNSIGNED_INT, (void*)0);
    }

    void finish_render() {
        glBindVertexArray(0);
    }
};

// Multi-threaded asynchronous chunk meshing worker pool (GL uploads stay on main thread)
class AsyncMesherPool {
public:
    struct SecKey {
        int cx = 0, cz = 0, sy = 0;
        bool operator==(const SecKey& o) const { return cx == o.cx && cz == o.cz && sy == o.sy; }
    };
    struct SecKeyHash {
        size_t operator()(const SecKey& k) const noexcept {
            size_t h = std::hash<int>{}(k.cx);
            h ^= std::hash<int>{}(k.cz) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            h ^= std::hash<int>{}(k.sy) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            return h;
        }
    };
    struct MeshJob {
        std::shared_ptr<Chunk> chunk;
        int cx = 0, cz = 0, sy = 0;
        int dist2 = 0;
        uint64_t world_epoch = 0;
        uint64_t pool_epoch = 0;
        ChunkMesher::XRayConfig xray{};
    };
    struct MeshResult {
        std::shared_ptr<Chunk> chunk;
        int cx = 0, cz = 0, sy = 0;
        uint64_t world_epoch = 0;
        uint64_t pool_epoch = 0;
        bool skipped = false;
        std::vector<BlockVertex> opaque;
        std::vector<BlockVertex> cutout;
        std::vector<BlockVertex> trans;
    };

    std::atomic<uint64_t> total_uploaded{0};

    ~AsyncMesherPool() { stop(); }

    void start(World* world, const BlockData* bd, ChunkMesher* mesher) {
        if (started_) return;
        world_ = world;
        bd_ = bd;
        mesher_ = mesher;
        stop_ = false;
        unsigned hc = std::thread::hardware_concurrency();
        int nw = std::clamp((int)hc - 2, 2, 4);
        workers_.reserve((size_t)nw);
        for (int i = 0; i < nw; i++) {
            workers_.emplace_back([this]() { worker_loop(); });
        }
        started_ = true;
        log_debug("[MESH_POOL] started workers=" + std::to_string(nw));
    }

    void stop() {
        if (!started_ && workers_.empty()) return;
        {
            std::lock_guard<std::mutex> l(job_mtx_);
            stop_ = true;
            jobs_.clear();
        }
        job_cv_.notify_all();
        for (auto& t : workers_) {
            if (t.joinable()) t.join();
        }
        workers_.clear();
        {
            std::lock_guard<std::mutex> l(done_mtx_);
            done_.clear();
            free_bufs_.clear();
        }
        in_flight_.clear();
        pending_redirty_.clear();
        started_ = false;
    }

    bool is_started() const { return started_; }
    size_t worker_count() const { return workers_.size(); }
    size_t in_flight_count() const { return in_flight_.size(); }
    uint64_t epoch() const { return pool_epoch_.load(std::memory_order_relaxed); }
    void bump_epoch() { pool_epoch_.fetch_add(1, std::memory_order_relaxed); }

    bool submit(const std::shared_ptr<Chunk>& chunk, int cx, int cz, int sy, int dist2,
                uint64_t world_epoch, uint64_t pool_epoch, const ChunkMesher::XRayConfig& xr) {
        if (!started_ || !chunk) return false;
        SecKey key{cx, cz, sy};
        if (in_flight_.count(key)) {
            pending_redirty_.insert(key);
            return false;
        }
        in_flight_.insert(key);
        {
            std::lock_guard<std::mutex> l(job_mtx_);
            jobs_.push_back(MeshJob{chunk, cx, cz, sy, dist2, world_epoch, pool_epoch, xr});
        }
        job_cv_.notify_one();
        return true;
    }

    bool pop_done(MeshResult& out) {
        std::lock_guard<std::mutex> l(done_mtx_);
        if (done_.empty()) return false;
        out = std::move(done_.front());
        done_.pop_front();
        return true;
    }

    bool mark_finished_and_recycle(int cx, int cz, int sy,
                                   std::vector<BlockVertex>&& op,
                                   std::vector<BlockVertex>&& cu,
                                   std::vector<BlockVertex>&& tr) {
        SecKey key{cx, cz, sy};
        in_flight_.erase(key);
        bool need_redirty = (pending_redirty_.erase(key) > 0);
        std::lock_guard<std::mutex> l(done_mtx_);
        op.clear();
        cu.clear();
        tr.clear();
        if (free_bufs_.size() < 96 && op.capacity() > 0) free_bufs_.push_back(std::move(op));
        if (free_bufs_.size() < 96 && cu.capacity() > 0) free_bufs_.push_back(std::move(cu));
        if (free_bufs_.size() < 96 && tr.capacity() > 0) free_bufs_.push_back(std::move(tr));
        return need_redirty;
    }

private:
    std::vector<BlockVertex> acquire_buf() {
        std::lock_guard<std::mutex> l(done_mtx_);
        if (!free_bufs_.empty()) {
            std::vector<BlockVertex> b = std::move(free_bufs_.back());
            free_bufs_.pop_back();
            b.clear();
            return b;
        }
        std::vector<BlockVertex> b;
        b.reserve(2048);
        return b;
    }

    void worker_loop() {
        while (true) {
            MeshJob job;
            {
                std::unique_lock<std::mutex> l(job_mtx_);
                job_cv_.wait(l, [this]() { return stop_ || !jobs_.empty(); });
                if (stop_) return;
                size_t best_i = 0;
                int best_d = jobs_[0].dist2;
                for (size_t i = 1; i < jobs_.size(); i++) {
                    if (jobs_[i].dist2 < best_d) {
                        best_d = jobs_[i].dist2;
                        best_i = i;
                    }
                }
                job = std::move(jobs_[best_i]);
                if (best_i + 1 < jobs_.size()) jobs_[best_i] = std::move(jobs_.back());
                jobs_.pop_back();
            }

            MeshResult res;
            res.chunk = job.chunk;
            res.cx = job.cx;
            res.cz = job.cz;
            res.sy = job.sy;
            res.world_epoch = job.world_epoch;
            res.pool_epoch = job.pool_epoch;

            if (job.world_epoch != world_->epoch.load(std::memory_order_relaxed) ||
                job.pool_epoch != pool_epoch_.load(std::memory_order_relaxed)) {
                res.skipped = true;
            } else {
                res.opaque = acquire_buf();
                res.cutout = acquire_buf();
                res.trans = acquire_buf();
                mesher_->mesh_section(*world_, *bd_, *job.chunk, job.sy, res.opaque, res.cutout, res.trans, &job.xray);
            }

            {
                std::lock_guard<std::mutex> l(done_mtx_);
                done_.push_back(std::move(res));
            }
        }
    }

    World* world_ = nullptr;
    const BlockData* bd_ = nullptr;
    ChunkMesher* mesher_ = nullptr;
    bool started_ = false;
    bool stop_ = false;
    std::atomic<uint64_t> pool_epoch_{1};
    std::mutex job_mtx_;
    std::condition_variable job_cv_;
    std::vector<MeshJob> jobs_;
    std::mutex done_mtx_;
    std::deque<MeshResult> done_;
    std::vector<std::vector<BlockVertex>> free_bufs_;
    std::vector<std::thread> workers_;
    std::unordered_set<SecKey, SecKeyHash> in_flight_;
    std::unordered_set<SecKey, SecKeyHash> pending_redirty_;
};
