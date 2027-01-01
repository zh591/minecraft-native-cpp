#pragma once
// Lightweight modern OpenGL 3.3+ / OpenGL ES 3.0 loader and shader wrappers (Windows, Linux, Android)
#include "platform.hpp"
#ifdef __ANDROID__
  #include <GLES3/gl3.h>
  #include <EGL/egl.h>
  #include <android/log.h>
#else
  #include <GL/gl.h>
#endif
#include <cstdint>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <iostream>

#if !defined(_WIN32) && !defined(__ANDROID__)
#ifndef APIENTRY
#define APIENTRY
#endif
extern "C" void (*glXGetProcAddressARB(const GLubyte* procName))(void);
#endif

#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_TEXTURE_WRAP_R
#define GL_TEXTURE_WRAP_R 0x8072
#endif
#ifndef GL_TEXTURE_CUBE_MAP
#define GL_TEXTURE_CUBE_MAP 0x8513
#endif
#ifndef GL_TEXTURE_CUBE_MAP_POSITIVE_X
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
#endif
#ifndef GL_TEXTURE_CUBE_MAP_SEAMLESS
#define GL_TEXTURE_CUBE_MAP_SEAMLESS 0x884F
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_DYNAMIC_DRAW
#define GL_DYNAMIC_DRAW 0x88E8
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_INFO_LOG_LENGTH
#define GL_INFO_LOG_LENGTH 0x8B84
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
#endif

#ifdef __ANDROID__
inline void gl_set_swap_interval(int) {}
inline bool load_gl_extensions() { return true; }
#else
// GL function pointer types
typedef void (APIENTRY *PFNGLGENBUFFERSPROC) (GLsizei n, GLuint *buffers);
typedef void (APIENTRY *PFNGLBINDBUFFERPROC) (GLenum target, GLuint buffer);
typedef void (APIENTRY *PFNGLBUFFERDATAPROC) (GLenum target, ptrdiff_t size, const void *data, GLenum usage);
typedef void (APIENTRY *PFNGLBUFFERSUBDATAPROC) (GLenum target, ptrdiff_t offset, ptrdiff_t size, const void *data);
typedef void (APIENTRY *PFNGLDELETEBUFFERSPROC) (GLsizei n, const GLuint *buffers);
typedef void (APIENTRY *PFNGLGENVERTEXARRAYSPROC) (GLsizei n, GLuint *arrays);
typedef void (APIENTRY *PFNGLBINDVERTEXARRAYPROC) (GLuint array);
typedef void (APIENTRY *PFNGLDELETEVERTEXARRAYSPROC) (GLsizei n, const GLuint *arrays);
typedef void (APIENTRY *PFNGLENABLEVERTEXATTRIBARRAYPROC) (GLuint index);
typedef void (APIENTRY *PFNGLDISABLEVERTEXATTRIBARRAYPROC) (GLuint index);
typedef void (APIENTRY *PFNGLVERTEXATTRIBPOINTERPROC) (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer);

typedef GLuint (APIENTRY *PFNGLCREATESHADERPROC) (GLenum type);
typedef void (APIENTRY *PFNGLSHADERSOURCEPROC) (GLuint shader, GLsizei count, const char* const *string, const GLint *length);
typedef void (APIENTRY *PFNGLCOMPILESHADERPROC) (GLuint shader);
typedef void (APIENTRY *PFNGLGETSHADERIVPROC) (GLuint shader, GLenum pname, GLint *params);
typedef void (APIENTRY *PFNGLGETSHADERINFOLOGPROC) (GLuint shader, GLsizei bufSize, GLsizei *length, char *infoLog);
typedef void (APIENTRY *PFNGLDELETESHADERPROC) (GLuint shader);

typedef GLuint (APIENTRY *PFNGLCREATEPROGRAMPROC) (void);
typedef void (APIENTRY *PFNGLATTACHSHADERPROC) (GLuint program, GLuint shader);
typedef void (APIENTRY *PFNGLLINKPROGRAMPROC) (GLuint program);
typedef void (APIENTRY *PFNGLGETPROGRAMIVPROC) (GLuint program, GLenum pname, GLint *params);
typedef void (APIENTRY *PFNGLGETPROGRAMINFOLOGPROC) (GLuint program, GLsizei bufSize, GLsizei *length, char *infoLog);
typedef void (APIENTRY *PFNGLUSEPROGRAMPROC) (GLuint program);
typedef void (APIENTRY *PFNGLDELETEPROGRAMPROC) (GLuint program);

