#pragma once
// Embedded 8x8 bitmap font and 2D UI batch renderer
#include "gl.hpp"
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <cstring>
#include <algorithm>
#include <cmath>

struct UIVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
};

class UIRenderer {
private:
    struct DrawRun {
        GLuint tex = 0;
        int mode = 0;
        uint32_t offset = 0;
        uint32_t count = 0;
    };

    GLuint vao = 0, quad_vao = 0;
    DynamicVBO dyn_vbo, quad_vbo;
    GLuint font_tex = 0;
    GLuint prog = 0;
    GLint u_proj = -1;
    std::vector<UIVertex> verts;
    std::vector<DrawRun> runs;
    std::vector<uint8_t> glyph_scratch;
public:
    uint32_t frame_draw_calls = 0;
    uint32_t last_frame_draw_calls = 0;
private:

    void append_quad(GLuint tex, int mode, const UIVertex& v0, const UIVertex& v1, const UIVertex& v2, const UIVertex& v3) {
        uint32_t off = (uint32_t)verts.size();
        verts.push_back(v0);
        verts.push_back(v1);
        verts.push_back(v2);
        verts.push_back(v0);
        verts.push_back(v2);
        verts.push_back(v3);
        if (!runs.empty() && runs.back().tex == tex && runs.back().mode == mode &&
            runs.back().offset + runs.back().count == off) {
            runs.back().count += 6;
        } else {
            runs.push_back({tex, mode, off, 6});
        }
    }

    // Standard 8x8 font bitmap data (ASCII 32 to 127)
    // 96 characters * 8 bytes
    static const uint8_t font_bits[96 * 8];

public:
    void init() {
        // Compile UI shader
        const char* vs = R"(#version 330 core
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_col;
uniform mat4 u_proj;
out vec2 v_uv;
out vec4 v_col;
void main() {
    v_uv = in_uv;
    v_col = in_col;
    gl_Position = u_proj * vec4(in_pos, 0.0, 1.0);
}
)";
        const char* fs = R"(#version 330 core
in highp vec2 v_uv;
in vec4 v_col;
uniform sampler2D u_tex;
uniform int u_mode; // 0: font / solid, 1: rgba atlas
out vec4 out_col;
void main() {
    if (u_mode == 1) {
        vec4 tex = texture(u_tex, v_uv);
        if (tex.a < 0.05) discard;
        out_col = tex * v_col;
    } else {
        if (v_uv.x < 0.0) {
            // Solid colored quad
            out_col = v_col;
        } else {
            // Font character: exact pixel-crisp alpha sampled from red channel
            float a = texture(u_tex, v_uv).r;
            if (a < 0.05) discard;
            out_col = vec4(v_col.rgb, v_col.a * a);
        }
    }
}
)";
        prog = create_program(vs, fs);
        u_proj = glGetUniformLocation(prog, "u_proj");
        u_mode = glGetUniformLocation(prog, "u_mode");

        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        dyn_vbo.ensure_created();
        glBindBuffer(GL_ARRAY_BUFFER, dyn_vbo.id);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, x));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, u));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, r));

        glGenVertexArrays(1, &quad_vao);
        glBindVertexArray(quad_vao);
        quad_vbo.ensure_created();
        glBindBuffer(GL_ARRAY_BUFFER, quad_vbo.id);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, x));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, u));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, r));

        glBindVertexArray(0);
        init_cjk();
    }

    void draw_rect(float x, float y, float w, float h, float r, float g, float b, float a) {
        // Quad with uv = -1.0
        append_quad(face_sm.tex, 0,
            {x, y, -1.0f, -1.0f, r, g, b, a},
            {x, y + h, -1.0f, -1.0f, r, g, b, a},
            {x + w, y + h, -1.0f, -1.0f, r, g, b, a},
            {x + w, y, -1.0f, -1.0f, r, g, b, a});
    }

    void draw_gradient_v(float x, float y, float w, float h,
                         float r1, float g1, float b1, float a1,
                         float r2, float g2, float b2, float a2) {
        append_quad(face_sm.tex, 0,
            {x, y, -1.0f, -1.0f, r1, g1, b1, a1},
            {x, y + h, -1.0f, -1.0f, r2, g2, b2, a2},
            {x + w, y + h, -1.0f, -1.0f, r2, g2, b2, a2},
            {x + w, y, -1.0f, -1.0f, r1, g1, b1, a1});
    }

    void draw_char(char ch, float x, float y, float scale, float r, float g, float b, float a) {
        unsigned char c = (unsigned char)ch;
        if (c < 32 || c >= 128) c = '?';
        draw_glyph((uint32_t)c, x, y, scale, r, g, b, a);
    }

    // ---- Dual-size sign atlas (face_sm, 2048px) + per-pixel-size crisp 1:1 UI font cache (GL_NEAREST) ----
    struct Glyph { int slot; float adv; };
    struct FontFace {
        GLuint tex = 0;
#ifdef _WIN32
        HDC gdi_dc = nullptr; HBITMAP gdi_bmp = nullptr; HFONT gdi_font = nullptr; void* gdi_bits = nullptr;
#endif
        int atlas_sz = 2048;
        int cell = 24, font_px = 16, per_row = 85, next_slot = 0;
        bool exact_1to1 = false;
        std::unordered_map<uint32_t, Glyph> glyphs;
        std::vector<uint32_t> slot_to_cp;
    };
    FontFace face_sm, face_lg;
    std::unordered_map<int, std::unique_ptr<FontFace>> ui_faces;
    GLuint cjk_tex = 0;
    static constexpr int ATLAS = 2048, CELL = 24, PER_ROW = ATLAS / CELL;

    // Vanilla 26.2 GPU Gaussian backdrop blur resources
    GLuint blur_prog = 0, blur_vao = 0, blur_vbo = 0;
    GLint u_blur_tex = -1, u_blur_dir = -1, u_blur_tint = -1;
    GLuint blur_src_tex = 0;
    GLuint blur_fbo[2] = {0, 0};
    GLuint blur_tex[2] = {0, 0};
    int blur_src_w = 0, blur_src_h = 0, blur_bw = 0, blur_bh = 0;

    void upload_cell(const FontFace& f, int slot, const uint8_t* cell_bits) {
        glBindTexture(GL_TEXTURE_2D, f.tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, (slot % f.per_row) * f.cell, (slot / f.per_row) * f.cell,
                        f.cell, f.cell, GL_RED, GL_UNSIGNED_BYTE, cell_bits);
    }

