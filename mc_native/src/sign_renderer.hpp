#pragma once
// 3D world-space renderer for standing, wall, and hanging Sign text
#include "gl.hpp"
#include "font.hpp"
#include "blockdata.hpp"
#include "client.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

struct SignVertex {
    float x, y, z;
    float u, v;
    float r, g, b, a;
};

class SignTextRenderer {
private:
    GLuint prog = 0;
    GLint u_proj = -1, u_view = -1, u_tex = -1;
    GLuint vao = 0;
    DynamicVBO dyn_vbo;
    bool state_cache_built = false;
    std::vector<uint32_t> first_state_of_name;

    void ensure_state_cache(const BlockData& bd) {
        if (state_cache_built) return;
        state_cache_built = true;
        first_state_of_name.assign(bd.nNames, 0xFFFFFFFFu);
        for (uint32_t sid = 0; sid < bd.nStates; sid++) {
            uint16_t nid = bd.states[sid].name;
            if (nid < bd.nNames && first_state_of_name[nid] == 0xFFFFFFFFu) {
                first_state_of_name[nid] = sid;
            }
        }
    }

    static void dye_color_rgb(const std::string& name, float& r, float& g, float& b) {
        if (name == "white")          { r = 1.00f; g = 1.00f; b = 1.00f; return; }
        if (name == "orange")         { r = 0.98f; g = 0.50f; b = 0.11f; return; }
        if (name == "magenta")        { r = 0.78f; g = 0.31f; b = 0.74f; return; }
        if (name == "light_blue")     { r = 0.23f; g = 0.70f; b = 0.85f; return; }
        if (name == "yellow")         { r = 1.00f; g = 0.85f; b = 0.24f; return; }
        if (name == "lime")           { r = 0.50f; g = 0.80f; b = 0.12f; return; }
        if (name == "pink")           { r = 0.95f; g = 0.55f; b = 0.67f; return; }
        if (name == "gray")           { r = 0.28f; g = 0.31f; b = 0.32f; return; }
        if (name == "light_gray")     { r = 0.62f; g = 0.62f; b = 0.59f; return; }
        if (name == "cyan")           { r = 0.09f; g = 0.61f; b = 0.61f; return; }
        if (name == "purple")         { r = 0.54f; g = 0.20f; b = 0.72f; return; }
        if (name == "blue")           { r = 0.24f; g = 0.27f; b = 0.67f; return; }
        if (name == "brown")          { r = 0.51f; g = 0.33f; b = 0.20f; return; }
        if (name == "green")          { r = 0.37f; g = 0.49f; b = 0.09f; return; }
        if (name == "red")            { r = 0.69f; g = 0.18f; b = 0.15f; return; }
        r = 0.0f; g = 0.0f; b = 0.0f; // black (default)
    }

    static bool is_sign_block_name(const std::string& bn) {
        if (bn.size() < 5) return false;
        return bn.compare(bn.size() - 5, 5, "_sign") == 0;
    }

    struct FaceGeom {
        float cx, cy, cz;
        float rx, ry, rz; // right unit vector on sign face
        float nx, ny, nz; // outward normal vector
        float board_w;
        float board_h;
    };