typedef GLint (APIENTRY *PFNGLGETUNIFORMLOCATIONPROC) (GLuint program, const char *name);
typedef void (APIENTRY *PFNGLUNIFORM1IPROC) (GLint location, GLint v0);
typedef void (APIENTRY *PFNGLUNIFORM1FPROC) (GLint location, GLfloat v0);
typedef void (APIENTRY *PFNGLUNIFORM2FPROC) (GLint location, GLfloat v0, GLfloat v1);
typedef void (APIENTRY *PFNGLUNIFORM3FPROC) (GLint location, GLfloat v0, GLfloat v1, GLfloat v2);
typedef void (APIENTRY *PFNGLUNIFORM4FPROC) (GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3);
typedef void (APIENTRY *PFNGLUNIFORMMATRIX4FVPROC) (GLint location, GLsizei count, GLboolean transpose, const GLfloat *value);

typedef void (APIENTRY *PFNGLACTIVETEXTUREPROC) (GLenum texture);
typedef void (APIENTRY *PFNGLGENERATEMIPMAPPROC) (GLenum target);
#ifdef _WIN32
typedef BOOL (APIENTRY *PFNWGLSWAPINTERVALEXTPROC) (int interval);
#endif
typedef void (APIENTRY *PFNGLGENFRAMEBUFFERSPROC) (GLsizei n, GLuint *framebuffers);
typedef void (APIENTRY *PFNGLBINDFRAMEBUFFERPROC) (GLenum target, GLuint framebuffer);
typedef void (APIENTRY *PFNGLDELETEFRAMEBUFFERSPROC) (GLsizei n, const GLuint *framebuffers);
typedef void (APIENTRY *PFNGLFRAMEBUFFERTEXTURE2DPROC) (GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
typedef void (APIENTRY *PFNGLGENRENDERBUFFERSPROC) (GLsizei n, GLuint *renderbuffers);
typedef void (APIENTRY *PFNGLBINDRENDERBUFFERPROC) (GLenum target, GLuint renderbuffer);
typedef void (APIENTRY *PFNGLDELETERENDERBUFFERSPROC) (GLsizei n, const GLuint *renderbuffers);
typedef void (APIENTRY *PFNGLRENDERBUFFERSTORAGEPROC) (GLenum target, GLenum internalformat, GLsizei width, GLsizei height);
typedef void (APIENTRY *PFNGLFRAMEBUFFERRENDERBUFFERPROC) (GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);
typedef GLenum (APIENTRY *PFNGLCHECKFRAMEBUFFERSTATUSPROC) (GLenum target);

// Function pointers live in mc_gl_fn to avoid redeclaration clashes with Mesa's <GL/gl.h> on Linux
namespace mc_gl_fn {
inline PFNGLGENBUFFERSPROC glGenBuffers = nullptr;
inline PFNGLBINDBUFFERPROC glBindBuffer = nullptr;
inline PFNGLBUFFERDATAPROC glBufferData = nullptr;
inline PFNGLBUFFERSUBDATAPROC glBufferSubData = nullptr;
inline PFNGLDELETEBUFFERSPROC glDeleteBuffers = nullptr;
inline PFNGLGENVERTEXARRAYSPROC glGenVertexArrays = nullptr;
inline PFNGLBINDVERTEXARRAYPROC glBindVertexArray = nullptr;
inline PFNGLDELETEVERTEXARRAYSPROC glDeleteVertexArrays = nullptr;
inline PFNGLENABLEVERTEXATTRIBARRAYPROC glEnableVertexAttribArray = nullptr;
inline PFNGLDISABLEVERTEXATTRIBARRAYPROC glDisableVertexAttribArray = nullptr;
inline PFNGLVERTEXATTRIBPOINTERPROC glVertexAttribPointer = nullptr;

inline PFNGLCREATESHADERPROC glCreateShader = nullptr;
inline PFNGLSHADERSOURCEPROC glShaderSource = nullptr;
inline PFNGLCOMPILESHADERPROC glCompileShader = nullptr;
inline PFNGLGETSHADERIVPROC glGetShaderiv = nullptr;
inline PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog = nullptr;
inline PFNGLDELETESHADERPROC glDeleteShader = nullptr;

inline PFNGLCREATEPROGRAMPROC glCreateProgram = nullptr;
inline PFNGLATTACHSHADERPROC glAttachShader = nullptr;
inline PFNGLLINKPROGRAMPROC glLinkProgram = nullptr;
inline PFNGLGETPROGRAMIVPROC glGetProgramiv = nullptr;
inline PFNGLGETPROGRAMINFOLOGPROC glGetProgramInfoLog = nullptr;
inline PFNGLUSEPROGRAMPROC glUseProgram = nullptr;
inline PFNGLDELETEPROGRAMPROC glDeleteProgram = nullptr;

inline PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation = nullptr;
inline PFNGLUNIFORM1IPROC glUniform1i = nullptr;
inline PFNGLUNIFORM1FPROC glUniform1f = nullptr;
inline PFNGLUNIFORM2FPROC glUniform2f = nullptr;
inline PFNGLUNIFORM3FPROC glUniform3f = nullptr;
inline PFNGLUNIFORM4FPROC glUniform4f = nullptr;
inline PFNGLUNIFORMMATRIX4FVPROC glUniformMatrix4fv = nullptr;

inline PFNGLACTIVETEXTUREPROC glActiveTexture = nullptr;
inline PFNGLGENERATEMIPMAPPROC glGenerateMipmap = nullptr;
#ifdef _WIN32
inline PFNWGLSWAPINTERVALEXTPROC wglSwapIntervalEXT = nullptr;
#endif
inline PFNGLGENFRAMEBUFFERSPROC glGenFramebuffers = nullptr;
inline PFNGLBINDFRAMEBUFFERPROC glBindFramebuffer = nullptr;
inline PFNGLDELETEFRAMEBUFFERSPROC glDeleteFramebuffers = nullptr;
inline PFNGLFRAMEBUFFERTEXTURE2DPROC glFramebufferTexture2D = nullptr;
inline PFNGLGENRENDERBUFFERSPROC glGenRenderbuffers = nullptr;
inline PFNGLBINDRENDERBUFFERPROC glBindRenderbuffer = nullptr;
inline PFNGLDELETERENDERBUFFERSPROC glDeleteRenderbuffers = nullptr;
inline PFNGLRENDERBUFFERSTORAGEPROC glRenderbufferStorage = nullptr;
inline PFNGLFRAMEBUFFERRENDERBUFFERPROC glFramebufferRenderbuffer = nullptr;
inline PFNGLCHECKFRAMEBUFFERSTATUSPROC glCheckFramebufferStatus = nullptr;
} // namespace mc_gl_fn

inline void* mc_get_gl_proc(const char* name) {
#ifdef _WIN32
    return (void*)wglGetProcAddress(name);
#else
    return (void*)glXGetProcAddressARB((const GLubyte*)name);
#endif
}

inline void gl_set_swap_interval(int interval) {
#ifdef _WIN32
    if (mc_gl_fn::wglSwapIntervalEXT) mc_gl_fn::wglSwapIntervalEXT(interval);
#else
    mc_plat::linux_set_swap_interval(interval);
#endif
}

inline bool load_gl_extensions() {
    #define LOAD_PROC(type, name) \
        mc_gl_fn::name = (type)mc_get_gl_proc(#name); \
        if (!mc_gl_fn::name) { std::cerr << "Failed to load GL proc: " << #name << "\n"; return false; }

    LOAD_PROC(PFNGLGENBUFFERSPROC, glGenBuffers);
    LOAD_PROC(PFNGLBINDBUFFERPROC, glBindBuffer);
    LOAD_PROC(PFNGLBUFFERDATAPROC, glBufferData);
    LOAD_PROC(PFNGLBUFFERSUBDATAPROC, glBufferSubData);
    LOAD_PROC(PFNGLDELETEBUFFERSPROC, glDeleteBuffers);
    LOAD_PROC(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays);
    LOAD_PROC(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray);
    LOAD_PROC(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays);
    LOAD_PROC(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray);
    LOAD_PROC(PFNGLDISABLEVERTEXATTRIBARRAYPROC, glDisableVertexAttribArray);
    LOAD_PROC(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer);

    LOAD_PROC(PFNGLCREATESHADERPROC, glCreateShader);
    LOAD_PROC(PFNGLSHADERSOURCEPROC, glShaderSource);
    LOAD_PROC(PFNGLCOMPILESHADERPROC, glCompileShader);
    LOAD_PROC(PFNGLGETSHADERIVPROC, glGetShaderiv);
    LOAD_PROC(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog);
    LOAD_PROC(PFNGLDELETESHADERPROC, glDeleteShader);

    LOAD_PROC(PFNGLCREATEPROGRAMPROC, glCreateProgram);
    LOAD_PROC(PFNGLATTACHSHADERPROC, glAttachShader);
    LOAD_PROC(PFNGLLINKPROGRAMPROC, glLinkProgram);
    LOAD_PROC(PFNGLGETPROGRAMIVPROC, glGetProgramiv);
    LOAD_PROC(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog);
    LOAD_PROC(PFNGLUSEPROGRAMPROC, glUseProgram);
    LOAD_PROC(PFNGLDELETEPROGRAMPROC, glDeleteProgram);

    LOAD_PROC(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation);
    LOAD_PROC(PFNGLUNIFORM1IPROC, glUniform1i);
    LOAD_PROC(PFNGLUNIFORM1FPROC, glUniform1f);
    LOAD_PROC(PFNGLUNIFORM2FPROC, glUniform2f);
    LOAD_PROC(PFNGLUNIFORM3FPROC, glUniform3f);
    LOAD_PROC(PFNGLUNIFORM4FPROC, glUniform4f);
    LOAD_PROC(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv);

    LOAD_PROC(PFNGLACTIVETEXTUREPROC, glActiveTexture);
    LOAD_PROC(PFNGLGENERATEMIPMAPPROC, glGenerateMipmap);

#ifdef _WIN32
    mc_gl_fn::wglSwapIntervalEXT = (PFNWGLSWAPINTERVALEXTPROC)mc_get_gl_proc("wglSwapIntervalEXT");
#endif
    mc_gl_fn::glGenFramebuffers = (PFNGLGENFRAMEBUFFERSPROC)mc_get_gl_proc("glGenFramebuffers");
    mc_gl_fn::glBindFramebuffer = (PFNGLBINDFRAMEBUFFERPROC)mc_get_gl_proc("glBindFramebuffer");
    mc_gl_fn::glDeleteFramebuffers = (PFNGLDELETEFRAMEBUFFERSPROC)mc_get_gl_proc("glDeleteFramebuffers");
    mc_gl_fn::glFramebufferTexture2D = (PFNGLFRAMEBUFFERTEXTURE2DPROC)mc_get_gl_proc("glFramebufferTexture2D");
    mc_gl_fn::glGenRenderbuffers = (PFNGLGENRENDERBUFFERSPROC)mc_get_gl_proc("glGenRenderbuffers");
    mc_gl_fn::glBindRenderbuffer = (PFNGLBINDRENDERBUFFERPROC)mc_get_gl_proc("glBindRenderbuffer");
    mc_gl_fn::glDeleteRenderbuffers = (PFNGLDELETERENDERBUFFERSPROC)mc_get_gl_proc("glDeleteRenderbuffers");
    mc_gl_fn::glRenderbufferStorage = (PFNGLRENDERBUFFERSTORAGEPROC)mc_get_gl_proc("glRenderbufferStorage");
    mc_gl_fn::glFramebufferRenderbuffer = (PFNGLFRAMEBUFFERRENDERBUFFERPROC)mc_get_gl_proc("glFramebufferRenderbuffer");
    mc_gl_fn::glCheckFramebufferStatus = (PFNGLCHECKFRAMEBUFFERSTATUSPROC)mc_get_gl_proc("glCheckFramebufferStatus");
    #undef LOAD_PROC
    return true;
}

#define glGenBuffers mc_gl_fn::glGenBuffers
#define glBindBuffer mc_gl_fn::glBindBuffer
#define glBufferData mc_gl_fn::glBufferData
#define glBufferSubData mc_gl_fn::glBufferSubData
#define glDeleteBuffers mc_gl_fn::glDeleteBuffers
#define glGenVertexArrays mc_gl_fn::glGenVertexArrays
#define glBindVertexArray mc_gl_fn::glBindVertexArray
#define glDeleteVertexArrays mc_gl_fn::glDeleteVertexArrays
#define glEnableVertexAttribArray mc_gl_fn::glEnableVertexAttribArray
#define glDisableVertexAttribArray mc_gl_fn::glDisableVertexAttribArray
#define glVertexAttribPointer mc_gl_fn::glVertexAttribPointer
#define glCreateShader mc_gl_fn::glCreateShader
#define glShaderSource mc_gl_fn::glShaderSource
#define glCompileShader mc_gl_fn::glCompileShader
#define glGetShaderiv mc_gl_fn::glGetShaderiv
#define glGetShaderInfoLog mc_gl_fn::glGetShaderInfoLog
#define glDeleteShader mc_gl_fn::glDeleteShader
#define glCreateProgram mc_gl_fn::glCreateProgram
#define glAttachShader mc_gl_fn::glAttachShader
#define glLinkProgram mc_gl_fn::glLinkProgram
#define glGetProgramiv mc_gl_fn::glGetProgramiv
#define glGetProgramInfoLog mc_gl_fn::glGetProgramInfoLog
#define glUseProgram mc_gl_fn::glUseProgram
#define glDeleteProgram mc_gl_fn::glDeleteProgram
#define glGetUniformLocation mc_gl_fn::glGetUniformLocation
#define glUniform1i mc_gl_fn::glUniform1i
#define glUniform1f mc_gl_fn::glUniform1f
#define glUniform2f mc_gl_fn::glUniform2f
#define glUniform3f mc_gl_fn::glUniform3f
#define glUniform4f mc_gl_fn::glUniform4f
#define glUniformMatrix4fv mc_gl_fn::glUniformMatrix4fv
#define glActiveTexture mc_gl_fn::glActiveTexture
#define glGenerateMipmap mc_gl_fn::glGenerateMipmap
#ifdef _WIN32
#define wglSwapIntervalEXT mc_gl_fn::wglSwapIntervalEXT
#endif
#define glGenFramebuffers mc_gl_fn::glGenFramebuffers
#define glBindFramebuffer mc_gl_fn::glBindFramebuffer
#define glDeleteFramebuffers mc_gl_fn::glDeleteFramebuffers
#define glFramebufferTexture2D mc_gl_fn::glFramebufferTexture2D
#define glGenRenderbuffers mc_gl_fn::glGenRenderbuffers
#define glBindRenderbuffer mc_gl_fn::glBindRenderbuffer
#define glDeleteRenderbuffers mc_gl_fn::glDeleteRenderbuffers
#define glRenderbufferStorage mc_gl_fn::glRenderbufferStorage
#define glFramebufferRenderbuffer mc_gl_fn::glFramebufferRenderbuffer
#define glCheckFramebufferStatus mc_gl_fn::glCheckFramebufferStatus
#endif // !__ANDROID__

// Persistent orphaned-streaming dynamic VBO to eliminate per-frame GPU allocation stalls
struct DynamicVBO {
    GLuint id = 0;
    size_t capacity = 0;

    void ensure_created() {
#ifdef __ANDROID__
        if (!id) glGenBuffers(1, &id);
#else
        if (!id && glGenBuffers) glGenBuffers(1, &id);
#endif
    }

    void destroy() {
#ifdef __ANDROID__
        if (id) glDeleteBuffers(1, &id);
#else
        if (id && glDeleteBuffers) glDeleteBuffers(1, &id);
#endif
        id = 0;
        capacity = 0;
    }

    void upload(const void* data, size_t bytes, GLenum usage = GL_STREAM_DRAW) {
        if (!data || bytes == 0) return;
        ensure_created();
        glBindBuffer(GL_ARRAY_BUFFER, id);
        if (bytes > capacity) {
            size_t next_cap = std::max<size_t>(4096, bytes);
            if (capacity > 0) next_cap = std::max(next_cap, capacity * 2);
            capacity = next_cap;
            glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)capacity, nullptr, usage);
        } else {
            // Buffer orphaning avoids stalling on in-flight GPU reads
            glBufferData(GL_ARRAY_BUFFER, (ptrdiff_t)capacity, nullptr, usage);
        }
        glBufferSubData(GL_ARRAY_BUFFER, 0, (ptrdiff_t)bytes, data);
    }
};

// Shader compiler helper (auto-translates "#version 330 core" -> GLSL ES 3.00 on Android)
inline GLuint compile_shader(GLenum type, const char* source) {
#ifdef __ANDROID__
    std::string es_src;
    if (source && std::strncmp(source, "#version 330 core", 17) == 0) {
        if (type == GL_FRAGMENT_SHADER) {
            es_src = "#version 300 es\nprecision mediump float;\nprecision highp int;\n";
        } else {
            es_src = "#version 300 es\nprecision highp float;\nprecision highp int;\n";
        }
        es_src += (source + 17);
        source = es_src.c_str();
    }
#endif
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &source, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::cerr << "Shader compile error:\n" << log << "\nSource:\n" << source << "\n";
#ifdef __ANDROID__
        __android_log_print(ANDROID_LOG_ERROR, "MC_NATIVE", "Shader compile error (%s):\n%s\nSource:\n%.800s",
                            type == GL_VERTEX_SHADER ? "VS" : "FS", log, source ? source : "");
#endif
        glDeleteShader(s);
        return 0;
    }
    return s;
}

