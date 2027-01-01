#pragma once
// Vanilla 26.2 3D rotating cubemap panorama renderer for TitleScreen and blurred menu backdrops
#include "gl.hpp"
#include "assets_vfs.hpp"
#include <cmath>
#include <cstdint>
#include <vector>

class PanoramaRenderer {
private:
    GLuint prog = 0;
    GLint u_mvp = -1;
    GLint u_cube = -1;
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint cubemap = 0;
    bool loaded = false;
    float spin_deg = 0.0f;

    static Mat4 rot_x(float a) {
        Mat4 m = Mat4::identity();
        float c = std::cos(a), s = std::sin(a);
        m.m[5] = c;  m.m[6] = s;
        m.m[9] = -s; m.m[10] = c;
        return m;
    }

    static Mat4 rot_y(float a) {
        Mat4 m = Mat4::identity();
        float c = std::cos(a), s = std::sin(a);
        m.m[0] = c;  m.m[2] = -s;
        m.m[8] = s;  m.m[10] = c;
        return m;
    }

public:
    bool ready() const { return loaded && cubemap != 0 && prog != 0 && vao != 0; }

    bool init_and_load() {
        if (loaded) return ready();
        loaded = true;

        const char* vs = R"(#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 uMVP;
out vec3 vDir;
void main() {
    vDir = vec3(aPos.x, aPos.y, -aPos.z);
    gl_Position = uMVP * vec4(aPos, 1.0);
}
)";
        const char* fs = R"(#version 330 core
in vec3 vDir;
uniform samplerCube uCube;
out vec4 FragColor;
void main() {
    FragColor = texture(uCube, vDir);
}
)";
        prog = create_program(vs, fs);
        if (!prog) return false;
        u_mvp = glGetUniformLocation(prog, "uMVP");
        u_cube = glGetUniformLocation(prog, "uCube");

        // Unit cube centered at origin (6 faces x 2 triangles = 36 vertices)
        static const float kVerts[] = {
            // +Z
            -1,-1, 1,  -1, 1, 1,   1, 1, 1,
            -1,-1, 1,   1, 1, 1,   1,-1, 1,
            // +X
             1,-1, 1,   1, 1, 1,   1, 1,-1,
             1,-1, 1,   1, 1,-1,   1,-1,-1,
            // -Z
             1,-1,-1,   1, 1,-1,  -1, 1,-1,
             1,-1,-1,  -1, 1,-1,  -1,-1,-1,
            // -X
            -1,-1,-1,  -1, 1,-1,  -1, 1, 1,
            -1,-1,-1,  -1, 1, 1,  -1,-1, 1,
            // -Y
            -1,-1,-1,  -1,-1, 1,   1,-1, 1,
            -1,-1,-1,   1,-1, 1,   1,-1,-1,
            // +Y
            -1, 1, 1,  -1, 1,-1,   1, 1,-1,
            -1, 1, 1,   1, 1,-1,   1, 1, 1,
        };
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(kVerts), kVerts, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
        glBindVertexArray(0);

        // OpenGL Table 8.19 cubemap order with vDir=(x,y,-z): +X=_1, -X=_3, +Y=_4(top), -Y=_5(bottom), +Z=_0(front), -Z=_2(back)
        static const char* kFaces[6] = {
            "mc_native/data/panorama_1.raw",
            "mc_native/data/panorama_3.raw",
            "mc_native/data/panorama_4.raw",
            "mc_native/data/panorama_5.raw",
            "mc_native/data/panorama_0.raw",
            "mc_native/data/panorama_2.raw",
        };
        glGenTextures(1, &cubemap);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cubemap);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

        bool all_ok = true;
        for (int i = 0; i < 6; i++) {
            uint32_t w = 0, h = 0;
            std::vector<uint8_t> data;
            if (!read_rgba_asset(kFaces[i], w, h, data) || w == 0 || h == 0) {
                all_ok = false;
                break;
            }
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGBA,
                         (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
        }
        if (!all_ok) {
            glDeleteTextures(1, &cubemap);
            cubemap = 0;
            return false;
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
#ifndef __ANDROID__
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
#endif
        return true;
    }

    void render(float aspect, float dt_sec, bool spin_enabled = true) {
        if (!ready()) return;
        constexpr float kPi = 3.14159265f;
        constexpr float kDeg = kPi / 180.0f;
        if (spin_enabled && dt_sec > 0.0f) {
            spin_deg = std::fmod(spin_deg + std::min(dt_sec, 0.25f) * 2.0f, 360.0f);
        }

        // Look straight into panorama_0 (+Z -> -Z via vDir flip) tilted slightly down, spinning smoothly
        Mat4 proj = Mat4::perspective(85.0f * kDeg, aspect, 0.05f, 10.0f);
        Mat4 mv = rot_x(10.0f * kDeg) * rot_y(-spin_deg * kDeg);
        Mat4 mvp = proj * mv;

        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);

        glUseProgram(prog);
        glUniformMatrix4fv(u_mvp, 1, GL_FALSE, mvp.m);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_CUBE_MAP, cubemap);
        glUniform1i(u_cube, 0);

        glBindVertexArray(vao);
        glDrawArrays(GL_TRIANGLES, 0, 36);
        glBindVertexArray(0);

        glDepthMask(GL_TRUE);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
    }
};
