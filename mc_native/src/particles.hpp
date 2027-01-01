#pragma once
// Lightweight billboard particle system: block-break crumbs and food-eating crumbs.
// Particles sample tiny 4x4 pixel regions of the terrain/item atlas, like vanilla.
#include <vector>
#include <functional>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include "gl.hpp"
#include "blockdata.hpp"
#include "entity_renderer.hpp"   // ItemUV
#include "mesher.hpp"            // World, DayNightParams, ChunkMesher::eval_lightmap_rgb

struct Particle {
    float x, y, z;
    float vx, vy, vz;
    float life, max_life, size;
    float u0, v0, u1, v1;
    float r, g, b;
    float grav;
    uint8_t tex_kind = 0;    // 0=atlas, 1=flame, 2=smoke, 3=crit, 4=damage, 5=sweep(8), 6=poof(8), 7=big_smoke(12), 8=glint, 9=leaves(12v), 10=cherry(12v), 11=pale(12v)
    uint8_t anim_frames = 1;
    bool emissive = false;
    bool vertical_anim = false;
    float sway_phase = 0.0f;
};

class ParticleSystem {
public:
    std::vector<Particle> ps;
    GLuint prog = 0, vao = 0;
    GLuint flame_tex = 0, smoke_tex = 0;
    GLuint crit_tex = 0, damage_tex = 0, sweep_tex = 0, poof_tex = 0, big_smoke_tex = 0;
    GLuint glint_tex = 0, leaves_tex = 0, cherry_tex = 0, pale_tex = 0;
    static constexpr int kTexCount = 12;
    std::vector<float> m_batches[kTexCount];
    DynamicVBO vbo;
    GLint u_proj = -1, u_view = -1, u_tex = -1;
    uint32_t rng = 0x9E3779B9u;
    float eat_next = 0.3f;
    static constexpr size_t kMax = 3000;

    float rnd() {
        rng = rng * 1664525u + 1013904223u;
        return (float)(rng >> 8) / 16777216.0f;
    }