inline GLuint create_program(const char* vs_src, const char* fs_src) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    if (!vs) return 0;
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!fs) { glDeleteShader(vs); return 0; }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        std::cerr << "Program link error:\n" << log << "\n";
#ifdef __ANDROID__
        __android_log_print(ANDROID_LOG_ERROR, "MC_NATIVE", "Program link error:\n%s", log);
#endif
        glDeleteProgram(prog);
        glDeleteShader(vs);
        glDeleteShader(fs);
        return 0;
    }

    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

// 4x4 Matrix math utilities
struct Mat4 {
    float m[16];

    static Mat4 identity() {
        Mat4 r{};
        r.m[0] = 1.0f; r.m[5] = 1.0f; r.m[10] = 1.0f; r.m[15] = 1.0f;
        return r;
    }

    static Mat4 perspective(float fov_rad, float aspect, float near_z, float far_z) {
        Mat4 r{};
        float tan_half = std::tan(fov_rad / 2.0f);
        r.m[0] = 1.0f / (aspect * tan_half);
        r.m[5] = 1.0f / tan_half;
        r.m[10] = -(far_z + near_z) / (far_z - near_z);
        r.m[11] = -1.0f;
        r.m[14] = -(2.0f * far_z * near_z) / (far_z - near_z);
        return r;
    }