#ifdef _WIN32
    void init_face(FontFace& f, int cell, int font_px, int atlas_sz = ATLAS, bool exact = false) {
        if (f.tex) return;
        f.atlas_sz = atlas_sz;
        f.cell = cell; f.font_px = font_px; f.per_row = atlas_sz / cell; f.next_slot = 0;
        f.exact_1to1 = exact;
        f.slot_to_cp.assign((size_t)f.per_row * f.per_row, 0);
        glGenTextures(1, &f.tex);
        glBindTexture(GL_TEXTURE_2D, f.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, exact ? GL_NEAREST : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, exact ? GL_NEAREST : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RED, atlas_sz, atlas_sz, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);

        f.gdi_dc = CreateCompatibleDC(nullptr);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = cell; bi.bmiHeader.biHeight = -cell;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        f.gdi_bmp = CreateDIBSection(f.gdi_dc, &bi, DIB_RGB_COLORS, &f.gdi_bits, nullptr, 0);
        SelectObject(f.gdi_dc, f.gdi_bmp);
        f.gdi_font = CreateFontW(-font_px, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        SelectObject(f.gdi_dc, f.gdi_font);
        SetBkColor(f.gdi_dc, RGB(0, 0, 0));
        SetTextColor(f.gdi_dc, RGB(255, 255, 255));
        SetBkMode(f.gdi_dc, OPAQUE);
    }

    FontFace& get_ui_face(int target_px) {
        int px = std::clamp(target_px, 10, 44);
        auto it = ui_faces.find(px);
        if (it != ui_faces.end()) return *it->second;
        auto nf = std::make_unique<FontFace>();
        int cell = px + 8;
        int atlas_sz = (cell <= 26) ? 1024 : 2048;
        init_face(*nf, cell, px, atlas_sz, true);
        FontFace& ref = *nf;
        ui_faces.emplace(px, std::move(nf));
        return ref;
    }

    void init_cjk() {
        init_face(face_sm, 24, 16, ATLAS, false);
        font_tex = face_sm.tex;
        cjk_tex = face_sm.tex;
    }

    Glyph get_glyph(uint32_t cp) { return get_glyph(face_sm, cp); }

    Glyph get_glyph(FontFace& f, uint32_t cp) {
        if (!f.tex) {
            if (&f == &face_lg) init_face(face_lg, 48, 32, ATLAS, false);
            else init_cjk();
        }
        auto it = f.glyphs.find(cp);
        if (it != f.glyphs.end()) return it->second;
        if (cp < 32) return get_glyph(f, '?');

        glyph_scratch.assign((size_t)f.cell * f.cell, 0);
        wchar_t w[2]; int n = 1;
        uint32_t tmp = cp;
        if (tmp >= 0x10000) { tmp -= 0x10000; w[0] = (wchar_t)(0xD800 + (tmp >> 10)); w[1] = (wchar_t)(0xDC00 + (tmp & 0x3FF)); n = 2; }
        else w[0] = (wchar_t)tmp;
        memset(f.gdi_bits, 0, (size_t)f.cell * f.cell * 4);
        SIZE ext{}; GetTextExtentPoint32W(f.gdi_dc, w, n, &ext);
        int pad = f.exact_1to1 ? 2 : ((f.cell >= 48) ? 2 : 1);
        int y_off = std::clamp((f.cell - (int)ext.cy) / 2, 1, f.cell - 2);
        TextOutW(f.gdi_dc, pad, y_off, w, n);
        GdiFlush();
        const uint8_t* src = (const uint8_t*)f.gdi_bits;
        for (int r = 0; r < f.cell; r++) {
            for (int c = 0; c < f.cell; c++) {
                glyph_scratch[(size_t)r * f.cell + c] = src[((size_t)r * f.cell + c) * 4 + 1];
            }
        }
        float adv;
        if (f.exact_1to1) {
            adv = (cp == ' ')
                ? std::max(3.0f, std::round((float)f.font_px * 0.34f))
                : std::max(2.0f, (float)std::min((int)ext.cx, f.cell - 2));
        } else {
            adv = (cp == ' ') ? 7.6f : ((float)std::max(6, std::min((int)ext.cx, f.cell - 2 * pad)) * (16.0f / (float)f.font_px) + 0.70f);
        }

        int slot = f.next_slot++;
        if (slot >= f.per_row * f.per_row) { slot = 96; f.next_slot = 97; }
        if (slot < (int)f.slot_to_cp.size() && f.slot_to_cp[slot] != 0) {
            f.glyphs.erase(f.slot_to_cp[slot]);
        }
        if (slot < (int)f.slot_to_cp.size()) f.slot_to_cp[slot] = cp;
        upload_cell(f, slot, glyph_scratch.data());
        Glyph g{slot, adv};
        f.glyphs[cp] = g;
        return g;
    }
#else
    void init_cjk() {
        if (face_sm.tex) return;
        glGenTextures(1, &face_sm.tex);
        glBindTexture(GL_TEXTURE_2D, face_sm.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        uint8_t white = 255;
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 1, 1, 0, GL_RED, GL_UNSIGNED_BYTE, &white);
        font_tex = face_sm.tex;
        cjk_tex = face_sm.tex;
    }
#endif

    static uint32_t next_cp(const std::string& s, size_t& i) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp; int len;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1F; len = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0F; len = 3; }
        else if ((c >> 3) == 30) { cp = c & 0x07; len = 4; }
        else { i++; return '?'; }
        if (i + len > s.size()) { i = s.size(); return '?'; }
        for (int k = 1; k < len; k++) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        i += len;
        return cp;
    }

    // ---- Exact Vanilla 26.2 Font Engine (space + bitmap ascii/european/accented + GNU Unifont) ----
    struct RawBmpRec { uint32_t pix_off; uint8_t w, h, ascent, advance; };
    struct RawUniRec { uint32_t bits_off; uint8_t left, right, width_bytes; };
    struct VGlyph {
        int slot = -1;
        float gw = 0.0f, gh = 0.0f;
        float y_off = 0.0f;
        float adv = 0.0f;
        float shadow_off = 1.0f;
        float u1 = 0.0f, v1 = 0.0f, u2 = 0.0f, v2 = 0.0f;
        bool empty = false;
    };
    static constexpr int VF_ATLAS = 2048;
    static constexpr int VF_CELL = 18;
    static constexpr int VF_PER_ROW = VF_ATLAS / VF_CELL; // 113 -> 12,769 cached glyphs
    GLuint vanilla_tex = 0;
    bool vf_loaded = false;
    int vf_next_slot = 0;
    std::vector<uint8_t> vf_blob;
    std::unordered_map<uint32_t, RawBmpRec> vf_bmp;
    std::unordered_map<uint32_t, RawUniRec> vf_uni;
    std::unordered_map<uint32_t, VGlyph> vf_cache;
    std::vector<uint32_t> vf_slot_to_cp;
    uint8_t vf_cell_buf[VF_CELL * VF_CELL] = {0};

    bool load_vanilla_font_bytes(std::vector<uint8_t>&& raw) {
        if (raw.size() < 16 || std::memcmp(raw.data(), "MCFN", 4) != 0) return false;
        uint32_t ver = 0, n_bmp = 0, n_uni = 0;
        std::memcpy(&ver, raw.data() + 4, 4);
        std::memcpy(&n_bmp, raw.data() + 8, 4);
        std::memcpy(&n_uni, raw.data() + 12, 4);
        if (ver != 1) return false;

        vf_blob = std::move(raw);
        vf_bmp.clear();
        vf_uni.clear();
        vf_cache.clear();
        vf_bmp.reserve(n_bmp);
        vf_uni.reserve(n_uni);

        size_t pos = 16;
        for (uint32_t i = 0; i < n_bmp; i++) {
            if (pos + 8 > vf_blob.size()) return false;
            uint32_t cp = 0;
            std::memcpy(&cp, vf_blob.data() + pos, 4);
            uint8_t w = vf_blob[pos + 4];
            uint8_t h = vf_blob[pos + 5];
            uint8_t asc = vf_blob[pos + 6];
            uint8_t adv = vf_blob[pos + 7];
            pos += 8;
            size_t sz = (size_t)w * (size_t)h;
            if (pos + sz > vf_blob.size()) return false;
            vf_bmp[cp] = RawBmpRec{(uint32_t)pos, w, h, asc, adv};
            pos += sz;
        }
        for (uint32_t i = 0; i < n_uni; i++) {
            if (pos + 8 > vf_blob.size()) return false;
            uint32_t cp = 0;
            std::memcpy(&cp, vf_blob.data() + pos, 4);
            uint8_t left = vf_blob[pos + 4];
            uint8_t right = vf_blob[pos + 5];
            uint8_t wb = vf_blob[pos + 6];
            pos += 8;
            size_t sz = 16u * (size_t)wb;
            if (pos + sz > vf_blob.size()) return false;
            vf_uni[cp] = RawUniRec{(uint32_t)pos, left, right, wb};
            pos += sz;
        }

        if (!vanilla_tex) {
            glGenTextures(1, &vanilla_tex);
            glBindTexture(GL_TEXTURE_2D, vanilla_tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, VF_ATLAS, VF_ATLAS, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
        }
        vf_next_slot = 0;
        vf_slot_to_cp.assign((size_t)VF_PER_ROW * VF_PER_ROW, 0);
        vf_loaded = true;
        return true;
    }

    int vf_alloc_slot(uint32_t cp) {
        int slot = vf_next_slot++;
        if (slot >= VF_PER_ROW * VF_PER_ROW) { slot = 0; vf_next_slot = 1; }
        if (slot < (int)vf_slot_to_cp.size() && vf_slot_to_cp[slot] != 0) {
            vf_cache.erase(vf_slot_to_cp[slot]);
        }
        if (slot < (int)vf_slot_to_cp.size()) vf_slot_to_cp[slot] = cp;
        return slot;
    }

    void vf_upload_cell(int slot) {
        glBindTexture(GL_TEXTURE_2D, vanilla_tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0,
                        (slot % VF_PER_ROW) * VF_CELL, (slot / VF_PER_ROW) * VF_CELL,
                        VF_CELL, VF_CELL, GL_RED, GL_UNSIGNED_BYTE, vf_cell_buf);
    }

    VGlyph get_vanilla_glyph(uint32_t cp) {
        if (cp == 0x20) return VGlyph{-1, 0, 0, 0, 4.0f, 1.0f, 0, 0, 0, 0, true};
        if (cp == 0x200C) return VGlyph{-1, 0, 0, 0, 0.0f, 1.0f, 0, 0, 0, 0, true};
        auto cit = vf_cache.find(cp);
        if (cit != vf_cache.end()) return cit->second;

        VGlyph vg{};
        const float af = (float)VF_ATLAS;
        auto bit = vf_bmp.find(cp);
        if (bit != vf_bmp.end()) {
            const RawBmpRec& rec = bit->second;
            int w = std::min<int>(rec.w, VF_CELL - 2);
            int h = std::min<int>(rec.h, VF_CELL - 2);
            std::memset(vf_cell_buf, 0, sizeof(vf_cell_buf));
            for (int r = 0; r < h; r++) {
                for (int c = 0; c < w; c++) {
                    vf_cell_buf[(r + 1) * VF_CELL + (c + 1)] = vf_blob[rec.pix_off + (size_t)r * rec.w + c];
                }
            }
            int slot = vf_alloc_slot(cp);
            vf_upload_cell(slot);
            int ox = (slot % VF_PER_ROW) * VF_CELL + 1;
            int oy = (slot / VF_PER_ROW) * VF_CELL + 1;
            vg.slot = slot;
            vg.gw = (float)w;
            vg.gh = (float)h;
            vg.y_off = 7.0f - (float)rec.ascent;
            vg.adv = (float)rec.advance;
            vg.shadow_off = 1.0f;
            vg.u1 = (float)ox / af;
            vg.v1 = (float)oy / af;
            vg.u2 = (float)(ox + w) / af;
            vg.v2 = (float)(oy + h) / af;
            vg.empty = false;
        } else {
            auto uit = vf_uni.find(cp);
            if (uit != vf_uni.end()) {
                const RawUniRec& rec = uit->second;
                int left = (int)rec.left;
                int right = (int)rec.right;
                if (right < left) right = left;
                int pw = std::clamp(right - left + 1, 1, 16);
                std::memset(vf_cell_buf, 0, sizeof(vf_cell_buf));
                const uint8_t* bits = vf_blob.data() + rec.bits_off;
                int max_w = (rec.width_bytes == 1) ? 8 : 16;
                for (int r = 0; r < 16; r++) {
                    uint32_t row_val = (rec.width_bytes == 1)
                        ? bits[r]
                        : (((uint32_t)bits[r * 2] << 8) | (uint32_t)bits[r * 2 + 1]);
                    for (int x = 0; x < pw; x++) {
                        int col = left + x;
                        if (col >= 0 && col < max_w && ((row_val >> (max_w - 1 - col)) & 1u)) {
                            vf_cell_buf[(r + 1) * VF_CELL + (x + 1)] = 255;
                        }
                    }
                }
                int slot = vf_alloc_slot(cp);
                vf_upload_cell(slot);
                int ox = (slot % VF_PER_ROW) * VF_CELL + 1;
                int oy = (slot / VF_PER_ROW) * VF_CELL + 1;
                vg.slot = slot;
                vg.gw = (float)pw * 0.5f;
                vg.gh = 8.0f;
                vg.y_off = 0.0f;
                vg.adv = (float)pw * 0.5f + 1.0f;
                vg.shadow_off = 0.5f;
                vg.u1 = (float)ox / af;
                vg.v1 = (float)oy / af;
                vg.u2 = (float)(ox + pw) / af;
                vg.v2 = (float)(oy + 16) / af;
                vg.empty = false;
            } else {
                // Vanilla missing-glyph hollow 5x8 box
                std::memset(vf_cell_buf, 0, sizeof(vf_cell_buf));
                for (int r = 0; r < 8; r++) {
                    for (int c = 0; c < 5; c++) {
                        if (r == 0 || r == 7 || c == 0 || c == 4) {
                            vf_cell_buf[(r + 1) * VF_CELL + (c + 1)] = 255;
                        }
                    }
                }
                int slot = vf_alloc_slot(cp);
                vf_upload_cell(slot);
                int ox = (slot % VF_PER_ROW) * VF_CELL + 1;
                int oy = (slot / VF_PER_ROW) * VF_CELL + 1;
                vg.slot = slot;
                vg.gw = 5.0f;
                vg.gh = 8.0f;
                vg.y_off = 0.0f;
                vg.adv = 6.0f;
                vg.shadow_off = 1.0f;
                vg.u1 = (float)ox / af;
                vg.v1 = (float)oy / af;
                vg.u2 = (float)(ox + 5) / af;
                vg.v2 = (float)(oy + 8) / af;
                vg.empty = false;
            }
        }
        vf_cache[cp] = vg;
        return vg;
    }

    // Draw one glyph at exact 1:1 texel-to-pixel resolution (GL_NEAREST); returns exact advance
    float draw_glyph(uint32_t cp, float x, float y, float scale, float r, float g, float b, float a) {
        if (vf_loaded) {
            VGlyph vg = get_vanilla_glyph(cp);
            if (!vg.empty) {
                float qx = std::floor(x + 0.5f);
                float qy = std::floor(y + vg.y_off * scale + 0.5f);
                float qw = vg.gw * scale;
                float qh = vg.gh * scale;
                append_quad(vanilla_tex, 0,
                    {qx, qy, vg.u1, vg.v1, r, g, b, a},
                    {qx, qy + qh, vg.u1, vg.v2, r, g, b, a},
                    {qx + qw, qy + qh, vg.u2, vg.v2, r, g, b, a},
                    {qx + qw, qy, vg.u2, vg.v1, r, g, b, a});
            }
            return vg.adv * scale;
        }
#ifdef _WIN32
        int px = std::clamp((int)std::round(8.0f * scale), 10, 44);
        FontFace& face = get_ui_face(px);
        Glyph gl = get_glyph(face, cp);
        float af = (float)face.atlas_sz;
        float u1 = (float)((gl.slot % face.per_row) * face.cell) / af;
        float v1 = (float)((gl.slot / face.per_row) * face.cell) / af;
        float u2 = u1 + (float)face.cell / af;
        float v2 = v1 + (float)face.cell / af;
        float qsz = (float)face.cell;
        float dy = -std::floor((float)(face.cell - face.font_px) * 0.5f);
        float qx = std::floor(x + 0.5f) - 2.0f;
        float qy = std::floor(y + dy + 0.5f);
        append_quad(face.tex, 0,
            {qx, qy, u1, v1, r, g, b, a},
            {qx, qy + qsz, u1, v2, r, g, b, a},
            {qx + qsz, qy + qsz, u2, v2, r, g, b, a},
            {qx + qsz, qy, u2, v1, r, g, b, a});
        return gl.adv;
#else
        (void)cp; (void)x; (void)y; (void)r; (void)g; (void)b; (void)a;
        return 6.0f * scale;
#endif
    }

    static bool try_parse_hex_color(const std::string& text, size_t& i, float& r, float& g, float& b) {
        if (i >= text.size() || text[i] != '#') return false;
        if (i + 7 > text.size()) return false;
        auto hex_val = [](char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
            if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
            return -1;
        };
        int d[6];
        for (int k = 0; k < 6; k++) {
            d[k] = hex_val(text[i + 1 + k]);
            if (d[k] < 0) return false;
        }
        r = (float)((d[0] << 4) | d[1]) / 255.0f;
        g = (float)((d[2] << 4) | d[3]) / 255.0f;
        b = (float)((d[4] << 4) | d[5]) / 255.0f;
        i += 7;
        return true;
    }

    float text_width(const std::string& text, float scale) {
        if (vf_loaded) {
            float w = 0.0f, best = 0.0f;
            for (size_t i = 0; i < text.size();) {
                uint32_t cp = next_cp(text, i);
                if (cp == 0xA7) {
                    float dr = 0, dg = 0, db = 0;
                    if (try_parse_hex_color(text, i, dr, dg, db)) continue;
                    if (i < text.size()) next_cp(text, i);
                    continue;
                }
                if (cp == '\n') { best = std::max(best, w); w = 0.0f; continue; }
                w += get_vanilla_glyph(cp).adv * scale;
            }
            return std::max(best, w);
        }
#ifdef _WIN32
        int px = std::clamp((int)std::round(8.0f * scale), 10, 44);
        FontFace& face = get_ui_face(px);
        float w = 0, best = 0;
        for (size_t i = 0; i < text.size();) {
            uint32_t cp = next_cp(text, i);
            if (cp == 0xA7) {
                float dummy_r = 0, dummy_g = 0, dummy_b = 0;
                if (try_parse_hex_color(text, i, dummy_r, dummy_g, dummy_b)) continue;
                if (i < text.size()) next_cp(text, i);
                continue;
            }
            if (cp == '\n') { best = std::max(best, w); w = 0; continue; }
            w += get_glyph(face, cp).adv;
        }
        return std::max(best, w);
#else
        return (float)text.size() * 6.0f * scale;
#endif
    }

    void draw_string(const std::string& text, float x, float y, float scale = 2.0f,
                     float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f, bool shadow = true) {
        if (vf_loaded) {
            for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
                float m = (pass == 0) ? 0.25f : 1.0f;
                float cur_x = x, cur_y = y;
                float cr = r, cg = g, cb = b;
                for (size_t i = 0; i < text.size();) {
                    uint32_t cp = next_cp(text, i);
                    if (cp == 0xA7) {
                        if (try_parse_hex_color(text, i, cr, cg, cb)) continue;
                        if (i < text.size()) {
                            uint32_t code_cp = next_cp(text, i);
                            char code = (char)tolower((int)code_cp);
                            switch (code) {
                                case '0': cr = 0.0f; cg = 0.0f; cb = 0.0f; break;
                                case '1': cr = 0.0f; cg = 0.0f; cb = 0.67f; break;
                                case '2': cr = 0.0f; cg = 0.67f; cb = 0.0f; break;
                                case '3': cr = 0.0f; cg = 0.67f; cb = 0.67f; break;
                                case '4': cr = 0.67f; cg = 0.0f; cb = 0.0f; break;
                                case '5': cr = 0.67f; cg = 0.0f; cb = 0.67f; break;
                                case '6': cr = 1.0f; cg = 0.67f; cb = 0.0f; break;
                                case '7': cr = 0.67f; cg = 0.67f; cb = 0.67f; break;
                                case '8': cr = 0.33f; cg = 0.33f; cb = 0.33f; break;
                                case '9': cr = 0.33f; cg = 0.33f; cb = 1.0f; break;
                                case 'a': cr = 0.33f; cg = 1.0f; cb = 0.33f; break;
                                case 'b': cr = 0.33f; cg = 1.0f; cb = 1.0f; break;
                                case 'c': cr = 1.0f; cg = 0.33f; cb = 0.33f; break;
                                case 'd': cr = 1.0f; cg = 0.33f; cb = 1.0f; break;
                                case 'e': cr = 1.0f; cg = 1.0f; cb = 0.33f; break;
                                case 'f': cr = 1.0f; cg = 1.0f; cb = 1.0f; break;
                                case 'r': cr = r; cg = g; cb = b; break;
                                default: break;
                            }
                        }
                        continue;
                    }
                    if (cp == '\n') { cur_x = x; cur_y += 9.0f * scale; continue; }
                    VGlyph vg = get_vanilla_glyph(cp);
                    if (!vg.empty) {
                        float so = (pass == 0) ? (vg.shadow_off * scale) : 0.0f;
                        float qx = std::floor(cur_x + so + 0.5f);
                        float qy = std::floor(cur_y + so + vg.y_off * scale + 0.5f);
                        float qw = vg.gw * scale;
                        float qh = vg.gh * scale;
                        append_quad(vanilla_tex, 0,
                            {qx, qy, vg.u1, vg.v1, cr * m, cg * m, cb * m, a},
                            {qx, qy + qh, vg.u1, vg.v2, cr * m, cg * m, cb * m, a},
                            {qx + qw, qy + qh, vg.u2, vg.v2, cr * m, cg * m, cb * m, a},
                            {qx + qw, qy, vg.u2, vg.v1, cr * m, cg * m, cb * m, a});
                    }
                    cur_x += vg.adv * scale;
                }
            }
            return;
        }
        int px = std::clamp((int)std::round(8.0f * scale), 10, 44);
        for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
            float ox = pass == 0 ? ((px >= 20) ? 2.0f : 1.0f) : 0.0f;
            float m = pass == 0 ? 0.22f : 1.0f;
            float cur_x = x, cur_y = y;
            float cr = r, cg = g, cb = b;
            for (size_t i = 0; i < text.size();) {
                uint32_t cp = next_cp(text, i);
                if (cp == 0xA7) {
                    if (try_parse_hex_color(text, i, cr, cg, cb)) continue;
                    if (i < text.size()) {
                        uint32_t code_cp = next_cp(text, i);
                        char code = (char)tolower((int)code_cp);
                        switch (code) {
                            case '0': cr = 0.0f; cg = 0.0f; cb = 0.0f; break;
                            case '1': cr = 0.0f; cg = 0.0f; cb = 0.67f; break;
                            case '2': cr = 0.0f; cg = 0.67f; cb = 0.0f; break;
                            case '3': cr = 0.0f; cg = 0.67f; cb = 0.67f; break;
                            case '4': cr = 0.67f; cg = 0.0f; cb = 0.0f; break;
                            case '5': cr = 0.67f; cg = 0.0f; cb = 0.67f; break;
                            case '6': cr = 1.0f; cg = 0.67f; cb = 0.0f; break;
                            case '7': cr = 0.67f; cg = 0.67f; cb = 0.67f; break;
                            case '8': cr = 0.33f; cg = 0.33f; cb = 0.33f; break;
                            case '9': cr = 0.33f; cg = 0.33f; cb = 1.0f; break;
                            case 'a': cr = 0.33f; cg = 1.0f; cb = 0.33f; break;
                            case 'b': cr = 0.33f; cg = 1.0f; cb = 1.0f; break;
                            case 'c': cr = 1.0f; cg = 0.33f; cb = 0.33f; break;
                            case 'd': cr = 1.0f; cg = 0.33f; cb = 1.0f; break;
                            case 'e': cr = 1.0f; cg = 1.0f; cb = 0.33f; break;
                            case 'f': cr = 1.0f; cg = 1.0f; cb = 1.0f; break;
                            case 'r': cr = r; cg = g; cb = b; break;
                            default: break;
                        }
                    }
                    continue;
                }
                if (cp == '\n') { cur_x = x; cur_y += 10.0f * scale; continue; }
                cur_x += draw_glyph(cp, cur_x + ox, cur_y + ox, scale, cr * m, cg * m, cb * m, a);
            }
        }
    }

    void draw_string_rotated(const std::string& text, float cx, float cy, float angle_rad,
                             float scale = 2.0f, float r = 1.0f, float g = 1.0f, float b = 1.0f,
                             float a = 1.0f, bool shadow = true) {
        if (vf_loaded) {
            float total_w = text_width(text, scale);
            float ca = std::cos(angle_rad);
            float sa = std::sin(angle_rad);
            auto rot_pt = [&](float lx, float ly, float& ox, float& oy) {
                ox = cx + lx * ca - ly * sa;
                oy = cy + lx * sa + ly * ca;
            };
            for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
                float m = (pass == 0) ? 0.25f : 1.0f;
                float cur_lx = -total_w * 0.5f;
                float base_ly = -4.0f * scale;
                float cr = r, cg = g, cb = b;
                for (size_t i = 0; i < text.size();) {
                    uint32_t cp = next_cp(text, i);
                    if (cp == 0xA7) {
                        if (try_parse_hex_color(text, i, cr, cg, cb)) continue;
                        if (i < text.size()) next_cp(text, i);
                        continue;
                    }
                    VGlyph vg = get_vanilla_glyph(cp);
                    if (!vg.empty) {
                        float so = (pass == 0) ? (vg.shadow_off * scale) : 0.0f;
                        float qx = cur_lx + so;
                        float qy = base_ly + vg.y_off * scale + so;
                        float qw = vg.gw * scale;
                        float qh = vg.gh * scale;
                        float x0, y0, x1, y1, x2, y2, x3, y3;
                        rot_pt(qx, qy, x0, y0);
                        rot_pt(qx, qy + qh, x1, y1);
                        rot_pt(qx + qw, qy + qh, x2, y2);
                        rot_pt(qx + qw, qy, x3, y3);
                        append_quad(vanilla_tex, 0,
                            {x0, y0, vg.u1, vg.v1, cr * m, cg * m, cb * m, a},
                            {x1, y1, vg.u1, vg.v2, cr * m, cg * m, cb * m, a},
                            {x2, y2, vg.u2, vg.v2, cr * m, cg * m, cb * m, a},
                            {x3, y3, vg.u2, vg.v1, cr * m, cg * m, cb * m, a});
                    }
                    cur_lx += vg.adv * scale;
                }
            }
            return;
        }