    void init() {
        const char* vs = R"(#version 330 core
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_col;
uniform mat4 u_proj;
uniform mat4 u_view;
out vec2 v_uv;
out vec4 v_col;
void main() {
    v_uv = in_uv;
    v_col = in_col;
    gl_Position = u_proj * (u_view * vec4(in_pos, 1.0));
})";
        const char* fs = R"(#version 330 core
in highp vec2 v_uv;
in vec4 v_col;
uniform sampler2D u_tex;
out vec4 out_col;
void main() {
    vec4 t = texture(u_tex, v_uv);
    if (t.a < 0.1) discard;
    out_col = vec4(t.rgb * v_col.rgb, t.a * v_col.a);
})";
        prog = create_program(vs, fs);
        u_proj = glGetUniformLocation(prog, "u_proj");
        u_view = glGetUniformLocation(prog, "u_view");
        u_tex = glGetUniformLocation(prog, "u_tex");
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        vbo.ensure_created();
        glBindBuffer(GL_ARRAY_BUFFER, vbo.id);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 9 * sizeof(float), (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 9 * sizeof(float), (void*)(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 9 * sizeof(float), (void*)(5 * sizeof(float)));
        glBindVertexArray(0);

        auto load_p_tex = [](const char* path) -> GLuint {
            uint32_t w = 0, h = 0;
            std::vector<uint8_t> data;
            if (!read_rgba_asset(path, w, h, data, 512) || w == 0 || h == 0) return 0;
            GLuint tex = 0;
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
            return tex;
        };
        flame_tex  = load_p_tex("mc_native/data/particle_flame.raw");
        smoke_tex  = load_p_tex("mc_native/data/particle_smoke.raw");
        crit_tex   = load_p_tex("mc_native/data/particle_crit.raw");
        damage_tex = load_p_tex("mc_native/data/particle_damage.raw");
        sweep_tex     = load_p_tex("mc_native/data/particle_sweep.raw");
        poof_tex      = load_p_tex("mc_native/data/particle_poof.raw");
        big_smoke_tex = load_p_tex("mc_native/data/particle_big_smoke.raw");
        glint_tex     = load_p_tex("mc_native/data/particle_glint.raw");
        leaves_tex    = load_p_tex("mc_native/data/particle_leaves.raw");
        cherry_tex    = load_p_tex("mc_native/data/particle_cherry_leaves.raw");
        pale_tex      = load_p_tex("mc_native/data/particle_pale_leaves.raw");
    }

    // Vanilla-style 4x4x4 crumbs flying out of a destroyed block.
    void spawn_block_break(int bx, int by, int bz, uint16_t st, const BlockData& bd) {
        if (st == 0 || st >= bd.nStates) return;
        if (bd.states[st].fluid != 0) return;
        const Model* m = bd.model_of(st);
        if (!m || m->quads.empty()) return;
        for (int ix = 0; ix < 4; ix++)
        for (int iy = 0; iy < 4; iy++)
        for (int iz = 0; iz < 4; iz++) {
            if (ps.size() >= kMax) return;
            float cx = ((float)ix + 0.5f) / 4.0f, cy = ((float)iy + 0.5f) / 4.0f, cz = ((float)iz + 0.5f) / 4.0f;
            const Quad& q = m->quads[(size_t)(rnd() * (float)m->quads.size()) % m->quads.size()];
            float umin = 1e9f, vmin = 1e9f, umax = -1e9f, vmax = -1e9f;
            for (int k = 0; k < 4; k++) {
                umin = std::min(umin, q.v[k][3]); umax = std::max(umax, q.v[k][3]);
                vmin = std::min(vmin, q.v[k][4]); vmax = std::max(vmax, q.v[k][4]);
            }
            float du = (umax - umin) * 0.25f, dv = (vmax - vmin) * 0.25f;
            int cu = (int)(rnd() * 4.0f) & 3, cv = (int)(rnd() * 4.0f) & 3;
            Particle p{};
            p.x = (float)bx + cx; p.y = (float)by + cy; p.z = (float)bz + cz;
            float dx = cx - 0.5f, dy = cy - 0.5f, dz = cz - 0.5f;
            p.vx = dx * 5.0f + (rnd() - 0.5f) * 1.2f;
            p.vy = dy * 5.0f + rnd() * 1.5f;
            p.vz = dz * 5.0f + (rnd() - 0.5f) * 1.2f;
            p.max_life = p.life = 0.5f + rnd() * 0.9f;
            p.size = 0.045f + rnd() * 0.045f;
            p.u0 = umin + du * (float)cu; p.u1 = p.u0 + du;
            p.v0 = vmin + dv * (float)cv; p.v1 = p.v0 + dv;
            float sh = std::clamp(q.shade / 255.0f, 0.55f, 0.85f) * 0.78f;
            p.r = q.tint[0] / 255.0f * sh; p.g = q.tint[1] / 255.0f * sh; p.b = q.tint[2] / 255.0f * sh;
            p.grav = 16.0f;
            p.emissive = false;
            ps.push_back(p);
        }
    }

    // A small burst of food crumbs in front of the camera.
    void spawn_eat_burst(float ex, float ey, float ez,
                         const float* fwd, const float* right, const float* up,
                         int item_id, const std::vector<ItemUV>& item_uv) {
        if (item_id <= 0 || item_id >= (int)item_uv.size()) return;
        const ItemUV& iu = item_uv[item_id];
        float du = (iu.u2 - iu.u1) * 0.25f, dv = (iu.v2 - iu.v1) * 0.25f;
        for (int i = 0; i < 6 && ps.size() < kMax; i++) {
            int cu = (int)(rnd() * 4.0f) & 3, cv = (int)(rnd() * 4.0f) & 3;
            Particle p{};
            float ox = (rnd() - 0.5f) * 0.12f, oy = (rnd() - 0.5f) * 0.08f;
            p.x = ex + fwd[0] * 0.5f + right[0] * ox + up[0] * (oy - 0.18f);
            p.y = ey + fwd[1] * 0.5f + right[1] * ox + up[1] * (oy - 0.18f);
            p.z = ez + fwd[2] * 0.5f + right[2] * ox + up[2] * (oy - 0.18f);
            float sx = (rnd() - 0.5f) * 1.4f, sy = 1.0f + rnd() * 1.4f, sf = 0.4f + rnd() * 0.6f;
            p.vx = right[0] * sx + up[0] * sy + fwd[0] * sf;
            p.vy = right[1] * sx + up[1] * sy + fwd[1] * sf;
            p.vz = right[2] * sx + up[2] * sy + fwd[2] * sf;
            p.max_life = p.life = 0.45f + rnd() * 0.4f;
            p.size = 0.03f + rnd() * 0.025f;
            p.u0 = iu.u1 + du * (float)cu; p.u1 = p.u0 + du;
            p.v0 = iu.v1 + dv * (float)cv; p.v1 = p.v0 + dv;
            p.r = p.g = p.b = 1.0f;
            p.grav = 16.0f;
            ps.push_back(p);
        }
    }

    // Call every frame with the local eating state.
    void update_eating(bool eating, float eat_timer, int item_id,
                       float ex, float ey, float ez, const Mat4& view,
                       const std::vector<ItemUV>& item_uv) {
        if (!eating) { eat_next = 0.3f; return; }
        if (eat_timer + 0.3f < eat_next) eat_next = 0.3f;   // eating restarted
        float right[3] = { view.m[0], view.m[4], view.m[8] };
        float up[3]    = { view.m[1], view.m[5], view.m[9] };
        float fwd[3]   = { -view.m[2], -view.m[6], -view.m[10] };
        int guard = 0;
        while (eat_timer >= eat_next && guard++ < 4) {
            spawn_eat_burst(ex, ey, ez, fwd, right, up, item_id, item_uv);
            eat_next += 0.2f;
        }
    }

    // Small block hit crumb on the targeted face while mining
    void spawn_hit_crumb(int bx, int by, int bz, int face, uint16_t st, const BlockData& bd) {
        if (ps.size() >= kMax || st == 0 || st >= bd.nStates) return;
        const Model* m = bd.model_of(st);
        if (!m || m->quads.empty()) return;
        const Quad& q = m->quads[(size_t)(rnd() * (float)m->quads.size()) % m->quads.size()];
        float umin = 1e9f, vmin = 1e9f, umax = -1e9f, vmax = -1e9f;
        for (int k = 0; k < 4; k++) {
            umin = std::min(umin, q.v[k][3]); umax = std::max(umax, q.v[k][3]);
            vmin = std::min(vmin, q.v[k][4]); vmax = std::max(vmax, q.v[k][4]);
        }
        float du = (umax - umin) * 0.25f, dv = (vmax - vmin) * 0.25f;
        int cu = (int)(rnd() * 4.0f) & 3, cv = (int)(rnd() * 4.0f) & 3;
        float px = bx + 0.1f + rnd() * 0.8f, py = by + 0.1f + rnd() * 0.8f, pz = bz + 0.1f + rnd() * 0.8f;
        if (face == 0) py = by - 0.05f; else if (face == 1) py = by + 1.05f;
        else if (face == 2) pz = bz - 0.05f; else if (face == 3) pz = bz + 1.05f;
        else if (face == 4) px = bx - 0.05f; else if (face == 5) px = bx + 1.05f;
        Particle p{};
        p.x = px; p.y = py; p.z = pz;
        p.vx = (rnd() - 0.5f) * 1.6f; p.vy = 0.8f + rnd() * 1.4f; p.vz = (rnd() - 0.5f) * 1.6f;
        p.max_life = p.life = 0.35f + rnd() * 0.35f;
        p.size = 0.035f + rnd() * 0.025f;
        p.u0 = umin + du * (float)cu; p.u1 = p.u0 + du;
        p.v0 = vmin + dv * (float)cv; p.v1 = p.v0 + dv;
        float sh = std::clamp(q.shade / 255.0f, 0.55f, 0.85f) * 0.78f;
        p.r = q.tint[0] / 255.0f * sh; p.g = q.tint[1] / 255.0f * sh; p.b = q.tint[2] / 255.0f * sh;
        p.grav = 14.0f;
        p.emissive = false;
        ps.push_back(p);
    }

    // Ambient Vanilla flame / smoke billboard (torches, lit furnaces, campfires, lava)
    void spawn_flame_smoke(float x, float y, float z, bool is_flame, const BlockData& bd) {
        (void)bd;
        if (ps.size() >= kMax) return;
        Particle p{};
        p.x = x; p.y = y; p.z = z;
        p.u0 = 0.0f; p.v0 = 0.0f; p.u1 = 1.0f; p.v1 = 1.0f;
        p.tex_kind = is_flame ? 1 : 2;
        p.emissive = is_flame;
        if (is_flame) {
            p.vx = (rnd() - 0.5f) * 0.02f;
            p.vy = 0.02f + rnd() * 0.04f;
            p.vz = (rnd() - 0.5f) * 0.02f;
            p.max_life = p.life = 0.55f + rnd() * 0.30f;
            p.size = 0.135f + rnd() * 0.030f;
            p.r = 1.0f; p.g = 1.0f; p.b = 1.0f;
            p.grav = 0.0f;
        } else {
            p.vx = (rnd() - 0.5f) * 0.22f;
            p.vy = 0.20f + rnd() * 0.14f;
            p.vz = (rnd() - 0.5f) * 0.22f;
            p.max_life = p.life = 0.38f + rnd() * 0.25f;
            p.size = 0.065f + rnd() * 0.030f;
            float g = 0.14f + rnd() * 0.08f;
            p.r = g; p.g = g; p.b = g;
            p.grav = -0.15f;
        }
        ps.push_back(p);
    }

    // Vanilla 26.2 melee hit particles: damage.png hearts, critical_hit.png stars, AttackSweepParticle arc
    void spawn_hit_fx(float x, float y, float z, bool is_crit, bool is_sweep, float yaw) {
        if (is_crit) {
            for (int i = 0; i < 12 && ps.size() < kMax; i++) {
                Particle p{};
                p.x = x + (rnd() - 0.5f) * 0.45f;
                p.y = y + (rnd() - 0.5f) * 0.45f;
                p.z = z + (rnd() - 0.5f) * 0.45f;
                float a = rnd() * 6.2831853f;
                float spd = 1.6f + rnd() * 1.8f;
                p.vx = std::cos(a) * spd;
                p.vy = 1.2f + rnd() * 2.0f;
                p.vz = std::sin(a) * spd;
                p.max_life = p.life = 0.35f + rnd() * 0.20f;
                p.size = 0.09f + rnd() * 0.04f;
                p.u0 = 0.0f; p.v0 = 0.0f; p.u1 = 1.0f; p.v1 = 1.0f;
                p.tex_kind = 3;
                p.anim_frames = 1;
                p.emissive = false;
                float c = 0.70f + rnd() * 0.25f;
                p.r = c; p.g = c * 0.92f; p.b = c * 0.78f;
                p.grav = 5.0f;
                ps.push_back(p);
            }
        } else {
            for (int i = 0; i < 6 && ps.size() < kMax; i++) {
                Particle p{};
                p.x = x + (rnd() - 0.5f) * 0.45f;
                p.y = y + (rnd() - 0.5f) * 0.35f;
                p.z = z + (rnd() - 0.5f) * 0.45f;
                p.vx = (rnd() - 0.5f) * 1.2f;
                p.vy = 0.9f + rnd() * 0.8f;
                p.vz = (rnd() - 0.5f) * 1.2f;
                p.max_life = p.life = 0.55f + rnd() * 0.25f;
                p.size = 0.14f + rnd() * 0.03f;
                p.u0 = 0.0f; p.v0 = 0.0f; p.u1 = 1.0f; p.v1 = 1.0f;
                p.tex_kind = 4;
                p.anim_frames = 1;
                p.emissive = false;
                float c = 0.95f + rnd() * 0.05f;
                p.r = c; p.g = c; p.b = c;
                p.grav = 3.8f;
                ps.push_back(p);
            }
        }
        if (is_sweep && ps.size() < kMax) {
            Particle p{};
            p.x = x + std::sin(yaw) * 0.35f;
            p.y = y + 0.08f;
            p.z = z + std::cos(yaw) * 0.35f;
            p.vx = 0.0f; p.vy = 0.0f; p.vz = 0.0f;
            p.max_life = p.life = 0.20f;
            p.size = 0.90f;
            p.u0 = 0.0f; p.v0 = 0.0f; p.u1 = 1.0f / 8.0f; p.v1 = 1.0f;
            p.tex_kind = 5;
            p.anim_frames = 8;
            p.emissive = true; // Matches AttackSweepParticle.getLightCoords() == 15728880
            float c = 0.65f + rnd() * 0.30f;
            p.r = c; p.g = c; p.b = c;
            p.grav = 0.0f;
            ps.push_back(p);
        }
    }

    // Vanilla 26.2 death poof burst (18 rising generic_7..0 puffs around the fallen mob)
    void spawn_death_smoke(float x, float y, float z, float w, float h) {
        float hw = std::max(0.3f, w * 0.65f);
        float hh = std::max(0.4f, h * 0.65f);
        for (int i = 0; i < 18 && ps.size() < kMax; i++) {
            Particle p{};
            p.x = x + (rnd() * 2.0f - 1.0f) * hw;
            p.y = y + rnd() * hh;
            p.z = z + (rnd() * 2.0f - 1.0f) * hw;
            p.vx = (rnd() - 0.5f) * 0.35f;
            p.vy = 0.35f + rnd() * 0.55f;
            p.vz = (rnd() - 0.5f) * 0.35f;
            p.max_life = p.life = 0.55f + rnd() * 0.40f;
            p.size = 0.22f + rnd() * 0.12f;
            p.u0 = 0.0f; p.v0 = 0.0f; p.u1 = 1.0f / 8.0f; p.v1 = 1.0f;
            p.tex_kind = 6;
            p.anim_frames = 8;
            p.emissive = false;
            float g = 0.88f + rnd() * 0.12f;
            p.r = g; p.g = g; p.b = g;
            p.grav = -0.35f;
            ps.push_back(p);
        }
    }

    // Vanilla 26.2 billowing campfire smoke column (big_smoke_0..11)
    void spawn_campfire_smoke(float x, float y, float z, bool is_signal) {
        if (ps.size() >= kMax) return;
        Particle p{};
        p.x = x + (rnd() - 0.5f) * 0.55f;
        p.y = y + 0.65f + rnd() * 0.25f;
        p.z = z + (rnd() - 0.5f) * 0.55f;
        p.vx = (rnd() - 0.5f) * 0.08f;
        p.vy = 1.15f + rnd() * 0.30f;
        p.vz = (rnd() - 0.5f) * 0.08f;
        p.max_life = p.life = is_signal ? (15.0f + rnd() * 5.0f) : (6.5f + rnd() * 3.0f);
        p.size = 0.24f + rnd() * 0.08f; // Matches Vanilla CampfireSmokeParticle scale
        int fr = (int)(rnd() * 12.0f) % 12; // Vanilla pickSprite(): one random frame per cloud
        p.u0 = (float)fr / 12.0f; p.v0 = 0.0f; p.u1 = (float)(fr + 1) / 12.0f; p.v1 = 1.0f;
        p.tex_kind = 7;
        p.anim_frames = 1;
        p.emissive = false;
        float g = 0.85f + rnd() * 0.10f;
        p.r = g; p.g = g; p.b = g;
        p.grav = 0.0f;
        ps.push_back(p);
    }

    // Vanilla bone meal / plant growth green sparkles (happy_villager)
    void spawn_bonemeal_sparkles(int bx, int by, int bz, int count = 14) {
        if (count <= 0) count = 14;
        count = std::min(count, 24);
        for (int i = 0; i < count && ps.size() < kMax; i++) {
            Particle p{};
            p.x = bx + 0.5f + (rnd() - 0.5f) * 1.3f;
            p.y = by + 0.3f + rnd() * 1.0f;
            p.z = bz + 0.5f + (rnd() - 0.5f) * 1.3f;
            p.vx = (rnd() - 0.5f) * 0.35f;
            p.vy = 0.35f + rnd() * 0.55f;
            p.vz = (rnd() - 0.5f) * 0.35f;
            p.max_life = p.life = 0.55f + rnd() * 0.45f;
            p.size = 0.095f + rnd() * 0.035f;
            p.u0 = 0.0f; p.v0 = 0.0f; p.u1 = 1.0f; p.v1 = 1.0f;
            p.tex_kind = 8;
            p.anim_frames = 1;
            p.emissive = true;
            p.r = 0.25f + rnd() * 0.15f;
            p.g = 0.88f + rnd() * 0.12f;
            p.b = 0.22f + rnd() * 0.12f;
            p.grav = 0.0f;
            ps.push_back(p);
        }
    }

    // Vanilla 26.2 Falling Leaves particle (kind: 0=biome-tinted leaf, 1=cherry, 2=pale oak)
    void spawn_falling_leaf(float wx, float wy, float wz, int kind, float r, float g, float b) {
        if (ps.size() >= kMax) return;
        Particle p{};
        p.x = wx; p.y = wy; p.z = wz;
        p.vx = (rnd() - 0.5f) * 0.15f;
        p.vy = -(0.35f + rnd() * 0.20f);
        p.vz = (rnd() - 0.5f) * 0.15f;
        p.max_life = p.life = 4.5f + rnd() * 2.5f;
        p.size = (kind == 1) ? (0.095f + rnd() * 0.03f) : (0.11f + rnd() * 0.035f);
        int fr = (int)(rnd() * 12.0f) % 12;
        p.u0 = 0.0f; p.u1 = 1.0f;
        p.v0 = (float)fr / 12.0f; p.v1 = (float)(fr + 1) / 12.0f;
        p.tex_kind = (uint8_t)(9 + std::clamp(kind, 0, 2));
        p.anim_frames = 1;
        p.vertical_anim = true;
        p.emissive = false;
        p.r = r; p.g = g; p.b = b;
        p.grav = 0.0f;
        p.sway_phase = rnd() * 6.2831853f;
        ps.push_back(p);
    }

    void update(float dt, const std::function<bool(int, int, int)>& solid) {
        for (size_t i = 0; i < ps.size();) {
            Particle& p = ps[i];
            p.life -= dt;
            if (p.life <= 0.0f) { ps[i] = ps.back(); ps.pop_back(); continue; }
            if (p.tex_kind == 7) {
                float age = p.max_life - p.life;
                p.vx += (rnd() - 0.5f) * 0.12f * dt;
                p.vz += (rnd() - 0.5f) * 0.12f * dt;
                p.vx *= 0.99f; p.vz *= 0.99f;
                float nx = p.x + p.vx * dt, ny = p.y + p.vy * dt, nz = p.z + p.vz * dt;
                if (age >= 0.4f && solid((int)std::floor(p.x), (int)std::floor(ny), (int)std::floor(p.z))) {
                    p.vy = 0.0f; ny = p.y;
                }
                p.x = nx; p.y = ny; p.z = nz;
                i++;
                continue;
            }
            if (p.tex_kind >= 9 && p.tex_kind <= 11) {
                float age = p.max_life - p.life;
                bool on_gnd = solid((int)std::floor(p.x), (int)std::floor(p.y - 0.06f), (int)std::floor(p.z));
                if (!on_gnd) {
                    float sw_x = std::sin(age * 2.2f + p.sway_phase) * 0.35f;
                    float sw_z = std::cos(age * 1.9f + p.sway_phase) * 0.35f;
                    float nx = p.x + (p.vx + sw_x) * dt;
                    float ny = p.y + p.vy * dt;
                    float nz = p.z + (p.vz + sw_z) * dt;
                    if (solid((int)std::floor(p.x), (int)std::floor(ny), (int)std::floor(p.z))) {
                        ny = std::floor(p.y) + 0.05f;
                        p.vx = p.vy = p.vz = 0.0f;
                        p.life = std::min(p.life, 0.8f);
                    }
                    p.x = nx; p.y = ny; p.z = nz;
                } else {
                    p.life = std::min(p.life, 0.6f);
                }
                i++;
                continue;
            }
            p.vy -= p.grav * dt;
            float nx = p.x + p.vx * dt, ny = p.y + p.vy * dt, nz = p.z + p.vz * dt;
            bool ground = false;
            if (solid((int)std::floor(p.x), (int)std::floor(ny), (int)std::floor(p.z))) {
                if (p.vy < 0.0f) ground = true;
                p.vy = 0.0f; ny = p.y;
            }
            if (solid((int)std::floor(nx), (int)std::floor(ny), (int)std::floor(p.z))) { p.vx = 0.0f; nx = p.x; }
            if (solid((int)std::floor(nx), (int)std::floor(ny), (int)std::floor(nz))) { p.vz = 0.0f; nz = p.z; }
            p.x = nx; p.y = ny; p.z = nz;
            float drag = ground ? 0.80f : 0.98f;
            p.vx *= drag; p.vz *= drag;
            i++;
        }
    }

    float nether_amb_acc = 0.0f;

    void spawn_nether_ambient(float ex, float ey, float ez, double dt) {
        if (ps.size() >= kMax - 64) return;
        nether_amb_acc += (float)dt;
        int burst = (int)(nether_amb_acc * 18.0f);
        if (burst <= 0) return;
        nether_amb_acc -= (float)burst / 18.0f;
        burst = std::min(burst, 10);
        for (int i = 0; i < burst && ps.size() < kMax; i++) {
            Particle p{};
            p.x = ex + (rnd() - 0.5f) * 26.0f;
            p.y = ey + (rnd() - 0.45f) * 14.0f;
            p.z = ez + (rnd() - 0.5f) * 26.0f;
            float roll = rnd();
            if (roll < 0.22f && flame_tex) {
                // Glowing rising ember spark
                p.tex_kind = 1;
                p.emissive = true;
                p.r = 1.0f; p.g = 0.62f + rnd() * 0.30f; p.b = 0.20f;
                p.size = 0.06f + rnd() * 0.04f;
                p.vx = (rnd() - 0.5f) * 0.6f;
                p.vy = 0.35f + rnd() * 0.65f;
                p.vz = (rnd() - 0.5f) * 0.6f;
                p.grav = -0.05f;
                p.max_life = p.life = 1.8f + rnd() * 1.8f;
            } else if (smoke_tex) {
                // Drifting volcanic ash / spore mote
                p.tex_kind = 2;
                p.emissive = (roll < 0.55f);
                if (roll < 0.55f) {
                    p.r = 0.92f; p.g = 0.38f; p.b = 0.30f;
                } else {
                    p.r = 0.26f; p.g = 0.16f; p.b = 0.15f;
                }
                p.size = 0.05f + rnd() * 0.05f;
                p.vx = (rnd() - 0.5f) * 0.45f;
                p.vy = (rnd() - 0.5f) * 0.25f - 0.06f;
                p.vz = (rnd() - 0.5f) * 0.45f;
                p.grav = 0.02f;
                p.max_life = p.life = 2.6f + rnd() * 2.4f;
            } else {
                continue;
            }
            p.u0 = 0.0f; p.v0 = 0.0f; p.u1 = 1.0f; p.v1 = 1.0f;
            ps.push_back(p);
        }
    }

    void render(const Mat4& proj, const Mat4& view, GLuint atlas_tex, float ex, float ey, float ez,
                const World* world = nullptr, const DayNightParams* dn = nullptr) {
        if (!prog || ps.empty() || !atlas_tex) return;
        float right[3] = { view.m[0], view.m[4], view.m[8] };
        float up[3]    = { view.m[1], view.m[5], view.m[9] };
        for (int k = 0; k < kTexCount; k++) m_batches[k].clear();
        GLuint texs[kTexCount] = { atlas_tex, flame_tex, smoke_tex, crit_tex, damage_tex, sweep_tex, poof_tex, big_smoke_tex,
                                   glint_tex, leaves_tex, cherry_tex, pale_tex };
        auto push = [](std::vector<float>& v, float x, float y, float z, float u, float w, float r, float g, float b, float a) {
            float t[9] = { x, y, z, u, w, r, g, b, a };
            v.insert(v.end(), t, t + 9);
        };
        auto emit_all = [&](bool has_world) {
            for (const Particle& p : ps) {
                float dx = p.x - ex, dy = p.y - ey, dz = p.z - ez;
                float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > 48.0f * 48.0f) continue;
                uint8_t k = (p.tex_kind < kTexCount) ? p.tex_kind : 0;
                if (!texs[k]) continue;
                float near_a = 1.0f;
                if (k == 7) {
                    near_a = std::clamp((std::sqrt(d2) - 0.35f) / 0.85f, 0.0f, 1.0f);
                    if (near_a <= 0.01f) continue;
                }
                auto& v = m_batches[k];
                float lr = 1.0f, lg = 1.0f, lb = 1.0f;
                if (!p.emissive && has_world) {
                    int bx = (int)std::floor(p.x), by = (int)std::floor(p.y), bz = (int)std::floor(p.z);
                    uint8_t L = world->get_light_locked(bx, by, bz);
                    int sky_i = (L >> 4) & 15, blk_i = L & 15;
                    if (sky_i == 0 && blk_i == 0) {
                        uint8_t L1 = world->get_light_locked(bx, by + 1, bz);
                        sky_i = std::max(sky_i, (int)((L1 >> 4) & 15));
                        blk_i = std::max(blk_i, (int)(L1 & 15));
                        static const int kH[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
                        for (int hi = 0; hi < 4; hi++) {
                            uint8_t Ln = world->get_light_locked(bx + kH[hi][0], by, bz + kH[hi][1]);
                            sky_i = std::max(sky_i, ((Ln >> 4) & 15) - 1);
                            blk_i = std::max(blk_i, (Ln & 15) - 1);
                        }
                    }
                    ChunkMesher::eval_lightmap_rgb(sky_i / 15.0f, blk_i / 15.0f, *dn, lr, lg, lb);
                    lr = std::max(0.06f, lr);
                    lg = std::max(0.06f, lg);
                    lb = std::max(0.06f, lb);
                }
                float u0 = p.u0, u1 = p.u1;
                if (p.anim_frames > 1) {
                    float age_f = 1.0f - p.life / std::max(0.01f, p.max_life);
                    int fr = std::clamp((int)(age_f * (float)p.anim_frames), 0, (int)p.anim_frames - 1);
                    u0 = (float)fr / (float)p.anim_frames;
                    u1 = (float)(fr + 1) / (float)p.anim_frames;
                }
                float a = (p.tex_kind == 7) ? (0.88f * std::min(1.0f, p.life / 1.8f) * near_a)
                        : ((p.anim_frames > 1) ? 1.0f : std::min(1.0f, p.life / 0.15f));
                float s = (k == 1) ? (p.size * (0.75f + 0.25f * (p.life / std::max(0.01f, p.max_life)))) : p.size;
                float pr = p.r * lr, pg = p.g * lg, pb = p.b * lb;
                float rx = right[0] * s, ry = right[1] * s, rz = right[2] * s;
                float ux = up[0] * s, uy = up[1] * s, uz = up[2] * s;
                float x0 = p.x - rx - ux, y0 = p.y - ry - uy, z0 = p.z - rz - uz;
                float x1 = p.x + rx - ux, y1 = p.y + ry - uy, z1 = p.z + rz - uz;
                float x2 = p.x + rx + ux, y2 = p.y + ry + uy, z2 = p.z + rz + uz;
                float x3 = p.x - rx + ux, y3 = p.y - ry + uy, z3 = p.z - rz + uz;
                push(v, x0, y0, z0, u0, p.v1, pr, pg, pb, a);
                push(v, x1, y1, z1, u1, p.v1, pr, pg, pb, a);
                push(v, x2, y2, z2, u1, p.v0, pr, pg, pb, a);
                push(v, x0, y0, z0, u0, p.v1, pr, pg, pb, a);
                push(v, x2, y2, z2, u1, p.v0, pr, pg, pb, a);
                push(v, x3, y3, z3, u0, p.v0, pr, pg, pb, a);
            }
        };
        if (world && dn) {
            std::shared_lock<std::shared_mutex> l(world->mtx);
            emit_all(true);
        } else {
            emit_all(false);
        }
        bool any = false;
        for (int k = 0; k < kTexCount; k++) if (!m_batches[k].empty()) { any = true; break; }
        if (!any) return;
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glUseProgram(prog);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_view, 1, GL_FALSE, view.m);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(u_tex, 0);
        glBindVertexArray(vao);
        for (int k = 0; k < kTexCount; k++) {
            if (m_batches[k].empty() || !texs[k]) continue;
            glBindTexture(GL_TEXTURE_2D, texs[k]);
            vbo.upload(m_batches[k].data(), m_batches[k].size() * sizeof(float), GL_STREAM_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(m_batches[k].size() / 9));
        }
        glBindVertexArray(0);
        glDepthMask(GL_TRUE);
        glEnable(GL_CULL_FACE);
    }
};

inline ParticleSystem g_particles;