    static void get_sign_faces(const std::string& bn, uint32_t offset, std::vector<FaceGeom>& out_faces,
                               float bx, float by, float bz) {
        const float PI = 3.14159265f;
        bool is_wall_hanging = (bn.size() > 18 && bn.compare(bn.size() - 18, 18, "_wall_hanging_sign") == 0);
        bool is_hanging = (!is_wall_hanging && bn.size() > 13 && bn.compare(bn.size() - 13, 13, "_hanging_sign") == 0);
        bool is_wall = (!is_wall_hanging && bn.size() > 10 && bn.compare(bn.size() - 10, 10, "_wall_sign") == 0);

        if (is_wall) {
            int f_idx = (int)((offset / 2u) & 3u); // 0:north(-Z), 1:south(+Z), 2:west(-X), 3:east(+X)
            static const float nx_t[4] = {  0.0f,  0.0f, -1.0f,  1.0f };
            static const float nz_t[4] = { -1.0f,  1.0f,  0.0f,  0.0f };
            static const float rx_t[4] = { -1.0f,  1.0f,  0.0f,  0.0f };
            static const float rz_t[4] = {  0.0f,  0.0f,  1.0f, -1.0f };
            static const float cx_t[4] = { 0.5000f, 0.5000f, 0.8918f, 0.1082f };
            static const float cz_t[4] = { 0.8918f, 0.1082f, 0.5000f, 0.5000f };
            out_faces.push_back({
                bx + cx_t[f_idx], by + 0.52083f, bz + cz_t[f_idx],
                rx_t[f_idx], 0.0f, rz_t[f_idx],
                nx_t[f_idx], 0.0f, nz_t[f_idx],
                0.92f, 0.48f
            });
            return;
        }

        if (is_wall_hanging) {
            int f_idx = (int)((offset / 2u) & 3u);
            static const float nx_t[4] = {  0.0f,  0.0f, -1.0f,  1.0f };
            static const float nz_t[4] = { -1.0f,  1.0f,  0.0f,  0.0f };
            static const float rx_t[4] = { -1.0f,  1.0f,  0.0f,  0.0f };
            static const float rz_t[4] = {  0.0f,  0.0f,  1.0f, -1.0f };
            const float half_t = 0.0665f;
            float nx = nx_t[f_idx], nz = nz_t[f_idx];
            float rx = rx_t[f_idx], rz = rz_t[f_idx];
            out_faces.push_back({
                bx + 0.5f + nx * half_t, by + 0.3125f, bz + 0.5f + nz * half_t,
                rx, 0.0f, rz, nx, 0.0f, nz, 0.82f, 0.58f
            });
            out_faces.push_back({
                bx + 0.5f - nx * half_t, by + 0.3125f, bz + 0.5f - nz * half_t,
                -rx, 0.0f, -rz, -nx, 0.0f, -nz, 0.82f, 0.58f
            });
            return;
        }

        if (is_hanging) {
            int rot = (int)((offset / 2u) & 15u);
            float ang = (float)rot * (2.0f * PI / 16.0f);
            float nx = -std::sin(ang), nz = std::cos(ang);
            float rx =  std::cos(ang), rz = std::sin(ang);
            const float half_t = 0.0665f;
            out_faces.push_back({
                bx + 0.5f + nx * half_t, by + 0.3125f, bz + 0.5f + nz * half_t,
                rx, 0.0f, rz, nx, 0.0f, nz, 0.82f, 0.58f
            });
            out_faces.push_back({
                bx + 0.5f - nx * half_t, by + 0.3125f, bz + 0.5f - nz * half_t,
                -rx, 0.0f, -rz, -nx, 0.0f, -nz, 0.82f, 0.58f
            });
            return;
        }

        // Standing sign (rotation 0..15)
        int rot = (int)((offset / 2u) & 15u);
        float ang = (float)rot * (2.0f * PI / 16.0f);
        float nx = -std::sin(ang), nz = std::cos(ang);
        float rx =  std::cos(ang), rz = std::sin(ang);
        const float half_t = 0.0457f;
        out_faces.push_back({
            bx + 0.5f + nx * half_t, by + 0.83333f, bz + 0.5f + nz * half_t,
            rx, 0.0f, rz, nx, 0.0f, nz, 0.92f, 0.48f
        });
        out_faces.push_back({
            bx + 0.5f - nx * half_t, by + 0.83333f, bz + 0.5f - nz * half_t,
            -rx, 0.0f, -rz, -nx, 0.0f, -nz, 0.92f, 0.48f
        });
    }

public:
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
}
)";
        const char* fs = R"(#version 330 core