#ifdef _WIN32
        int px = std::clamp((int)std::round(8.0f * scale), 10, 44);
        FontFace& face = get_ui_face(px);
        float total_w = text_width(text, scale);
        float line_h = 8.0f * scale;
        float ca = std::cos(angle_rad);
        float sa = std::sin(angle_rad);
        float af = (float)face.atlas_sz;
        float qsz = (float)face.cell;
        float dy = -std::floor((float)(face.cell - face.font_px) * 0.5f);
        auto rot_pt = [&](float lx, float ly, float& ox, float& oy) {
            ox = cx + lx * ca - ly * sa;
            oy = cy + lx * sa + ly * ca;
        };
        for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
            float off = (pass == 0) ? ((px >= 20) ? 2.0f : 1.0f) : 0.0f;
            float m = (pass == 0) ? 0.25f : 1.0f;
            float cur_lx = -total_w * 0.5f;
            float base_ly = -line_h * 0.5f;
            float cr = r, cg = g, cb = b;
            for (size_t i = 0; i < text.size();) {
                uint32_t cp = next_cp(text, i);
                if (cp == 0xA7) {
                    if (try_parse_hex_color(text, i, cr, cg, cb)) continue;
                    if (i < text.size()) next_cp(text, i);
                    continue;
                }
                Glyph gl = get_glyph(face, cp);
                float u1 = (float)((gl.slot % face.per_row) * face.cell) / af;
                float v1 = (float)((gl.slot / face.per_row) * face.cell) / af;
                float u2 = u1 + qsz / af;
                float v2 = v1 + qsz / af;
                float qx = cur_lx + off - 2.0f;
                float qy = base_ly + dy + off;
                float x0, y0, x1, y1, x2, y2, x3, y3;
                rot_pt(qx, qy, x0, y0);
                rot_pt(qx, qy + qsz, x1, y1);
                rot_pt(qx + qsz, qy + qsz, x2, y2);
                rot_pt(qx + qsz, qy, x3, y3);
                append_quad(face.tex, 0,
                    {x0, y0, u1, v1, cr * m, cg * m, cb * m, a},
                    {x1, y1, u1, v2, cr * m, cg * m, cb * m, a},
                    {x2, y2, u2, v2, cr * m, cg * m, cb * m, a},
                    {x3, y3, u2, v1, cr * m, cg * m, cb * m, a});
                cur_lx += gl.adv;
            }
        }
