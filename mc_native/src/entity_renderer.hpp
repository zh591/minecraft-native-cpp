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

struct DayNightParams;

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

    static bool is_handheld_item_name(const std::string& n);

    struct ArmorMatInfo {
        std::string key;
        int slot_type = -1; // 0=boots, 1=leggings, 2=chestplate, 3=helmet
        float r = 1.0f, g = 1.0f, b = 1.0f;
    };

    static ArmorMatInfo parse_armor_item(const std::string& n);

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

    static bool is_flat_block_item_name(const std::string& bn);

    uint16_t resolve_item_block_state(int iid, const BlockData& bd,
                                      const std::vector<uint16_t>& item_to_state,
                                      const std::vector<std::string>& item_names);

    const std::vector<ExtrudedQuad>& get_extruded_item(int item_id, const ItemUV& uv, const BlockData& bd);

    static void emit_extruded_item_transformed(std::vector<EntityVertex>& out,
                                             const std::vector<ExtrudedQuad>& quads,
                                             const PoseMat4& M, float bright = 1.0f,
                                             bool for_dropped_item = false);

    static void emit_block_quads_transformed(std::vector<EntityVertex>& out, const Model* m, const PoseMat4& M,
                                             bool for_dropped_item = false);

    static MobTex load_mob_tex(const char* path);

    MobTex load_or_get_tex(const std::string& key) const;

    MobTex get_tex(const std::string& key, const std::string& fallback = "") const {
        MobTex mt = load_or_get_tex(key);
        if (mt.id != 0) return mt;
        if (!fallback.empty()) return load_or_get_tex(fallback);
        return MobTex{};
    }

    MobTex get_armor_tex(const std::string& key) const;

    void init();

    static void add_billboard_quad(std::vector<EntityVertex>& out,
                                   float cx, float cy, float cz,
                                   float right_x, float right_y, float right_z,
                                   float up_x, float up_y, float up_z,
                                   float hs_x, float hs_y,
                                   float u1, float v1, float u2, float v2,
                                   float r, float g, float b, float a = 1.0f,
                                   float rot_rad = 0.0f);

    static void add_box_uv_mat(std::vector<EntityVertex>& verts, const PoseMat4& M,
                               float x0, float y0, float z0, float dx, float dy, float dz,
                               float u, float v, float pw, float ph, float pd,
                               float tex_w, float tex_h, bool mirror_x = false,
                               float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f);

    // Authentic Vanilla 26.2 PhantomModel (exact javap dimensions & wing articulation)
    static void render_phantom(std::vector<EntityVertex>& verts, std::vector<EntityVertex>* eye_verts,
                               const Entity& ent, const MobTex& mt, const MobTex& eyes_mt,
                               float hr = 1.0f, float hg = 1.0f, float hb = 1.0f);

    static void add_textured_box_mat(std::vector<EntityVertex>& out, const PoseMat4& M,
                                     float x0, float y0, float z0, float x1, float y1, float z1,
                                     float u0, float v0, float u1, float v1,
                                     float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f);

    MobTex get_shield_tex() {
        return get_tex("__shield_base");
    }

    // Authentic Vanilla ShieldModel (64x64 shield_base_nopattern.png):
    // Plate 12x22x1 at z=[-1/16..0], handle 2x6x6 at z=[0..6/16] (+Z faces holder/camera in first-person offhand).
    static void emit_shield_3d(std::vector<EntityVertex>& out, const PoseMat4& SM,
                               float hr = 1.0f, float hg = 1.0f, float hb = 1.0f, float shade_mul = 0.96f);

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
                                float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f);

    // Solid untextured fallback box (supports rotation around yaw)
    static void add_box_solid(std::vector<EntityVertex>& verts,
                              float min_x, float min_y, float min_z,
                              float max_x, float max_y, float max_z,
                              float r, float g, float b, float a = 1.0f);

    static void add_oriented_box(std::vector<EntityVertex>& verts,
                                 float cx, float cy, float cz,
                                 float rx, float ry, float rz,
                                 float ux, float uy, float uz,
                                 float fx, float fy, float fz,
                                 float hx, float hy, float hz,
                                 float r, float g, float b, float a = 1.0f);

    static void compute_basis_from_fwd(float fx, float fy, float fz,
                                       float& rx, float& ry, float& rz,
                                       float& ux, float& uy, float& uz);

    static void render_arrow_geometry(std::vector<EntityVertex>& solid_verts,
                                      float cx, float cy, float cz,
                                      float fx, float fy, float fz,
                                      bool is_spectral, bool is_trident);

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
                               float leg_rx, float hr, float hg, float hb) const;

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
                         std::unordered_map<GLuint, std::vector<EntityVertex>>* armor_batches = nullptr);

    void render_armor_stand(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt,
                            const std::vector<std::string>* item_names = nullptr,
                            std::unordered_map<GLuint, std::vector<EntityVertex>>* armor_batches = nullptr);

    void render_enderman(std::vector<EntityVertex>& verts, std::vector<EntityVertex>* eye_verts,
                         const Entity& ent, const MobTex& mt);

    void render_ender_dragon(std::vector<EntityVertex>& verts, std::vector<EntityVertex>* eye_verts,
                             const Entity& ent, const MobTex& mt);

    void render_end_crystal(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt);

    void render_villager(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt);

    void render_iron_golem(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt);

    void render_spider(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt, float scale = 1.0f);

    void render_creeper(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt);

    struct QuadrupedSpec {
        float bw, bh, bd; float bu, bv;
        float hw, hh, hd; float hu, hv; float hy, hz;
        float lw, lh, ld; float lu, lv; float lx, lzf, lzb;
        bool body_rot_x90 = true;
    };

    void render_quadruped_ex(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt,
                             const QuadrupedSpec& q, float scale = 1.0f);

    void render_chicken(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt);

    void render_horse_family(std::vector<EntityVertex>& verts, const Entity& ent, const MobTex& mt);

    // First-person hand / held block / held 2D item rendered in view space after clearing depth buffer
    void render_first_person_hand(float aspect, const SlotItem& held_item, uint16_t held_block_state,
                                  const BlockData& bd, GLuint atlas_tex, const std::vector<ItemUV>& item_uvs,
                                  float swing_prog, float walk_dist, float walk_bob, float equip_dip,
                                  bool is_eating, float eat_timer,
                                  float light_r = 1.0f, float light_g = 1.0f, float light_b = 1.0f,
                                  const std::string& held_name = "",
                                  const SlotItem& off_item = {}, uint16_t off_block_state = 0,
                                  const std::string& off_name = "");

    static void add_sprite_uv(std::vector<EntityVertex>& verts,
                              float cx, float cy, float cz,
                              float size, float u1, float v1, float u2, float v2,
                              float yaw_rad,
                              float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f);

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
                         const Frustum* frustum = nullptr);

    // Renders a standalone 3D player portrait inside a screen-space rectangle (e.g., Inventory preview box)
    void render_player_portrait(int vx, int vy, int vw, int vh,
                                int screen_w, int screen_h,
                                const Entity& player_ent,
                                GLuint atlas_tex,
                                const std::vector<ItemUV>& item_uvs,
                                const BlockData& bd,
                                const std::vector<uint16_t>& item_to_state,
                                const std::vector<std::string>& item_names,
                                SkinManager* skin_mgr = nullptr);
};