    static Mat4 ortho(float left, float right, float bottom, float top, float near_z = -1.0f, float far_z = 1.0f) {
        Mat4 r{};
        r.m[0] = 2.0f / (right - left);
        r.m[5] = 2.0f / (top - bottom);
        r.m[10] = -2.0f / (far_z - near_z);
        r.m[12] = -(right + left) / (right - left);
        r.m[13] = -(top + bottom) / (top - bottom);
        r.m[14] = -(far_z + near_z) / (far_z - near_z);
        r.m[15] = 1.0f;
        return r;
    }

    static Mat4 look_at(float eyex, float eyey, float eyez, float yaw, float pitch) {
        // Build rotation matrix from yaw (around Y) and pitch (around X)
        float cos_p = std::cos(pitch);
        float sin_p = std::sin(pitch);
        float cos_y = std::cos(yaw);
        float sin_y = std::sin(yaw);

        // Forward vector
        float fx = -sin_y * cos_p;
        float fy = sin_p;
        float fz = -cos_y * cos_p;

        // Right vector
        float rx = cos_y;
        float ry = 0.0f;
        float rz = -sin_y;

        // Up vector = Right x Forward
        float ux = ry * fz - rz * fy;
        float uy = rz * fx - rx * fz;
        float uz = rx * fy - ry * fx;

        Mat4 res = identity();
        res.m[0] = rx; res.m[4] = ry; res.m[8]  = rz; res.m[12] = -(rx * eyex + ry * eyey + rz * eyez);
        res.m[1] = ux; res.m[5] = uy; res.m[9]  = uz; res.m[13] = -(ux * eyex + uy * eyey + uz * eyez);
        res.m[2] = -fx; res.m[6] = -fy; res.m[10] = -fz; res.m[14] = fx * eyex + fy * eyey + fz * eyez;
        res.m[3] = 0.0f; res.m[7] = 0.0f; res.m[11] = 0.0f; res.m[15] = 1.0f;
        return res;
    }