#else
        (void)text; (void)cx; (void)cy; (void)angle_rad; (void)scale; (void)r; (void)g; (void)b; (void)a; (void)shadow;
#endif
    }

    GLuint tex_btn = 0, tex_btn_hl = 0, tex_btn_dis = 0;
    GLuint tex_slider = 0, tex_slider_hl = 0, tex_handle = 0, tex_handle_hl = 0;

    void set_widget_textures(GLuint btn, GLuint btn_hl, GLuint btn_dis,
                             GLuint slider, GLuint slider_hl, GLuint handle, GLuint handle_hl) {
        tex_btn = btn; tex_btn_hl = btn_hl; tex_btn_dis = btn_dis;
        tex_slider = slider; tex_slider_hl = slider_hl;
        tex_handle = handle; tex_handle_hl = handle_hl;
    }

    void draw_tex_quad(GLuint tex, float x, float y, float w, float h,
                       float u1 = 0.0f, float v1 = 0.0f, float u2 = 1.0f, float v2 = 1.0f,
                       float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
        if (!tex) return;
        append_quad(tex, 1,
            {x, y, u1, v1, r, g, b, a},
            {x, y + h, u1, v2, r, g, b, a},
            {x + w, y + h, u2, v2, r, g, b, a},
            {x + w, y, u2, v1, r, g, b, a});
    }

    void draw_nine_slice(GLuint tex, float x, float y, float w, float h,
                         float tex_w, float tex_h, float bl, float bt, float br, float bb,
                         float scale, float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
        if (!tex || w <= 0.0f || h <= 0.0f) return;
        float dl = std::min(bl * scale, w * 0.5f);
        float dr = std::min(br * scale, w * 0.5f);
        float dt = std::min(bt * scale, h * 0.5f);
        float db = std::min(bb * scale, h * 0.5f);
        float xs[4] = { x, x + dl, x + w - dr, x + w };
        float ys[4] = { y, y + dt, y + h - db, y + h };
        float us[4] = { 0.0f, bl / tex_w, 1.0f - br / tex_w, 1.0f };
        float vs[4] = { 0.0f, bt / tex_h, 1.0f - bb / tex_h, 1.0f };
        for (int iy = 0; iy < 3; iy++) {
            float ch = ys[iy + 1] - ys[iy];
            if (ch <= 0.0f) continue;
            for (int ix = 0; ix < 3; ix++) {
                float cw = xs[ix + 1] - xs[ix];
                if (cw <= 0.0f) continue;
                draw_tex_quad(tex, xs[ix], ys[iy], cw, ch, us[ix], vs[iy], us[ix + 1], vs[iy + 1], r, g, b, a);
            }
        }
    }

    // Vanilla Minecraft Stone Button Widget
    void draw_vanilla_button(float x, float y, float w, float h, const std::string& label,
                             bool hovered, float text_scale = 2.0f, bool selected = false, bool disabled = false) {
        if (tex_btn != 0) {
            GLuint t = disabled ? (tex_btn_dis ? tex_btn_dis : tex_btn)
                                : ((hovered || selected) ? (tex_btn_hl ? tex_btn_hl : tex_btn) : tex_btn);
            float sc = std::max(1.0f, std::floor(h / 20.0f + 0.5f));
            float cr = (selected && !disabled) ? 0.85f : 1.0f;
            float cg = (selected && !disabled) ? 0.95f : 1.0f;
            float cb = 1.0f;
            draw_nine_slice(t, x, y, w, h, 200.0f, 20.0f, 3.0f, 3.0f, 3.0f, 3.0f, sc, cr, cg, cb, 1.0f);
            float fit_s = text_scale;
            float tw = text_width(label, fit_s);
            if (tw > w - 18.0f && tw > 1.0f) { fit_s *= (w - 18.0f) / tw; tw = text_width(label, fit_s); }
            float tx = std::floor(x + (w - tw) * 0.5f);
            float ty = std::floor(y + (h - 8.0f * fit_s) * 0.5f);
            float tc = disabled ? 0.62f : 1.0f;
            draw_string(label, tx, ty, fit_s, tc, tc, tc, 1.0f, true);
            return;
        }
        float bw = std::max(2.0f, std::floor(h / 18.0f));
        float br = (!disabled && hovered) ? 1.0f : 0.0f;
        draw_rect(x, y, w, h, br, br, br, 1.0f); // outer border
        if (disabled) {
            draw_rect(x + bw, y + bw, w - 2.0f * bw, h - 2.0f * bw, 0.18f, 0.18f, 0.18f, 1.0f);
            float fit_s = text_scale;
            float tw = text_width(label, fit_s);
            if (tw > w - 18.0f && tw > 1.0f) { fit_s *= (w - 18.0f) / tw; tw = text_width(label, fit_s); }
            float tx = std::floor(x + (w - tw) * 0.5f);
            float ty = std::floor(y + (h - 8.0f * fit_s) * 0.5f);
            draw_string(label, tx, ty, fit_s, 0.55f, 0.55f, 0.55f, 1.0f, true);
            return;
        }
        if (selected) {
            // Sunken/active tab button style
            draw_rect(x + bw, y + bw, w - 2.0f * bw, h - 2.0f * bw, 0.16f, 0.16f, 0.16f, 1.0f);
            draw_rect(x + 2.0f * bw, y + 2.0f * bw, w - 4.0f * bw, h - 4.0f * bw, 0.28f, 0.28f, 0.28f, 1.0f);
        } else {
            float hi = hovered ? 0.75f : 0.65f;
            float lo = hovered ? 0.35f : 0.27f;
            float bg = hovered ? 0.53f : 0.43f;
            // Top & Left highlight bevel
            draw_rect(x + bw, y + bw, w - 2.0f * bw, h - 2.0f * bw, hi, hi, hi, 1.0f);
            // Bottom & Right shadow bevel
            draw_rect(x + 2.0f * bw, y + 2.0f * bw, w - 3.0f * bw, h - 3.0f * bw, lo, lo, lo, 1.0f);
            // Main stone fill
            draw_rect(x + 2.0f * bw, y + 2.0f * bw, w - 4.0f * bw, h - 4.5f * bw, bg, bg, bg, 1.0f);
        }
        float fit_s = text_scale;
        float tw = text_width(label, fit_s);
        if (tw > w - 18.0f && tw > 1.0f) { fit_s *= (w - 18.0f) / tw; tw = text_width(label, fit_s); }
        float tx = std::floor(x + (w - tw) * 0.5f);
        float ty = std::floor(y + (h - 8.0f * fit_s) * 0.5f);
        draw_string(label, tx, ty, fit_s, 1.0f, 1.0f, 1.0f, 1.0f, true);
    }

    // Vanilla Minecraft Slider Widget
    void draw_vanilla_slider(float x, float y, float w, float h, float ratio,
                             const std::string& label, bool hovered, float text_scale = 2.0f) {
        if (tex_slider != 0 && tex_handle != 0) {
            float sc = std::max(1.0f, std::floor(h / 20.0f + 0.5f));
            draw_nine_slice(hovered && tex_slider_hl ? tex_slider_hl : tex_slider,
                            x, y, w, h, 200.0f, 20.0f, 1.0f, 1.0f, 1.0f, 1.0f, sc);
            float thumb_w = std::floor(8.0f * sc);
            float r_clamped = std::max(0.0f, std::min(1.0f, ratio));
            float kx = std::floor(x + sc + r_clamped * (w - 2.0f * sc - thumb_w));
            draw_nine_slice(hovered && tex_handle_hl ? tex_handle_hl : tex_handle,
                            kx, y, thumb_w, h, 8.0f, 20.0f, 2.0f, 2.0f, 2.0f, 3.0f, sc);
            float fit_s = text_scale;
            float tw = text_width(label, fit_s);
            if (tw > w - 18.0f && tw > 1.0f) { fit_s *= (w - 18.0f) / tw; tw = text_width(label, fit_s); }
            float tx = std::floor(x + (w - tw) * 0.5f);
            float ty = std::floor(y + (h - 8.0f * fit_s) * 0.5f);
            draw_string(label, tx, ty, fit_s, 1.0f, 1.0f, 1.0f, 1.0f, true);
            return;
        }
        float bw = std::max(2.0f, std::floor(h / 18.0f));
        float br = hovered ? 1.0f : 0.0f;
        // 1. Sunken dark track
        draw_rect(x, y, w, h, br, br, br, 1.0f); // outer border
        draw_rect(x + bw, y + bw, w - 2.0f * bw, h - 2.0f * bw, 0.22f, 0.22f, 0.22f, 1.0f);
        draw_rect(x + bw, y + bw, w - 3.0f * bw, h - 3.0f * bw, 0.06f, 0.06f, 0.06f, 1.0f);
        draw_rect(x + 2.0f * bw, y + 2.0f * bw, w - 4.0f * bw, h - 4.0f * bw, 0.14f, 0.14f, 0.14f, 0.95f);

        // 2. Raised stone slider thumb/handle
        float thumb_w = std::max(16.0f, std::floor(h * 0.42f));
        float r_clamped = std::max(0.0f, std::min(1.0f, ratio));
        float kx = std::floor(x + bw + r_clamped * (w - 2.0f * bw - thumb_w));
        float ky = y + bw;
        float kh = h - 2.0f * bw;

        float hi = hovered ? 0.78f : 0.68f;
        float lo = hovered ? 0.36f : 0.28f;
        float bg = hovered ? 0.56f : 0.46f;
        draw_rect(kx - bw, ky, thumb_w + 2.0f * bw, kh, 0.0f, 0.0f, 0.0f, 1.0f);
        draw_rect(kx, ky, thumb_w, kh, hi, hi, hi, 1.0f);
        draw_rect(kx + bw, ky + bw, thumb_w - bw, kh - bw, lo, lo, lo, 1.0f);
        draw_rect(kx + bw, ky + bw, thumb_w - 2.0f * bw, kh - 2.5f * bw, bg, bg, bg, 1.0f);

        // 3. Centered crisp text over track and thumb
        float fit_s = text_scale;
        float tw = text_width(label, fit_s);
        if (tw > w - 18.0f && tw > 1.0f) { fit_s *= (w - 18.0f) / tw; tw = text_width(label, fit_s); }
        float tx = std::floor(x + (w - tw) * 0.5f);
        float ty = std::floor(y + (h - 8.0f * fit_s) * 0.5f);
        draw_string(label, tx, ty, fit_s, 1.0f, 1.0f, 1.0f, 1.0f, true);
    }

    GLuint atlas_tex = 0;
    GLint u_mode = -1;

    void set_atlas_texture(GLuint tex) { atlas_tex = tex; }

    void draw_texture(float x, float y, float w, float h, float u1, float v1, float u2, float v2,
                      float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
        append_quad(atlas_tex, 1,
            {x, y, u1, v1, r, g, b, a},
            {x, y + h, u1, v2, r, g, b, a},
            {x + w, y + h, u2, v2, r, g, b, a},
            {x + w, y, u2, v1, r, g, b, a});
    }

    void draw_atlas_quad(float x0, float y0, float u0, float v0,
                         float x1, float y1, float u1, float v1,
                         float x2, float y2, float u2, float v2,
                         float x3, float y3, float u3, float v3,
                         float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f) {
        append_quad(atlas_tex, 1,
            {x0, y0, u0, v0, r, g, b, a},
            {x1, y1, u1, v1, r, g, b, a},
            {x2, y2, u2, v2, r, g, b, a},
            {x3, y3, u3, v3, r, g, b, a});
    }

    void flush(int screen_w, int screen_h, bool keep_blend = false) {
        if (verts.empty()) {
            runs.clear();
            return;
        }

        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        if (!keep_blend) {
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }

        glUseProgram(prog);
        Mat4 ortho = Mat4::ortho(0.0f, (float)screen_w, (float)screen_h, 0.0f);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, ortho.m);

        glActiveTexture(GL_TEXTURE0);
        glBindVertexArray(vao);
        dyn_vbo.upload(verts.data(), verts.size() * sizeof(UIVertex), GL_STREAM_DRAW);

        for (const DrawRun& run : runs) {
            if (run.count == 0) continue;
            if (run.mode == 1 && !run.tex) continue;
            if (u_mode >= 0) glUniform1i(u_mode, run.mode);
            glBindTexture(GL_TEXTURE_2D, run.tex);
            glDrawArrays(GL_TRIANGLES, (GLint)run.offset, (GLsizei)run.count);
            frame_draw_calls++;
        }

        glBindVertexArray(0);
        verts.clear();
        runs.clear();
        glEnable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
    }

    void draw_single_texture(GLuint tex, float x, float y, float w, float h,
                             float u1 = 0.0f, float v1 = 0.0f, float u2 = 1.0f, float v2 = 1.0f,
                             float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f,
                             int screen_w = 0, int screen_h = 0) {
        (void)screen_w;
        (void)screen_h;
        draw_tex_quad(tex, x, y, w, h, u1, v1, u2, v2, r, g, b, a);
    }

    void ensure_blur_resources(int win_w, int win_h) {
        if (!blur_prog) {
            const char* bvs = R"(#version 330 core
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec2 in_uv;
out vec2 v_uv;
void main() {
    v_uv = in_uv;
    gl_Position = vec4(in_pos, 0.0, 1.0);
}
)";
            const char* bfs = R"(#version 330 core
in vec2 v_uv;
uniform sampler2D u_tex;
uniform vec2 u_dir;
uniform vec2 u_tint; // x: top dim alpha, y: bottom dim alpha (negative = no tint)
out vec4 out_col;
void main() {
    vec3 col;
    if (u_dir.x == 0.0 && u_dir.y == 0.0) {
        col = texture(u_tex, v_uv).rgb;
        if (u_tint.x >= 0.0) {
            float dim = mix(u_tint.y, u_tint.x, v_uv.y);
            col *= (1.0 - clamp(dim, 0.0, 0.9));
        }
    } else {
        col = texture(u_tex, v_uv).rgb * 0.227027;
        col += texture(u_tex, v_uv + u_dir * 1.0).rgb * 0.1945946;
        col += texture(u_tex, v_uv - u_dir * 1.0).rgb * 0.1945946;
        col += texture(u_tex, v_uv + u_dir * 2.0).rgb * 0.1216216;
        col += texture(u_tex, v_uv - u_dir * 2.0).rgb * 0.1216216;
        col += texture(u_tex, v_uv + u_dir * 3.0).rgb * 0.054054;
        col += texture(u_tex, v_uv - u_dir * 3.0).rgb * 0.054054;
        col += texture(u_tex, v_uv + u_dir * 4.0).rgb * 0.016216;
        col += texture(u_tex, v_uv - u_dir * 4.0).rgb * 0.016216;
    }
    out_col = vec4(col, 1.0);
}
)";
            blur_prog = create_program(bvs, bfs);
            u_blur_tex = glGetUniformLocation(blur_prog, "u_tex");
            u_blur_dir = glGetUniformLocation(blur_prog, "u_dir");
            u_blur_tint = glGetUniformLocation(blur_prog, "u_tint");

            static const float fsq[24] = {
                -1.0f, -1.0f, 0.0f, 0.0f,
                 1.0f, -1.0f, 1.0f, 0.0f,
                 1.0f,  1.0f, 1.0f, 1.0f,
                -1.0f, -1.0f, 0.0f, 0.0f,
                 1.0f,  1.0f, 1.0f, 1.0f,
                -1.0f,  1.0f, 0.0f, 1.0f
            };
            glGenVertexArrays(1, &blur_vao);
            glGenBuffers(1, &blur_vbo);
            glBindVertexArray(blur_vao);
            glBindBuffer(GL_ARRAY_BUFFER, blur_vbo);
            glBufferData(GL_ARRAY_BUFFER, sizeof(fsq), fsq, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
            glBindVertexArray(0);
        }
        int bw = std::max(1, win_w / 2);
        int bh = std::max(1, win_h / 2);
        if (blur_src_tex == 0 || blur_src_w != win_w || blur_src_h != win_h) {
            blur_src_w = win_w; blur_src_h = win_h;
            if (!blur_src_tex) glGenTextures(1, &blur_src_tex);
            glBindTexture(GL_TEXTURE_2D, blur_src_tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, win_w, win_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        if (blur_fbo[0] == 0 || blur_bw != bw || blur_bh != bh) {
            blur_bw = bw; blur_bh = bh;
            for (int i = 0; i < 2; i++) {
                if (!blur_fbo[i]) glGenFramebuffers(1, &blur_fbo[i]);
                if (!blur_tex[i]) glGenTextures(1, &blur_tex[i]);
                glBindTexture(GL_TEXTURE_2D, blur_tex[i]);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bw, bh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo[i]);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, blur_tex[i], 0);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    }

    // Vanilla 26.2 frosted-glass separable Gaussian blur over the active framebuffer (0 or headless FBO)
    void apply_backdrop_blur(int win_w, int win_h, GLuint target_fbo, float dim_top = 0.16f, float dim_bot = 0.24f) {
        if (win_w <= 2 || win_h <= 2) return;
#ifdef __ANDROID__
        // Skip glCopyTexSubImage2D + 4-pass Gaussian FBO blur on mobile TBDR GPUs; use clean translucent dim overlay
        (void)target_fbo;
        draw_rect(0.0f, 0.0f, (float)win_w, (float)win_h, 0.03f, 0.03f, 0.05f, std::clamp((dim_top + dim_bot) * 1.6f + 0.20f, 0.35f, 0.65f));
        flush(win_w, win_h);
        return;
#else
        if (!glGenFramebuffers || !glBindFramebuffer) return;
#endif
        ensure_blur_resources(win_w, win_h);
        if (!blur_prog || !blur_src_tex || !blur_fbo[0] || !blur_fbo[1]) return;

        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);

        // Copy currently rendered world + HUD from target_fbo
        glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, blur_src_tex);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, win_w, win_h);

        glUseProgram(blur_prog);
        glUniform1i(u_blur_tex, 0);
        glUniform2f(u_blur_tint, -1.0f, -1.0f);
        glBindVertexArray(blur_vao);
        glViewport(0, 0, blur_bw, blur_bh);

        auto pass = [&](GLuint src, GLuint dst_fbo, float dx, float dy) {
            glBindFramebuffer(GL_FRAMEBUFFER, dst_fbo);
            glBindTexture(GL_TEXTURE_2D, src);
            glUniform2f(u_blur_dir, dx, dy);
            glDrawArrays(GL_TRIANGLES, 0, 6);
        };
        float ibw = 1.0f / (float)blur_bw;
        float ibh = 1.0f / (float)blur_bh;
        pass(blur_src_tex, blur_fbo[0], 1.25f * ibw, 0.0f);
        pass(blur_tex[0],  blur_fbo[1], 0.0f, 1.25f * ibh);
        pass(blur_tex[1],  blur_fbo[0], 2.35f * ibw, 0.0f);
        pass(blur_tex[0],  blur_fbo[1], 0.0f, 2.35f * ibh);

        // Composite blurred result + subtle Vanilla gradient tint back onto target_fbo
        glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
        glViewport(0, 0, win_w, win_h);
        glBindTexture(GL_TEXTURE_2D, blur_tex[1]);
        glUniform2f(u_blur_dir, 0.0f, 0.0f);
        glUniform2f(u_blur_tint, dim_top, dim_bot);
        glDrawArrays(GL_TRIANGLES, 0, 6);

        glBindVertexArray(0);
        glUseProgram(0);
        glEnable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
    }
};