in highp vec2 v_uv;
in vec4 v_col;
uniform sampler2D u_tex;
out vec4 out_col;
void main() {
    float a = texture(u_tex, v_uv).r;
    if (a < 0.05) discard;
    out_col = vec4(v_col.rgb, v_col.a * a);
}
)";
        prog = create_program(vs, fs);
        u_proj = glGetUniformLocation(prog, "u_proj");
        u_view = glGetUniformLocation(prog, "u_view");
        u_tex = glGetUniformLocation(prog, "u_tex");

        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        dyn_vbo.ensure_created();
        glBindBuffer(GL_ARRAY_BUFFER, dyn_vbo.id);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SignVertex), (void*)offsetof(SignVertex, x));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(SignVertex), (void*)offsetof(SignVertex, u));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(SignVertex), (void*)offsetof(SignVertex, r));
        glBindVertexArray(0);
    }

    void render_signs(const Mat4& proj, const Mat4& view, World& world, const BlockData& bd,
                      UIRenderer& ui, float cam_x, float cam_y, float cam_z) {
        if (prog == 0 || !ui.cjk_tex) return;
        ensure_state_cache(bd);

        struct DrawSignItem {
            int bx, by, bz;
            uint16_t state;
            SignData sd;
        };
        std::vector<DrawSignItem> visible;
        {
            std::shared_lock<std::shared_mutex> l(world.mtx);
            if (world.signs.empty()) return;
            visible.reserve(world.signs.size());
            for (const auto& kv : world.signs) {
                int bx = std::get<0>(kv.first);
                int by = std::get<1>(kv.first);
                int bz = std::get<2>(kv.first);
                float dx = ((float)bx + 0.5f) - cam_x;
                float dy = ((float)by + 0.5f) - cam_y;
                float dz = ((float)bz + 0.5f) - cam_z;
                if (dx * dx + dy * dy + dz * dz > 36.0f * 36.0f) continue;

                int cx = bx >> 4, cz = bz >> 4;
                auto cit = world.chunks.find(World::key(cx, cz));
                if (cit == world.chunks.end()) continue;
                uint16_t st = cit->second->get(bx & 15, by, bz & 15);
                if (st == 0 || st >= bd.nStates) continue;
                uint16_t nid = bd.states[st].name;
                if (nid >= bd.nNames || !is_sign_block_name(bd.names[nid])) continue;
                visible.push_back({bx, by, bz, st, kv.second});
            }
        }
        if (visible.empty()) return;

        std::vector<SignVertex> verts;
        std::vector<FaceGeom> faces;
        const bool use_vf = ui.vf_loaded && ui.vanilla_tex != 0;
        const float inv_atlas = 1.0f / (float)UIRenderer::ATLAS;
        const float cell_uv = (float)UIRenderer::CELL / (float)UIRenderer::ATLAS;

        auto emit_face_text = [&](const FaceGeom& fg, const SignTextSide& side, bool is_wall) {
            bool any_non_empty = false;
            for (int i = 0; i < 4; i++) {
                if (!side.lines[i].empty()) { any_non_empty = true; break; }
            }
            if (!any_non_empty) return;

            // Backface check relative to eye
            float vx = cam_x - fg.cx, vy = cam_y - fg.cy, vz = cam_z - fg.cz;
            if (vx * fg.nx + vy * fg.ny + vz * fg.nz <= 0.0f) return;

            float def_r = 0.0f, def_g = 0.0f, def_b = 0.0f;
            dye_color_rgb(side.color, def_r, def_g, def_b);

            float line_step = fg.board_h * 0.215f;
            float char_h = line_step * 0.90f;
            float base_px = char_h / (use_vf ? 8.0f : 16.0f);

            for (int li = 0; li < 4; li++) {
                const std::string& line = side.lines[li];
                if (line.empty()) continue;

                // Measure total horizontal advance at base_px (and cache any new glyphs before binding texture)
                float raw_adv = 0.0f;
                for (size_t i = 0; i < line.size(); ) {
                    uint32_t cp = UIRenderer::next_cp(line, i);
                    if (cp == 0xA7) {
                        float dr = 0, dg = 0, db = 0;
                        if (UIRenderer::try_parse_hex_color(line, i, dr, dg, db)) continue;
                        if (i < line.size()) UIRenderer::next_cp(line, i);
                        continue;
                    }
                    if (use_vf) raw_adv += ui.get_vanilla_glyph(cp).adv * base_px;
#ifdef _WIN32
                    else raw_adv += ui.get_glyph(cp).adv * base_px;
#else
                    else raw_adv += 6.0f * base_px;
#endif
                }
                if (raw_adv <= 0.0f) continue;

                float fit = (raw_adv > fg.board_w) ? (fg.board_w / raw_adv) : 1.0f;
                float x_px = base_px * fit;
                float y_h = char_h * std::max(0.65f, fit);
                float y_scale = y_h / (use_vf ? 8.0f : 16.0f);
                float cy_line = fg.cy + (1.5f - (float)li) * line_step;
                float y_top = cy_line + 0.5f * y_h;
                float y_bot = cy_line - 0.5f * y_h;
                float glyph_w = 16.0f * x_px;
                float start_x = -0.5f * raw_adv * fit;

                int pass_start = side.glowing ? 0 : 1;
                static const float ox_glow[4] = {-1.0f, 1.0f, 0.0f, 0.0f};
                static const float oy_glow[4] = {0.0f, 0.0f, -1.0f, 1.0f};

                for (int pass = pass_start; pass < 2; pass++) {
                    int n_sub = (pass == 0) ? 4 : 1;
                    float z_off = (pass == 0) ? 0.0f : (side.glowing ? 0.0015f : 0.0f);
                    for (int sub = 0; sub < n_sub; sub++) {
                        float dx_off = (pass == 0) ? (ox_glow[sub] * x_px * (use_vf ? 0.5f : 1.0f)) : 0.0f;
                        float dy_off = (pass == 0) ? (oy_glow[sub] * y_scale * (use_vf ? 0.5f : 1.0f)) : 0.0f;
                        float cur_x = start_x;
                        float cr = def_r, cg = def_g, cb = def_b;

                        for (size_t i = 0; i < line.size(); ) {
                            uint32_t cp = UIRenderer::next_cp(line, i);
                            if (cp == 0xA7) {
                                if (UIRenderer::try_parse_hex_color(line, i, cr, cg, cb)) continue;
                                if (i < line.size()) {
                                    char code = (char)std::tolower((int)UIRenderer::next_cp(line, i));
                                    switch (code) {
                                        case '0': cr = 0.0f;  cg = 0.0f;  cb = 0.0f;  break;
                                        case '1': cr = 0.0f;  cg = 0.0f;  cb = 0.67f; break;
                                        case '2': cr = 0.0f;  cg = 0.67f; cb = 0.0f;  break;
                                        case '3': cr = 0.0f;  cg = 0.67f; cb = 0.67f; break;
                                        case '4': cr = 0.67f; cg = 0.0f;  cb = 0.0f;  break;
                                        case '5': cr = 0.67f; cg = 0.0f;  cb = 0.67f; break;
                                        case '6': cr = 1.0f;  cg = 0.67f; cb = 0.0f;  break;
                                        case '7': cr = 0.67f; cg = 0.67f; cb = 0.67f; break;
                                        case '8': cr = 0.33f; cg = 0.33f; cb = 0.33f; break;
                                        case '9': cr = 0.33f; cg = 0.33f; cb = 1.0f;  break;
                                        case 'a': cr = 0.33f; cg = 1.0f;  cb = 0.33f; break;
                                        case 'b': cr = 0.33f; cg = 1.0f;  cb = 1.0f;  break;
                                        case 'c': cr = 1.0f;  cg = 0.33f; cb = 0.33f; break;
                                        case 'd': cr = 1.0f;  cg = 0.33f; cb = 1.0f;  break;
                                        case 'e': cr = 1.0f;  cg = 1.0f;  cb = 0.33f; break;
                                        case 'f': cr = 1.0f;  cg = 1.0f;  cb = 1.0f;  break;
                                        case 'r': cr = def_r; cg = def_g; cb = def_b; break;
                                        default: break;
                                    }
                                }
                                continue;
                            }

                            float u1 = 0, v1 = 0, u2 = 0, v2 = 0;
                            float xL = 0, xR = 0, yT = 0, yB = 0, adv_step = 0;
                            if (use_vf) {
                                UIRenderer::VGlyph vg = ui.get_vanilla_glyph(cp);
                                adv_step = vg.adv * x_px;
                                if (vg.empty) { cur_x += adv_step; continue; }
                                u1 = vg.u1; v1 = vg.v1; u2 = vg.u2; v2 = vg.v2;
                                xL = cur_x + dx_off;
                                xR = xL + vg.gw * x_px;
                                yT = y_top - vg.y_off * y_scale + dy_off;
                                yB = yT - vg.gh * y_scale;
                            } else {
#ifdef _WIN32
                                UIRenderer::Glyph gl = ui.get_glyph(cp);
                                u1 = (float)((gl.slot % UIRenderer::PER_ROW) * UIRenderer::CELL) * inv_atlas;
                                v1 = (float)((gl.slot / UIRenderer::PER_ROW) * UIRenderer::CELL) * inv_atlas;
                                u2 = u1 + cell_uv;
                                v2 = v1 + cell_uv;
                                xL = cur_x + dx_off;
                                xR = xL + glyph_w;
                                yT = y_top + dy_off;
                                yB = y_bot + dy_off;
                                adv_step = gl.adv * x_px;
#else
                                (void)inv_atlas; (void)cell_uv; (void)glyph_w; (void)y_bot;
                                cur_x += 6.0f * x_px;
                                continue;
#endif
                            }

                            float pxL = fg.cx + fg.nx * z_off + fg.rx * xL;
                            float pzL = fg.cz + fg.nz * z_off + fg.rz * xL;
                            float pxR = fg.cx + fg.nx * z_off + fg.rx * xR;
                            float pzR = fg.cz + fg.nz * z_off + fg.rz * xR;

                            float fr = (pass == 0) ? (cr * 0.28f) : cr;
                            float fg_c = (pass == 0) ? (cg * 0.28f) : cg;
                            float fb = (pass == 0) ? (cb * 0.28f) : cb;
                            if (pass == 0 && (cr + cg + cb) < 0.1f) {
                                fr = 0.94f; fg_c = 0.92f; fb = 0.80f;
                            }

                            // CCW winding looking against normal (bottom-left -> bottom-right -> top-right -> top-left)
                            verts.push_back({pxL, yB, pzL, u1, v2, fr, fg_c, fb, 1.0f});
                            verts.push_back({pxR, yB, pzR, u2, v2, fr, fg_c, fb, 1.0f});
                            verts.push_back({pxR, yT, pzR, u2, v1, fr, fg_c, fb, 1.0f});

                            verts.push_back({pxL, yB, pzL, u1, v2, fr, fg_c, fb, 1.0f});
                            verts.push_back({pxR, yT, pzR, u2, v1, fr, fg_c, fb, 1.0f});
                            verts.push_back({pxL, yT, pzL, u1, v1, fr, fg_c, fb, 1.0f});

                            cur_x += adv_step;
                        }
                    }
                }
            }
            (void)is_wall;
        };

        for (const auto& item : visible) {
            uint16_t nid = bd.states[item.state].name;
            uint32_t first_sid = first_state_of_name[nid];
            if (first_sid == 0xFFFFFFFFu || item.state < first_sid) continue;
            uint32_t offset = (uint32_t)item.state - first_sid;
            const std::string& bn = bd.names[nid];
            faces.clear();
            get_sign_faces(bn, offset, faces, (float)item.bx, (float)item.by, (float)item.bz);
            if (!faces.empty()) {
                emit_face_text(faces[0], item.sd.front, faces.size() == 1);
            }
            if (faces.size() >= 2) {
                emit_face_text(faces[1], item.sd.back, false);
            }
        }

        if (verts.empty()) return;

        glEnable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);

        glUseProgram(prog);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_view, 1, GL_FALSE, view.m);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, use_vf ? ui.vanilla_tex : ui.cjk_tex);
        glUniform1i(u_tex, 0);

        glBindVertexArray(vao);
        dyn_vbo.upload(verts.data(), verts.size() * sizeof(SignVertex), GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)verts.size());
        glBindVertexArray(0);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
};
