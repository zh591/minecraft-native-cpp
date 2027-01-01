#pragma once
// Entity & First-Person Hand rendering: smooth interpolation, articulated limb animations,
// complete 26.2 mob coverage, and first-person arm / held block / held item viewmodel.
#include "gl.hpp"
#include "font.hpp"
#include "client.hpp"
#include "blockdata.hpp"
#include "skin_manager.hpp"
#include "assets_vfs.hpp"
#include <vector>
#include <cmath>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <string>

struct EntityVertex {
    float x, y, z;
    float u, v;
    float r, g, b, a;
    float overlay_r = 0.0f;
};

struct ItemUV {
    float u1 = 0.0f, v1 = 0.0f, u2 = 0.0f, v2 = 0.0f;
};

struct MobTex {
    GLuint id = 0;
    float w = 64.0f;
    float h = 64.0f;
    bool has_left_arm = false;
    bool has_left_leg = false;
};

class EntityRenderer {
public:
    GLuint prog = 0;
    GLint u_proj = -1, u_view = -1;
    GLint u_tex = -1, u_use_tex = -1;
    GLuint vao = 0;
    DynamicVBO dyn_vbo;
    std::vector<std::string> entity_type_names;
    mutable std::unordered_map<std::string, MobTex> textures;
    mutable std::unordered_map<std::string, MobTex> armor_textures;
    mutable std::unordered_set<std::string> failed_textures;
    mutable std::unordered_set<std::string> failed_armor_textures;
    std::unordered_map<std::string, std::string> extra_tex_paths;
    std::vector<Entity> m_ents;
    std::unordered_map<GLuint, std::vector<EntityVertex>> m_batches;
    std::vector<EntityVertex> m_solid_verts;
    std::vector<EntityVertex> m_shadow_verts;
    std::unordered_map<GLuint, size_t> m_prev_batch_sz;
    struct NameTagEntry { std::string text; double wx, wy, wz; float dist; };
    std::vector<NameTagEntry> m_name_tags;
    std::vector<NetClient::PickupAnim> m_pickup_buf;
    std::unordered_map<std::string, int> m_item_name_to_id;

    static inline float vanilla_2light_shade(float nx, float ny, float nz) {
        // Exact Vanilla 2-light diffuse (Gui/Entity lighting: L0=(0.2,1.0,-0.7), L1=(-0.2,1.0,0.7))
        const float l0x = 0.16169f, l0y = 0.80845f, l0z = -0.56592f;
        const float l1x = -0.16169f, l1y = 0.80845f, l1z = 0.56592f;
        float d0 = std::max(0.0f, nx * l0x + ny * l0y + nz * l0z);
        float d1 = std::max(0.0f, nx * l1x + ny * l1y + nz * l1z);
        return std::clamp(0.42f + 0.46f * std::min(1.0f, d0 * 0.62f + d1 * 0.52f + 0.10f), 0.42f, 0.88f);
    }

    static inline float vanilla_item_shade(float nx, float ny, float nz) {
        // Balanced entity/item diffuse matching surrounding blocks & mobs (never glowing)
        const float l0x = 0.16169f, l0y = 0.80845f, l0z = -0.56592f;
        const float l1x = -0.16169f, l1y = 0.80845f, l1z = 0.56592f;
        float d0 = std::max(0.0f, nx * l0x + ny * l0y + nz * l0z);
        float d1 = std::max(0.0f, nx * l1x + ny * l1y + nz * l1z);
        return std::clamp(0.48f + 0.40f * std::min(1.0f, d0 * 0.62f + d1 * 0.52f + 0.10f), 0.48f, 0.88f);
    }

    static bool is_handheld_item_name(const std::string& n) {
        static const char* kSuffixes[] = { "_sword", "_pickaxe", "_axe", "_shovel", "_hoe" };
        for (const char* s : kSuffixes) {
            size_t sl = std::strlen(s);
            if (n.size() >= sl && n.compare(n.size() - sl, sl, s) == 0) return true;
        }
        return n == "stick" || n == "blaze_rod" || n == "breeze_rod" || n == "trident" ||
               n == "mace" || n == "fishing_rod" || n == "warped_fungus_on_a_stick" ||
               n == "carrot_on_a_stick" || n == "brush" || n == "bone";
    }

    struct ArmorMatInfo {
        std::string key;
        int slot_type = -1; // 0=boots, 1=leggings, 2=chestplate, 3=helmet
        float r = 1.0f, g = 1.0f, b = 1.0f;
    };

    static ArmorMatInfo parse_armor_item(const std::string& n) {
        ArmorMatInfo info;
        if (n.empty()) return info;
        auto match_slot = [&](const char* suf, int s) -> std::string {
            size_t sl = std::strlen(suf);
            if (n.size() > sl && n.compare(n.size() - sl, sl, suf) == 0) {
                info.slot_type = s;
                return n.substr(0, n.size() - sl);
            }
            return "";
        };
        std::string mat = match_slot("_helmet", 3);
        if (mat.empty()) mat = match_slot("_chestplate", 2);
        if (mat.empty()) mat = match_slot("_leggings", 1);
        if (mat.empty()) mat = match_slot("_boots", 0);
        if (n == "turtle_helmet") { info.slot_type = 3; mat = "turtle_scute"; }
        if (mat == "golden") mat = "gold";
        if (mat == "leather") { info.r = 0.627f; info.g = 0.396f; info.b = 0.251f; }
        if (info.slot_type >= 0 && !mat.empty()) {
            info.key = (info.slot_type == 1) ? (mat + "_leggings") : mat;
        }
        return info;
    }

    struct ExtrudedQuad {
        float x[4], y[4], z[4];
        float u[4], v[4];
        float shade;
    };
    std::unordered_map<int, std::vector<ExtrudedQuad>> extruded_cache;
    std::unordered_map<std::string, uint16_t> block_name_to_state;

    struct PartCoord {
        float x, y, z;
    };

    // Column-major 4x4 matrix matching JOML PoseStack right-multiplication
    struct PoseMat4 {
        float m[16];
        static PoseMat4 identity() {
            PoseMat4 r{};
            r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
            return r;
        }
        static PoseMat4 mul(const PoseMat4& a, const PoseMat4& b) {
            PoseMat4 r{};
            for (int c = 0; c < 4; c++) {
                for (int row = 0; row < 4; row++) {
                    float s = 0.0f;
                    for (int k = 0; k < 4; k++) s += a.m[k * 4 + row] * b.m[c * 4 + k];
                    r.m[c * 4 + row] = s;
                }
            }
            return r;
        }
        static PoseMat4 translate(float x, float y, float z) {
            PoseMat4 r = identity();
            r.m[12] = x; r.m[13] = y; r.m[14] = z;
            return r;
        }
        static PoseMat4 scale(float x, float y, float z) {
            PoseMat4 r{};
            r.m[0] = x; r.m[5] = y; r.m[10] = z; r.m[15] = 1.0f;
            return r;
        }
        static PoseMat4 rot_x(float a) {
            float c = std::cos(a), s = std::sin(a);
            PoseMat4 r = identity();
            r.m[5] = c;  r.m[6] = s;
            r.m[9] = -s; r.m[10] = c;
            return r;
        }
        static PoseMat4 rot_y(float a) {
            float c = std::cos(a), s = std::sin(a);
            PoseMat4 r = identity();
            r.m[0] = c; r.m[2] = -s;
            r.m[8] = s; r.m[10] = c;
            return r;
        }
        static PoseMat4 rot_z(float a) {
            float c = std::cos(a), s = std::sin(a);
            PoseMat4 r = identity();
            r.m[0] = c;  r.m[1] = s;
            r.m[4] = -s; r.m[5] = c;
            return r;
        }
        PartCoord transform_point(float x, float y, float z) const {
            return {
                m[0] * x + m[4] * y + m[8]  * z + m[12],
                m[1] * x + m[5] * y + m[9]  * z + m[13],
                m[2] * x + m[6] * y + m[10] * z + m[14]
            };
        }
        PartCoord transform_dir(float x, float y, float z) const {
            float ox = m[0] * x + m[4] * y + m[8]  * z;
            float oy = m[1] * x + m[5] * y + m[9]  * z;
            float oz = m[2] * x + m[6] * y + m[10] * z;
            float len = std::sqrt(ox * ox + oy * oy + oz * oz);
            if (len > 1e-6f) { ox /= len; oy /= len; oz /= len; }
            return { ox, oy, oz };
        }
    };

    static bool is_flat_block_item_name(const std::string& bn) {
        if (bn.empty()) return false;
        auto has = [&](const char* sub) { return bn.find(sub) != std::string::npos; };
        auto ends = [&](const char* sfx) {
            size_t l = strlen(sfx);
            return bn.size() >= l && bn.compare(bn.size() - l, l, sfx) == 0;
        };
        if (ends("_sign") || ends("_door") || ends("_sapling") || ends("_rail") || ends("_bed") ||
            ends("_pane") || ends("_bars") || ends("_candle") || ends("_fern") || ends("_tulip") ||
            ends("_orchid") || ends("_bud") || ends("_vines") || ends("_coral") || ends("_fan") ||
            ends("_bush") || ends("_bloom") || ends("_sprouts") || ends("_roots")) {
            return true;
        }
        if (has("torch") || has("lantern") || has("ladder") || has("chain") || has("lever") ||
            has("tripwire") || has("flower_pot") || has("repeater") || has("comparator") ||
            has("redstone") || has("campfire") || has("sugar_cane") || has("bamboo") ||
            has("kelp") || has("seagrass") || has("lily_pad") || has("cobweb") ||
            has("amethyst_cluster") || has("mushroom") || has("hopper") || has("cauldron") ||
            has("brewing_stand") || has("cake") || has("bell") || has("pointed_dripstone")) {
            return true;
        }
        if (bn == "short_grass" || bn == "tall_grass" || bn == "dandelion" || bn == "poppy" ||
            bn == "allium" || bn == "azure_bluet" || bn == "oxeye_daisy" || bn == "cornflower" ||
            bn == "lily_of_the_valley" || bn == "wither_rose" || bn == "sunflower" ||
            bn == "lilac" || bn == "rose_bush" || bn == "peony" || bn == "vine" ||
            bn == "glass_pane" || bn == "iron_bars" || bn == "string") {
            return true;
        }
        return false;
    }

    uint16_t resolve_item_block_state(int iid, const BlockData& bd,
                                      const std::vector<uint16_t>& item_to_state,
                                      const std::vector<std::string>& item_names) {
        if (iid <= 0) return 0;
        uint16_t st = 0;
        if (iid < (int)item_to_state.size()) st = item_to_state[iid];
        if (st == 0 && iid < (int)item_names.size()) {
            if (block_name_to_state.empty() && bd.nStates > 1) {
                for (uint32_t i = 1; i < bd.nStates; i++) {
                    uint32_t nid = bd.states[i].name;
                    if (nid < bd.nNames) {
                        const std::string& bn = bd.names[nid];
                        if (block_name_to_state.find(bn) == block_name_to_state.end()) {
                            block_name_to_state[bn] = (uint16_t)i;
                        }
                    }
                }
            }
            auto it = block_name_to_state.find(item_names[iid]);
            if (it != block_name_to_state.end()) st = it->second;
        }
        if (st == 0 || st >= bd.nStates) return 0;
        const std::string* bn = bd.name_of(st);
        if (bn && is_flat_block_item_name(*bn)) return 0;
        return st;
    }

    const std::vector<ExtrudedQuad>& get_extruded_item(int item_id, const ItemUV& uv, const BlockData& bd) {
        auto it = extruded_cache.find(item_id);
        if (it != extruded_cache.end()) return it->second;

        std::vector<ExtrudedQuad> quads;
        if (uv.u2 > uv.u1 && uv.v2 > uv.v1 && !bd.atlas.empty() && bd.atlasW > 0 && bd.atlasH > 0) {
            int aw = (int)bd.atlasW, ah = (int)bd.atlasH;
            int px0 = std::clamp((int)std::lround(uv.u1 * aw), 0, aw);
            int py0 = std::clamp((int)std::lround(uv.v1 * ah), 0, ah);
            int px1 = std::clamp((int)std::lround(uv.u2 * aw), 0, aw);
            int py1 = std::clamp((int)std::lround(uv.v2 * ah), 0, ah);
            int pw = px1 - px0;
            int ph = py1 - py0;

            const float z_f =  0.03125f;
            const float z_b = -0.03125f;
            // Front face (+Z) and back face (-Z) in Vanilla builtin/generated coords (ix=0 at +0.5, ix=pw at -0.5)
            quads.push_back({ {  0.5f, -0.5f, -0.5f,  0.5f }, { -0.5f, -0.5f,  0.5f,  0.5f }, { z_f, z_f, z_f, z_f },
                              { uv.u1, uv.u2, uv.u2, uv.u1 }, { uv.v2, uv.v2, uv.v1, uv.v1 }, 0.96f });
            quads.push_back({ { -0.5f,  0.5f,  0.5f, -0.5f }, {  0.5f,  0.5f, -0.5f, -0.5f }, { z_b, z_b, z_b, z_b },
                              { uv.u2, uv.u1, uv.u1, uv.u2 }, { uv.v1, uv.v1, uv.v2, uv.v2 }, 0.92f });

            if (pw > 0 && ph > 0 && pw <= 64 && ph <= 64) {
                auto is_opaque = [&](int ix, int iy) -> bool {
                    if (ix < 0 || ix >= pw || iy < 0 || iy >= ph) return false;
                    size_t idx = ((size_t)(py0 + iy) * aw + (px0 + ix)) * 4;
                    return idx + 3 < bd.atlas.size() && bd.atlas[idx + 3] >= 128;
                };
                for (int iy = 0; iy < ph; iy++) {
                    for (int ix = 0; ix < pw; ix++) {
                        if (!is_opaque(ix, iy)) continue;
                        float x_hi = 0.5f - (float)ix / (float)pw;
                        float x_lo = 0.5f - (float)(ix + 1) / (float)pw;
                        float y_hi = 0.5f - (float)iy / (float)ph;
                        float y_lo = 0.5f - (float)(iy + 1) / (float)ph;
                        float uc = ((float)(px0 + ix) + 0.5f) / (float)aw;
                        float vc = ((float)(py0 + iy) + 0.5f) / (float)ah;

                        if (!is_opaque(ix, iy - 1)) { // Top (+Y)
                            quads.push_back({ { x_lo, x_hi, x_hi, x_lo }, { y_hi, y_hi, y_hi, y_hi }, { z_f, z_f, z_b, z_b },
                                              { uc, uc, uc, uc }, { vc, vc, vc, vc }, 1.00f });
                        }
                        if (!is_opaque(ix, iy + 1)) { // Bottom (-Y)
                            quads.push_back({ { x_hi, x_lo, x_lo, x_hi }, { y_lo, y_lo, y_lo, y_lo }, { z_f, z_f, z_b, z_b },
                                              { uc, uc, uc, uc }, { vc, vc, vc, vc }, 0.58f });
                        }
                        if (!is_opaque(ix - 1, iy)) { // Left pixel edge (+X)
                            quads.push_back({ { x_hi, x_hi, x_hi, x_hi }, { y_lo, y_hi, y_hi, y_lo }, { z_b, z_b, z_f, z_f },
                                              { uc, uc, uc, uc }, { vc, vc, vc, vc }, 0.78f });
                        }
                        if (!is_opaque(ix + 1, iy)) { // Right pixel edge (-X)
                            quads.push_back({ { x_lo, x_lo, x_lo, x_lo }, { y_lo, y_hi, y_hi, y_lo }, { z_f, z_f, z_b, z_b },
                                              { uc, uc, uc, uc }, { vc, vc, vc, vc }, 0.72f });
                        }
                    }
                }
            }
        }
        return extruded_cache.emplace(item_id, std::move(quads)).first->second;
    }

    static void emit_extruded_item_transformed(std::vector<EntityVertex>& out,
                                             const std::vector<ExtrudedQuad>& quads,
                                             const PoseMat4& M, float bright = 1.0f,
                                             bool for_dropped_item = false) {
        for (const ExtrudedQuad& q : quads) {
            float e1x = q.x[1] - q.x[0], e1y = q.y[1] - q.y[0], e1z = q.z[1] - q.z[0];
            float e2x = q.x[2] - q.x[0], e2y = q.y[2] - q.y[0], e2z = q.z[2] - q.z[0];
            float nx = e1y * e2z - e1z * e2y;
            float ny = e1z * e2x - e1x * e2z;
            float nz = e1x * e2y - e1y * e2x;
            PartCoord wn = M.transform_dir(nx, ny, nz);
            float lit = for_dropped_item ? vanilla_item_shade(wn.x, wn.y, wn.z) : vanilla_2light_shade(wn.x, wn.y, wn.z);
            float sh = (for_dropped_item ? (0.25f * q.shade + 0.75f * lit) : (0.40f * q.shade + 0.60f * lit)) * bright;
            EntityVertex pv[4];
            for (int k = 0; k < 4; k++) {
                PartCoord p = M.transform_point(q.x[k], q.y[k], q.z[k]);
                pv[k] = { p.x, p.y, p.z, q.u[k], q.v[k], sh, sh, sh, 1.0f };
            }
            out.push_back(pv[0]); out.push_back(pv[1]); out.push_back(pv[2]);
            out.push_back(pv[0]); out.push_back(pv[2]); out.push_back(pv[3]);
        }
    }

    static void emit_block_quads_transformed(std::vector<EntityVertex>& out, const Model* m, const PoseMat4& M,
                                             bool for_dropped_item = false) {
        for (const Quad& qd : m->quads) {
            float tr = (float)qd.tint[0] / 255.0f;
            float tg = (float)qd.tint[1] / 255.0f;
            float tb = (float)qd.tint[2] / 255.0f;
            float lnx = 0, lny = 1, lnz = 0;
            if (qd.cull == 0) { lnx = 0; lny = -1; lnz = 0; }
            else if (qd.cull == 1) { lnx = 0; lny = 1; lnz = 0; }
            else if (qd.cull == 2) { lnx = 0; lny = 0; lnz = -1; }
            else if (qd.cull == 3) { lnx = 0; lny = 0; lnz = 1; }
            else if (qd.cull == 4) { lnx = -1; lny = 0; lnz = 0; }
            else if (qd.cull == 5) { lnx = 1; lny = 0; lnz = 0; }
            PartCoord wn = M.transform_dir(lnx, lny, lnz);
            float shade = for_dropped_item ? vanilla_item_shade(wn.x, wn.y, wn.z) : vanilla_2light_shade(wn.x, wn.y, wn.z);
            float r = tr * shade, g = tg * shade, b = tb * shade;
            bool tinted_side = (qd.cull >= 2 && qd.cull <= 5 && (qd.tint[0] != 255 || qd.tint[1] != 255 || qd.tint[2] != 255));
            float bx = tinted_side ? (lnx * 0.002f) : 0.0f;
            float by = tinted_side ? (lny * 0.002f) : 0.0f;
            float bz = tinted_side ? (lnz * 0.002f) : 0.0f;
            EntityVertex pv[4];
            for (int k = 0; k < 4; k++) {
                PartCoord p = M.transform_point(qd.v[k][0] - 0.5f + bx, qd.v[k][1] - 0.5f + by, qd.v[k][2] - 0.5f + bz);
                pv[k] = { p.x, p.y, p.z, qd.v[k][3], qd.v[k][4], r, g, b, 1.0f };
            }
            out.push_back(pv[0]); out.push_back(pv[1]); out.push_back(pv[2]);
            out.push_back(pv[0]); out.push_back(pv[2]); out.push_back(pv[3]);
        }
    }

    static MobTex load_mob_tex(const char* path) {
        MobTex mt;
        uint32_t w = 0, h = 0;
        std::vector<uint8_t> data;
        if (!read_rgba_asset(path, w, h, data, 2048)) return mt;

        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
        mt.id = tex;
        mt.w = (float)w;
        mt.h = (float)h;
        if (h >= w && w >= 64) {
            uint32_t sc = w / 64;
            auto region_opaque = [&](uint32_t rx0, uint32_t ry0, uint32_t rw, uint32_t rh) -> bool {
                uint32_t x1 = std::min(w, (rx0 + rw) * sc);
                uint32_t y1 = std::min(h, (ry0 + rh) * sc);
                int cnt = 0;
                for (uint32_t yy = ry0 * sc; yy < y1; yy++) {
                    for (uint32_t xx = rx0 * sc; xx < x1; xx++) {
                        size_t idx = ((size_t)yy * w + xx) * 4;
                        if (idx + 3 < data.size() && data[idx + 3] > 20) {
                            if (++cnt > 16) return true;
                        }
                    }
                }
                return false;
            };
            mt.has_left_arm = region_opaque(32, 48, 16, 16);
            mt.has_left_leg = region_opaque(16, 48, 16, 16);
        }
        return mt;
    }

    MobTex load_or_get_tex(const std::string& key) const {
        auto it = textures.find(key);
        if (it != textures.end()) return it->second;
        if (failed_textures.count(key)) return MobTex{};
        std::string path;
        auto ep = extra_tex_paths.find(key);
        if (ep != extra_tex_paths.end()) {
            path = ep->second;
        } else if (key.rfind("__", 0) != 0) {
            path = "mc_native/assets/entity/" + key + ".raw";
        } else {
            failed_textures.insert(key);
            return MobTex{};
        }
        MobTex mt = load_mob_tex(path.c_str());
        if (mt.id != 0) {
            textures[key] = mt;
            return mt;
        }
        failed_textures.insert(key);
        return MobTex{};
    }

    MobTex get_tex(const std::string& key, const std::string& fallback = "") const {
        MobTex mt = load_or_get_tex(key);
        if (mt.id != 0) return mt;
        if (!fallback.empty()) return load_or_get_tex(fallback);
        return MobTex{};
    }

    MobTex get_armor_tex(const std::string& key) const {
        auto it = armor_textures.find(key);
        if (it != armor_textures.end()) return it->second;
        if (failed_armor_textures.count(key)) return MobTex{};
        std::string path = "mc_native/assets/entity/armor/" + key + ".raw";
        MobTex mt = load_mob_tex(path.c_str());
        if (mt.id != 0) {
            armor_textures[key] = mt;
            return mt;
        }
        failed_armor_textures.insert(key);
        return MobTex{};
    }