// 8x8 font bit patterns for ASCII 32..127
inline const uint8_t UIRenderer::font_bits[96 * 8] = {
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00, // 32 ' '
    0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00, // 33 '!'
    0x66,0x66,0x24,0x00,0x00,0x00,0x00,0x00, // 34 '"'
    0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00, // 35 '#'
    0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00, // 36 '$'
    0x00,0x63,0x66,0x0C,0x18,0x33,0x63,0x00, // 37 '%'
    0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00, // 38 '&'
    0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00, // 39 '\''
    0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00, // 40 '('
    0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00, // 41 ')'
    0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00, // 42 '*'
    0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00, // 43 '+'
    0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30, // 44 ','
    0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00, // 45 '-'
    0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00, // 46 '.'
    0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00, // 47 '/'
    0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00, // 48 '0'
    0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00, // 49 '1'
    0x3C,0x66,0x06,0x0C,0x18,0x30,0x7E,0x00, // 50 '2'
    0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00, // 51 '3'
    0x0C,0x1C,0x34,0x64,0x7E,0x04,0x0E,0x00, // 52 '4'
    0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00, // 53 '5'
    0x1C,0x30,0x60,0x7C,0x66,0x66,0x3C,0x00, // 54 '6'
    0x7E,0x06,0x0C,0x18,0x30,0x30,0x30,0x00, // 55 '7'
    0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00, // 56 '8'
    0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00, // 57 '9'
    0x00,0x18,0x18,0x00,0x18,0x18,0x00,0x00, // 58 ':'
    0x00,0x18,0x18,0x00,0x18,0x18,0x30,0x00, // 59 ';'
    0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00, // 60 '<'
    0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00, // 61 '='
    0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00, // 62 '>'
    0x3C,0x66,0x06,0x0C,0x18,0x00,0x18,0x00, // 63 '?'
    0x3C,0x66,0x6E,0x6A,0x6E,0x60,0x3C,0x00, // 64 '@'
    0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00, // 65 'A'
    0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00, // 66 'B'
    0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00, // 67 'C'
    0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00, // 68 'D'
    0x7E,0x60,0x60,0x7C,0x60,0x60,0x7E,0x00, // 69 'E'
    0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0x00, // 70 'F'
    0x3C,0x66,0x60,0x6E,0x66,0x66,0x3A,0x00, // 71 'G'
    0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00, // 72 'H'
    0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00, // 73 'I'
    0x0E,0x06,0x06,0x06,0x66,0x66,0x3C,0x00, // 74 'J'
    0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00, // 75 'K'
    0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00, // 76 'L'
    0x63,0x77,0x7F,0x6B,0x63,0x63,0x63,0x00, // 77 'M'
    0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00, // 78 'N'
    0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00, // 79 'O'
    0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00, // 80 'P'
    0x3C,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00, // 81 'Q'
    0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00, // 82 'R'
    0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00, // 83 'S'
    0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00, // 84 'T'
    0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00, // 85 'U'
    0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0x00, // 86 'V'
    0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0x00, // 87 'W'
    0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00, // 88 'X'
    0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x00, // 89 'Y'
    0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00, // 90 'Z'
    0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00, // 91 '['
    0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00, // 92 '\'
    0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00, // 93 ']'
    0x18,0x3C,0x66,0x00,0x00,0x00,0x00,0x00, // 94 '^'
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF, // 95 '_'
    0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00, // 96 '`'
    0x00,0x00,0x3C,0x06,0x3E,0x66,0x3E,0x00, // 97 'a'
    0x60,0x60,0x7C,0x66,0x66,0x66,0x7C,0x00, // 98 'b'
    0x00,0x00,0x3C,0x66,0x60,0x66,0x3C,0x00, // 99 'c'
    0x06,0x06,0x3E,0x66,0x66,0x66,0x3E,0x00, // 100 'd'
    0x00,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00, // 101 'e'
    0x1C,0x30,0x30,0x7C,0x30,0x30,0x30,0x00, // 102 'f'
    0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x3C, // 103 'g'
    0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0x00, // 104 'h'
    0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00, // 105 'i'
    0x06,0x00,0x0E,0x06,0x06,0x66,0x66,0x3C, // 106 'j'
    0x60,0x60,0x66,0x6C,0x78,0x6C,0x66,0x00, // 107 'k'
    0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00, // 108 'l'
    0x00,0x00,0x66,0x7F,0x7F,0x6B,0x63,0x00, // 109 'm'
    0x00,0x00,0x7C,0x66,0x66,0x66,0x66,0x00, // 110 'n'
    0x00,0x00,0x3C,0x66,0x66,0x66,0x3C,0x00, // 111 'o'
    0x00,0x00,0x7C,0x66,0x66,0x7C,0x60,0x60, // 112 'p'
    0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x06, // 113 'q'
    0x00,0x00,0x7C,0x66,0x60,0x60,0x60,0x00, // 114 'r'
    0x00,0x00,0x3E,0x60,0x3C,0x06,0x7C,0x00, // 115 's'
    0x18,0x18,0x7E,0x18,0x18,0x18,0x0E,0x00, // 116 't'
    0x00,0x00,0x66,0x66,0x66,0x66,0x3E,0x00, // 117 'u'
    0x00,0x00,0x66,0x66,0x66,0x3C,0x18,0x00, // 118 'v'
    0x00,0x00,0x63,0x6B,0x7F,0x77,0x36,0x00, // 119 'w'
    0x00,0x00,0x66,0x3C,0x18,0x3C,0x66,0x00, // 120 'x'
    0x00,0x00,0x66,0x66,0x66,0x3E,0x06,0x3C, // 121 'y'
    0x00,0x00,0x7E,0x0C,0x18,0x30,0x7E,0x00, // 122 'z'
    0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00, // 123 '{'
    0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00, // 124 '|'
    0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00, // 125 '}'
    0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00, // 126 '~'
    0x7E,0x7E,0x7E,0x7E,0x7E,0x7E,0x7E,0x00  // 127 delta / solid box
};