    Mat4 operator*(const Mat4& b) const {
        Mat4 r{};
        for (int col = 0; col < 4; col++) {
            for (int row = 0; row < 4; row++) {
                float sum = 0.0f;
                for (int k = 0; k < 4; k++) {
                    sum += m[k * 4 + row] * b.m[col * 4 + k];
                }
                r.m[col * 4 + row] = sum;
            }
        }
        return r;
    }
};

struct Frustum {
    float planes[6][4]; // ax + by + cz + d >= 0

    void extract(const Mat4& clip) {
        // Left
        planes[0][0] = clip.m[3]  + clip.m[0];  planes[0][1] = clip.m[7]  + clip.m[4];
        planes[0][2] = clip.m[11] + clip.m[8];  planes[0][3] = clip.m[15] + clip.m[12];
        // Right
        planes[1][0] = clip.m[3]  - clip.m[0];  planes[1][1] = clip.m[7]  - clip.m[4];
        planes[1][2] = clip.m[11] - clip.m[8];  planes[1][3] = clip.m[15] - clip.m[12];
        // Bottom
        planes[2][0] = clip.m[3]  + clip.m[1];  planes[2][1] = clip.m[7]  + clip.m[5];
        planes[2][2] = clip.m[11] + clip.m[9];  planes[2][3] = clip.m[15] + clip.m[13];
        // Top
        planes[3][0] = clip.m[3]  - clip.m[1];  planes[3][1] = clip.m[7]  - clip.m[5];
        planes[3][2] = clip.m[11] - clip.m[9];  planes[3][3] = clip.m[15] - clip.m[13];
        // Near
        planes[4][0] = clip.m[3]  + clip.m[2];  planes[4][1] = clip.m[7]  + clip.m[6];
        planes[4][2] = clip.m[11] + clip.m[10]; planes[4][3] = clip.m[15] + clip.m[14];
        // Far
        planes[5][0] = clip.m[3]  - clip.m[2];  planes[5][1] = clip.m[7]  - clip.m[6];
        planes[5][2] = clip.m[11] - clip.m[10]; planes[5][3] = clip.m[15] - clip.m[14];

        for (int i = 0; i < 6; i++) {
            float len = std::hypot(planes[i][0], planes[i][1], planes[i][2]);
            if (len > 0.0f) {
                planes[i][0] /= len; planes[i][1] /= len;
                planes[i][2] /= len; planes[i][3] /= len;
            }
        }
    }

    inline bool is_box_visible(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) const {
        for (int i = 0; i < 6; i++) {
            float px = (planes[i][0] > 0.0f) ? maxX : minX;
            float py = (planes[i][1] > 0.0f) ? maxY : minY;
            float pz = (planes[i][2] > 0.0f) ? maxZ : minZ;
            if (planes[i][0] * px + planes[i][1] * py + planes[i][2] * pz + planes[i][3] < 0.0f) {
                return false;
            }
        }
        return true;
    }
};