    void init() {
        const char* vs = R"(#version 330 core
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_col;
layout(location = 3) in float in_ov_r;
uniform mat4 u_proj;
uniform mat4 u_view;
out vec2 v_uv;
out vec4 v_col;
out float v_ov_r;
void main() {
    v_uv = in_uv;
    v_col = in_col;
    v_ov_r = in_ov_r;
    gl_Position = u_proj * (u_view * vec4(in_pos, 1.0));
}
)";
        const char* fs = R"(#version 330 core
in highp vec2 v_uv;
in vec4 v_col;
in float v_ov_r;
uniform sampler2D u_tex;
uniform int u_use_tex;
out vec4 out_col;
void main() {
    vec4 base;
    if (u_use_tex == 1) {
        vec4 texel = texture(u_tex, v_uv);
        if (texel.a < 0.08) discard;
        base = texel * v_col;
    } else {
        base = v_col;
    }
    out_col = vec4(base.rgb + vec3(v_ov_r, 0.0, 0.0), base.a);
}
)";
        prog = create_program(vs, fs);
        u_proj = glGetUniformLocation(prog, "u_proj");
        u_view = glGetUniformLocation(prog, "u_view");
        u_tex = glGetUniformLocation(prog, "u_tex");
        u_use_tex = glGetUniformLocation(prog, "u_use_tex");

        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        dyn_vbo.ensure_created();
        glBindBuffer(GL_ARRAY_BUFFER, dyn_vbo.id);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(EntityVertex), (void*)offsetof(EntityVertex, x));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(EntityVertex), (void*)offsetof(EntityVertex, u));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(EntityVertex), (void*)offsetof(EntityVertex, r));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(EntityVertex), (void*)offsetof(EntityVertex, overlay_r));
        glBindVertexArray(0);

        // Lazy-load entity & armor textures on first use; register non-default paths here.
        extra_tex_paths["__shield_base"] = "mc_native/assets/entity/shield_base.raw";
        extra_tex_paths["__item_compass"] = "mc_native/data/item_compass.raw";
        extra_tex_paths["phantom"] = "mc_native/data/mob_phantom.raw";
        extra_tex_paths["__phantom_eyes"] = "mc_native/data/ent_phantom_eyes.raw";
        extra_tex_paths["ender_dragon"] = "mc_native/data/mob_ender_dragon.raw";
        extra_tex_paths["__ender_dragon_eyes"] = "mc_native/data/mob_ender_dragon_eyes.raw";
        extra_tex_paths["end_crystal"] = "mc_native/data/ent_end_crystal.raw";
        extra_tex_paths["__enderman_eyes"] = "mc_native/data/mob_enderman_eyes.raw";
        extra_tex_paths["__xp_orb"] = "mc_native/data/ent_xp_orb.raw";
        extra_tex_paths["__wind_charge"] = "mc_native/data/ent_wind_charge.raw";
        extra_tex_paths["__fire_0"] = "mc_native/data/fx_fire_0.raw";
        extra_tex_paths["__frame_wood"] = "mc_native/data/frame_wood.raw";
        extra_tex_paths["__frame_bg"] = "mc_native/data/frame_bg.raw";
        extra_tex_paths["__glow_frame_bg"] = "mc_native/data/glow_frame_bg.raw";
    }

    static void add_billboard_quad(std::vector<EntityVertex>& out,
                                   float cx, float cy, float cz,
                                   float right_x, float right_y, float right_z,
                                   float up_x, float up_y, float up_z,
                                   float hs_x, float hs_y,
                                   float u1, float v1, float u2, float v2,
                                   float r, float g, float b, float a = 1.0f,
                                   float rot_rad = 0.0f) {
        float cr = std::cos(rot_rad), sr = std::sin(rot_rad);
        float rx = (right_x * cr + up_x * sr) * hs_x;
        float ry = (right_y * cr + up_y * sr) * hs_x;
        float rz = (right_z * cr + up_z * sr) * hs_x;
        float ux = (up_x * cr - right_x * sr) * hs_y;
        float uy = (up_y * cr - right_y * sr) * hs_y;
        float uz = (up_z * cr - right_z * sr) * hs_y;
        out.push_back({ cx - rx - ux, cy - ry - uy, cz - rz - uz, u1, v2, r, g, b, a });
        out.push_back({ cx + rx - ux, cy + ry - uy, cz + rz - uz, u2, v2, r, g, b, a });
        out.push_back({ cx + rx + ux, cy + ry + uy, cz + rz + uz, u2, v1, r, g, b, a });
        out.push_back({ cx - rx - ux, cy - ry - uy, cz - rz - uz, u1, v2, r, g, b, a });
        out.push_back({ cx + rx + ux, cy + ry + uy, cz + rz + uz, u2, v1, r, g, b, a });
        out.push_back({ cx - rx + ux, cy - ry + uy, cz - rz + uz, u1, v1, r, g, b, a });
    }

    static void add_box_uv_mat(std::vector<EntityVertex>& verts, const PoseMat4& M,
                               float x0, float y0, float z0, float dx, float dy, float dz,
                               float u, float v, float pw, float ph, float pd,
                               float tex_w, float tex_h, bool mirror_x = false,
                               float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
        float x1 = x0 + dx, y1 = y0 + dy, z1 = z0 + dz;
        PartCoord raw[8] = {
            {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
            {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}
        };
        PartCoord w[8];
        for (int i = 0; i < 8; i++) w[i] = M.transform_point(raw[i].x, raw[i].y, raw[i].z);
        auto uv_c = [&](float px, float py) -> std::pair<float, float> {
            return { std::clamp(px / tex_w, 0.0f, 1.0f), std::clamp(py / tex_h, 0.0f, 1.0f) };
        };
        auto push_f = [&](int c0, int c1, int c2, int c3,
                          float u0, float v0, float u1, float v1, float nx, float ny, float nz) {
            PartCoord wn = M.transform_dir(nx, ny, nz);
            float sh = vanilla_2light_shade(wn.x, wn.y, wn.z);
            float fr = r * sh, fg = g * sh, fb = b * sh;
            if (mirror_x) std::swap(u0, u1);
            auto p0 = uv_c(u0, v0), p1 = uv_c(u1, v0), p2 = uv_c(u1, v1), p3 = uv_c(u0, v1);
            verts.push_back({ w[c0].x, w[c0].y, w[c0].z, p0.first, p0.second, fr, fg, fb, a });
            verts.push_back({ w[c1].x, w[c1].y, w[c1].z, p1.first, p1.second, fr, fg, fb, a });
            verts.push_back({ w[c2].x, w[c2].y, w[c2].z, p2.first, p2.second, fr, fg, fb, a });
            verts.push_back({ w[c0].x, w[c0].y, w[c0].z, p0.first, p0.second, fr, fg, fb, a });
            verts.push_back({ w[c2].x, w[c2].y, w[c2].z, p2.first, p2.second, fr, fg, fb, a });
            verts.push_back({ w[c3].x, w[c3].y, w[c3].z, p3.first, p3.second, fr, fg, fb, a });
        };
        push_f(3, 2, 1, 0, u + pd, v + pd, u + pd + pw, v + pd + ph, 0, 0, -1); // Front (-Z)
        push_f(6, 7, 4, 5, u + pd + pw + pd, v + pd, u + pd + pw + pd + pw, v + pd + ph, 0, 0, 1); // Back (+Z)
        push_f(7, 3, 0, 4, u, v + pd, u + pd, v + pd + ph, -1, 0, 0); // West (-X)
        push_f(2, 6, 5, 1, u + pd + pw, v + pd, u + pd + pw + pd, v + pd + ph, 1, 0, 0); // East (+X)
        push_f(7, 6, 2, 3, u + pd, v, u + pd + pw, v + pd, 0, 1, 0); // Top (+Y)
        push_f(0, 1, 5, 4, u + pd + pw, v, u + pd + pw + pw, v + pd, 0, -1, 0); // Bottom (-Y)
    }

    // Authentic Vanilla 26.2 PhantomModel (exact javap dimensions & wing articulation)
    static void render_phantom(std::vector<EntityVertex>& verts, std::vector<EntityVertex>* eye_verts,
                               const Entity& ent, const MobTex& mt, const MobTex& eyes_mt,
                               float hr = 1.0f, float hg = 1.0f, float hb = 1.0f) {
        const float PI = 3.14159265f;
        const float S = 1.0f / 16.0f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float pitch_rad = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y + 0.25f, ez = (float)ent.render_z;
        float phase = (ent.age * 20.0f + (float)(ent.id * 3)) * 0.1294f;
        float wing_z = (16.0f * std::cos(phase)) * (PI / 180.0f);
        float tip_z  = (16.0f * std::cos(phase)) * (PI / 180.0f);
        float tail1_x = -(5.0f + std::cos(phase * 2.0f) * 5.0f) * (PI / 180.0f);
        float tail2_x = -(5.0f + std::cos(phase * 2.0f) * 5.0f) * (PI / 180.0f);

        // Root body matrix (Y-up world coords from Vanilla Y-down ModelPart coords)
        PoseMat4 M_body = PoseMat4::translate(ex, ey, ez);
        M_body = PoseMat4::mul(M_body, PoseMat4::rot_y(-body_rad));
        M_body = PoseMat4::mul(M_body, PoseMat4::rot_x(pitch_rad + 0.1f));
        // Body: 5x3x9 at texOffs(0,8)
        add_box_uv_mat(verts, M_body, -2.5f * S, -1.0f * S, -8.0f * S, 5.0f * S, 3.0f * S, 9.0f * S,
                       0, 8, 5, 3, 9, mt.w, mt.h, false, hr, hg, hb);
        // Head: 7x3x5 at texOffs(0,0), offset (0, -1, -7)
        PoseMat4 M_head = PoseMat4::mul(M_body, PoseMat4::translate(0.0f, -1.0f * S, -7.0f * S));
        add_box_uv_mat(verts, M_head, -3.5f * S, -1.0f * S, -5.0f * S, 7.0f * S, 3.0f * S, 5.0f * S,
                       0, 0, 7, 3, 5, mt.w, mt.h, false, hr, hg, hb);
        if (eye_verts && eyes_mt.id != 0) {
            // Glowing phantom eyes inflated slightly so they never Z-fight
            add_box_uv_mat(*eye_verts, M_head, -3.55f * S, -1.05f * S, -5.06f * S, 7.10f * S, 3.10f * S, 5.12f * S,
                           0, 0, 7, 3, 5, eyes_mt.w, eyes_mt.h, false, 1.0f, 1.0f, 1.0f);
        }
        // Tail base: 3x2x6 at texOffs(3,20)
        PoseMat4 M_tb = PoseMat4::mul(M_body, PoseMat4::translate(0.0f, 0.5f * S, 1.0f * S));
        M_tb = PoseMat4::mul(M_tb, PoseMat4::rot_x(tail1_x));
        add_box_uv_mat(verts, M_tb, -1.5f * S, -1.0f * S, 0.0f, 3.0f * S, 2.0f * S, 6.0f * S,
                       3, 20, 3, 2, 6, mt.w, mt.h, false, hr, hg, hb);
        // Tail tip: 1x1x6 at texOffs(4,29)
        PoseMat4 M_tt = PoseMat4::mul(M_tb, PoseMat4::translate(0.0f, 0.0f, 6.0f * S));
        M_tt = PoseMat4::mul(M_tt, PoseMat4::rot_x(tail2_x));
        add_box_uv_mat(verts, M_tt, -0.5f * S, -0.5f * S, 0.0f, 1.0f * S, 1.0f * S, 6.0f * S,
                       4, 29, 1, 1, 6, mt.w, mt.h, false, hr, hg, hb);
        // Left wing chain (+X)
        PoseMat4 M_lw = PoseMat4::mul(M_body, PoseMat4::translate(2.5f * S, 1.5f * S, -8.0f * S));
        M_lw = PoseMat4::mul(M_lw, PoseMat4::rot_z(wing_z));
        add_box_uv_mat(verts, M_lw, 0.0f, -1.5f * S, 0.0f, 6.0f * S, 2.0f * S, 9.0f * S,
                       23, 12, 6, 2, 9, mt.w, mt.h, false, hr, hg, hb);
        PoseMat4 M_lt = PoseMat4::mul(M_lw, PoseMat4::translate(6.0f * S, 0.0f, 0.0f));
        M_lt = PoseMat4::mul(M_lt, PoseMat4::rot_z(tip_z));
        add_box_uv_mat(verts, M_lt, 0.0f, -0.5f * S, 0.0f, 13.0f * S, 1.0f * S, 9.0f * S,
                       16, 24, 13, 1, 9, mt.w, mt.h, false, hr, hg, hb);
        // Right wing chain (-X, mirrored UVs)
        PoseMat4 M_rw = PoseMat4::mul(M_body, PoseMat4::translate(-2.5f * S, 1.5f * S, -8.0f * S));
        M_rw = PoseMat4::mul(M_rw, PoseMat4::rot_z(-wing_z));
        add_box_uv_mat(verts, M_rw, -6.0f * S, -1.5f * S, 0.0f, 6.0f * S, 2.0f * S, 9.0f * S,
                       23, 12, 6, 2, 9, mt.w, mt.h, true, hr, hg, hb);
        PoseMat4 M_rt = PoseMat4::mul(M_rw, PoseMat4::translate(-6.0f * S, 0.0f, 0.0f));
        M_rt = PoseMat4::mul(M_rt, PoseMat4::rot_z(-tip_z));
        add_box_uv_mat(verts, M_rt, -13.0f * S, -0.5f * S, 0.0f, 13.0f * S, 1.0f * S, 9.0f * S,
                       16, 24, 13, 1, 9, mt.w, mt.h, true, hr, hg, hb);
    }

    static void add_textured_box_mat(std::vector<EntityVertex>& out, const PoseMat4& M,
                                     float x0, float y0, float z0, float x1, float y1, float z1,
                                     float u0, float v0, float u1, float v1,
                                     float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
        PartCoord p[8] = {
            M.transform_point(x0, y0, z0), M.transform_point(x1, y0, z0),
            M.transform_point(x1, y1, z0), M.transform_point(x0, y1, z0),
            M.transform_point(x0, y0, z1), M.transform_point(x1, y0, z1),
            M.transform_point(x1, y1, z1), M.transform_point(x0, y1, z1)
        };
        auto qf = [&](int i0, int i1, int i2, int i3, float nx, float ny, float nz) {
            PartCoord wn = M.transform_dir(nx, ny, nz);
            float sh = vanilla_item_shade(wn.x, wn.y, wn.z);
            float fr = r * sh, fg = g * sh, fb = b * sh;
            out.push_back({ p[i0].x, p[i0].y, p[i0].z, u0, v1, fr, fg, fb, a });
            out.push_back({ p[i1].x, p[i1].y, p[i1].z, u1, v1, fr, fg, fb, a });
            out.push_back({ p[i2].x, p[i2].y, p[i2].z, u1, v0, fr, fg, fb, a });
            out.push_back({ p[i0].x, p[i0].y, p[i0].z, u0, v1, fr, fg, fb, a });
            out.push_back({ p[i2].x, p[i2].y, p[i2].z, u1, v0, fr, fg, fb, a });
            out.push_back({ p[i3].x, p[i3].y, p[i3].z, u0, v0, fr, fg, fb, a });
        };
        qf(4, 5, 6, 7,  0,  0,  1); // front (+Z)
        qf(1, 0, 3, 2,  0,  0, -1); // back (-Z)
        qf(0, 4, 7, 3, -1,  0,  0); // left (-X)
        qf(5, 1, 2, 6,  1,  0,  0); // right (+X)
        qf(7, 6, 2, 3,  0,  1,  0); // top (+Y)
        qf(0, 1, 5, 4,  0, -1,  0); // bottom (-Y)
    }

    MobTex get_shield_tex() {
        return get_tex("__shield_base");
    }

    // Authentic Vanilla ShieldModel (64x64 shield_base_nopattern.png):
    // Plate 12x22x1 at z=[-1/16..0], handle 2x6x6 at z=[0..6/16] (+Z faces holder/camera in first-person offhand).
    static void emit_shield_3d(std::vector<EntityVertex>& out, const PoseMat4& SM,
                               float hr = 1.0f, float hg = 1.0f, float hb = 1.0f, float shade_mul = 0.96f) {
        const float S = 1.0f / 16.0f;
        const float tw = 64.0f, th = 64.0f;
        auto emit_uv_box = [&](float x0, float y0, float z0, float x1, float y1, float z1,
                               float uf, float vf, float ub, float vb,
                               float ul, float vl, float ur, float vr,
                               float ut, float vt, float ubot, float vbot,
                               float sx, float sy, float sz) {
            PartCoord p[8] = {
                SM.transform_point(x0, y0, z0), SM.transform_point(x1, y0, z0),
                SM.transform_point(x1, y1, z0), SM.transform_point(x0, y1, z0),
                SM.transform_point(x0, y0, z1), SM.transform_point(x1, y0, z1),
                SM.transform_point(x1, y1, z1), SM.transform_point(x0, y1, z1)
            };
            auto qf = [&](int a, int b, int c, int d,
                          float u0, float v0, float u1, float v1,
                          float nx, float ny, float nz) {
                PartCoord wn = SM.transform_dir(nx, ny, nz);
                float top_boost = (ny > 0.5f) ? 1.24f : 1.0f;
                float sh = std::clamp(0.56f + 0.28f * vanilla_2light_shade(wn.x, wn.y, wn.z), 0.56f, 0.88f) * shade_mul * top_boost;
                float r = std::clamp(sh * hr, 0.0f, 1.0f);
                float g = std::clamp(sh * hg, 0.0f, 1.0f);
                float bl = std::clamp(sh * hb, 0.0f, 1.0f);
                float tu0 = u0 / tw, tv0 = v0 / th, tu1 = u1 / tw, tv1 = v1 / th;
                out.push_back({ p[a].x, p[a].y, p[a].z, tu0, tv1, r, g, bl, 1.0f });
                out.push_back({ p[b].x, p[b].y, p[b].z, tu1, tv1, r, g, bl, 1.0f });
                out.push_back({ p[c].x, p[c].y, p[c].z, tu1, tv0, r, g, bl, 1.0f });
                out.push_back({ p[a].x, p[a].y, p[a].z, tu0, tv1, r, g, bl, 1.0f });
                out.push_back({ p[c].x, p[c].y, p[c].z, tu1, tv0, r, g, bl, 1.0f });
                out.push_back({ p[d].x, p[d].y, p[d].z, tu0, tv0, r, g, bl, 1.0f });
            };
            qf(0, 1, 2, 3, uf,   vf,   uf + sx,   vf + sy,    0.0f,  0.0f, -1.0f); // front (-Z, faces enemy)
            qf(5, 4, 7, 6, ub,   vb,   ub + sx,   vb + sy,    0.0f,  0.0f,  1.0f); // back (+Z, faces player)
            qf(4, 0, 3, 7, ul,   vl,   ul + sz,   vl + sy,   -1.0f,  0.0f,  0.0f); // left (-X)
            qf(1, 5, 6, 2, ur,   vr,   ur + sz,   vr + sy,    1.0f,  0.0f,  0.0f); // right (+X)
            qf(3, 2, 6, 7, ut,   vt,   ut + sx,   vt + sz,    0.0f,  1.0f,  0.0f); // top (+Y)
            qf(4, 5, 1, 0, ubot, vbot, ubot + sx, vbot + sz,  0.0f, -1.0f,  0.0f); // bottom (-Y)
        };
        // Shield plate: 12x22x1 pixels (use brighter front oak+iron UV (1,1) on both sides so wood matches Vanilla!)
        emit_uv_box(-6.0f * S, -11.0f * S, -1.0f * S, 6.0f * S, 11.0f * S, 0.0f,
                    1.0f, 1.0f, 1.0f, 1.0f,
                    0.0f, 1.0f, 13.0f, 1.0f,
                    1.0f, 0.0f, 13.0f, 0.0f,
                    12.0f, 22.0f, 1.0f);
        // Handle: 2x6x6 pixels at UV (26, 0)
        emit_uv_box(-1.0f * S, -3.0f * S, 0.0f, 1.0f * S, 3.0f * S, 6.0f * S,
                    32.0f, 6.0f, 40.0f, 6.0f,
                    26.0f, 6.0f, 34.0f, 6.0f,
                    32.0f, 0.0f, 34.0f, 0.0f,
                    2.0f, 6.0f, 6.0f);
    }

    static inline PartCoord rot_y(float x, float y, float z, float rad) {
        float c = std::cos(rad), s = std::sin(rad);
        return { x * c - z * s, y, x * s + z * c };
    }

    static inline PartCoord rot_xyz(float x, float y, float z, float rx, float ry, float rz) {
        if (rx != 0.0f) {
            float c = std::cos(rx), s = std::sin(rx);
            float ny = y * c - z * s, nz = y * s + z * c;
            y = ny; z = nz;
        }
        if (ry != 0.0f) {
            float c = std::cos(ry), s = std::sin(ry);
            float nx = x * c - z * s, nz = x * s + z * c;
            x = nx; z = nz;
        }
        if (rz != 0.0f) {
            float c = std::cos(rz), s = std::sin(rz);
            float nx = x * c - y * s, ny = x * s + y * c;
            x = nx; y = ny;
        }
        return {x, y, z};
    }

    // Pivot-based 3D textured box helper (all entity-local coords use front = -Z, right = +X, up = +Y).
    static void add_box_uv_part(std::vector<EntityVertex>& verts,
                                float wx, float wy, float wz, float body_rad,
                                float piv_x, float piv_y, float piv_z,
                                float off_x, float off_y, float off_z,
                                float dx, float dy, float dz,
                                float rx, float ry, float rz,
                                float u, float v, float pw, float ph, float pd,
                                float tex_w, float tex_h,
                                float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
        float hx = dx * 0.5f, hy = dy * 0.5f, hz = dz * 0.5f;
        PartCoord raw[8] = {
            {-hx, -hy, -hz}, { hx, -hy, -hz}, { hx,  hy, -hz}, {-hx,  hy, -hz}, // 0..3 Front (-Z)
            {-hx, -hy,  hz}, { hx, -hy,  hz}, { hx,  hy,  hz}, {-hx,  hy,  hz}  // 4..7 Back (+Z)
        };
        PartCoord w[8];
        for (int i = 0; i < 8; i++) {
            PartCoord p1 = rot_xyz(off_x + raw[i].x, off_y + raw[i].y, off_z + raw[i].z, rx, ry, rz);
            PartCoord p2 = rot_y(piv_x + p1.x, piv_y + p1.y, piv_z + p1.z, body_rad);
            w[i] = { wx + p2.x, wy + p2.y, wz + p2.z };
        }

        auto uv_coord = [&](float px, float py) -> std::pair<float, float> {
            return { std::clamp(px / tex_w, 0.0f, 1.0f), std::clamp(py / tex_h, 0.0f, 1.0f) };
        };

        auto push_face = [&](int c0, int c1, int c2, int c3,
                             float u0, float v0, float u1, float v1, float nx, float ny, float nz) {
            PartCoord rn = rot_xyz(nx, ny, nz, rx, ry, rz);
            PartCoord wn = rot_y(rn.x, rn.y, rn.z, body_rad);
            float shade = vanilla_2light_shade(wn.x, wn.y, wn.z);
            float fr = r * shade, fg = g * shade, fb = b * shade;
            auto p0 = uv_coord(u0, v0);
            auto p1 = uv_coord(u1, v0);
            auto p2 = uv_coord(u1, v1);
            auto p3 = uv_coord(u0, v1);

            verts.push_back({w[c0].x, w[c0].y, w[c0].z, p3.first, p3.second, fr, fg, fb, a});
            verts.push_back({w[c1].x, w[c1].y, w[c1].z, p2.first, p2.second, fr, fg, fb, a});
            verts.push_back({w[c2].x, w[c2].y, w[c2].z, p1.first, p1.second, fr, fg, fb, a});

            verts.push_back({w[c0].x, w[c0].y, w[c0].z, p3.first, p3.second, fr, fg, fb, a});
            verts.push_back({w[c2].x, w[c2].y, w[c2].z, p1.first, p1.second, fr, fg, fb, a});
            verts.push_back({w[c3].x, w[c3].y, w[c3].z, p0.first, p0.second, fr, fg, fb, a});
        };

        push_face(3, 2, 6, 7, u + pd,            v,      u + pd + pw,            v + pd,       0.0f,  1.0f,  0.0f); // Top (Y+)
        push_face(4, 5, 1, 0, u + pd + pw,       v,      u + pd + pw * 2.0f,       v + pd,       0.0f, -1.0f,  0.0f); // Bottom (Y-)
        push_face(0, 1, 2, 3, u + pd,            v + pd, u + pd + pw,            v + pd + ph,  0.0f,  0.0f, -1.0f); // Front (Z-)
        push_face(5, 4, 7, 6, u + pd * 2.0f + pw,v + pd, u + pd * 2.0f + pw * 2.0f,v + pd + ph,  0.0f,  0.0f,  1.0f); // Back (Z+)
        push_face(4, 0, 3, 7, u + pd + pw,       v + pd, u + pd * 2.0f + pw,     v + pd + ph, -1.0f,  0.0f,  0.0f); // Left (X-)
        push_face(1, 5, 6, 2, u,                 v + pd, u + pd,                 v + pd + ph,  1.0f,  0.0f,  0.0f); // Right (X+)
    }

    // Solid untextured fallback box (supports rotation around yaw)
    static void add_box_solid(std::vector<EntityVertex>& verts,
                              float min_x, float min_y, float min_z,
                              float max_x, float max_y, float max_z,
                              float r, float g, float b, float a = 1.0f) {
        auto push_quad = [&](float x1, float y1, float z1,
                             float x2, float y2, float z2,
                             float x3, float y3, float z3,
                             float x4, float y4, float z4,
                             float shade) {
            float fr = r * shade, fg = g * shade, fb = b * shade;
            verts.push_back({x1, y1, z1, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({x2, y2, z2, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({x3, y3, z3, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({x1, y1, z1, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({x3, y3, z3, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({x4, y4, z4, 0.0f, 0.0f, fr, fg, fb, a});
        };
        push_quad(min_x, max_y, max_z, max_x, max_y, max_z, max_x, max_y, min_z, min_x, max_y, min_z, 1.0f);
        push_quad(min_x, min_y, min_z, max_x, min_y, min_z, max_x, min_y, max_z, min_x, min_y, max_z, 0.55f);
        push_quad(max_x, min_y, min_z, min_x, min_y, min_z, min_x, max_y, min_z, max_x, max_y, min_z, 0.78f);
        push_quad(min_x, min_y, max_z, max_x, min_y, max_z, max_x, max_y, max_z, min_x, max_y, max_z, 0.85f);
        push_quad(min_x, min_y, min_z, min_x, min_y, max_z, min_x, max_y, max_z, min_x, max_y, min_z, 0.68f);
        push_quad(max_x, min_y, max_z, max_x, min_y, min_z, max_x, max_y, min_z, max_x, max_y, max_z, 0.68f);
    }

    static void add_oriented_box(std::vector<EntityVertex>& verts,
                                 float cx, float cy, float cz,
                                 float rx, float ry, float rz,
                                 float ux, float uy, float uz,
                                 float fx, float fy, float fz,
                                 float hx, float hy, float hz,
                                 float r, float g, float b, float a = 1.0f) {
        PartCoord p[8];
        int idx = 0;
        for (int sz = -1; sz <= 1; sz += 2) {
            for (int sy = -1; sy <= 1; sy += 2) {
                for (int sx = -1; sx <= 1; sx += 2) {
                    float dx = (float)sx * hx, dy = (float)sy * hy, dz = (float)sz * hz;
                    p[idx++] = {
                        cx + rx * dx + ux * dy + fx * dz,
                        cy + ry * dx + uy * dy + fy * dz,
                        cz + rz * dx + uz * dy + fz * dz
                    };
                }
            }
        }
        // Corner indices: (-x,-y,-z)=0, (+x,-y,-z)=1, (-x,+y,-z)=2, (+x,+y,-z)=3,
        //                 (-x,-y,+z)=4, (+x,-y,+z)=5, (-x,+y,+z)=6, (+x,+y,+z)=7
        auto push_quad = [&](int c0, int c1, int c2, int c3, float shade) {
            float fr = r * shade, fg = g * shade, fb = b * shade;
            verts.push_back({p[c0].x, p[c0].y, p[c0].z, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({p[c1].x, p[c1].y, p[c1].z, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({p[c2].x, p[c2].y, p[c2].z, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({p[c0].x, p[c0].y, p[c0].z, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({p[c2].x, p[c2].y, p[c2].z, 0.0f, 0.0f, fr, fg, fb, a});
            verts.push_back({p[c3].x, p[c3].y, p[c3].z, 0.0f, 0.0f, fr, fg, fb, a});
        };
        push_quad(2, 3, 7, 6, 1.00f); // +U top
        push_quad(4, 5, 1, 0, 0.58f); // -U bottom
        push_quad(4, 5, 7, 6, 0.90f); // +F tip
        push_quad(1, 0, 2, 3, 0.80f); // -F tail
        push_quad(0, 4, 6, 2, 0.72f); // -R left
        push_quad(5, 1, 3, 7, 0.76f); // +R right
    }

    static void compute_basis_from_fwd(float fx, float fy, float fz,
                                       float& rx, float& ry, float& rz,
                                       float& ux, float& uy, float& uz) {
        float wu_x = 0.0f, wu_y = 1.0f, wu_z = 0.0f;
        if (std::fabs(fy) > 0.985f) {
            wu_y = 0.0f; wu_z = 1.0f;
        }
        // right = normalize(cross(world_up, fwd))
        rx = wu_y * fz - wu_z * fy;
        ry = wu_z * fx - wu_x * fz;
        rz = wu_x * fy - wu_y * fx;
        float rlen = std::sqrt(rx * rx + ry * ry + rz * rz);
        if (rlen > 1e-6f) { rx /= rlen; ry /= rlen; rz /= rlen; }
        else { rx = 1.0f; ry = 0.0f; rz = 0.0f; }
        // up = cross(fwd, right)
        ux = fy * rz - fz * ry;
        uy = fz * rx - fx * rz;
        uz = fx * ry - fy * rx;
    }

    static void render_arrow_geometry(std::vector<EntityVertex>& solid_verts,
                                      float cx, float cy, float cz,
                                      float fx, float fy, float fz,
                                      bool is_spectral, bool is_trident) {
        float flen = std::sqrt(fx * fx + fy * fy + fz * fz);
        if (flen > 1e-6f) { fx /= flen; fy /= flen; fz /= flen; }
        else { fx = 0.0f; fy = 0.0f; fz = 1.0f; }
        float rx, ry, rz, ux, uy, uz;
        compute_basis_from_fwd(fx, fy, fz, rx, ry, rz, ux, uy, uz);

        if (is_trident) {
            // Teal prismarine shaft + crossguard + 3 prongs
            add_oriented_box(solid_verts, cx, cy, cz, rx, ry, rz, ux, uy, uz, fx, fy, fz,
                             0.032f, 0.032f, 0.52f, 0.18f, 0.68f, 0.65f);
            add_oriented_box(solid_verts, cx + fx * 0.48f, cy + fy * 0.48f, cz + fz * 0.48f,
                             rx, ry, rz, ux, uy, uz, fx, fy, fz,
                             0.18f, 0.045f, 0.045f, 0.25f, 0.80f, 0.78f);
            for (int p = -1; p <= 1; p++) {
                float off = (float)p * 0.13f;
                float plen = (p == 0) ? 0.16f : 0.13f;
                add_oriented_box(solid_verts, cx + rx * off + fx * (0.50f + plen),
                                 cy + ry * off + fy * (0.50f + plen),
                                 cz + rz * off + fz * (0.50f + plen),
                                 rx, ry, rz, ux, uy, uz, fx, fy, fz,
                                 0.024f, 0.024f, plen, 0.75f, 0.92f, 0.92f);
            }
            return;
        }

        float sr = is_spectral ? 0.96f : 0.56f;
        float sg = is_spectral ? 0.80f : 0.40f;
        float sb = is_spectral ? 0.24f : 0.22f;
        float fr = is_spectral ? 1.00f : 0.94f;
        float fg = is_spectral ? 0.92f : 0.94f;
        float fb = is_spectral ? 0.45f : 0.94f;

        // Wooden / spectral shaft (length 0.78)
        add_oriented_box(solid_verts, cx, cy, cz, rx, ry, rz, ux, uy, uz, fx, fy, fz,
                         0.024f, 0.024f, 0.39f, sr, sg, sb);
        // Iron / glowing arrowhead tip
        add_oriented_box(solid_verts, cx + fx * 0.41f, cy + fy * 0.41f, cz + fz * 0.41f,
                         rx, ry, rz, ux, uy, uz, fx, fy, fz,
                         0.048f, 0.022f, 0.08f, is_spectral ? 1.0f : 0.76f, is_spectral ? 0.88f : 0.79f, is_spectral ? 0.35f : 0.84f);
        add_oriented_box(solid_verts, cx + fx * 0.41f, cy + fy * 0.41f, cz + fz * 0.41f,
                         rx, ry, rz, ux, uy, uz, fx, fy, fz,
                         0.022f, 0.048f, 0.08f, is_spectral ? 1.0f : 0.76f, is_spectral ? 0.88f : 0.79f, is_spectral ? 0.35f : 0.84f);
        // Crossed feather fletching fins near tail (-0.31 * fwd)
        add_oriented_box(solid_verts, cx - fx * 0.31f, cy - fy * 0.31f, cz - fz * 0.31f,
                         rx, ry, rz, ux, uy, uz, fx, fy, fz,
                         0.085f, 0.012f, 0.11f, fr, fg, fb);
        add_oriented_box(solid_verts, cx - fx * 0.31f, cy - fy * 0.31f, cz - fz * 0.31f,
                         rx, ry, rz, ux, uy, uz, fx, fy, fz,
                         0.012f, 0.085f, 0.11f, fr, fg, fb);
    }

    static float wrap_deg(float a) {
        while (a > 180.0f) a -= 360.0f;
        while (a < -180.0f) a += 360.0f;
        return a;
    }

    void render_humanoid_armor(std::unordered_map<GLuint, std::vector<EntityVertex>>& batches,
                               const Entity& ent, float scale, bool player_slim,
                               const std::vector<std::string>* item_names,
                               float r_arm_rx, float r_arm_ry, float r_arm_rz,
                               float l_arm_rx, float l_arm_ry, float l_arm_rz,
                               float leg_rx, float hr, float hg, float hb) const {
        if (!item_names) return;
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = (1.0f / 16.0f) * scale;
        float arm_x = player_slim ? 5.5f : 6.0f;

        for (int ai = 0; ai < 4; ai++) {
            const SlotItem& item = ent.armor[ai];
            if (item.id <= 0 || item.count <= 0 || item.id >= (int)item_names->size()) continue;
            ArmorMatInfo am = parse_armor_item((*item_names)[item.id]);
            if (am.key.empty() || am.slot_type < 0) continue;
            MobTex mt = get_armor_tex(am.key);
            if (mt.id == 0) continue;
            auto& out = batches[mt.id];
            float cr = hr * am.r, cg = hg * am.g, cb = hb * am.b;

            if (am.slot_type == 3) { // HELMET (+1.0px inflate on head)
                float inf = 2.0f;
                add_box_uv_part(out, ex, ey, ez, body_rad, 0.0f, 24.0f * S, 0.0f, 0.0f, 4.0f * S, 0.0f,
                                (8.0f + inf) * S, (8.0f + inf) * S, (8.0f + inf) * S, head_rx, head_ry, 0.0f,
                                0.0f, 0.0f, 8.0f, 8.0f, 8.0f, mt.w, mt.h, cr, cg, cb);
                add_box_uv_part(out, ex, ey, ez, body_rad, 0.0f, 24.0f * S, 0.0f, 0.0f, 4.0f * S, 0.0f,
                                (8.0f + inf + 0.5f) * S, (8.0f + inf + 0.5f) * S, (8.0f + inf + 0.5f) * S, head_rx, head_ry, 0.0f,
                                32.0f, 0.0f, 8.0f, 8.0f, 8.0f, mt.w, mt.h, cr, cg, cb);
            } else if (am.slot_type == 2) { // CHESTPLATE (+1.0px inflate on torso & arms)
                float inf = 2.0f;
                add_box_uv_part(out, ex, ey, ez, body_rad, 0.0f, 24.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                                (8.0f + inf) * S, (12.0f + inf) * S, (4.0f + inf) * S, 0.0f, 0.0f, 0.0f,
                                16.0f, 16.0f, 8.0f, 12.0f, 4.0f, mt.w, mt.h, cr, cg, cb);
                add_box_uv_part(out, ex, ey, ez, body_rad, arm_x * S, 22.0f * S, 0.0f, 0.0f, -4.0f * S, 0.0f,
                                (4.0f + inf) * S, (12.0f + inf) * S, (4.0f + inf) * S, r_arm_rx, r_arm_ry, r_arm_rz,
                                40.0f, 16.0f, 4.0f, 12.0f, 4.0f, mt.w, mt.h, cr, cg, cb);
                add_box_uv_part(out, ex, ey, ez, body_rad, -arm_x * S, 22.0f * S, 0.0f, 0.0f, -4.0f * S, 0.0f,
                                (4.0f + inf) * S, (12.0f + inf) * S, (4.0f + inf) * S, l_arm_rx, l_arm_ry, l_arm_rz,
                                40.0f, 16.0f, 4.0f, 12.0f, 4.0f, mt.w, mt.h, cr, cg, cb);
            } else if (am.slot_type == 1) { // LEGGINGS (+0.5px inflate on torso & legs)
                float inf = 1.0f;
                add_box_uv_part(out, ex, ey, ez, body_rad, 0.0f, 24.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                                (8.0f + inf) * S, (12.0f + inf) * S, (4.0f + inf) * S, 0.0f, 0.0f, 0.0f,
                                16.0f, 16.0f, 8.0f, 12.0f, 4.0f, mt.w, mt.h, cr, cg, cb);
                add_box_uv_part(out, ex, ey, ez, body_rad, 2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                                (4.0f + inf) * S, (12.0f + inf) * S, (4.0f + inf) * S, leg_rx, 0.0f, 0.0f,
                                0.0f, 16.0f, 4.0f, 12.0f, 4.0f, mt.w, mt.h, cr, cg, cb);
                add_box_uv_part(out, ex, ey, ez, body_rad, -2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                                (4.0f + inf) * S, (12.0f + inf) * S, (4.0f + inf) * S, -leg_rx, 0.0f, 0.0f,
                                0.0f, 16.0f, 4.0f, 12.0f, 4.0f, mt.w, mt.h, cr, cg, cb);
            } else if (am.slot_type == 0) { // BOOTS (+1.0px inflate on legs)
                float inf = 2.0f;
                add_box_uv_part(out, ex, ey, ez, body_rad, 2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                                (4.0f + inf) * S, (12.0f + inf) * S, (4.0f + inf) * S, leg_rx, 0.0f, 0.0f,
                                0.0f, 16.0f, 4.0f, 12.0f, 4.0f, mt.w, mt.h, cr, cg, cb);
                add_box_uv_part(out, ex, ey, ez, body_rad, -2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                                (4.0f + inf) * S, (12.0f + inf) * S, (4.0f + inf) * S, -leg_rx, 0.0f, 0.0f,
                                0.0f, 16.0f, 4.0f, 12.0f, 4.0f, mt.w, mt.h, cr, cg, cb);
            }
        }
    }

    void render_humanoid(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt,
                         bool slim_limbs = false, bool zombie_arms = false, float scale = 1.0f,
                         bool player_slim = false, bool render_overlays = false,
                         GLuint atlas_tex = 0,
                         const std::vector<ItemUV>* item_uvs = nullptr,
                         const BlockData* bd = nullptr,
                         const std::vector<uint16_t>* item_to_state = nullptr,
                         const std::vector<std::string>* item_names = nullptr,
                         std::vector<EntityVertex>* item_verts = nullptr,
                         std::vector<EntityVertex>* solid_verts = nullptr,
                         std::unordered_map<GLuint, std::vector<EntityVertex>>* armor_batches = nullptr) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = (1.0f / 16.0f) * scale;
        float tw = mt.w, th = mt.h;
        float uv_sc = (tw > 0.0f && th >= tw) ? (tw / 64.0f) : 1.0f;

        float hr = 1.0f, hg = 1.0f;
        float hb = hg;
        float walk = ent.render_limb_swing, amp = ent.render_limb_swing_amount;
        float leg_rx = std::cos(walk * 0.6662f) * 1.4f * amp;
        float arm_walk = std::cos(walk * 0.6662f + PI) * 1.1f * amp;
        float idle_x = std::sin(ent.age * 1.3f) * 0.04f;
        float idle_z = std::cos(ent.age * 1.1f) * 0.04f + 0.04f;
        float swing_x = (ent.swing_progress > 0.0f) ? (-1.8f * std::sin(ent.swing_progress * PI)) : 0.0f;

        std::string main_name, off_name;
        if (item_names) {
            if (ent.main_hand.id > 0 && ent.main_hand.id < (int)item_names->size()) {
                main_name = (*item_names)[ent.main_hand.id];
            }
            if (ent.off_hand.id > 0 && ent.off_hand.id < (int)item_names->size()) {
                off_name = (*item_names)[ent.off_hand.id];
            }
        }
        bool holding_bow = (main_name == "bow" || main_name == "crossbow" || off_name == "bow" || off_name == "crossbow");
        bool aiming_bow = holding_bow && (((ent.living_flags & 1) != 0) || ((ent.mob_flags & 4) != 0));

        // Head
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        0.0f, 24.0f * S, 0.0f, 0.0f, 4.0f * S, 0.0f,
                        8.0f * S, 8.0f * S, 8.0f * S, head_rx, head_ry, 0.0f,
                        0.0f, 0.0f, 8.0f * uv_sc, 8.0f * uv_sc, 8.0f * uv_sc, tw, th, hr, hg, hb);
        // Torso
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        0.0f, 24.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                        8.0f * S, 12.0f * S, 4.0f * S, 0.0f, 0.0f, 0.0f,
                        16.0f * uv_sc, 16.0f * uv_sc, 8.0f * uv_sc, 12.0f * uv_sc, 4.0f * uv_sc, tw, th, hr, hg, hb);

        float leg_w = slim_limbs ? 2.0f : 4.0f;
        float arm_w = slim_limbs ? 2.0f : (player_slim ? 3.0f : 4.0f);
        float arm_d = slim_limbs ? 2.0f : 4.0f;
        float arm_x = slim_limbs ? 5.0f : (player_slim ? 5.5f : 6.0f);

        float r_arm_rx, r_arm_ry = 0.0f, r_arm_rz = idle_z;
        float l_arm_rx, l_arm_ry = 0.0f, l_arm_rz = -idle_z;
        if (aiming_bow) {
            r_arm_rx = PI * 0.5f + head_rx;
            r_arm_ry = head_ry - 0.10f;
            r_arm_rz = 0.0f;
            l_arm_rx = PI * 0.5f + head_rx;
            l_arm_ry = head_ry + 0.45f;
            l_arm_rz = 0.0f;
        } else if (holding_bow) {
            r_arm_rx = 0.10f + arm_walk - idle_x;
            l_arm_rx = -arm_walk + idle_x;
        } else {
            r_arm_rx = zombie_arms ? (1.35f + arm_walk * 0.35f - idle_x) : (arm_walk - idle_x - swing_x);
            l_arm_rx = zombie_arms ? (1.35f - arm_walk * 0.35f + idle_x) : (-arm_walk + idle_x);
        }

        // Right arm (entity-local -X/+X note: arm_x is +X here)
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        arm_x * S, 22.0f * S, 0.0f, 0.0f, -4.0f * S, 0.0f,
                        arm_w * S, 12.0f * S, arm_d * S, r_arm_rx, r_arm_ry, r_arm_rz,
                        40.0f * uv_sc, 16.0f * uv_sc, arm_w * uv_sc, 12.0f * uv_sc, arm_d * uv_sc, tw, th, hr, hg, hb);
        // Left arm
        float lau = mt.has_left_arm ? 32.0f * uv_sc : 40.0f * uv_sc;
        float lav = mt.has_left_arm ? 48.0f * uv_sc : 16.0f * uv_sc;
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        -arm_x * S, 22.0f * S, 0.0f, 0.0f, -4.0f * S, 0.0f,
                        arm_w * S, 12.0f * S, arm_d * S, l_arm_rx, l_arm_ry, l_arm_rz,
                        lau, lav, arm_w * uv_sc, 12.0f * uv_sc, arm_d * uv_sc, tw, th, hr, hg, hb);

        // Right & Left Legs
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                        leg_w * S, 12.0f * S, leg_w * S, leg_rx, 0.0f, 0.0f,
                        0.0f, 16.0f * uv_sc, leg_w * uv_sc, 12.0f * uv_sc, leg_w * uv_sc, tw, th, hr, hg, hb);
        float llu = mt.has_left_leg ? 16.0f * uv_sc : 0.0f;
        float llv = mt.has_left_leg ? 48.0f * uv_sc : 16.0f * uv_sc;
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        -2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                        leg_w * S, 12.0f * S, leg_w * S, -leg_rx, 0.0f, 0.0f,
                        llu, llv, leg_w * uv_sc, 12.0f * uv_sc, leg_w * uv_sc, tw, th, hr, hg, hb);

        // Held equipment (main hand & off hand)
        auto render_arm_held = [&](const SlotItem& hand_item, const std::string& hname, float piv_x,
                                   float arx, float ary, float arz, bool is_bow_slot) {
            if (hand_item.id <= 0 || hand_item.count <= 0) return;
            if (!atlas_tex || !item_uvs || !bd || !item_to_state || !item_names || !item_verts) return;
            const float DEG = PI / 180.0f;
            PoseMat4 M = PoseMat4::translate(ex, ey, ez);
            M = PoseMat4::mul(M, PoseMat4::rot_y(-body_rad));
            M = PoseMat4::mul(M, PoseMat4::translate(piv_x * S, 22.0f * S, 0.0f));
            M = PoseMat4::mul(M, PoseMat4::rot_z(arz));
            M = PoseMat4::mul(M, PoseMat4::rot_y(-ary));
            M = PoseMat4::mul(M, PoseMat4::rot_x(arx));
            M = PoseMat4::mul(M, PoseMat4::translate(0.0f, -9.5f * S, -1.5f * S));

            if (hname == "shield" && armor_batches) {
                MobTex sh_mt = get_shield_tex();
                if (sh_mt.id != 0) {
                    PoseMat4 SHM = PoseMat4::mul(M, PoseMat4::translate((piv_x < 0.0f ? -2.4f : 2.4f) * S, 1.2f * S, -0.6f * S));
                    SHM = PoseMat4::mul(SHM, PoseMat4::rot_y((piv_x < 0.0f ? -78.0f : 78.0f) * DEG));
                    SHM = PoseMat4::mul(SHM, PoseMat4::scale(0.68f * scale, 0.68f * scale, 0.68f * scale));
                    emit_shield_3d((*armor_batches)[sh_mt.id], SHM, hr, hg, hb, 1.05f);
                    return;
                }
            }

            uint16_t bst = resolve_item_block_state(hand_item.id, *bd, *item_to_state, *item_names);
            const Model* bm = (bst > 0) ? bd->model_of(bst) : nullptr;
            if (bm && !bm->quads.empty()) {
                PoseMat4 BM = PoseMat4::mul(M, PoseMat4::translate(0.0f, -1.0f * S, -2.0f * S));
                BM = PoseMat4::mul(BM, PoseMat4::rot_y(45.0f * DEG));
                BM = PoseMat4::mul(BM, PoseMat4::scale(0.36f * scale, 0.36f * scale, 0.36f * scale));
                emit_block_quads_transformed(*item_verts, bm, BM);
                return;
            }
            if (hand_item.id < (int)item_uvs->size()) {
                const auto& uv = (*item_uvs)[hand_item.id];
                if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
                    const auto& quads = get_extruded_item(hand_item.id, uv, *bd);
                    if (!quads.empty()) {
                        PoseMat4 IM = M;
                        if (is_bow_slot) {
                            IM = PoseMat4::mul(IM, PoseMat4::translate(-1.6f * S, -1.2f * S, -2.2f * S));
                            IM = PoseMat4::mul(IM, PoseMat4::rot_y(90.0f * DEG));
                            IM = PoseMat4::mul(IM, PoseMat4::rot_z(-135.0f * DEG));
                            IM = PoseMat4::mul(IM, PoseMat4::rot_x(-10.0f * DEG));
                            IM = PoseMat4::mul(IM, PoseMat4::scale(0.82f * scale, 0.82f * scale, 0.82f * scale));
                        } else {
                            IM = PoseMat4::mul(IM, PoseMat4::translate(0.0f, -1.0f * S, -3.5f * S));
                            IM = PoseMat4::mul(IM, PoseMat4::rot_y(90.0f * DEG));
                            IM = PoseMat4::mul(IM, PoseMat4::rot_z(-92.0f * DEG));
                            IM = PoseMat4::mul(IM, PoseMat4::scale(0.68f * scale, 0.68f * scale, 0.68f * scale));
                        }
                        (void)hname;
                        emit_extruded_item_transformed(*item_verts, quads, IM, hg);
                    }
                }
            }
        };

        render_arm_held(ent.main_hand, main_name, arm_x, r_arm_rx, r_arm_ry, r_arm_rz,
                        main_name == "bow" || main_name == "crossbow");
        render_arm_held(ent.off_hand, off_name, -arm_x, l_arm_rx, l_arm_ry, l_arm_rz,
                        off_name == "bow" || off_name == "crossbow");

        // Nocked arrow on aiming skeleton's bow
        if (aiming_bow && solid_verts) {
            PoseMat4 AM = PoseMat4::translate(ex, ey, ez);
            AM = PoseMat4::mul(AM, PoseMat4::rot_y(-body_rad));
            AM = PoseMat4::mul(AM, PoseMat4::translate(arm_x * S, 22.0f * S, 0.0f));
            AM = PoseMat4::mul(AM, PoseMat4::rot_z(r_arm_rz));
            AM = PoseMat4::mul(AM, PoseMat4::rot_y(-r_arm_ry));
            AM = PoseMat4::mul(AM, PoseMat4::rot_x(r_arm_rx));
            float pull_back = ent.bow_draw_time * 0.14f * scale;
            PartCoord ap = AM.transform_point(-1.5f * S, -10.5f * S + pull_back, -1.5f * S);
            PartCoord ad = AM.transform_dir(0.0f, -1.0f, 0.0f);
            render_arrow_geometry(*solid_verts, ap.x, ap.y, ap.z, ad.x, ad.y, ad.z, false, false);
        }

        // Second-layer skin overlays (Hat, Jacket, Sleeves, Pants) for modern 64x64 player skins
        if (render_overlays && th >= 64.0f * uv_sc) {
            // Hat (+0.5 px radius = +1.0 px full extent)
            add_box_uv_part(verts, ex, ey, ez, body_rad,
                            0.0f, 24.0f * S, 0.0f, 0.0f, 4.0f * S, 0.0f,
                            9.0f * S, 9.0f * S, 9.0f * S, head_rx, head_ry, 0.0f,
                            32.0f * uv_sc, 0.0f, 8.0f * uv_sc, 8.0f * uv_sc, 8.0f * uv_sc, tw, th, hr, hg, hb);
            // Jacket
            add_box_uv_part(verts, ex, ey, ez, body_rad,
                            0.0f, 24.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                            8.5f * S, 12.5f * S, 4.5f * S, 0.0f, 0.0f, 0.0f,
                            16.0f * uv_sc, 32.0f * uv_sc, 8.0f * uv_sc, 12.0f * uv_sc, 4.0f * uv_sc, tw, th, hr, hg, hb);
            // Right Sleeve
            add_box_uv_part(verts, ex, ey, ez, body_rad,
                            arm_x * S, 22.0f * S, 0.0f, 0.0f, -4.0f * S, 0.0f,
                            (arm_w + 0.5f) * S, 12.5f * S, (arm_d + 0.5f) * S, r_arm_rx, r_arm_ry, r_arm_rz,
                            40.0f * uv_sc, 32.0f * uv_sc, arm_w * uv_sc, 12.0f * uv_sc, arm_d * uv_sc, tw, th, hr, hg, hb);
            // Left Sleeve
            add_box_uv_part(verts, ex, ey, ez, body_rad,
                            -arm_x * S, 22.0f * S, 0.0f, 0.0f, -4.0f * S, 0.0f,
                            (arm_w + 0.5f) * S, 12.5f * S, (arm_d + 0.5f) * S, l_arm_rx, l_arm_ry, l_arm_rz,
                            48.0f * uv_sc, 48.0f * uv_sc, arm_w * uv_sc, 12.0f * uv_sc, arm_d * uv_sc, tw, th, hr, hg, hb);
            // Right Pants
            add_box_uv_part(verts, ex, ey, ez, body_rad,
                            2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                            (leg_w + 0.5f) * S, 12.5f * S, (leg_w + 0.5f) * S, leg_rx, 0.0f, 0.0f,
                            0.0f, 32.0f * uv_sc, leg_w * uv_sc, 12.0f * uv_sc, leg_w * uv_sc, tw, th, hr, hg, hb);
            // Left Pants
            add_box_uv_part(verts, ex, ey, ez, body_rad,
                            -2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                            (leg_w + 0.5f) * S, 12.5f * S, (leg_w + 0.5f) * S, -leg_rx, 0.0f, 0.0f,
                            0.0f, 48.0f * uv_sc, leg_w * uv_sc, 12.0f * uv_sc, leg_w * uv_sc, tw, th, hr, hg, hb);
        }
        // 3D Equipped Humanoid Armor (helmet, chestplate, leggings, boots)
        if (armor_batches) {
            render_humanoid_armor(*armor_batches, ent, scale, player_slim, item_names,
                                  r_arm_rx, r_arm_ry, r_arm_rz,
                                  l_arm_rx, l_arm_ry, l_arm_rz,
                                  leg_rx, hr, hg, hb);
        }
    }

    void render_armor_stand(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt,
                            const std::vector<std::string>* item_names = nullptr,
                            std::unordered_map<GLuint, std::vector<EntityVertex>>* armor_batches = nullptr) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        // Vanilla ArmorStand entity data flags at byte index 15:
        // 0x01 = small, 0x04 = show arms, 0x08 = no base plate
        bool is_small  = (ent.mob_flags & 0x01) != 0;
        bool show_arms = (ent.mob_flags & 0x04) != 0;
        bool show_base = (ent.mob_flags & 0x08) == 0;
        float scale = is_small ? 0.5f : 1.0f;
        const float S = (1.0f / 16.0f) * scale;
        float tw = (mt.w > 1.0f) ? mt.w : 64.0f;
        float th = (mt.h > 1.0f) ? mt.h : 64.0f;
        float hr = 1.0f, hg = 1.0f, hb = 1.0f;

        // 1. Stone base plate (always world-axis aligned like Vanilla basePlate.yRot = -yRot)
        if (show_base) {
            add_box_uv_part(verts, ex, ey, ez, 0.0f,
                            0.0f, 0.5f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                            12.0f * S, 1.0f * S, 12.0f * S, 0.0f, 0.0f, 0.0f,
                            0.0f, 32.0f, 12.0f, 1.0f, 12.0f, tw, th, hr, hg, hb);
        }
        // 2. Right & Left legs
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        1.9f * S, 12.0f * S, 0.0f, 0.0f, -5.5f * S, 0.0f,
                        2.0f * S, 11.0f * S, 2.0f * S, 0.0f, 0.0f, 0.0f,
                        8.0f, 0.0f, 2.0f, 11.0f, 2.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        -1.9f * S, 12.0f * S, 0.0f, 0.0f, -5.5f * S, 0.0f,
                        2.0f * S, 11.0f * S, 2.0f * S, 0.0f, 0.0f, 0.0f,
                        40.0f, 16.0f, 2.0f, 11.0f, 2.0f, tw, th, hr, hg, hb);
        // 3. Waist/hip crossbar (shoulder_stick in Vanilla)
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        0.0f, 13.0f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        8.0f * S, 2.0f * S, 2.0f * S, 0.0f, 0.0f, 0.0f,
                        0.0f, 48.0f, 8.0f, 2.0f, 2.0f, tw, th, hr, hg, hb);
        // 4. Vertical spine sticks (right_body_stick & left_body_stick)
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        2.0f * S, 17.5f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        2.0f * S, 7.0f * S, 2.0f * S, 0.0f, 0.0f, 0.0f,
                        16.0f, 0.0f, 2.0f, 7.0f, 2.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        -2.0f * S, 17.5f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        2.0f * S, 7.0f * S, 2.0f * S, 0.0f, 0.0f, 0.0f,
                        48.0f, 16.0f, 2.0f, 7.0f, 2.0f, tw, th, hr, hg, hb);
        // 5. Shoulder crossbar (body)
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        0.0f, 22.5f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        12.0f * S, 3.0f * S, 3.0f * S, 0.0f, 0.0f, 0.0f,
                        0.0f, 26.0f, 12.0f, 3.0f, 3.0f, tw, th, hr, hg, hb);
        // 6. Neck/head vertical post
        add_box_uv_part(verts, ex, ey, ez, body_rad,
                        0.0f, 23.0f * S, 0.0f, 0.0f, 3.5f * S, 0.0f,
                        2.0f * S, 7.0f * S, 2.0f * S, 0.0f, 0.0f, 0.0f,
                        0.0f, 0.0f, 2.0f, 7.0f, 2.0f, tw, th, hr, hg, hb);
        // 7. Optional arms (only when ShowArms flag is set)
        if (show_arms) {
            add_box_uv_part(verts, ex, ey, ez, body_rad,
                            5.0f * S, 22.0f * S, 0.0f, 1.0f * S, -4.0f * S, 0.0f,
                            2.0f * S, 12.0f * S, 2.0f * S, 0.0f, 0.0f, 0.0f,
                            24.0f, 0.0f, 2.0f, 12.0f, 2.0f, tw, th, hr, hg, hb);
            add_box_uv_part(verts, ex, ey, ez, body_rad,
                            -5.0f * S, 22.0f * S, 0.0f, -1.0f * S, -4.0f * S, 0.0f,
                            2.0f * S, 12.0f * S, 2.0f * S, 0.0f, 0.0f, 0.0f,
                            32.0f, 16.0f, 2.0f, 12.0f, 2.0f, tw, th, hr, hg, hb);
        }
        // 8. Equipped armor pieces (if any)
        if (armor_batches) {
            render_humanoid_armor(*armor_batches, ent, scale, false, item_names,
                                  0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, hr, hg, hb);
        }
    }

    void render_enderman(std::vector<EntityVertex>& verts, std::vector<EntityVertex>* eye_verts,
                         const Entity& ent, const MobTex& mt) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = 1.0f / 16.0f;
        float tw = mt.w, th = mt.h;
        float hr = 1.0f, hg = 1.0f, hb = 1.0f;
        // Authentic Vanilla Enderman clamped long-stride swing + subtle idle sway
        float raw_leg = std::cos(ent.render_limb_swing * 0.6662f) * 1.4f * ent.render_limb_swing_amount * 0.5f;
        float leg_rx = std::clamp(raw_leg, -0.4f, 0.4f);
        float arm_sway = std::sin(ent.age * 2.1f + (float)(ent.id & 15)) * 0.045f;
        bool is_creepy = (ent.render_limb_swing_amount > 0.35f) || ((ent.entity_flags & 0x20) != 0);
        float jaw_lift = is_creepy ? (3.0f * S) : (0.5f * S);

        // Enderman total height ~ 46 px = 2.875 blocks (30px legs, 12px torso, 8px head)
        // Head + raised jaw outer layer (Vanilla UV 0,0 & 0,16)
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 42.0f * S, 0.0f, 0.0f, 4.0f * S, 0.0f,
                        8.0f * S, 8.0f * S, 8.0f * S, head_rx, head_ry, 0.0f, 0.0f, 0.0f, 8.0f, 8.0f, 8.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 42.0f * S, 0.0f, 0.0f, 4.0f * S + jaw_lift, 0.0f,
                        8.4f * S, 8.4f * S, 8.4f * S, head_rx, head_ry, 0.0f, 0.0f, 16.0f, 8.0f, 8.0f, 8.0f, tw, th, hr, hg, hb);
        // Fullbright glowing purple eyes matching exact head transform
        if (eye_verts) {
            add_box_uv_part(*eye_verts, ex, ey, ez, body_rad, 0.0f, 42.0f * S, 0.0f, 0.0f, 4.0f * S, 0.0f,
                            8.2f * S, 8.2f * S, 8.2f * S, head_rx, head_ry, 0.0f, 0.0f, 0.0f, 8.0f, 8.0f, 8.0f, 64.0f, 32.0f, 1.0f, 1.0f, 1.0f);
        }
        // Torso
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 42.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                        8.0f * S, 12.0f * S, 4.0f * S, 0.0f, 0.0f, 0.0f, 32.0f, 16.0f, 8.0f, 12.0f, 4.0f, tw, th, hr, hg, hb);
        // Long arms with idle sway + walking swing
        add_box_uv_part(verts, ex, ey, ez, body_rad, 5.0f * S, 40.0f * S, 0.0f, 0.0f, -13.0f * S, 0.0f,
                        2.0f * S, 30.0f * S, 2.0f * S, -leg_rx + arm_sway, 0.0f, 0.03f, 56.0f, 0.0f, 2.0f, 30.0f, 2.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -5.0f * S, 40.0f * S, 0.0f, 0.0f, -13.0f * S, 0.0f,
                        2.0f * S, 30.0f * S, 2.0f * S, leg_rx - arm_sway, 0.0f, -0.03f, 56.0f, 0.0f, 2.0f, 30.0f, 2.0f, tw, th, hr, hg, hb);
        // Long legs
        add_box_uv_part(verts, ex, ey, ez, body_rad, 2.0f * S, 30.0f * S, 0.0f, 0.0f, -15.0f * S, 0.0f,
                        2.0f * S, 30.0f * S, 2.0f * S, leg_rx, 0.0f, 0.0f, 56.0f, 0.0f, 2.0f, 30.0f, 2.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -2.0f * S, 30.0f * S, 0.0f, 0.0f, -15.0f * S, 0.0f,
                        2.0f * S, 30.0f * S, 2.0f * S, -leg_rx, 0.0f, 0.0f, 56.0f, 0.0f, 2.0f, 30.0f, 2.0f, tw, th, hr, hg, hb);
    }

    void render_ender_dragon(std::vector<EntityVertex>& verts, std::vector<EntityVertex>* eye_verts,
                             const Entity& ent, const MobTex& mt) {
        const float PI = 3.14159265f;
        // Ender Dragon protocol yaw points opposite to standard living mobs (head faces -Z in local space)
        float body_rad = ent.body_yaw * (PI / 180.0f);
        float pitch_rad = std::clamp(ent.render_pitch * (PI / 180.0f) * 0.5f, -0.45f, 0.45f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y + 1.8f, ez = (float)ent.render_z;
        const float S = 1.0f / 16.0f;
        const float TW = (mt.w > 1.0f) ? mt.w : 256.0f;
        const float TH = (mt.h > 1.0f) ? mt.h : 256.0f;
        float flap_t = ent.age * 3.8f;
        float bob = std::sin(flap_t - 0.5f) * 0.25f;

        PoseMat4 Root = PoseMat4::translate(ex, ey + bob, ez);
        Root = PoseMat4::mul(Root, PoseMat4::rot_y(body_rad));
        Root = PoseMat4::mul(Root, PoseMat4::rot_x(pitch_rad));

        // 1. Body torso (24x24x64) + 3 dorsal scales
        add_box_uv_mat(verts, Root, -12.0f * S, -12.0f * S, -32.0f * S,
                       24.0f * S, 24.0f * S, 64.0f * S,
                       0.0f, 0.0f, 24.0f, 24.0f, 64.0f, TW, TH);
        for (int si = 0; si < 3; si++) {
            float sz = (-22.0f + (float)si * 20.0f) * S;
            add_box_uv_mat(verts, Root, -1.0f * S, 12.0f * S, sz,
                           2.0f * S, 6.0f * S, 12.0f * S,
                           48.0f, 0.0f, 2.0f, 4.0f, 12.0f, TW, TH);
        }

        // 2. Articulated Neck (5 undulating segments forward toward -Z)
        PoseMat4 Neck = PoseMat4::mul(Root, PoseMat4::translate(0.0f, 2.0f * S, -32.0f * S));
        for (int i = 0; i < 5; i++) {
            float npitch = std::sin(flap_t * 0.5f + (float)i * 0.45f) * 0.06f;
            float nyaw = std::sin(ent.age * 0.9f + (float)i * 0.3f) * 0.03f;
            Neck = PoseMat4::mul(Neck, PoseMat4::rot_y(nyaw));
            Neck = PoseMat4::mul(Neck, PoseMat4::rot_x(npitch));
            add_box_uv_mat(verts, Neck, -5.0f * S, -5.0f * S, -10.0f * S,
                           10.0f * S, 10.0f * S, 10.0f * S,
                           192.0f, 104.0f, 10.0f, 10.0f, 10.0f, TW, TH);
            add_box_uv_mat(verts, Neck, -1.0f * S, 5.0f * S, -8.0f * S,
                           2.0f * S, 4.0f * S, 6.0f * S,
                           48.0f, 0.0f, 2.0f, 4.0f, 6.0f, TW, TH);
            Neck = PoseMat4::mul(Neck, PoseMat4::translate(0.0f, 0.0f, -10.0f * S));
        }

        // 3. Head + upper snout + animated jaw + ears + nostrils + fullbright glowing eyes
        float jaw_open = 0.12f + 0.10f * (0.5f + 0.5f * std::sin(ent.age * 2.2f));
        auto emit_head = [&](std::vector<EntityVertex>& target, bool is_eyes) {
            float ex_pad = is_eyes ? (0.18f * S) : 0.0f;
            add_box_uv_mat(target, Neck, -8.0f * S - ex_pad, -8.0f * S - ex_pad, -16.0f * S - ex_pad,
                           16.0f * S + 2.0f * ex_pad, 16.0f * S + 2.0f * ex_pad, 16.0f * S + 2.0f * ex_pad,
                           112.0f, 30.0f, 16.0f, 16.0f, 16.0f, TW, TH);
            add_box_uv_mat(target, Neck, -6.0f * S - ex_pad, -2.0f * S - ex_pad, -32.0f * S - ex_pad,
                           12.0f * S + 2.0f * ex_pad, 5.0f * S + 2.0f * ex_pad, 16.0f * S + 2.0f * ex_pad,
                           176.0f, 44.0f, 12.0f, 5.0f, 16.0f, TW, TH);
            PoseMat4 Jaw = PoseMat4::mul(Neck, PoseMat4::translate(0.0f, -2.0f * S, -16.0f * S));
            Jaw = PoseMat4::mul(Jaw, PoseMat4::rot_x(jaw_open));
            add_box_uv_mat(target, Jaw, -6.0f * S - ex_pad, -4.0f * S - ex_pad, -16.0f * S - ex_pad,
                           12.0f * S + 2.0f * ex_pad, 4.0f * S + 2.0f * ex_pad, 16.0f * S + 2.0f * ex_pad,
                           176.0f, 65.0f, 12.0f, 4.0f, 16.0f, TW, TH);
            if (!is_eyes) {
                // Horns/ears
                add_box_uv_mat(target, Neck, -5.0f * S, 8.0f * S, -10.0f * S,
                               2.0f * S, 4.0f * S, 6.0f * S,
                               0.0f, 0.0f, 2.0f, 4.0f, 6.0f, TW, TH);
                add_box_uv_mat(target, Neck, 3.0f * S, 8.0f * S, -10.0f * S,
                               2.0f * S, 4.0f * S, 6.0f * S,
                               0.0f, 0.0f, 2.0f, 4.0f, 6.0f, TW, TH);
                // Nostrils
                add_box_uv_mat(target, Neck, -5.0f * S, 3.0f * S, -30.0f * S,
                               2.0f * S, 2.0f * S, 4.0f * S,
                               112.0f, 0.0f, 2.0f, 2.0f, 4.0f, TW, TH);
                add_box_uv_mat(target, Neck, 3.0f * S, 3.0f * S, -30.0f * S,
                               2.0f * S, 2.0f * S, 4.0f * S,
                               112.0f, 0.0f, 2.0f, 2.0f, 4.0f, TW, TH);
            }
        };
        emit_head(verts, false);
        if (eye_verts) emit_head(*eye_verts, true);

        // 4. Articulated Tail (12 smoothly waving segments trailing toward +Z)
        PoseMat4 Tail = PoseMat4::mul(Root, PoseMat4::translate(0.0f, 2.0f * S, 32.0f * S));
        for (int i = 0; i < 12; i++) {
            float tpitch = std::sin(flap_t * 0.5f - (float)i * 0.38f) * 0.055f;
            float tyaw = std::sin(ent.age * 1.1f - (float)i * 0.35f) * 0.045f;
            float sc = 1.0f - (float)i * 0.03f;
            Tail = PoseMat4::mul(Tail, PoseMat4::rot_y(tyaw));
            Tail = PoseMat4::mul(Tail, PoseMat4::rot_x(tpitch));
            add_box_uv_mat(verts, Tail, -5.0f * sc * S, -5.0f * sc * S, 0.0f,
                           10.0f * sc * S, 10.0f * sc * S, 10.0f * S,
                           192.0f, 104.0f, 10.0f, 10.0f, 10.0f, TW, TH);
            if ((i & 1) == 0) {
                add_box_uv_mat(verts, Tail, -1.0f * S, 5.0f * sc * S, 2.0f * S,
                               2.0f * S, 3.5f * sc * S, 6.0f * S,
                               48.0f, 0.0f, 2.0f, 4.0f, 6.0f, TW, TH);
            }
            Tail = PoseMat4::mul(Tail, PoseMat4::translate(0.0f, 0.0f, 9.6f * S));
        }

        // 5. Two huge articulated flapping wings
        for (int side = -1; side <= 1; side += 2) {
            bool right = (side < 0);
            float f_in = std::sin(flap_t) * 0.48f;
            float f_out = std::sin(flap_t - 0.85f) * 0.56f;
            PoseMat4 W = PoseMat4::mul(Root, PoseMat4::translate((float)side * 12.0f * S, 8.0f * S, -14.0f * S));
            W = PoseMat4::mul(W, PoseMat4::rot_z((float)side * f_in));
            if (right) {
                // Inner wing extending along -X
                add_box_uv_mat(verts, W, -56.0f * S, -4.0f * S, -4.0f * S,
                               56.0f * S, 8.0f * S, 8.0f * S,
                               112.0f, 88.0f, 56.0f, 4.0f, 4.0f, TW, TH, true);
                add_box_uv_mat(verts, W, -56.0f * S, 0.0f, 4.0f * S,
                               56.0f * S, 0.5f * S, 52.0f * S,
                               0.0f, 88.0f, 56.0f, 0.0f, 56.0f, TW, TH, true);
                PoseMat4 WT = PoseMat4::mul(W, PoseMat4::translate(-56.0f * S, 0.0f, 0.0f));
                WT = PoseMat4::mul(WT, PoseMat4::rot_z(-f_out));
                add_box_uv_mat(verts, WT, -56.0f * S, -2.0f * S, -2.0f * S,
                               56.0f * S, 4.0f * S, 4.0f * S,
                               112.0f, 136.0f, 56.0f, 2.0f, 2.0f, TW, TH, true);
                add_box_uv_mat(verts, WT, -56.0f * S, 0.0f, 2.0f * S,
                               56.0f * S, 0.5f * S, 52.0f * S,
                               0.0f, 136.0f, 56.0f, 0.0f, 56.0f, TW, TH, true);
            } else {
                // Inner wing extending along +X
                add_box_uv_mat(verts, W, 0.0f, -4.0f * S, -4.0f * S,
                               56.0f * S, 8.0f * S, 8.0f * S,
                               112.0f, 88.0f, 56.0f, 4.0f, 4.0f, TW, TH, false);
                add_box_uv_mat(verts, W, 0.0f, 0.0f, 4.0f * S,
                               56.0f * S, 0.5f * S, 52.0f * S,
                               0.0f, 88.0f, 56.0f, 0.0f, 56.0f, TW, TH, false);
                PoseMat4 WT = PoseMat4::mul(W, PoseMat4::translate(56.0f * S, 0.0f, 0.0f));
                WT = PoseMat4::mul(WT, PoseMat4::rot_z(f_out));
                add_box_uv_mat(verts, WT, 0.0f, -2.0f * S, -2.0f * S,
                               56.0f * S, 4.0f * S, 4.0f * S,
                               112.0f, 136.0f, 56.0f, 2.0f, 2.0f, TW, TH, false);
                add_box_uv_mat(verts, WT, 0.0f, 0.0f, 2.0f * S,
                               56.0f * S, 0.5f * S, 52.0f * S,
                               0.0f, 136.0f, 56.0f, 0.0f, 56.0f, TW, TH, false);
            }
        }

        // 6. Four tucked dragon legs
        for (int side = -1; side <= 1; side += 2) {
            PoseMat4 FL = PoseMat4::mul(Root, PoseMat4::translate((float)side * 12.0f * S, -4.0f * S, -20.0f * S));
            FL = PoseMat4::mul(FL, PoseMat4::rot_x(1.15f));
            add_box_uv_mat(verts, FL, -4.0f * S, -24.0f * S, -4.0f * S, 8.0f * S, 24.0f * S, 8.0f * S,
                           112.0f, 0.0f, 8.0f, 24.0f, 8.0f, TW, TH);
            PoseMat4 RL = PoseMat4::mul(Root, PoseMat4::translate((float)side * 16.0f * S, -6.0f * S, 16.0f * S));
            RL = PoseMat4::mul(RL, PoseMat4::rot_x(1.05f));
            add_box_uv_mat(verts, RL, -6.0f * S, -28.0f * S, -6.0f * S, 12.0f * S, 28.0f * S, 12.0f * S,
                           0.0f, 0.0f, 12.0f, 28.0f, 12.0f, TW, TH);
        }
    }

    void render_end_crystal(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt) {
        (void)mt;
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        float t = ent.age + (float)(ent.id & 31) * 0.7f;
        float bob = std::sin(t * 3.0f) * 0.14f + 0.88f;
        const float TW = 64.0f, TH = 32.0f; // ent_end_crystal.raw is 2x hi-res of 64x32 UV space

        // 1. Bedrock pedestal base
        PoseMat4 Base = PoseMat4::translate(ex, ey, ez);
        add_box_uv_mat(verts, Base, -0.375f, 0.0f, -0.375f, 0.75f, 0.25f, 0.75f,
                       0.0f, 16.0f, 12.0f, 4.0f, 12.0f, TW, TH);

        // 2. Outer spinning translucent glass shell (cube tilted on diagonal axis)
        PoseMat4 Outer = PoseMat4::translate(ex, ey + bob, ez);
        Outer = PoseMat4::mul(Outer, PoseMat4::rot_y(t * 1.4f));
        Outer = PoseMat4::mul(Outer, PoseMat4::rot_x(0.785398f));
        Outer = PoseMat4::mul(Outer, PoseMat4::rot_z(0.615480f));
        add_box_uv_mat(verts, Outer, -0.50f, -0.50f, -0.50f, 1.00f, 1.00f, 1.00f,
                       0.0f, 0.0f, 16.0f, 16.0f, 16.0f, TW, TH, false, 1.0f, 1.0f, 1.0f, 0.88f);

        // 3. Inner counter-spinning glass shell
        PoseMat4 Inner = PoseMat4::translate(ex, ey + bob, ez);
        Inner = PoseMat4::mul(Inner, PoseMat4::rot_y(-t * 2.1f));
        Inner = PoseMat4::mul(Inner, PoseMat4::rot_x(0.615480f));
        Inner = PoseMat4::mul(Inner, PoseMat4::rot_z(-0.785398f));
        add_box_uv_mat(verts, Inner, -0.43f, -0.43f, -0.43f, 0.86f, 0.86f, 0.86f,
                       0.0f, 0.0f, 16.0f, 16.0f, 16.0f, TW, TH, false, 1.0f, 1.0f, 1.0f, 0.92f);

        // 4. Glowing magenta core cube (UV 32, 0)
        PoseMat4 Core = PoseMat4::translate(ex, ey + bob, ez);
        Core = PoseMat4::mul(Core, PoseMat4::rot_y(t * 2.8f));
        Core = PoseMat4::mul(Core, PoseMat4::rot_x(t * 1.3f));
        add_box_uv_mat(verts, Core, -0.30f, -0.30f, -0.30f, 0.60f, 0.60f, 0.60f,
                       32.0f, 0.0f, 16.0f, 16.0f, 16.0f, TW, TH, false, 1.0f, 1.0f, 1.0f, 1.0f);
    }

    void render_villager(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = 1.0f / 16.0f;
        float tw = mt.w, th = mt.h;
        float hr = 1.0f, hg = 1.0f, hb = hg;
        float leg_rx = std::cos(ent.render_limb_swing * 0.6662f) * 1.4f * ent.render_limb_swing_amount;

        // Head (8x10x8) + Nose (2x4x2)
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 24.0f * S, 0.0f, 0.0f, 5.0f * S, 0.0f,
                        8.0f * S, 10.0f * S, 8.0f * S, head_rx, head_ry, 0.0f, 0.0f, 0.0f, 8.0f, 10.0f, 8.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 24.0f * S, 0.0f, 0.0f, 1.0f * S, -5.0f * S,
                        2.0f * S, 4.0f * S, 2.0f * S, head_rx, head_ry, 0.0f, 24.0f, 0.0f, 2.0f, 4.0f, 2.0f, tw, th, hr, hg, hb);
        // Body (8x12x6)
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 24.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                        8.0f * S, 12.0f * S, 6.0f * S, 0.0f, 0.0f, 0.0f, 16.0f, 20.0f, 8.0f, 12.0f, 6.0f, tw, th, hr, hg, hb);
        // Crossed arms
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 20.0f * S, 0.0f, 6.0f * S, -3.0f * S, -2.0f * S,
                        4.0f * S, 8.0f * S, 4.0f * S, 0.75f, 0.0f, 0.0f, 44.0f, 22.0f, 4.0f, 8.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 20.0f * S, 0.0f, -6.0f * S, -3.0f * S, -2.0f * S,
                        4.0f * S, 8.0f * S, 4.0f * S, 0.75f, 0.0f, 0.0f, 44.0f, 22.0f, 4.0f, 8.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 20.0f * S, 0.0f, 0.0f, -5.0f * S, -4.0f * S,
                        8.0f * S, 4.0f * S, 4.0f * S, 0.75f, 0.0f, 0.0f, 40.0f, 38.0f, 8.0f, 4.0f, 4.0f, tw, th, hr, hg, hb);
        // Legs
        add_box_uv_part(verts, ex, ey, ez, body_rad, 2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                        4.0f * S, 12.0f * S, 4.0f * S, leg_rx, 0.0f, 0.0f, 0.0f, 22.0f, 4.0f, 12.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -2.0f * S, 12.0f * S, 0.0f, 0.0f, -6.0f * S, 0.0f,
                        4.0f * S, 12.0f * S, 4.0f * S, -leg_rx, 0.0f, 0.0f, 0.0f, 22.0f, 4.0f, 12.0f, 4.0f, tw, th, hr, hg, hb);
    }

    void render_iron_golem(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = 1.0f / 16.0f;
        float tw = mt.w, th = mt.h;
        float hr = 1.0f, hg = 1.0f, hb = hg;
        float leg_rx = std::cos(ent.render_limb_swing * 0.5f) * 1.2f * ent.render_limb_swing_amount;
        float swing_x = (ent.swing_progress > 0.0f) ? (-1.6f * std::sin(ent.swing_progress * PI)) : 0.0f;

        // Head (8x10x8) + Nose
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 33.0f * S, -2.0f * S, 0.0f, 5.0f * S, 0.0f,
                        8.0f * S, 10.0f * S, 8.0f * S, head_rx, head_ry, 0.0f, 0.0f, 0.0f, 8.0f, 10.0f, 8.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 33.0f * S, -2.0f * S, 0.0f, 2.0f * S, -5.0f * S,
                        2.0f * S, 4.0f * S, 2.0f * S, head_rx, head_ry, 0.0f, 24.0f, 0.0f, 2.0f, 4.0f, 2.0f, tw, th, hr, hg, hb);
        // Upper Chest (18x12x11) + Waist (9x5x6)
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 27.0f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        18.0f * S, 12.0f * S, 11.0f * S, 0.0f, 0.0f, 0.0f, 0.0f, 40.0f, 18.0f, 12.0f, 11.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 18.5f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        9.0f * S, 5.0f * S, 6.0f * S, 0.0f, 0.0f, 0.0f, 0.0f, 70.0f, 9.0f, 5.0f, 6.0f, tw, th, hr, hg, hb);
        // Huge Arms (4x30x6)
        add_box_uv_part(verts, ex, ey, ez, body_rad, 11.0f * S, 31.0f * S, 0.0f, 0.0f, -12.5f * S, 0.0f,
                        4.0f * S, 30.0f * S, 6.0f * S, -leg_rx - swing_x, 0.0f, 0.0f, 60.0f, 21.0f, 4.0f, 30.0f, 6.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -11.0f * S, 31.0f * S, 0.0f, 0.0f, -12.5f * S, 0.0f,
                        4.0f * S, 30.0f * S, 6.0f * S, leg_rx - swing_x, 0.0f, 0.0f, 60.0f, 58.0f, 4.0f, 30.0f, 6.0f, tw, th, hr, hg, hb);
        // Legs (6x16x5)
        add_box_uv_part(verts, ex, ey, ez, body_rad, 4.5f * S, 16.0f * S, 0.0f, 0.0f, -8.0f * S, 0.0f,
                        6.0f * S, 16.0f * S, 5.0f * S, leg_rx, 0.0f, 0.0f, 37.0f, 0.0f, 6.0f, 16.0f, 5.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -4.5f * S, 16.0f * S, 0.0f, 0.0f, -8.0f * S, 0.0f,
                        6.0f * S, 16.0f * S, 5.0f * S, -leg_rx, 0.0f, 0.0f, 60.0f, 0.0f, 6.0f, 16.0f, 5.0f, tw, th, hr, hg, hb);
    }

    void render_spider(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt, float scale = 1.0f) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = (1.0f / 16.0f) * scale;
        float tw = mt.w, th = mt.h;
        float hr = 1.0f, hg = 1.0f, hb = hg;

        // Head, Thorax, Abdomen
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 9.0f * S, -3.0f * S, 0.0f, 0.0f, -4.0f * S,
                        8.0f * S, 8.0f * S, 8.0f * S, head_rx, head_ry, 0.0f, 32.0f, 4.0f, 8.0f, 8.0f, 8.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 9.0f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        6.0f * S, 6.0f * S, 6.0f * S, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 6.0f, 6.0f, 6.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 9.0f * S, 9.0f * S, 0.0f, 0.0f, 0.0f,
                        10.0f * S, 8.0f * S, 12.0f * S, 0.0f, 0.0f, 0.0f, 0.0f, 12.0f, 10.0f, 8.0f, 12.0f, tw, th, hr, hg, hb);

        float leg_yaws[4] = {-0.78f, -0.39f, 0.39f, 0.78f};
        float z_pos[4] = {-2.0f * S, 0.0f, 2.0f * S, 4.0f * S};
        for (int i = 0; i < 4; i++) {
            float swing = std::cos(ent.render_limb_swing * 0.6662f + (float)i * PI * 0.5f) * 0.45f * ent.render_limb_swing_amount;
            float lift = std::abs(std::sin(ent.render_limb_swing * 0.6662f + (float)i * PI * 0.5f)) * 0.25f * ent.render_limb_swing_amount;
            add_box_uv_part(verts, ex, ey, ez, body_rad, 4.0f * S, 8.0f * S, z_pos[i], 8.0f * S, 0.0f, 0.0f,
                            16.0f * S, 2.0f * S, 2.0f * S, 0.0f, leg_yaws[i] + swing, -0.58f + lift,
                            18.0f, 0.0f, 16.0f, 2.0f, 2.0f, tw, th, hr, hg, hb);
            add_box_uv_part(verts, ex, ey, ez, body_rad, -4.0f * S, 8.0f * S, z_pos[i], -8.0f * S, 0.0f, 0.0f,
                            16.0f * S, 2.0f * S, 2.0f * S, 0.0f, -leg_yaws[i] - swing, 0.58f - lift,
                            18.0f, 0.0f, 16.0f, 2.0f, 2.0f, tw, th, hr, hg, hb);
        }
    }

    void render_creeper(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = 1.0f / 16.0f;
        float tw = mt.w, th = mt.h;
        float hr = 1.0f, hg = 1.0f, hb = hg;
        float w1 = std::cos(ent.render_limb_swing * 0.6662f) * 1.4f * ent.render_limb_swing_amount;

        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 18.0f * S, 0.0f, 0.0f, 4.0f * S, 0.0f,
                        8.0f * S, 8.0f * S, 8.0f * S, head_rx, head_ry, 0.0f, 0.0f, 0.0f, 8.0f, 8.0f, 8.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 12.0f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        8.0f * S, 12.0f * S, 4.0f * S, 0.0f, 0.0f, 0.0f, 16.0f, 16.0f, 8.0f, 12.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 2.0f * S, 6.0f * S, -4.0f * S, 0.0f, -3.0f * S, 0.0f,
                        4.0f * S, 6.0f * S, 4.0f * S, w1, 0.0f, 0.0f, 0.0f, 16.0f, 4.0f, 6.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -2.0f * S, 6.0f * S, -4.0f * S, 0.0f, -3.0f * S, 0.0f,
                        4.0f * S, 6.0f * S, 4.0f * S, -w1, 0.0f, 0.0f, 0.0f, 16.0f, 4.0f, 6.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 2.0f * S, 6.0f * S, 4.0f * S, 0.0f, -3.0f * S, 0.0f,
                        4.0f * S, 6.0f * S, 4.0f * S, -w1, 0.0f, 0.0f, 0.0f, 16.0f, 4.0f, 6.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -2.0f * S, 6.0f * S, 4.0f * S, 0.0f, -3.0f * S, 0.0f,
                        4.0f * S, 6.0f * S, 4.0f * S, w1, 0.0f, 0.0f, 0.0f, 16.0f, 4.0f, 6.0f, 4.0f, tw, th, hr, hg, hb);
    }

    struct QuadrupedSpec {
        float bw, bh, bd; float bu, bv;
        float hw, hh, hd; float hu, hv; float hy, hz;
        float lw, lh, ld; float lu, lv; float lx, lzf, lzb;
        bool body_rot_x90 = true;
    };

    void render_quadruped_ex(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt,
                             const QuadrupedSpec& q, float scale = 1.0f) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = (1.0f / 16.0f) * scale;
        float tw = mt.w, th = mt.h;
        float hr = 1.0f, hg = 1.0f, hb = hg;
        float w1 = std::cos(ent.render_limb_swing * 0.6662f) * 1.4f * ent.render_limb_swing_amount;

        // Body center sits right above leg tops
        float body_cy = (q.lh + (q.body_rot_x90 ? q.bd * 0.5f : q.bh * 0.5f)) * S;
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, body_cy, 0.0f, 0.0f, 0.0f, 0.0f,
                        q.bw * S, q.bh * S, q.bd * S, q.body_rot_x90 ? (PI * 0.5f) : 0.0f, 0.0f, 0.0f,
                        q.bu, q.bv, q.bw, q.bh, q.bd, tw, th, hr, hg, hb);
        // Head
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, q.hy * S, q.hz * S, 0.0f, 0.0f, -q.hd * 0.4f * S,
                        q.hw * S, q.hh * S, q.hd * S, head_rx, head_ry, 0.0f,
                        q.hu, q.hv, q.hw, q.hh, q.hd, tw, th, hr, hg, hb);
        // 4 Legs
        float leg_piv_y = q.lh * S;
        float leg_off_y = -q.lh * 0.5f * S;
        add_box_uv_part(verts, ex, ey, ez, body_rad, q.lx * S, leg_piv_y, q.lzf * S, 0.0f, leg_off_y, 0.0f,
                        q.lw * S, q.lh * S, q.ld * S, w1, 0.0f, 0.0f, q.lu, q.lv, q.lw, q.lh, q.ld, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -q.lx * S, leg_piv_y, q.lzf * S, 0.0f, leg_off_y, 0.0f,
                        q.lw * S, q.lh * S, q.ld * S, -w1, 0.0f, 0.0f, q.lu, q.lv, q.lw, q.lh, q.ld, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, q.lx * S, leg_piv_y, q.lzb * S, 0.0f, leg_off_y, 0.0f,
                        q.lw * S, q.lh * S, q.ld * S, -w1, 0.0f, 0.0f, q.lu, q.lv, q.lw, q.lh, q.ld, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -q.lx * S, leg_piv_y, q.lzb * S, 0.0f, leg_off_y, 0.0f,
                        q.lw * S, q.lh * S, q.ld * S, w1, 0.0f, 0.0f, q.lu, q.lv, q.lw, q.lh, q.ld, tw, th, hr, hg, hb);
    }

    void render_chicken(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = 1.0f / 16.0f;
        float tw = mt.w, th = mt.h;
        float hr = 1.0f, hg = 1.0f, hb = hg;
        float w1 = std::cos(ent.render_limb_swing * 0.6662f) * 1.4f * ent.render_limb_swing_amount;
        float flap = (std::sin(ent.age * 8.0f) * 0.5f + 0.5f) * ent.render_limb_swing_amount * 0.9f;

        // Body 6x8x6 rotated 90 deg
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 8.0f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        6.0f * S, 8.0f * S, 6.0f * S, PI * 0.5f, 0.0f, 0.0f, 0.0f, 9.0f, 6.0f, 8.0f, 6.0f, tw, th, hr, hg, hb);
        // Head 4x6x3 + Beak
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 9.0f * S, -4.0f * S, 0.0f, 3.0f * S, 0.0f,
                        4.0f * S, 6.0f * S, 3.0f * S, head_rx, head_ry, 0.0f, 0.0f, 0.0f, 4.0f, 6.0f, 3.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 9.0f * S, -4.0f * S, 0.0f, 3.0f * S, -2.5f * S,
                        4.0f * S, 2.0f * S, 2.0f * S, head_rx, head_ry, 0.0f, 14.0f, 0.0f, 4.0f, 2.0f, 2.0f, tw, th, hr, hg, hb);
        // Wings 1x4x6
        add_box_uv_part(verts, ex, ey, ez, body_rad, 4.0f * S, 10.0f * S, 0.0f, 0.0f, -2.0f * S, 0.0f,
                        1.0f * S, 4.0f * S, 6.0f * S, 0.0f, 0.0f, flap, 24.0f, 13.0f, 1.0f, 4.0f, 6.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -4.0f * S, 10.0f * S, 0.0f, 0.0f, -2.0f * S, 0.0f,
                        1.0f * S, 4.0f * S, 6.0f * S, 0.0f, 0.0f, -flap, 24.0f, 13.0f, 1.0f, 4.0f, 6.0f, tw, th, hr, hg, hb);
        // Legs 3x5x3
        add_box_uv_part(verts, ex, ey, ez, body_rad, 1.5f * S, 5.0f * S, 1.0f * S, 0.0f, -2.5f * S, 0.0f,
                        3.0f * S, 5.0f * S, 3.0f * S, w1, 0.0f, 0.0f, 26.0f, 0.0f, 3.0f, 5.0f, 3.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -1.5f * S, 5.0f * S, 1.0f * S, 0.0f, -2.5f * S, 0.0f,
                        3.0f * S, 5.0f * S, 3.0f * S, -w1, 0.0f, 0.0f, 26.0f, 0.0f, 3.0f, 5.0f, 3.0f, tw, th, hr, hg, hb);
    }

    void render_horse_family(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt) {
        const float PI = 3.14159265f;
        float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
        float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
        float head_rx = -ent.render_pitch * (PI / 180.0f);
        float ex = (float)ent.render_x, ey = (float)ent.render_y, ez = (float)ent.render_z;
        const float S = 1.0f / 16.0f;
        float tw = mt.w, th = mt.h;
        float hr = 1.0f, hg = 1.0f, hb = hg;
        float w1 = std::cos(ent.render_limb_swing * 0.6662f) * 1.1f * ent.render_limb_swing_amount;

        // Body 10x10x22 at Y=16*S
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 16.0f * S, 0.0f, 0.0f, 0.0f, 0.0f,
                        10.0f * S, 10.0f * S, 22.0f * S, 0.0f, 0.0f, 0.0f, 0.0f, 32.0f, 10.0f, 10.0f, 22.0f, tw, th, hr, hg, hb);
        // Neck 4x12x7 at front Z=-9*S, tilted forward
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 20.0f * S, -9.0f * S, 0.0f, 4.0f * S, 0.0f,
                        4.0f * S, 12.0f * S, 7.0f * S, 0.45f + head_rx * 0.4f, head_ry * 0.5f, 0.0f,
                        0.0f, 35.0f, 4.0f, 12.0f, 7.0f, tw, th, hr, hg, hb);
        // Head 6x5x7 + Muzzle 4x5x5
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 28.0f * S, -11.5f * S, 0.0f, 1.5f * S, -2.5f * S,
                        6.0f * S, 5.0f * S, 7.0f * S, 0.3f + head_rx, head_ry, 0.0f, 0.0f, 13.0f, 6.0f, 5.0f, 7.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 0.0f, 28.0f * S, -11.5f * S, 0.0f, 0.5f * S, -7.5f * S,
                        4.0f * S, 5.0f * S, 5.0f * S, 0.3f + head_rx, head_ry, 0.0f, 0.0f, 25.0f, 4.0f, 5.0f, 5.0f, tw, th, hr, hg, hb);
        // 4 Tall Legs 4x11x4
        add_box_uv_part(verts, ex, ey, ez, body_rad, 3.5f * S, 11.0f * S, -9.0f * S, 0.0f, -5.5f * S, 0.0f,
                        4.0f * S, 11.0f * S, 4.0f * S, w1, 0.0f, 0.0f, 48.0f, 21.0f, 4.0f, 11.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -3.5f * S, 11.0f * S, -9.0f * S, 0.0f, -5.5f * S, 0.0f,
                        4.0f * S, 11.0f * S, 4.0f * S, -w1, 0.0f, 0.0f, 48.0f, 21.0f, 4.0f, 11.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, 3.5f * S, 11.0f * S, 9.0f * S, 0.0f, -5.5f * S, 0.0f,
                        4.0f * S, 11.0f * S, 4.0f * S, -w1, 0.0f, 0.0f, 48.0f, 21.0f, 4.0f, 11.0f, 4.0f, tw, th, hr, hg, hb);
        add_box_uv_part(verts, ex, ey, ez, body_rad, -3.5f * S, 11.0f * S, 9.0f * S, 0.0f, -5.5f * S, 0.0f,
                        4.0f * S, 11.0f * S, 4.0f * S, w1, 0.0f, 0.0f, 48.0f, 21.0f, 4.0f, 11.0f, 4.0f, tw, th, hr, hg, hb);
    }

    // First-person hand / held block / held 2D item rendered in view space after clearing depth buffer
    void render_first_person_hand(float aspect, const SlotItem& held_item, uint16_t held_block_state,
                                  const BlockData& bd, GLuint atlas_tex, const std::vector<ItemUV>& item_uvs,
                                  float swing_prog, float walk_dist, float walk_bob, float equip_dip,
                                  bool is_eating, float eat_timer,
                                  float light_r = 1.0f, float light_g = 1.0f, float light_b = 1.0f,
                                  const std::string& held_name = "",
                                  const SlotItem& off_item = {}, uint16_t off_block_state = 0,
                                  const std::string& off_name = "") {
        if (!prog) return;
        const float PI = 3.14159265f;
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        Mat4 fp_proj = Mat4::perspective(70.0f * (PI / 180.0f), aspect, 0.05f, 10.0f);
        Mat4 fp_view = Mat4::identity();

        float bob_x = std::cos(walk_dist * PI) * 0.032f * walk_bob;
        float bob_y = -std::abs(std::sin(walk_dist * PI)) * 0.042f * walk_bob;
        float sw = (swing_prog > 0.0f) ? std::sin(std::sqrt(swing_prog) * PI) : 0.0f;
        float sw2 = (swing_prog > 0.0f) ? std::sin(swing_prog * swing_prog * PI) : 0.0f;
        const float DEG = PI / 180.0f;

        auto add_modelpart_cube = [&](std::vector<EntityVertex>& out, const PoseMat4& mat,
                                      float x0_px, float y0_px, float z0_px,
                                      float dx_px, float dy_px, float dz_px, float expand_px,
                                      float u_off, float v_off, float tex_w, float tex_h) {
            float x0 = (x0_px - expand_px) / 16.0f, x1 = (x0_px + dx_px + expand_px) / 16.0f;
            float y0 = (y0_px - expand_px) / 16.0f, y1 = (y0_px + dy_px + expand_px) / 16.0f;
            float z0 = (z0_px - expand_px) / 16.0f, z1 = (z0_px + dz_px + expand_px) / 16.0f;
            PartCoord v19 = mat.transform_point(x0, y0, z0);
            PartCoord v20 = mat.transform_point(x1, y0, z0);
            PartCoord v21 = mat.transform_point(x1, y1, z0);
            PartCoord v22 = mat.transform_point(x0, y1, z0);
            PartCoord v23 = mat.transform_point(x0, y0, z1);
            PartCoord v24 = mat.transform_point(x1, y0, z1);
            PartCoord v25 = mat.transform_point(x1, y1, z1);
            PartCoord v26 = mat.transform_point(x0, y1, z1);

            float u0 = u_off;
            float u1 = u_off + dz_px;
            float u2 = u1 + dx_px;
            float u3 = u2 + dx_px;
            float u4 = u2 + dz_px;
            float u5 = u4 + dx_px;
            float v0 = v_off;
            float v1 = v_off + dz_px;
            float v2 = v1 + dy_px;

            auto emit_poly = [&](const PartCoord& p0, const PartCoord& p1, const PartCoord& p2, const PartCoord& p3,
                                 float ua, float va, float ub, float vb, float nx, float ny, float nz) {
                PartCoord vn = mat.transform_dir(nx, ny, nz);
                float light = vn.x * 0.25f + vn.y * 0.85f + vn.z * 0.45f;
                float shade = std::clamp(0.72f + 0.28f * std::max(0.0f, light), 0.72f, 1.0f);
                float tu0 = ub / tex_w, tv0 = va / tex_h;
                float tu1 = ua / tex_w, tv1 = va / tex_h;
                float tu2 = ua / tex_w, tv2 = vb / tex_h;
                float tu3 = ub / tex_w, tv3 = vb / tex_h;
                out.push_back({ p0.x, p0.y, p0.z, tu0, tv0, shade, shade, shade, 1.0f });
                out.push_back({ p1.x, p1.y, p1.z, tu1, tv1, shade, shade, shade, 1.0f });
                out.push_back({ p2.x, p2.y, p2.z, tu2, tv2, shade, shade, shade, 1.0f });
                out.push_back({ p0.x, p0.y, p0.z, tu0, tv0, shade, shade, shade, 1.0f });
                out.push_back({ p2.x, p2.y, p2.z, tu2, tv2, shade, shade, shade, 1.0f });
                out.push_back({ p3.x, p3.y, p3.z, tu3, tv3, shade, shade, shade, 1.0f });
            };

            // Exact Vanilla ModelPart$Cube faces & UVs (+Y DOWN in ModelPart space)
            emit_poly(v24, v23, v19, v20, u1, v0, u2, v1,  0.0f, -1.0f,  0.0f); // DOWN (shoulder)
            emit_poly(v21, v22, v26, v25, u2, v1, u3, v0,  0.0f,  1.0f,  0.0f); // UP (fist end)
            emit_poly(v19, v23, v26, v22, u0, v1, u1, v2, -1.0f,  0.0f,  0.0f); // WEST (outer)
            emit_poly(v20, v19, v22, v21, u1, v1, u2, v2,  0.0f,  0.0f, -1.0f); // NORTH (front)
            emit_poly(v24, v20, v21, v25, u2, v1, u4, v2,  1.0f,  0.0f,  0.0f); // EAST (inner)
            emit_poly(v23, v24, v25, v26, u4, v1, u5, v2,  0.0f,  0.0f,  1.0f); // SOUTH (back)
        };

        std::vector<EntityVertex> verts;
        GLuint use_tex = 0;

        auto build_arm_item_pose = [&]() -> PoseMat4 {
            PoseMat4 M = PoseMat4::identity();
            if (is_eating) {
                // Exact Vanilla 26.2 ItemInHandRenderer.applyEatTransform() -> applyItemArmTransform()
                float rem_ticks = std::max(0.0f, (1.6f - eat_timer) * 20.0f) + 1.0f;
                float frac = std::clamp(rem_ticks / 32.0f, 0.0f, 1.0f);
                if (frac < 0.8f) {
                    float bob = std::abs(std::cos(rem_ticks / 4.0f * PI) * 0.1f);
                    M = PoseMat4::mul(M, PoseMat4::translate(0.0f, bob, 0.0f));
                }
                float f = 1.0f - std::pow(frac, 27.0f);
                M = PoseMat4::mul(M, PoseMat4::translate(f * 0.6f, f * -0.5f, 0.0f));
                M = PoseMat4::mul(M, PoseMat4::rot_y(f * 90.0f * DEG));
                M = PoseMat4::mul(M, PoseMat4::rot_x(f * 10.0f * DEG));
                M = PoseMat4::mul(M, PoseMat4::rot_z(f * 30.0f * DEG));
                M = PoseMat4::mul(M, PoseMat4::translate(0.56f, -0.52f + equip_dip * -0.6f, -0.72f));
                return M;
            }
            // Exact Vanilla applyItemArmTransform + applyItemArmAttackTransform (XYZ slash sweep + rotation)
            float sq = std::sqrt(swing_prog);
            float f_sw = std::sin(swing_prog * swing_prog * PI);
            float f1 = std::sin(sq * PI);
            float f2 = std::sin(sq * 2.0f * PI);
            float s_sin = std::sin(swing_prog * PI);
            M = PoseMat4::mul(M, PoseMat4::translate(bob_x * 0.5f, bob_y * 0.5f, 0.0f));
            M = PoseMat4::mul(M, PoseMat4::translate(0.56f - 0.28f * f1,
                                                     -0.52f + equip_dip * -0.6f + 0.12f * f2,
                                                     -0.72f - 0.14f * s_sin));
            M = PoseMat4::mul(M, PoseMat4::rot_y((45.0f - 20.0f * f_sw) * DEG));
            M = PoseMat4::mul(M, PoseMat4::rot_z(-20.0f * f1 * DEG));
            M = PoseMat4::mul(M, PoseMat4::rot_x(-72.0f * f1 * DEG));
            M = PoseMat4::mul(M, PoseMat4::rot_y((-45.0f + 7.0f * f1) * DEG));
            return M;
        };

        bool has_block = false;
        if (held_block_state > 0 && held_block_state < bd.nStates) {
            const std::string* bn = bd.name_of(held_block_state);
            const Model* m = (bn && is_flat_block_item_name(*bn)) ? nullptr : bd.model_of(held_block_state);
            if (m && !m->quads.empty()) {
                has_block = true;
                use_tex = atlas_tex;
                PoseMat4 M = build_arm_item_pose();
                // Vanilla block.json firstperson_righthand (Y 45°, scale 0.4)
                M = PoseMat4::mul(M, PoseMat4::rot_y(45.0f * DEG));
                M = PoseMat4::mul(M, PoseMat4::scale(0.4f, 0.4f, 0.4f));
                emit_block_quads_transformed(verts, m, M);
            }
        }

        if (!has_block && held_item.id > 0 && held_item.id < (int)item_uvs.size()) {
            const auto& uv = item_uvs[held_item.id];
            if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
                const auto& quads = get_extruded_item(held_item.id, uv, bd);
                if (!quads.empty()) {
                    use_tex = atlas_tex;
                    bool hh = is_handheld_item_name(held_name);
                    PoseMat4 M = build_arm_item_pose();
                    // Exact Vanilla 26.2 firstperson_righthand for both generated.json & handheld.json:
                    // translation [1.13, 3.2, 1.13], rotation [0, -90, +25], scale [0.68, 0.68, 0.68]
                    // (trailing rot_y(180) matches our extruded item coordinates)
                    M = PoseMat4::mul(M, PoseMat4::translate(1.13f / 16.0f, 3.2f / 16.0f, 1.13f / 16.0f));
                    M = PoseMat4::mul(M, PoseMat4::rot_y(90.0f * DEG));
                    M = PoseMat4::mul(M, PoseMat4::rot_z(-25.0f * DEG));
                    M = PoseMat4::mul(M, PoseMat4::scale(0.68f, 0.68f, 0.68f));
                    float fp_dusk = std::clamp((light_g - 0.35f) / 0.65f, 0.86f, 1.0f);
                    emit_extruded_item_transformed(verts, quads, M, (hh ? 0.90f : 0.92f) * fp_dusk);
                }
            }
        }

        // Empty hand: exact Vanilla 26.2 ItemInHandRenderer.renderPlayerArm + AvatarRenderer.renderRightHand!
        if (verts.empty()) {
            MobTex st = get_tex("steve");
            use_tex = st.id;
            float f = 1.0f;
            float g_sw = std::sqrt(swing_prog);
            float h_off = -0.3f * std::sin(g_sw * PI);
            float i_off =  0.4f * std::sin(g_sw * 2.0f * PI);
            float j_off = -0.4f * std::sin(swing_prog * PI);

            PoseMat4 M = PoseMat4::identity();
            M = PoseMat4::mul(M, PoseMat4::translate(bob_x * 0.6f, bob_y * 0.6f, 0.0f));
            M = PoseMat4::mul(M, PoseMat4::translate(f * (h_off + 0.64000005f),
                                                     i_off - 0.72f + equip_dip * -0.6f,
                                                     j_off - 0.71999997f));
            M = PoseMat4::mul(M, PoseMat4::rot_y(f * 45.0f * DEG));
            M = PoseMat4::mul(M, PoseMat4::rot_y(f * sw * 70.0f * DEG));
            M = PoseMat4::mul(M, PoseMat4::rot_z(f * sw2 * -20.0f * DEG));
            M = PoseMat4::mul(M, PoseMat4::translate(f * -1.0f, 3.6f, 3.5f));
            M = PoseMat4::mul(M, PoseMat4::rot_z(f * 120.0f * DEG));
            M = PoseMat4::mul(M, PoseMat4::rot_x(200.0f * DEG));
            M = PoseMat4::mul(M, PoseMat4::rot_y(f * -135.0f * DEG));
            M = PoseMat4::mul(M, PoseMat4::translate(f * 5.6f, 0.0f, 0.0f));
            // HumanoidModel right_arm PartPose.offset(-5, 2, 0) + AvatarRenderer rightArm.zRot = 0.1f
            M = PoseMat4::mul(M, PoseMat4::translate(-5.0f / 16.0f, 2.0f / 16.0f, 0.0f));
            M = PoseMat4::mul(M, PoseMat4::rot_z(0.1f));

            if (st.id != 0) {
                add_modelpart_cube(verts, M, -3.0f, -2.0f, -2.0f, 4.0f, 12.0f, 4.0f, 0.0f,
                                   40.0f, 16.0f, st.w, st.h);
                if (st.h >= 64.0f) {
                    add_modelpart_cube(verts, M, -3.0f, -2.0f, -2.0f, 4.0f, 12.0f, 4.0f, 0.25f,
                                       40.0f, 32.0f, st.w, st.h);
                }
            } else {
                add_box_solid(verts, 0.35f, -0.55f, -0.80f, 0.65f, -0.15f, -0.35f, 0.76f, 0.56f, 0.44f);
            }
        }

        if (!verts.empty()) {
            for (auto& v : verts) {
                v.r *= light_r;
                v.g *= light_g;
                v.b *= light_b;
            }
            glUseProgram(prog);
            glUniformMatrix4fv(u_proj, 1, GL_FALSE, fp_proj.m);
            glUniformMatrix4fv(u_view, 1, GL_FALSE, fp_view.m);
            glBindVertexArray(vao);
            glActiveTexture(GL_TEXTURE0);
            glUniform1i(u_tex, 0);
            if (use_tex != 0) {
                glUniform1i(u_use_tex, 1);
                glBindTexture(GL_TEXTURE_2D, use_tex);
            } else {
                glUniform1i(u_use_tex, 0);
            }
            dyn_vbo.upload(verts.data(), verts.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)verts.size());
            glBindVertexArray(0);
        }

        // Render First-Person Offhand Item / Shield / Block on the left side
        if (off_item.id > 0 && off_item.count > 0 && atlas_tex != 0) {
            std::vector<EntityVertex> overts;
            PoseMat4 OM = PoseMat4::identity();
            OM = PoseMat4::mul(OM, PoseMat4::translate(bob_x * 0.5f, bob_y * 0.5f, 0.0f));
            OM = PoseMat4::mul(OM, PoseMat4::translate(-0.56f, -0.52f, -0.72f));
            bool off_done = false;
            if (off_name == "shield") {
                MobTex sh_mt = get_shield_tex();
                if (sh_mt.id != 0) {
                    // Authentic Vanilla textured 3D shield in left offhand (flush with left screen edge)
                    PoseMat4 SM = PoseMat4::identity();
                    SM = PoseMat4::mul(SM, PoseMat4::translate(bob_x * 0.5f, bob_y * 0.5f, 0.0f));
                    SM = PoseMat4::mul(SM, PoseMat4::translate(-0.485f, -1.092f, -0.65f));
                    SM = PoseMat4::mul(SM, PoseMat4::rot_y(-10.0f * DEG));
                    SM = PoseMat4::mul(SM, PoseMat4::rot_x(-3.0f * DEG));
                    SM = PoseMat4::mul(SM, PoseMat4::rot_z(5.8f * DEG));
                    SM = PoseMat4::mul(SM, PoseMat4::scale(1.26f, 1.26f, 1.26f));
                    float sh_dark = std::clamp((light_g - 0.15f) / 0.85f, 0.58f, 1.0f);
                    emit_shield_3d(overts, SM, light_r * sh_dark, light_g * sh_dark, light_b * sh_dark, 0.84f);
                    glUseProgram(prog);
                    glUniformMatrix4fv(u_proj, 1, GL_FALSE, fp_proj.m);
                    glUniformMatrix4fv(u_view, 1, GL_FALSE, fp_view.m);
                    glBindVertexArray(vao);
                    glActiveTexture(GL_TEXTURE0);
                    glUniform1i(u_tex, 0);
                    glUniform1i(u_use_tex, 1);
                    glBindTexture(GL_TEXTURE_2D, sh_mt.id);
                    dyn_vbo.upload(overts.data(), overts.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
                    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)overts.size());
                    glBindVertexArray(0);
                    off_done = true;
                }
            } else if (off_block_state > 0 && off_block_state < bd.nStates) {
                const std::string* bn = bd.name_of(off_block_state);
                const Model* m = (bn && is_flat_block_item_name(*bn)) ? nullptr : bd.model_of(off_block_state);
                if (m && !m->quads.empty()) {
                    // Exact Vanilla block/block.json firstperson_lefthand [0, 225, 0] negated -> [0, -225, 0] == [0, 135, 0]
                    PoseMat4 BM = PoseMat4::mul(OM, PoseMat4::rot_y(135.0f * DEG));
                    BM = PoseMat4::mul(BM, PoseMat4::scale(0.4f, 0.4f, 0.4f));
                    emit_block_quads_transformed(overts, m, BM);
                }
            }
            if (!off_done && overts.empty() && off_item.id < (int)item_uvs.size()) {
                const auto& uv = item_uvs[off_item.id];
                if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
                    const auto& quads = get_extruded_item(off_item.id, uv, bd);
                    if (!quads.empty()) {
                        bool off_hh = is_handheld_item_name(off_name);
                        PoseMat4 IM = PoseMat4::mul(OM, PoseMat4::translate(-1.13f / 16.0f, 3.2f / 16.0f, 1.13f / 16.0f));
                        if (off_hh) {
                            // handheld.json firstperson_lefthand [0, 90, -25] negated -> [0, -90, +25] * rot_y(180)
                            IM = PoseMat4::mul(IM, PoseMat4::rot_y(90.0f * DEG));
                            IM = PoseMat4::mul(IM, PoseMat4::rot_z(-25.0f * DEG));
                        } else {
                            // generated.json fallback [0, -90, +25] negated -> [0, +90, -25] * rot_y(180)
                            IM = PoseMat4::mul(IM, PoseMat4::rot_y(-90.0f * DEG));
                            IM = PoseMat4::mul(IM, PoseMat4::rot_z(25.0f * DEG));
                        }
                        IM = PoseMat4::mul(IM, PoseMat4::scale(0.68f, 0.68f, 0.68f));
                        float fp_dusk = std::clamp((light_g - 0.35f) / 0.65f, 0.86f, 1.0f);
                        emit_extruded_item_transformed(overts, quads, IM, (off_hh ? 0.90f : 0.92f) * fp_dusk);
                    }
                }
            }
            if (!off_done && !overts.empty()) {
                for (auto& v : overts) { v.r *= light_r; v.g *= light_g; v.b *= light_b; }
                glUseProgram(prog);
                glUniformMatrix4fv(u_proj, 1, GL_FALSE, fp_proj.m);
                glUniformMatrix4fv(u_view, 1, GL_FALSE, fp_view.m);
                glBindVertexArray(vao);
                glActiveTexture(GL_TEXTURE0);
                glUniform1i(u_tex, 0);
                glUniform1i(u_use_tex, 1);
                glBindTexture(GL_TEXTURE_2D, atlas_tex);
                dyn_vbo.upload(overts.data(), overts.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, (GLsizei)overts.size());
                glBindVertexArray(0);
            }
        }
        glEnable(GL_CULL_FACE);
    }

    static void add_sprite_uv(std::vector<EntityVertex>& verts,
                              float cx, float cy, float cz,
                              float size, float u1, float v1, float u2, float v2,
                              float yaw_rad,
                              float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
        float hs = size * 0.5f;
        PartCoord c0 = rot_y(-hs, -hs, 0.0f, yaw_rad);
        PartCoord c1 = rot_y( hs, -hs, 0.0f, yaw_rad);
        PartCoord c2 = rot_y( hs,  hs, 0.0f, yaw_rad);
        PartCoord c3 = rot_y(-hs,  hs, 0.0f, yaw_rad);

        verts.push_back({ cx + c0.x, cy + c0.y, cz + c0.z, u1, v2, r, g, b, a });
        verts.push_back({ cx + c1.x, cy + c1.y, cz + c1.z, u2, v2, r, g, b, a });
        verts.push_back({ cx + c2.x, cy + c2.y, cz + c2.z, u2, v1, r, g, b, a });
        verts.push_back({ cx + c0.x, cy + c0.y, cz + c0.z, u1, v2, r, g, b, a });
        verts.push_back({ cx + c2.x, cy + c2.y, cz + c2.z, u2, v1, r, g, b, a });
        verts.push_back({ cx + c3.x, cy + c3.y, cz + c3.z, u1, v1, r, g, b, a });

        verts.push_back({ cx + c1.x, cy + c1.y, cz + c1.z, u2, v2, r, g, b, a });
        verts.push_back({ cx + c0.x, cy + c0.y, cz + c0.z, u1, v2, r, g, b, a });
        verts.push_back({ cx + c3.x, cy + c3.y, cz + c3.z, u1, v1, r, g, b, a });
        verts.push_back({ cx + c1.x, cy + c1.y, cz + c1.z, u2, v2, r, g, b, a });
        verts.push_back({ cx + c3.x, cy + c3.y, cz + c3.z, u1, v1, r, g, b, a });
        verts.push_back({ cx + c2.x, cy + c2.y, cz + c2.z, u2, v1, r, g, b, a });
    }

    void render_entities(const Mat4& proj, const Mat4& view,
                         NetClient& client, int local_player_eid,
                         UIRenderer& ui, int screen_w, int screen_h,
                         float cam_x, float cam_y, float cam_z,
                         GLuint atlas_tex,
                         const std::vector<ItemUV>& item_uvs,
                         const BlockData& bd,
                         const std::vector<uint16_t>& item_to_state,
                         const std::vector<std::string>& item_names,
                         SkinManager* skin_mgr = nullptr,
                         const Entity* extra_local_player = nullptr,
                         const World* world = nullptr,
                         const DayNightParams* dn = nullptr,
                         bool draw_shadows = true,
                         const Frustum* frustum = nullptr) {
        auto& ents = m_ents;
        ents.clear();
        m_pickup_buf.clear();
        {
            std::lock_guard<std::mutex> l(client.entitiesMtx);
            if (ents.capacity() < client.entities.size() + 2) ents.reserve(client.entities.size() + 16);
            for (const auto& kv : client.entities) {
                if (kv.second.id == local_player_eid) continue;
                ents.push_back(kv.second);
            }
            m_pickup_buf = client.pickup_anims;
        }
        if (extra_local_player) {
            ents.push_back(*extra_local_player);
        }
        if (ents.empty() && m_pickup_buf.empty()) return;

        if (m_item_name_to_id.empty() && !item_names.empty()) {
            m_item_name_to_id.reserve(item_names.size());
            for (int ii = 0; ii < (int)item_names.size(); ii++) {
                if (!item_names[ii].empty()) m_item_name_to_id[item_names[ii]] = ii;
            }
        }
        float cam_rx = view.m[0], cam_ry = view.m[4], cam_rz = view.m[8];
        float cam_ux = view.m[1], cam_uy = view.m[5], cam_uz = view.m[9];

        auto& batches = m_batches;
        auto& solid_verts = m_solid_verts;
        auto& shadow_verts = m_shadow_verts;
        auto& prev_batch_sz = m_prev_batch_sz;
        for (auto& kv : batches) kv.second.clear();
        solid_verts.clear();
        shadow_verts.clear();
        prev_batch_sz.clear();

        auto sample_ent_light = [&](float wx, float wy, float wz, float& lr, float& lg, float& lb) {
            if (!world || !dn) { lr = lg = lb = 1.0f; return; }
            int bx = (int)std::floor(wx), by = (int)std::floor(wy), bz = (int)std::floor(wz);
            uint8_t L = world->get_light_locked(bx, by, bz);
            float sky = ((L >> 4) & 15) / 15.0f;
            float blk = (L & 15) / 15.0f;
            ChunkMesher::eval_lightmap_rgb(sky, blk, *dn, lr, lg, lb);
            lr = std::max(0.15f, lr);
            lg = std::max(0.15f, lg);
            lb = std::max(0.15f, lb);
        };

        auto emit_ground_shadow = [&](const Entity& ent, float ex, float ey, float ez) {
            if (!world || !draw_shadows || ent.is_projectile) return;
            int bx = (int)std::floor(ex), bz = (int)std::floor(ez);
            int start_by = (int)std::floor(ey - 0.05f);
            float ground_top = -1e9f;
            bool found = false;
            {
                auto it = world->chunks.find(World::key(bx >> 4, bz >> 4));
                if (it != world->chunks.end() && it->second->blocks) {
                    const Chunk& ch = *it->second;
                    for (int dy = 0; dy <= 3; dy++) {
                        int gy = start_by - dy;
                        uint16_t st = ch.get(bx & 15, gy, bz & 15);
                        if (st != 0 && !bd.is_air(st)) {
                            const Model* m = bd.model_of(st);
                            if (m && !(m->flags & 1) && st < bd.nStates && bd.states[st].fluid == 0) {
                                ground_top = (float)gy + 1.0f;
                                found = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (!found) return;
            float gap = ey - ground_top;
            if (gap < -0.15f || gap > (ent.is_item ? 2.2f : 2.8f)) return;
            float alpha_c = ent.is_item
                ? (0.40f * std::clamp(1.0f - std::max(0.0f, gap) / 2.2f, 0.0f, 1.0f))
                : (0.38f * std::clamp(1.0f - std::max(0.0f, gap) / 3.0f, 0.0f, 1.0f));
            if (alpha_c <= 0.01f) return;
            float r_outer = ent.is_item ? 0.19f : std::clamp(ent.width * 0.55f, 0.25f, 0.85f);
            float r_inner = ent.is_item ? 0.09f : (r_outer * 0.45f);
            float sy = ground_top + 0.015f;
            const int segs = 8;
            const float step = (2.0f * 3.14159265f) / (float)segs;
            float alpha_m = alpha_c * 0.55f;
            for (int i = 0; i < segs; i++) {
                float a0 = i * step, a1 = (i + 1) * step;
                float c0 = std::cos(a0), s0 = std::sin(a0);
                float c1 = std::cos(a1), s1 = std::sin(a1);
                // Inner fan
                shadow_verts.push_back({ ex, sy, ez, 0, 0, 0.0f, 0.0f, 0.0f, alpha_c });
                shadow_verts.push_back({ ex + c0 * r_inner, sy, ez + s0 * r_inner, 0, 0, 0.0f, 0.0f, 0.0f, alpha_m });
                shadow_verts.push_back({ ex + c1 * r_inner, sy, ez + s1 * r_inner, 0, 0, 0.0f, 0.0f, 0.0f, alpha_m });
                // Outer ring fading to 0
                shadow_verts.push_back({ ex + c0 * r_inner, sy, ez + s0 * r_inner, 0, 0, 0.0f, 0.0f, 0.0f, alpha_m });
                shadow_verts.push_back({ ex + c0 * r_outer, sy, ez + s0 * r_outer, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f });
                shadow_verts.push_back({ ex + c1 * r_outer, sy, ez + s1 * r_outer, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f });
                shadow_verts.push_back({ ex + c0 * r_inner, sy, ez + s0 * r_inner, 0, 0, 0.0f, 0.0f, 0.0f, alpha_m });
                shadow_verts.push_back({ ex + c1 * r_outer, sy, ez + s1 * r_outer, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f });
                shadow_verts.push_back({ ex + c1 * r_inner, sy, ez + s1 * r_inner, 0, 0, 0.0f, 0.0f, 0.0f, alpha_m });
            }
        };

        auto tint_since_prev = [&](size_t solid_start, float lr, float lg, float lb, bool is_hurt = false) {
            // Exact Vanilla 26.2 entity.fsh + OverlayTexture (0xB2FF0000):
            // mix(vec3(1,0,0), color, 0xB2/255 = 0.69804) * lightmap
            constexpr float ov_a = 0.69804f;
            constexpr float ov_inv = 1.0f - ov_a; // 0.30196f
            float cmr = is_hurt ? (ov_a * lr) : lr;
            float cmg = is_hurt ? (ov_a * lg) : lg;
            float cmb = is_hurt ? (ov_a * lb) : lb;
            float ovr = is_hurt ? (ov_inv * lr) : 0.0f;
            for (auto& kv : batches) {
                size_t st = 0;
                auto it = prev_batch_sz.find(kv.first);
                if (it != prev_batch_sz.end()) st = it->second;
                auto& bv = kv.second;
                for (size_t i = st; i < bv.size(); i++) {
                    bv[i].r *= cmr; bv[i].g *= cmg; bv[i].b *= cmb;
                    bv[i].overlay_r = ovr;
                }
            }
            for (size_t i = solid_start; i < solid_verts.size(); i++) {
                solid_verts[i].r *= cmr; solid_verts[i].g *= cmg; solid_verts[i].b *= cmb;
                solid_verts[i].overlay_r = ovr;
            }
        };

        auto& name_tags = m_name_tags;
        name_tags.clear();
        const float PI = 3.14159265f;
        const float S = 1.0f / 16.0f;
#ifdef __ANDROID__
        const float max_ent_dist_sq = 64.0f * 64.0f;
#else
        const float max_ent_dist_sq = 128.0f * 128.0f;
#endif
        std::shared_lock<std::shared_mutex> world_rd_lock;
        if (world) world_rd_lock = std::shared_lock<std::shared_mutex>(world->mtx);

        for (const auto& ent : ents) {
            float ex = (float)ent.render_x;
            float ey = (float)ent.render_y;
            float ez = (float)ent.render_z;
            float dx = ex - cam_x, dy = ey - cam_y, dz = ez - cam_z;
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > max_ent_dist_sq) continue;
            if (frustum) {
                float hw = std::max(0.45f, ent.width * 0.75f);
                float eh = std::max(0.6f, ent.height + 0.35f);
                if (!frustum->is_box_visible(ex - hw, ey - 0.1f, ez - hw, ex + hw, ey + eh, ez + hw)) continue;
            }
            float dist = std::sqrt(d2);

            std::string ent_name;
            if (ent.type >= 0 && ent.type < (int)entity_type_names.size()) {
                ent_name = entity_type_names[ent.type];
            }
            if (ent_name == "marker" || ent_name == "interaction" || ent_name == "block_display" ||
                ent_name == "item_display" || ent_name == "text_display" || ent_name == "area_effect_cloud") continue;

            float elr = 1.0f, elg = 1.0f, elb = 1.0f;
            sample_ent_light(ex, ey + std::max(0.2f, ent.height * 0.5f), ez, elr, elg, elb);
            prev_batch_sz.clear();
            for (const auto& kv : batches) prev_batch_sz[kv.first] = kv.second.size();
            size_t solid_start = solid_verts.size();

            if (ent.is_item || ent_name == "item") {
                emit_ground_shadow(ent, ex, ey, ez);

                // Exact Vanilla 26.2 ItemEntityRenderer bobbing & spin
                uint32_t h = (uint32_t)ent.id * 2654435761u;
                float bob_off = (float)(h & 0xFFFFu) / 65536.0f * 2.0f * PI;
                float bob = std::sin(ent.age * 2.0f + bob_off) * 0.1f + 0.1f;
                float angle = ent.age * 1.0f + bob_off;

                int iid = ent.item.id;
                int cnt = std::max(1, ent.item.count);
                // Vanilla ItemClusterRenderState copy count: 1 / 2..16 / 17..32 / 33..48 / 49..64
                int copies = (cnt <= 1) ? 1 : (cnt <= 16 ? 2 : (cnt <= 32 ? 3 : (cnt <= 48 ? 4 : 5)));
                uint32_t seed = 187u + (uint32_t)iid * 31u;
                auto next_f = [&]() -> float {
                    seed = seed * 1664525u + 1013904223u;
                    return (float)(seed & 0x00FFFFFFu) / 16777216.0f;
                };
                std::string iname = (iid > 0 && iid < (int)item_names.size()) ? item_names[iid] : "";

                // 1. Dropped Shield (3D plate + handle)
                if (iname == "shield") {
                    MobTex sht = get_shield_tex();
                    if (sht.id != 0) {
                        PoseMat4 base = PoseMat4::translate(ex, ey + 0.25f + bob, ez);
                        base = PoseMat4::mul(base, PoseMat4::rot_y(angle));
                        PoseMat4 M = PoseMat4::mul(base, PoseMat4::scale(0.25f, 0.25f, 0.25f));
                        emit_shield_3d(batches[sht.id], M, 1.0f, 1.0f, 1.0f, 1.08f);
                        tint_since_prev(solid_start, elr, elg, elb);
                        continue;
                    }
                }

                // 2. Dropped Compass (double-sided rotating quad)
                if (iname == "compass") {
                    MobTex ct = get_tex("__item_compass");
                    if (ct.id != 0) {
                        PoseMat4 base = PoseMat4::translate(ex, ey + 0.25f + bob, ez);
                        base = PoseMat4::mul(base, PoseMat4::rot_y(angle));
                        float z_step = 0.046875f;
                        float z_start = -0.5f * (float)(copies - 1) * z_step;
                        auto& cv = batches[ct.id];
                        for (int c = 0; c < copies; c++) {
                            float ox = (c == 0) ? 0.0f : (next_f() * 2.0f - 1.0f) * 0.075f;
                            float oy = (c == 0) ? 0.0f : (next_f() * 2.0f - 1.0f) * 0.075f;
                            float oz = z_start + (float)c * z_step;
                            PoseMat4 M = PoseMat4::mul(base, PoseMat4::translate(ox, oy, oz));
                            M = PoseMat4::mul(M, PoseMat4::scale(0.50f, 0.50f, 0.50f));
                            const float zf = 0.015625f, zb = -0.015625f;
                            PartCoord p0 = M.transform_point( 0.5f, -0.5f, zf), p1 = M.transform_point(-0.5f, -0.5f, zf);
                            PartCoord p2 = M.transform_point(-0.5f,  0.5f, zf), p3 = M.transform_point( 0.5f,  0.5f, zf);
                            PartCoord wn = M.transform_dir(0.0f, 0.0f, 1.0f);
                            float sh = vanilla_item_shade(wn.x, wn.y, wn.z);
                            cv.push_back({ p0.x, p0.y, p0.z, 0.0f, 1.0f, sh, sh, sh, 1.0f });
                            cv.push_back({ p1.x, p1.y, p1.z, 1.0f, 1.0f, sh, sh, sh, 1.0f });
                            cv.push_back({ p2.x, p2.y, p2.z, 1.0f, 0.0f, sh, sh, sh, 1.0f });
                            cv.push_back({ p0.x, p0.y, p0.z, 0.0f, 1.0f, sh, sh, sh, 1.0f });
                            cv.push_back({ p2.x, p2.y, p2.z, 1.0f, 0.0f, sh, sh, sh, 1.0f });
                            cv.push_back({ p3.x, p3.y, p3.z, 0.0f, 0.0f, sh, sh, sh, 1.0f });
                            PartCoord b0 = M.transform_point(-0.5f,  0.5f, zb), b1 = M.transform_point( 0.5f,  0.5f, zb);
                            PartCoord b2 = M.transform_point( 0.5f, -0.5f, zb), b3 = M.transform_point(-0.5f, -0.5f, zb);
                            PartCoord bn = M.transform_dir(0.0f, 0.0f, -1.0f);
                            float shb = vanilla_item_shade(bn.x, bn.y, bn.z);
                            cv.push_back({ b0.x, b0.y, b0.z, 1.0f, 0.0f, shb, shb, shb, 1.0f });
                            cv.push_back({ b1.x, b1.y, b1.z, 0.0f, 0.0f, shb, shb, shb, 1.0f });
                            cv.push_back({ b2.x, b2.y, b2.z, 0.0f, 1.0f, shb, shb, shb, 1.0f });
                            cv.push_back({ b0.x, b0.y, b0.z, 1.0f, 0.0f, shb, shb, shb, 1.0f });
                            cv.push_back({ b2.x, b2.y, b2.z, 0.0f, 1.0f, shb, shb, shb, 1.0f });
                            cv.push_back({ b3.x, b3.y, b3.z, 1.0f, 1.0f, shb, shb, shb, 1.0f });
                        }
                        tint_since_prev(solid_start, elr, elg, elb);
                        continue;
                    }
                }

                // 3. 3D Block items (Vanilla block.json ground translation [0,3,0] -> y+0.25, scale 0.25, 3D cluster offsets)
                uint16_t bst = (atlas_tex != 0) ? resolve_item_block_state(iid, bd, item_to_state, item_names) : 0;
                const Model* bm = (bst > 0) ? bd.model_of(bst) : nullptr;
                if (bm && !bm->quads.empty()) {
                    PoseMat4 base = PoseMat4::translate(ex, ey + 0.25f + bob, ez);
                    base = PoseMat4::mul(base, PoseMat4::rot_y(angle));
                    for (int c = 0; c < copies; c++) {
                        float ox = (c == 0) ? 0.0f : (next_f() * 2.0f - 1.0f) * 0.085f;
                        float oy = (c == 0) ? 0.0f : (next_f() * 2.0f - 1.0f) * 0.065f;
                        float oz = (c == 0) ? 0.0f : (next_f() * 2.0f - 1.0f) * 0.085f;
                        PoseMat4 M = PoseMat4::mul(base, PoseMat4::translate(ox, oy, oz));
                        M = PoseMat4::mul(M, PoseMat4::scale(0.25f, 0.25f, 0.25f));
                        emit_block_quads_transformed(batches[atlas_tex], bm, M, true);
                    }
                    tint_since_prev(solid_start, elr, elg, elb);
                    continue;
                }

                // 4. 2D Extruded items (Vanilla generated.json ground scale 0.50, Z-layer cluster stacking)
                if (atlas_tex && iid > 0 && iid < (int)item_uvs.size()) {
                    const auto& uv = item_uvs[iid];
                    if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
                        const auto& quads = get_extruded_item(iid, uv, bd);
                        if (!quads.empty()) {
                            PoseMat4 base = PoseMat4::translate(ex, ey + 0.25f + bob, ez);
                            base = PoseMat4::mul(base, PoseMat4::rot_y(angle));
                            float z_step = 0.03125f;
                            float z_start = -0.5f * (float)(copies - 1) * z_step;
                            for (int c = 0; c < copies; c++) {
                                float ox = (c == 0) ? 0.0f : (next_f() * 2.0f - 1.0f) * 0.025f;
                                float oy = (c == 0) ? 0.0f : (next_f() * 2.0f - 1.0f) * 0.025f;
                                float oz = z_start + (float)c * z_step;
                                PoseMat4 M = PoseMat4::mul(base, PoseMat4::translate(ox, oy, oz));
                                M = PoseMat4::mul(M, PoseMat4::scale(0.50f, 0.50f, 0.50f));
                                emit_extruded_item_transformed(batches[atlas_tex], quads, M, 1.0f, true);
                            }
                            tint_since_prev(solid_start, elr, elg, elb);
                            continue;
                        }
                    }
                }
                add_box_solid(solid_verts, ex - 0.125f, ey + 0.125f + bob, ez - 0.125f, ex + 0.125f, ey + 0.375f + bob, ez + 0.125f, 0.95f, 0.85f, 0.25f);
                tint_since_prev(solid_start, elr, elg, elb);
                continue;
            }

            float body_rad = (ent.body_yaw + 180.0f) * (PI / 180.0f);
            float hr = 1.0f, hg = 1.0f, hb = hg;
            float tag_height = 2.0f;
            std::vector<EntityVertex>* item_batch = (atlas_tex != 0) ? &batches[atlas_tex] : nullptr;

            // 1. Humanoids & Player-like Mobs
            if (ent.is_player || ent_name == "player" || ent_name == "mannequin") {
                MobTex mt = get_tex("steve");
                if (skin_mgr && !ent.skin_url.empty()) {
                    GLuint sid = 0; float sw = 64.0f, sh = 64.0f;
                    if (skin_mgr->get_skin(ent.skin_url, sid, sw, sh)) {
                        mt.id = sid;
                        mt.w = sw;
                        mt.h = sh;
                        mt.has_left_arm = (sh >= sw);
                        mt.has_left_leg = (sh >= sw);
                    }
                }
                std::vector<EntityVertex>& mv = batches[mt.id];
                render_humanoid(mv, ent, mt, false, false, 1.0f, ent.is_slim, true,
                                atlas_tex, &item_uvs, &bd, &item_to_state, &item_names, item_batch, &solid_verts, &batches);
                tag_height = 2.05f;
            } else if (ent_name == "armor_stand") {
                MobTex mt = get_tex("armor_stand", "steve");
                std::vector<EntityVertex>& mv = batches[mt.id];
                render_armor_stand(mv, ent, mt, &item_names, &batches);
                tag_height = 2.05f;
            } else if (ent_name == "zombie" || ent_name == "drowned" || ent_name == "husk" ||
                       ent_name == "giant" || ent_name == "piglin" || ent_name == "piglin_brute" ||
                       ent_name == "zombified_piglin") {
                std::string tk = ent_name;
                if (tk == "giant") tk = "zombie";
                else if (tk == "piglin_brute") tk = "piglin";
                MobTex mt = get_tex(tk, "zombie");
                float sc = (ent_name == "giant") ? 4.0f : 1.0f;
                bool raised = (ent_name == "zombie" || ent_name == "drowned" || ent_name == "husk" || ent_name == "giant" || ent_name == "zombified_piglin");
                std::vector<EntityVertex>& mv = batches[mt.id];
                render_humanoid(mv, ent, mt, false, raised, sc, false, false,
                                atlas_tex, &item_uvs, &bd, &item_to_state, &item_names, item_batch, &solid_verts, &batches);
                tag_height = 2.1f * sc;
            } else if (ent_name == "skeleton" || ent_name == "stray" || ent_name == "wither_skeleton" ||
                       ent_name == "bogged" || ent_name == "parched") {
                MobTex mt = get_tex(ent_name, "skeleton");
                float sc = (ent_name == "wither_skeleton") ? 1.2f : 1.0f;
                std::vector<EntityVertex>& mv = batches[mt.id];
                render_humanoid(mv, ent, mt, true, false, sc, false, false,
                                atlas_tex, &item_uvs, &bd, &item_to_state, &item_names, item_batch, &solid_verts, &batches);
                tag_height = 2.15f * sc;
            } else if (ent_name == "enderman") {
                MobTex mt = get_tex("enderman", "zombie");
                MobTex emt = get_tex("__enderman_eyes");
                std::vector<EntityVertex>* eye_b = (emt.id != 0) ? &batches[emt.id] : nullptr;
                render_enderman(batches[mt.id], eye_b, ent, mt);
                if (eye_b) prev_batch_sz[emt.id] = eye_b->size();
                tag_height = 3.05f;
            } else if (ent_name == "villager" || ent_name == "wandering_trader" || ent_name == "zombie_villager" ||
                       ent_name == "pillager" || ent_name == "vindicator" || ent_name == "evoker" ||
                       ent_name == "illusioner" || ent_name == "witch") {
                std::string tk = ent_name;
                if (tk == "illusioner") tk = "evoker";
                MobTex mt = get_tex(tk, "villager");
                render_villager(batches[mt.id], ent, mt);
                tag_height = 2.15f;
            } else if (ent_name == "iron_golem") {
                MobTex mt = get_tex("iron_golem", "steve");
                render_iron_golem(batches[mt.id], ent, mt);
                tag_height = 2.9f;
            } else if (ent_name == "warden") {
                MobTex mt = get_tex("warden", "iron_golem");
                render_iron_golem(batches[mt.id], ent, mt);
                tag_height = 3.1f;
            } else if (ent_name == "snow_golem" || ent_name == "copper_golem" || ent_name == "creaking") {
                MobTex mt = get_tex(ent_name, "steve");
                render_humanoid(batches[mt.id], ent, mt, false, false, ent_name == "creaking" ? 1.35f : 0.9f);
                tag_height = ent_name == "creaking" ? 2.7f : 1.9f;
            // 2. Spiders & Creeper
            } else if (ent_name == "spider" || ent_name == "cave_spider") {
                MobTex mt = get_tex(ent_name, "spider");
                float sc = (ent_name == "cave_spider") ? 0.65f : 1.0f;
                render_spider(batches[mt.id], ent, mt, sc);
                tag_height = 1.15f;
            } else if (ent_name == "creeper") {
                MobTex mt = get_tex("creeper");
                render_creeper(batches[mt.id], ent, mt);
                tag_height = 1.95f;
            // 3. Quadrupeds with exact Vanilla UVs & sizes
            } else if (ent_name == "cow" || ent_name == "mooshroom") {
                MobTex mt = get_tex(ent_name, "cow");
                QuadrupedSpec cow{12, 18, 10, 18, 4,  8, 8, 6, 0, 0, 20, -10,  4, 12, 4, 0, 16, 4, -6, 7};
                render_quadruped_ex(batches[mt.id], ent, mt, cow);
                tag_height = 1.6f;
            } else if (ent_name == "pig") {
                MobTex mt = get_tex("pig");
                QuadrupedSpec pig{10, 16, 8, 28, 8,  8, 8, 8, 0, 0, 12, -8,  4, 6, 4, 0, 16, 3, -5, 7};
                render_quadruped_ex(batches[mt.id], ent, mt, pig);
                tag_height = 1.15f;
            } else if (ent_name == "sheep") {
                MobTex mt = get_tex("sheep");
                QuadrupedSpec sh{8, 16, 6, 28, 8,  6, 6, 8, 0, 0, 18, -8,  4, 12, 4, 0, 16, 3, -5, 7};
                render_quadruped_ex(batches[mt.id], ent, mt, sh);
                MobTex fur = get_tex("sheep_fur");
                if (fur.id != 0) {
                    // Exact Vanilla SheepFurModel inflated wool layer (body + head + upper legs)
                    float w1 = std::cos(ent.render_limb_swing * 0.6662f) * 1.4f * ent.render_limb_swing_amount;
                    auto& fv = batches[fur.id];
                    float body_cy = (12.0f + 6.0f * 0.5f) * S;
                    add_box_uv_part(fv, ex, ey, ez, body_rad, 0.0f, body_cy, 0.0f, 0.0f, 0.0f, 0.0f,
                                    (8.0f + 3.5f) * S, (16.0f + 3.5f) * S, (6.0f + 3.5f) * S, PI * 0.5f, 0.0f, 0.0f,
                                    28.0f, 8.0f, 8.0f, 16.0f, 6.0f, fur.w, fur.h, hr, hg, hb);
                    float head_ry = wrap_deg(ent.render_head_yaw - ent.body_yaw) * (PI / 180.0f);
                    float head_rx = -ent.render_pitch * (PI / 180.0f);
                    add_box_uv_part(fv, ex, ey, ez, body_rad, 0.0f, 18.0f * S, -8.0f * S, 0.0f, 0.0f, -2.0f * S,
                                    (6.0f + 1.2f) * S, (6.0f + 1.2f) * S, (6.0f + 1.2f) * S, head_rx, head_ry, 0.0f,
                                    0.0f, 0.0f, 6.0f, 6.0f, 6.0f, fur.w, fur.h, hr, hg, hb);
                    float lpiv = 12.0f * S;
                    add_box_uv_part(fv, ex, ey, ez, body_rad,  3.0f * S, lpiv, -5.0f * S, 0.0f, -3.0f * S, 0.0f, 5.0f * S, 7.0f * S, 5.0f * S,  w1, 0, 0, 0, 16, 4, 6, 4, fur.w, fur.h, hr, hg, hb);
                    add_box_uv_part(fv, ex, ey, ez, body_rad, -3.0f * S, lpiv, -5.0f * S, 0.0f, -3.0f * S, 0.0f, 5.0f * S, 7.0f * S, 5.0f * S, -w1, 0, 0, 0, 16, 4, 6, 4, fur.w, fur.h, hr, hg, hb);
                    add_box_uv_part(fv, ex, ey, ez, body_rad,  3.0f * S, lpiv,  7.0f * S, 0.0f, -3.0f * S, 0.0f, 5.0f * S, 7.0f * S, 5.0f * S, -w1, 0, 0, 0, 16, 4, 6, 4, fur.w, fur.h, hr, hg, hb);
                    add_box_uv_part(fv, ex, ey, ez, body_rad, -3.0f * S, lpiv,  7.0f * S, 0.0f, -3.0f * S, 0.0f, 5.0f * S, 7.0f * S, 5.0f * S,  w1, 0, 0, 0, 16, 4, 6, 4, fur.w, fur.h, hr, hg, hb);
                }
                tag_height = 1.5f;
            } else if (ent_name == "wolf") {
                MobTex mt = get_tex("wolf");
                QuadrupedSpec wf{6, 9, 6, 18, 14,  6, 6, 4, 0, 0, 11, -7,  2, 8, 2, 0, 18, 1.5f, -4, 4};
                render_quadruped_ex(batches[mt.id], ent, mt, wf);
                tag_height = 1.05f;
            } else if (ent_name == "fox") {
                MobTex mt = get_tex("fox");
                QuadrupedSpec fx{6, 11, 6, 24, 15,  8, 6, 6, 1, 5, 8, -7,  2, 6, 2, 4, 24, 2, -4, 4};
                render_quadruped_ex(batches[mt.id], ent, mt, fx);
                tag_height = 0.95f;
            } else if (ent_name == "cat" || ent_name == "ocelot") {
                MobTex mt = get_tex(ent_name, "cat");
                QuadrupedSpec ct{4, 16, 6, 20, 0,  5, 4, 5, 0, 0, 10, -9,  2, 6, 2, 8, 13, 1.2f, -5, 6};
                render_quadruped_ex(batches[mt.id], ent, mt, ct);
                tag_height = 0.95f;
            } else if (ent_name == "horse" || ent_name == "zombie_horse" || ent_name == "skeleton_horse" ||
                       ent_name == "donkey" || ent_name == "mule") {
                MobTex mt = get_tex(ent_name, "horse");
                render_horse_family(batches[mt.id], ent, mt);
                tag_height = 1.85f;
            } else if (ent_name == "camel" || ent_name == "camel_husk" || ent_name == "llama" ||
                       ent_name == "trader_llama" || ent_name == "polar_bear" || ent_name == "panda" ||
                       ent_name == "goat" || ent_name == "hoglin" || ent_name == "zoglin" ||
                       ent_name == "ravager" || ent_name == "sniffer") {
                std::string tk = ent_name;
                if (tk == "camel_husk") tk = "camel";
                else if (tk == "trader_llama") tk = "llama";
                else if (tk == "zoglin") tk = "hoglin";
                MobTex mt = get_tex(tk, "cow");
                if (ent_name == "polar_bear" || ent_name == "panda") {
                    QuadrupedSpec br{14, 18, 12, 0, 19,  8, 8, 7, 0, 0, 18, -11,  4, 10, 4, 0, 16, 4, -6, 7};
                    render_quadruped_ex(batches[mt.id], ent, mt, br, ent_name == "polar_bear" ? 1.15f : 1.0f);
                } else {
                    render_horse_family(batches[mt.id], ent, mt);
                }
                tag_height = (ent_name == "camel" || ent_name == "camel_husk" || ent_name == "ravager") ? 2.4f : 1.75f;
            } else if (ent_name == "rabbit" || ent_name == "turtle" || ent_name == "axolotl" ||
                       ent_name == "armadillo" || ent_name == "frog" || ent_name == "strider") {
                MobTex mt = get_tex(ent_name, "fox");
                float w1 = std::cos(ent.render_limb_swing * 0.6662f) * 1.1f * ent.render_limb_swing_amount;
                float u0 = 0.0f, v0 = 0.0f;
                float bw = 8.0f, bh = 5.0f, bd = 8.0f;
                if (ent_name == "axolotl") { u0 = 0; v0 = 0; bw = 8; bh = 4; bd = 8; }
                else if (ent_name == "strider") { bw = 12; bh = 12; bd = 12; }
                float bcy = (ent_name == "strider" ? 14.0f : 5.0f) * S;
                float leg_piv_y = (ent_name == "strider") ? 14.0f * S : 4.0f * S;
                float leg_off_y = -leg_piv_y * 0.5f;
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, bcy, 0.0f, 0.0f, 0.0f, 0.0f,
                                bw * S, bh * S, bd * S, 0.0f, 0.0f, 0.0f, u0, v0, bw, bh, bd, mt.w, mt.h, hr, hg, hb);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 3.0f * S, leg_piv_y, -2.5f * S, 0.0f, leg_off_y, 0.0f,
                                3.0f * S, leg_piv_y, 3.0f * S, w1, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 4.0f, 3.0f, mt.w, mt.h, hr, hg, hb);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, -3.0f * S, leg_piv_y, -2.5f * S, 0.0f, leg_off_y, 0.0f,
                                3.0f * S, leg_piv_y, 3.0f * S, -w1, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 4.0f, 3.0f, mt.w, mt.h, hr, hg, hb);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 3.0f * S, leg_piv_y, 2.5f * S, 0.0f, leg_off_y, 0.0f,
                                3.0f * S, leg_piv_y, 3.0f * S, -w1, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 4.0f, 3.0f, mt.w, mt.h, hr, hg, hb);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, -3.0f * S, leg_piv_y, 2.5f * S, 0.0f, leg_off_y, 0.0f,
                                3.0f * S, leg_piv_y, 3.0f * S, w1, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 4.0f, 3.0f, mt.w, mt.h, hr, hg, hb);
                tag_height = (ent_name == "strider") ? 1.85f : 0.85f;
            // 4. Birds
            } else if (ent_name == "chicken" || ent_name == "parrot") {
                MobTex mt = get_tex(ent_name, "chicken");
                render_chicken(batches[mt.id], ent, mt);
                tag_height = 0.95f;
            // 5. Slimes & Cube Mobs
            } else if (ent_name == "slime" || ent_name == "magma_cube") {
                MobTex mt = get_tex(ent_name, "slime");
                float sz = (ent.width > 0.25f) ? ent.width : 1.0f;
                float sq = 1.0f + 0.08f * std::sin(ent.age * 4.0f);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, sz * 0.5f / sq, 0.0f, 0.0f, 0.0f, 0.0f,
                                sz * sq * 0.72f, sz / sq * 0.72f, sz * sq * 0.72f, 0.0f, 0.0f, 0.0f,
                                0.0f, 16.0f, 6.0f, 6.0f, 6.0f, mt.w, mt.h, hr, hg, hb, 1.0f);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, sz * 0.5f / sq, 0.0f, 0.0f, 0.0f, 0.0f,
                                sz * sq, sz / sq, sz * sq, 0.0f, 0.0f, 0.0f,
                                0.0f, 0.0f, 8.0f, 8.0f, 8.0f, mt.w, mt.h, hr, hg, hb, 0.82f);
                tag_height = sz + 0.35f;
            // 6. Flying Mobs (Phantom, Bee, Bat, Allay, Vex, Blaze, Ghast, Breeze)
            } else if (ent_name == "phantom") {
                MobTex mt = get_tex("phantom");
                MobTex emt = get_tex("__phantom_eyes");
                std::vector<EntityVertex>* eye_b = (emt.id != 0) ? &batches[emt.id] : nullptr;
                render_phantom(batches[mt.id], eye_b, ent, mt, emt, hr, hg, hb);
                // Keep glowing phantom eyes fullbright by excluding them from tint_since_prev
                if (eye_b) prev_batch_sz[emt.id] = eye_b->size();
                tag_height = 0.85f;
            } else if (ent_name == "bat" || ent_name == "bee" ||
                       ent_name == "allay" || ent_name == "vex" || ent_name == "breeze") {
                MobTex mt = get_tex(ent_name, "bee");
                float flap = std::sin(ent.age * 16.0f) * 0.75f;
                float bob = std::sin(ent.age * 3.5f) * 0.08f;
                add_box_uv_part(batches[mt.id], ex, ey + bob, ez, body_rad, 0.0f, 0.45f, 0.0f, 0.0f, 0.0f, 0.0f,
                                0.45f, 0.45f, 0.65f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 7.0f, 7.0f, 10.0f, mt.w, mt.h, hr, hg, hb);
                add_box_uv_part(batches[mt.id], ex, ey + bob, ez, body_rad, 0.25f, 0.65f, 0.0f, 0.22f, 0.0f, 0.0f,
                                0.45f, 0.04f, 0.35f, 0.0f, 0.0f, flap, 0.0f, 18.0f, 9.0f, 1.0f, 6.0f, mt.w, mt.h, hr, hg, hb);
                add_box_uv_part(batches[mt.id], ex, ey + bob, ez, body_rad, -0.25f, 0.65f, 0.0f, -0.22f, 0.0f, 0.0f,
                                0.45f, 0.04f, 0.35f, 0.0f, 0.0f, -flap, 0.0f, 18.0f, 9.0f, 1.0f, 6.0f, mt.w, mt.h, hr, hg, hb);
                tag_height = 1.0f;
            } else if (ent_name == "blaze") {
                MobTex mt = get_tex("blaze");
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, 1.35f, 0.0f, 0.0f, 0.0f, 0.0f,
                                0.5f, 0.5f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 8.0f, 8.0f, 8.0f, mt.w, mt.h, hr, hg, hb);
                for (int i = 0; i < 8; i++) {
                    float a = ent.age * 2.2f + (float)i * (PI * 0.25f);
                    float r_off = (i < 4) ? 0.55f : 0.38f;
                    float y_off = (i < 4) ? 0.9f : 0.45f;
                    add_box_uv_part(batches[mt.id], ex + std::cos(a) * r_off, ey + y_off + 0.1f * std::sin(ent.age * 3.0f + i),
                                    ez + std::sin(a) * r_off, a, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                    0.12f, 0.5f, 0.12f, 0.0f, 0.0f, 0.0f, 0.0f, 16.0f, 2.0f, 8.0f, 2.0f, mt.w, mt.h, hr, hg, hb);
                }
                tag_height = 2.0f;
            } else if (ent_name == "ghast" || ent_name == "happy_ghast") {
                MobTex mt = get_tex(ent_name, "ghast");
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f,
                                4.0f, 4.0f, 4.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 16.0f, 16.0f, 16.0f, mt.w, mt.h, hr, hg, hb);
                for (int i = 0; i < 6; i++) {
                    float tx = (-1.2f + (float)(i % 3) * 1.2f);
                    float tz = (i < 3) ? -1.0f : 1.0f;
                    float sway = std::sin(ent.age * 2.0f + (float)i) * 0.25f;
                    add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, tx, 0.5f, tz, 0.0f, -0.6f, 0.0f,
                                    0.28f, 1.4f, 0.28f, sway, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f, 9.0f, 2.0f, mt.w, mt.h, hr, hg, hb);
                }
                tag_height = 4.6f;
            // 7. Aquatic Mobs (Squid, Fish, Dolphin, Guardian, Tadpole, Nautilus)
            } else if (ent_name == "squid" || ent_name == "glow_squid") {
                MobTex mt = get_tex(ent_name, "squid");
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, 0.65f, 0.0f, 0.0f, 0.0f, 0.0f,
                                0.75f, 1.0f, 0.75f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 12.0f, 16.0f, 12.0f, mt.w, mt.h, hr, hg, hb);
                for (int i = 0; i < 8; i++) {
                    float a = (float)i * (PI * 0.25f);
                    float swing = 0.35f + 0.3f * std::sin(ent.age * 3.0f);
                    add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, std::cos(a) * 0.25f, 0.15f, std::sin(a) * 0.25f,
                                    0.0f, -0.35f, 0.0f, 0.12f, 0.7f, 0.12f, swing * std::sin(a), 0.0f, -swing * std::cos(a),
                                    48.0f, 0.0f, 2.0f, 18.0f, 2.0f, mt.w, mt.h, hr, hg, hb);
                }
                tag_height = 1.2f;
            } else if (ent_name == "cod" || ent_name == "salmon" || ent_name == "tropical_fish" ||
                       ent_name == "pufferfish" || ent_name == "dolphin" || ent_name == "tadpole" ||
                       ent_name == "guardian" || ent_name == "elder_guardian" ||
                       ent_name == "nautilus" || ent_name == "zombie_nautilus") {
                std::string tk = ent_name;
                if (tk == "elder_guardian") tk = "guardian";
                else if (tk.find("nautilus") != std::string::npos) tk = "turtle";
                MobTex mt = get_tex(tk, "cod");
                float tail_ry = std::sin(ent.age * 7.0f) * 0.35f;
                float sz = (ent_name == "dolphin") ? 0.9f : ((ent_name.find("guardian") != std::string::npos) ? 1.0f : 0.45f);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, sz * 0.5f, 0.0f, 0.0f, 0.0f, 0.0f,
                                sz * 0.6f, sz * 0.6f, sz * 1.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4.0f, 4.0f, 7.0f, mt.w, mt.h, hr, hg, hb);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, sz * 0.5f, sz * 0.55f, 0.0f, 0.0f, sz * 0.25f,
                                sz * 0.2f, sz * 0.5f, sz * 0.45f, 0.0f, tail_ry, 0.0f, 0.0f, 0.0f, 2.0f, 4.0f, 4.0f, mt.w, mt.h, hr, hg, hb);
                tag_height = sz + 0.4f;
            // 8. Boats, Rafts & Minecarts
            } else if (ent_name.find("_boat") != std::string::npos || ent_name.find("_raft") != std::string::npos) {
                MobTex mt = get_tex("boat");
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, 0.22f, 0.0f, 0.0f, 0.0f, 0.0f,
                                1.35f, 0.45f, 1.8f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 28.0f, 16.0f, 6.0f, mt.w, mt.h, hr, hg, hb);
                tag_height = 0.9f;
            } else if (ent_name.find("minecart") != std::string::npos) {
                MobTex mt = get_tex("minecart");
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, 0.35f, 0.0f, 0.0f, 0.0f, 0.0f,
                                0.98f, 0.65f, 1.25f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 20.0f, 16.0f, 8.0f, mt.w, mt.h, hr, hg, hb);
                tag_height = 1.0f;
            // 9. Experience Orb / Projectiles / Miscellaneous Vehicles & Living Mobs
            } else if (ent_name == "experience_orb") {
                MobTex xt = get_tex("__xp_orb");
                if (xt.id != 0) {
                    int idx = ent.id & 7;
                    float col = (float)(idx % 4), row = (float)(idx / 4);
                    float u1 = col * 0.25f, v1 = row * 0.25f, u2 = u1 + 0.25f, v2 = v1 + 0.25f;
                    float t = ent.age * 4.5f + (float)(ent.id % 13);
                    float pr = (std::sin(t) + 1.0f) * 0.5f;
                    float pg = 1.0f;
                    float pb = (std::sin(t + 4.18879f) + 1.0f) * 0.12f;
                    add_billboard_quad(batches[xt.id], ex, ey + 0.16f, ez,
                                       cam_rx, cam_ry, cam_rz, cam_ux, cam_uy, cam_uz,
                                       0.16f, 0.16f, u1, v1, u2, v2, pr, pg, pb, 0.96f);
                } else {
                    float pulse = 0.55f + 0.45f * std::sin(ent.age * 5.0f);
                    add_box_solid(solid_verts, ex - 0.14f, ey + 0.05f, ez - 0.14f, ex + 0.14f, ey + 0.33f, ez + 0.14f, 0.3f * pulse, 0.95f, 0.2f);
                }
                tag_height = 0.0f;
                continue;
            } else if (ent_name == "arrow" || ent_name == "spectral_arrow" || ent_name == "trident") {
                const float DEG = PI / 180.0f;
                float yr = ent.render_yaw * DEG;
                float pr = ent.render_pitch * DEG;
                float cp = std::cos(pr);
                float afx = std::sin(yr) * cp;
                float afy = std::sin(pr);
                float afz = std::cos(yr) * cp;
                render_arrow_geometry(solid_verts, ex, ey, ez, afx, afy, afz,
                                      ent_name == "spectral_arrow", ent_name == "trident");
                tag_height = 0.0f;
            } else if (ent_name == "wind_charge" || ent_name == "breeze_wind_charge") {
                bool drew = false;
                auto iit = m_item_name_to_id.find("wind_charge");
                if (atlas_tex != 0 && iit != m_item_name_to_id.end() && iit->second > 0 && iit->second < (int)item_uvs.size()) {
                    const auto& uv = item_uvs[iit->second];
                    if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
                        add_billboard_quad(batches[atlas_tex], ex, ey + 0.16f, ez,
                                           cam_rx, cam_ry, cam_rz, cam_ux, cam_uy, cam_uz,
                                           0.22f, 0.22f, uv.u1, uv.v1, uv.u2, uv.v2,
                                           0.95f, 0.98f, 1.0f, 0.98f, ent.age * 9.0f);
                        drew = true;
                    }
                }
                MobTex wt = get_tex("__wind_charge");
                if (wt.id != 0) {
                    float u_off = std::fmod(ent.age * 1.8f, 1.0f);
                    float u1 = std::min(0.5f, u_off * 0.5f), u2 = u1 + 0.5f;
                    add_billboard_quad(batches[wt.id], ex, ey + 0.16f, ez,
                                       cam_rx, cam_ry, cam_rz, cam_ux, cam_uy, cam_uz,
                                       0.25f, 0.25f, u1, 0.0f, u2, 1.0f,
                                       0.88f, 0.95f, 1.0f, 0.65f, -ent.age * 6.0f);
                    drew = true;
                }
                if (!drew) {
                    add_box_solid(solid_verts, ex - 0.16f, ey, ez - 0.16f, ex + 0.16f, ey + 0.32f, ez + 0.16f, 0.75f, 0.9f, 1.0f);
                }
                tag_height = 0.0f;
                continue;
            } else if (ent_name == "snowball" || ent_name == "egg" || ent_name == "ender_pearl" ||
                       ent_name == "fireball" || ent_name == "small_fireball" ||
                       ent_name == "experience_bottle" || ent_name == "splash_potion" ||
                       ent_name == "lingering_potion" || ent_name == "eye_of_ender") {
                std::string spr_name = ent_name;
                bool fullbright_p = false;
                float hs = 0.20f;
                if (ent_name == "fireball") { spr_name = "fire_charge"; fullbright_p = true; hs = 0.45f; }
                else if (ent_name == "small_fireball") { spr_name = "fire_charge"; fullbright_p = true; hs = 0.20f; }
                else if (ent_name == "eye_of_ender") { spr_name = "ender_eye"; fullbright_p = true; }
                auto iit = m_item_name_to_id.find(spr_name);
                if (atlas_tex != 0 && iit != m_item_name_to_id.end() && iit->second > 0 && iit->second < (int)item_uvs.size()) {
                    const auto& uv = item_uvs[iit->second];
                    if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
                        add_billboard_quad(batches[atlas_tex], ex, ey + hs * 0.75f, ez,
                                           cam_rx, cam_ry, cam_rz, cam_ux, cam_uy, cam_uz,
                                           hs, hs, uv.u1, uv.v1, uv.u2, uv.v2, 1.0f, 1.0f, 1.0f, 1.0f);
                        if (!fullbright_p) tint_since_prev(solid_start, elr, elg, elb);
                        tag_height = 0.0f;
                        continue;
                    }
                }
                add_box_solid(solid_verts, ex - 0.16f, ey, ez - 0.16f, ex + 0.16f, ey + 0.32f, ez + 0.16f, 0.9f, 0.9f, 0.9f);
                tag_height = 0.0f;
            } else if (ent_name == "wither_skull") {
                add_box_solid(solid_verts, ex - 0.16f, ey, ez - 0.16f, ex + 0.16f, ey + 0.32f, ez + 0.16f, 0.2f, 0.2f, 0.25f);
                tag_height = 0.0f;
            } else if (ent_name == "item_frame" || ent_name == "glow_item_frame") {
                bool is_glow = (ent_name == "glow_item_frame");
                int dir = ent.data; // 0=DOWN, 1=UP, 2=NORTH, 3=SOUTH, 4=WEST, 5=EAST
                PoseMat4 F = PoseMat4::translate(ex, ey, ez);
                if (dir == 0) F = PoseMat4::mul(F, PoseMat4::rot_x(PI * 0.5f));       // faces -Y
                else if (dir == 1) F = PoseMat4::mul(F, PoseMat4::rot_x(-PI * 0.5f)); // faces +Y
                else if (dir == 2) F = PoseMat4::mul(F, PoseMat4::rot_y(PI));         // faces -Z
                else if (dir == 4) F = PoseMat4::mul(F, PoseMat4::rot_y(-PI * 0.5f)); // faces -X
                else if (dir == 5) F = PoseMat4::mul(F, PoseMat4::rot_y(PI * 0.5f));  // faces +X
                // dir == 3 (SOUTH, +Z) is identity

                MobTex wt = get_tex("__frame_wood");
                MobTex bt = get_tex(is_glow ? "__glow_frame_bg" : "__frame_bg");
                float hw = 0.375f, iw = 0.3125f, t = 0.03125f;
                if (bt.id != 0) {
                    add_textured_box_mat(batches[bt.id], F, -iw, -iw, -t, iw, iw, 0.004f,
                                         3.0f / 16.0f, 3.0f / 16.0f, 13.0f / 16.0f, 13.0f / 16.0f);
                } else {
                    add_textured_box_mat(solid_verts, F, -iw, -iw, -t, iw, iw, 0.004f, 0, 0, 1, 1,
                                         is_glow ? 0.65f : 0.45f, is_glow ? 0.50f : 0.28f, is_glow ? 0.28f : 0.16f);
                }
                if (wt.id != 0) {
                    auto& wb = batches[wt.id];
                    add_textured_box_mat(wb, F, -hw,  iw, -t,  hw,  hw, t, 0, 0, 1, 1.0f / 16.0f); // top rail
                    add_textured_box_mat(wb, F, -hw, -hw, -t,  hw, -iw, t, 0, 0, 1, 1.0f / 16.0f); // bottom rail
                    add_textured_box_mat(wb, F, -hw, -iw, -t, -iw,  iw, t, 0, 0, 1.0f / 16.0f, 1); // left rail
                    add_textured_box_mat(wb, F,  iw, -iw, -t,  hw,  iw, t, 0, 0, 1.0f / 16.0f, 1); // right rail
                } else {
                    float fr = is_glow ? 0.88f : 0.56f, fg = is_glow ? 0.72f : 0.39f, fb = is_glow ? 0.36f : 0.22f;
                    add_textured_box_mat(solid_verts, F, -hw, -hw, -t, hw, hw, t, 0, 0, 1, 1, fr, fg, fb);
                }
                // Render held item inside frame!
                if (ent.item.id > 0 && ent.item.count > 0 && atlas_tex != 0) {
                    const float DEG = PI / 180.0f;
                    PoseMat4 IM = PoseMat4::mul(F, PoseMat4::translate(0.0f, 0.0f, 0.036f));
                    IM = PoseMat4::mul(IM, PoseMat4::rot_z(-(float)(ent.item_frame_rotation & 7) * 45.0f * DEG));
                    uint16_t bst = resolve_item_block_state(ent.item.id, bd, item_to_state, item_names);
                    const Model* bm = (bst > 0) ? bd.model_of(bst) : nullptr;
                    if (bm && !bm->quads.empty()) {
                        IM = PoseMat4::mul(IM, PoseMat4::scale(0.28f, 0.28f, 0.28f));
                        emit_block_quads_transformed(batches[atlas_tex], bm, IM, true);
                    } else if (ent.item.id < (int)item_uvs.size()) {
                        const auto& uv = item_uvs[ent.item.id];
                        if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
                            const auto& quads = get_extruded_item(ent.item.id, uv, bd);
                            if (!quads.empty()) {
                                IM = PoseMat4::mul(IM, PoseMat4::scale(0.50f, 0.50f, 0.50f));
                                emit_extruded_item_transformed(batches[atlas_tex], quads, IM, 1.0f, true);
                            }
                        }
                    }
                }
                if (!is_glow) tint_since_prev(solid_start, elr, elg, elb);
                tag_height = 0.0f;
                continue;
            } else if (ent_name == "ender_dragon") {
                MobTex mt = get_tex("ender_dragon", "wither");
                MobTex emt = get_tex("__ender_dragon_eyes");
                std::vector<EntityVertex>* eye_b = (emt.id != 0) ? &batches[emt.id] : nullptr;
                render_ender_dragon(batches[mt.id], eye_b, ent, mt);
                if (eye_b) prev_batch_sz[emt.id] = eye_b->size();
                tag_height = 5.5f;
            } else if (ent_name == "end_crystal") {
                MobTex mt = get_tex("end_crystal");
                if (mt.id != 0) {
                    render_end_crystal(batches[mt.id], ent, mt);
                    prev_batch_sz[mt.id] = batches[mt.id].size(); // Keep crystal glowing vividly in dark End!
                } else {
                    add_box_solid(solid_verts, ex - 0.5f, ey + 0.5f, ez - 0.5f, ex + 0.5f, ey + 1.5f, ez + 0.5f, 0.95f, 0.3f, 0.95f);
                }
                tag_height = 0.0f;
            } else if (ent_name == "wither" || ent_name == "endermite" ||
                       ent_name == "silverfish" || ent_name == "shulker") {
                MobTex mt = get_tex(ent_name, "spider");
                float sz = (ent_name == "wither") ? 1.8f : ((ent_name == "shulker") ? 1.0f : 0.4f);
                add_box_uv_part(batches[mt.id], ex, ey, ez, body_rad, 0.0f, sz * 0.5f, 0.0f, 0.0f, 0.0f, 0.0f,
                                sz, sz, sz, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 8.0f, 8.0f, 8.0f, mt.w, mt.h, hr, hg, hb);
                tag_height = sz + 0.5f;
            } else {
                // Styled visible fallback for any remaining entity type (tnt, falling_block, firework, display, etc.)
                float half_w = (ent.width > 0.05f && ent.width < 3.0f) ? ent.width * 0.5f : 0.4f;
                float h = (ent.height > 0.05f && ent.height < 5.0f) ? ent.height : 1.0f;
                float cr = 0.85f, cg = 0.75f, cb = 0.65f;
                if (ent_name == "tnt") { cr = 0.9f; cg = 0.25f; cb = 0.2f; }
                else if (ent_name == "end_crystal") { cr = 0.95f; cg = 0.3f; cb = 0.95f; }
                add_box_solid(solid_verts, ex - half_w, ey, ez - half_w, ex + half_w, ey + h, ez + half_w, cr * hr, cg * hg, cb * hb);
                tag_height = h + 0.25f;
            }

            // Exact Vanilla 26.2 LivingEntityRenderer.setupRotations() 90-degree sideways death collapse
            if (ent.death_time > 0.0f) {
                float f = std::min(1.0f, std::sqrt(std::max(0.0f, ent.death_time * 1.6f)));
                float roll_ang = f * (PI * 0.5f);
                if (std::abs(roll_ang) > 1e-4f) {
                    float cr = std::cos(roll_ang), sr = std::sin(roll_ang);
                    float ax_x = std::sin(body_rad), ax_z = std::cos(body_rad);
                    auto rotate_verts = [&](std::vector<EntityVertex>& bv, size_t start) {
                        for (size_t i = start; i < bv.size(); i++) {
                            float px = bv[i].x - ex;
                            float py = bv[i].y - ey;
                            float pz = bv[i].z - ez;
                            // Right-handed Rodrigues rotation around horizontal unit axis (ax_x, 0, ax_z)
                            float dot = px * ax_x + pz * ax_z;
                            float cxp = -ax_z * py;
                            float cyp = ax_z * px - ax_x * pz;
                            float czp = ax_x * py;
                            bv[i].x = ex + px * cr + cxp * sr + ax_x * dot * (1.0f - cr);
                            bv[i].y = ey + py * cr + cyp * sr;
                            bv[i].z = ez + pz * cr + czp * sr + ax_z * dot * (1.0f - cr);
                        }
                    };
                    for (auto& kv : batches) {
                        size_t st = 0;
                        auto it = prev_batch_sz.find(kv.first);
                        if (it != prev_batch_sz.end()) st = it->second;
                        rotate_verts(kv.second, st);
                    }
                    rotate_verts(solid_verts, solid_start);
                }
            }

            tint_since_prev(solid_start, elr, elg, elb, (ent.hurt_time > 0.0f || ent.death_time > 0.0f));
            // Vanilla Entity On-Fire flame animation (fullbright, un-tinted, stacked wrapping sheets)
            if ((ent.entity_flags & 0x01) != 0 && !ent.is_item) {
                MobTex ft = get_tex("__fire_0");
                if (ft.id != 0) {
                    int f_frame = ((int)(ent.age * 20.0f) + ent.id * 3) & 31;
                    float fv0 = (float)f_frame / 32.0f;
                    float fv1 = (float)(f_frame + 1) / 32.0f;
                    float fw = std::max(0.45f, ent.width * 1.4f) * 0.5f;
                    float fh = std::max(0.6f, ent.height);
                    float to_cx = cam_x - ex, to_cz = cam_z - ez;
                    float tc_len = std::max(1e-4f, std::hypot(to_cx, to_cz));
                    to_cx /= tc_len; to_cz /= tc_len;
                    auto& fb = batches[ft.id];
                    int layers = (fh >= 1.5f) ? 3 : 2;
                    for (int li = 0; li < layers; li++) {
                        float y0 = ey + (fh / (float)layers) * (float)li - 0.02f;
                        float y1 = y0 + (fh / (float)layers) * 1.32f;
                        float wscale = 1.0f - 0.14f * (float)li;
                        float off_d = (float)(layers - 1 - li) * 0.11f;
                        float cx_l = ex + to_cx * off_d, cz_l = ez + to_cz * off_d;
                        add_billboard_quad(fb, cx_l, (y0 + y1) * 0.5f, cz_l,
                                           cam_rx, 0.0f, cam_rz, 0.0f, 1.0f, 0.0f,
                                           fw * wscale, (y1 - y0) * 0.5f,
                                           (li & 1) ? 1.0f : 0.0f, fv0, (li & 1) ? 0.0f : 1.0f, fv1,
                                           1.0f, 1.0f, 1.0f, 0.95f);
                    }
                }
            }
            emit_ground_shadow(ent, ex, ey, ez);

            if (tag_height > 0.0f) {
                // Vanilla: only players and entities with a custom name show a name tag
                std::string label = ent.name;
                if (label.empty() && (ent.is_player || ent_name == "player")) label = "Player";
                if (!label.empty()) {
                    name_tags.push_back({label, ent.render_x, ent.render_y + (double)tag_height, ent.render_z, dist});
                }
            }
        }

        // Render flying pickup animations for XP orbs and dropped items
        for (const auto& pa : m_pickup_buf) {
            float tx = cam_x, ty = cam_y - 0.55f, tz = cam_z;
            if (pa.collector_eid != local_player_eid) {
                bool found_col = false;
                for (const auto& e : ents) {
                    if (e.id == pa.collector_eid) {
                        tx = (float)e.render_x; ty = (float)e.render_y + e.height * 0.5f; tz = (float)e.render_z;
                        found_col = true;
                        break;
                    }
                }
                if (!found_col) continue;
            }
            float t = std::clamp(pa.age / std::max(0.05f, pa.duration), 0.0f, 1.0f);
            float ease = t * t;
            float px = (float)pa.start_x + (tx - (float)pa.start_x) * ease;
            float py = (float)pa.start_y + (ty - (float)pa.start_y) * ease + 0.12f * std::sin(t * PI);
            float pz = (float)pa.start_z + (tz - (float)pa.start_z) * ease;
            float sc = 1.0f - 0.35f * ease;
            if (pa.is_xp) {
                MobTex xt = get_tex("__xp_orb");
                if (xt.id != 0) {
                    int idx = pa.id & 7;
                    float u1 = (float)(idx % 4) * 0.25f, v1 = (float)(idx / 4) * 0.25f;
                    add_billboard_quad(batches[xt.id], px, py + 0.16f, pz,
                                       cam_rx, cam_ry, cam_rz, cam_ux, cam_uy, cam_uz,
                                       0.15f * sc, 0.15f * sc, u1, v1, u1 + 0.25f, v1 + 0.25f,
                                       0.65f, 1.0f, 0.25f, 0.96f);
                }
            } else if (atlas_tex != 0 && pa.item.id > 0) {
                uint16_t bst = resolve_item_block_state(pa.item.id, bd, item_to_state, item_names);
                const Model* bm = (bst > 0) ? bd.model_of(bst) : nullptr;
                PoseMat4 PM = PoseMat4::translate(px, py + 0.20f, pz);
                PM = PoseMat4::mul(PM, PoseMat4::rot_y(pa.spin_off + pa.age * 10.0f));
                if (bm && !bm->quads.empty()) {
                    PM = PoseMat4::mul(PM, PoseMat4::scale(0.24f * sc, 0.24f * sc, 0.24f * sc));
                    emit_block_quads_transformed(batches[atlas_tex], bm, PM, true);
                } else if (pa.item.id < (int)item_uvs.size()) {
                    const auto& uv = item_uvs[pa.item.id];
                    if (uv.u2 > uv.u1 && uv.v2 > uv.v1) {
                        const auto& quads = get_extruded_item(pa.item.id, uv, bd);
                        if (!quads.empty()) {
                            PM = PoseMat4::mul(PM, PoseMat4::scale(0.45f * sc, 0.45f * sc, 0.45f * sc));
                            emit_extruded_item_transformed(batches[atlas_tex], quads, PM, 1.0f, true);
                        }
                    }
                }
            }
        }

        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        glUseProgram(prog);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_view, 1, GL_FALSE, view.m);

        glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(u_tex, 0);

        for (auto& kv : batches) {
            GLuint tex = kv.first;
            auto& bverts = kv.second;
            if (bverts.empty()) continue;
            if (tex != 0) {
                glUniform1i(u_use_tex, 1);
                glBindTexture(GL_TEXTURE_2D, tex);
            } else {
                glUniform1i(u_use_tex, 0);
            }
            dyn_vbo.upload(bverts.data(), bverts.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)bverts.size());
        }

        if (!solid_verts.empty()) {
            glUniform1i(u_use_tex, 0);
            dyn_vbo.upload(solid_verts.data(), solid_verts.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)solid_verts.size());
        }

        if (!shadow_verts.empty()) {
            glUniform1i(u_use_tex, 0);
            glDepthMask(GL_FALSE);
            dyn_vbo.upload(shadow_verts.data(), shadow_verts.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)shadow_verts.size());
            glDepthMask(GL_TRUE);
        }

        glBindVertexArray(0);
        glEnable(GL_CULL_FACE);

        // Project name tags smoothly using render_x/y/z
        Mat4 vp = proj * view;
        for (const auto& tag : name_tags) {
            float wx = (float)tag.wx, wy = (float)tag.wy, wz = (float)tag.wz;
            float clip_x = vp.m[0] * wx + vp.m[4] * wy + vp.m[8]  * wz + vp.m[12];
            float clip_y = vp.m[1] * wx + vp.m[5] * wy + vp.m[9]  * wz + vp.m[13];
            float clip_z = vp.m[2] * wx + vp.m[6] * wy + vp.m[10] * wz + vp.m[14];
            float clip_w = vp.m[3] * wx + vp.m[7] * wy + vp.m[11] * wz + vp.m[15];

            if (clip_w <= 0.05f) continue;

            float ndc_x = clip_x / clip_w;
            float ndc_y = clip_y / clip_w;
            float ndc_z = clip_z / clip_w;
            if (ndc_z < -1.0f || ndc_z > 1.0f) continue;

            float sx = (ndc_x * 0.5f + 0.5f) * (float)screen_w;
            float sy = (1.0f - (ndc_y * 0.5f + 0.5f)) * (float)screen_h;

            float scale = std::clamp(1.2f - (tag.dist * 0.02f), 0.7f, 1.2f);
            float tw = ui.text_width(tag.text, scale);
            float th = 10.0f * scale;

            float pad = 3.0f * scale;
            ui.draw_rect(sx - tw * 0.5f - pad, sy - pad, tw + pad * 2.0f, th + pad * 2.0f, 0.0f, 0.0f, 0.0f, 0.45f);
            ui.draw_string(tag.text, sx - tw * 0.5f, sy, scale, 1.0f, 1.0f, 1.0f, 1.0f, false);
        }
    }

    // Renders a standalone 3D player portrait inside a screen-space rectangle (e.g., Inventory preview box)
    void render_player_portrait(int vx, int vy, int vw, int vh,
                                int screen_w, int screen_h,
                                const Entity& player_ent,
                                GLuint atlas_tex,
                                const std::vector<ItemUV>& item_uvs,
                                const BlockData& bd,
                                const std::vector<uint16_t>& item_to_state,
                                const std::vector<std::string>& item_names,
                                SkinManager* skin_mgr = nullptr) {
        if (vw <= 4 || vh <= 4 || prog == 0 || vao == 0) return;
        MobTex mt = get_tex("steve");
        if (skin_mgr && !player_ent.skin_url.empty()) {
            GLuint sid = 0; float sw = 64.0f, sh = 64.0f;
            if (skin_mgr->get_skin(player_ent.skin_url, sid, sw, sh)) {
                mt.id = sid; mt.w = sw; mt.h = sh;
                mt.has_left_arm = (sh >= sw); mt.has_left_leg = (sh >= sw);
            }
        }
        std::vector<EntityVertex> mv, item_v, solid_v;
        std::unordered_map<GLuint, std::vector<EntityVertex>> armor_b;
        render_humanoid(mv, player_ent, mt, false, false, 1.0f, player_ent.is_slim, true,
                        atlas_tex, &item_uvs, &bd, &item_to_state, &item_names, &item_v, &solid_v, &armor_b);
        if (mv.empty() && item_v.empty() && solid_v.empty() && armor_b.empty()) return;
        // Vanilla GUI portrait lighting boost (~+28% vs dark entity diffuse) so diamond armor & skin match InventoryScreen
        auto boost_v = [](std::vector<EntityVertex>& vs) {
            for (auto& v : vs) {
                v.r = std::min(1.0f, v.r * 1.28f);
                v.g = std::min(1.0f, v.g * 1.28f);
                v.b = std::min(1.0f, v.b * 1.28f);
            }
        };
        boost_v(mv);
        boost_v(item_v);
        for (auto& kv : armor_b) boost_v(kv.second);

        GLint prev_vp[4] = {0, 0, screen_w, screen_h};
        glGetIntegerv(GL_VIEWPORT, prev_vp);
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM 0x8B8D
#endif
        GLint prev_prog = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
        GLboolean prev_scissor = glIsEnabled(GL_SCISSOR_TEST);
        GLboolean prev_depth = glIsEnabled(GL_DEPTH_TEST);
        GLboolean prev_cull = glIsEnabled(GL_CULL_FACE);

        glViewport(vx, vy, vw, vh);
        glEnable(GL_SCISSOR_TEST);
        glScissor(vx, vy, vw, vh);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        float aspect = (float)vw / (float)vh;
        Mat4 proj = Mat4::perspective(36.0f * (3.14159265f / 180.0f), aspect, 0.1f, 20.0f);
        // Player stands from y=0 to y=1.8 facing +Z (body_yaw=0 -> rotated +PI in render_humanoid -> faces -Z!)
        // Place camera at z=-3.6 looking straight toward (0, 0.92, 0) (yaw = 0 looks -Z? Use look_at(0,0.92,3.6, 0,0) facing player front)
        Mat4 view = Mat4::look_at(0.0f, 1.05f, 3.94f, 0.0f, 0.0f);

        glUseProgram(prog);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_view, 1, GL_FALSE, view.m);
        glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(u_tex, 0);

        if (!mv.empty() && mt.id != 0) {
            glUniform1i(u_use_tex, 1);
            glBindTexture(GL_TEXTURE_2D, mt.id);
            dyn_vbo.upload(mv.data(), mv.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)mv.size());
        }
        for (auto& kv : armor_b) {
            if (kv.first == 0 || kv.second.empty()) continue;
            glUniform1i(u_use_tex, 1);
            glBindTexture(GL_TEXTURE_2D, kv.first);
            dyn_vbo.upload(kv.second.data(), kv.second.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)kv.second.size());
        }
        if (!item_v.empty() && atlas_tex != 0) {
            glUniform1i(u_use_tex, 1);
            glBindTexture(GL_TEXTURE_2D, atlas_tex);
            dyn_vbo.upload(item_v.data(), item_v.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)item_v.size());
        }
        if (!solid_v.empty()) {
            glUniform1i(u_use_tex, 0);
            dyn_vbo.upload(solid_v.data(), solid_v.size() * sizeof(EntityVertex), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)solid_v.size());
        }

        glBindVertexArray(0);
        glUseProgram((GLuint)prev_prog);
        glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
        if (!prev_scissor) glDisable(GL_SCISSOR_TEST);
        if (!prev_depth) glDisable(GL_DEPTH_TEST);
        if (prev_cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    }
};
