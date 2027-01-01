#pragma once
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <cmath>
#include <algorithm>

struct Settings {
    int max_fps = 120;         // 0: Unlimited (无限制), 10..250 in steps of 10
    int render_distance = 12;  // 2..24 chunks
    float fov = 75.0f;         // 30..110 degrees
    bool vsync = true;         // Separate toggle like vanilla Minecraft
    bool shadows = true;       // Smooth lighting / ambient occlusion shadows
    bool show_sun_moon = true; // Sun, moon & stars in sky
    bool bright_lighting = false; // false: 原版昼夜, true: 高亮夜视
#ifdef __ANDROID__
    bool anim_textures = false;   // Disabled by default on Android to avoid Adreno glTexSubImage2D stalls
#else
    bool anim_textures = true;    // Animated water/lava/fire atlas tiles
#endif
    int gui_scale = 0;            // 0: 自动, 1..5 manual GUI scale
    bool baritone_break = false;
    bool baritone_place = false;
    bool baritone_parkour = true;
    bool baritone_sprint = true;
    bool baritone_sprint_jump = true;
    bool baritone_avoid_hazards = true;
    bool baritone_avoid_mobs = true;
    bool baritone_render_path = true;
    float freecam_speed = 14.0f;
    // Transient: current jump velocity multiplier from the Jump Boost mob effect
    // (1.0 = no boost). Set every tick by main.cpp; never saved to options.
    float baritone_jump_mul = 1.0f;
    // Transient: horizontal movement speed multiplier (Speed/Slowness effects and
    // server attributes). Scales how far a jump can carry.
    float baritone_speed_mul = 1.0f;

    const std::vector<int> fps_presets = { 30, 60, 90, 120, 144, 240, 0 };
    const std::vector<int> dist_presets = { 4, 6, 8, 10, 12, 16, 20, 24 };
    const std::vector<float> fov_presets = { 70.0f, 75.0f, 80.0f, 85.0f, 90.0f, 100.0f, 110.0f };

    void load(const std::string& path = "options_native.txt") {
        std::ifstream f(path);
        if (!f.is_open()) {
            std::ifstream vf("options.txt");
            if (vf.is_open()) {
                std::string line;
                while (std::getline(vf, line)) {
                    if (line.empty() || line[0] == '#') continue;
                    size_t eq = line.find(':');
                    if (eq == std::string::npos) eq = line.find('=');
                    if (eq == std::string::npos) continue;
                    std::string k = line.substr(0, eq);
                    std::string v = line.substr(eq + 1);
                    try {
                        if (k == "maxFps" || k == "max_fps") max_fps = std::stoi(v);
                        else if (k == "renderDistance" || k == "render_distance") render_distance = std::stoi(v);
                        else if (k == "enableVsync" || k == "vsync") vsync = (v == "1" || v == "true");
                    } catch (...) {}
                }
            }
            if (max_fps == 260 || max_fps < 0) max_fps = 0;
            render_distance = std::max(2, std::min(24, render_distance));
            save(path);
            return;
        }
        std::string line;
        while (std::getline(f, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' || line.back() == '\t')) {
                line.pop_back();
            }
            if (line.empty() || line[0] == '#') continue;
            size_t eq = line.find(':');
            if (eq == std::string::npos) eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
            size_t vs = v.find_first_not_of(" \t");
            if (vs != std::string::npos) v.erase(0, vs); else v.clear();
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r')) v.pop_back();
            try {
                if (k == "max_fps" || k == "maxFps") max_fps = std::stoi(v);
                else if (k == "render_distance" || k == "renderDistance") render_distance = std::stoi(v);
                else if (k == "fov") { float val = std::stof(v); if (val >= 30.0f && val <= 110.0f) fov = val; }
                else if (k == "vsync" || k == "enableVsync") vsync = (v == "1" || v == "true");
                else if (k == "shadows") shadows = (v == "1" || v == "true");
                else if (k == "show_sun_moon") show_sun_moon = (v == "1" || v == "true");
                else if (k == "bright_lighting") bright_lighting = (v == "1" || v == "true");
                else if (k == "anim_textures") anim_textures = (v == "1" || v == "true");
                else if (k == "gui_scale" || k == "guiScale") gui_scale = std::clamp(std::stoi(v), 0, 5);
                else if (k == "baritone_break") baritone_break = (v == "1" || v == "true");
                else if (k == "baritone_place") baritone_place = (v == "1" || v == "true");
                else if (k == "baritone_parkour") baritone_parkour = (v == "1" || v == "true");
                else if (k == "baritone_sprint") baritone_sprint = (v == "1" || v == "true");
                else if (k == "baritone_sprint_jump") baritone_sprint_jump = (v == "1" || v == "true");
                else if (k == "baritone_avoid_hazards") baritone_avoid_hazards = (v == "1" || v == "true");
                else if (k == "baritone_avoid_mobs") baritone_avoid_mobs = (v == "1" || v == "true");
                else if (k == "baritone_render_path") baritone_render_path = (v == "1" || v == "true");
                else if (k == "freecam_speed") { float sp = std::stof(v); freecam_speed = std::clamp(sp, 4.0f, 40.0f); }
            } catch (...) {}
        }
        if (max_fps == -1) { vsync = true; max_fps = 120; }
        if (max_fps >= 260 || max_fps < 0) max_fps = 0;
        render_distance = std::max(2, std::min(24, render_distance));
    }

    void save(const std::string& path = "options_native.txt") const {
        std::ofstream f(path);
        if (!f.is_open()) return;
        f << "max_fps:" << max_fps << "\n";
        f << "render_distance:" << render_distance << "\n";
        f << "fov:" << (int)fov << "\n";
        f << "vsync:" << (vsync ? 1 : 0) << "\n";
        f << "shadows:" << (shadows ? 1 : 0) << "\n";
        f << "show_sun_moon:" << (show_sun_moon ? 1 : 0) << "\n";
        f << "bright_lighting:" << (bright_lighting ? 1 : 0) << "\n";
        f << "anim_textures:" << (anim_textures ? 1 : 0) << "\n";
        f << "gui_scale:" << std::clamp(gui_scale, 0, 5) << "\n";
        f << "baritone_break:" << (baritone_break ? 1 : 0) << "\n";
        f << "baritone_place:" << (baritone_place ? 1 : 0) << "\n";
        f << "baritone_parkour:" << (baritone_parkour ? 1 : 0) << "\n";
        f << "baritone_sprint:" << (baritone_sprint ? 1 : 0) << "\n";
        f << "baritone_sprint_jump:" << (baritone_sprint_jump ? 1 : 0) << "\n";
        f << "baritone_avoid_hazards:" << (baritone_avoid_hazards ? 1 : 0) << "\n";
        f << "baritone_avoid_mobs:" << (baritone_avoid_mobs ? 1 : 0) << "\n";
        f << "baritone_render_path:" << (baritone_render_path ? 1 : 0) << "\n";
        f << "freecam_speed:" << (int)std::round(freecam_speed) << "\n";
    }

    // ---- Vanilla Slider Ratio & Text Helpers ----
    // Max FPS slider: steps 1..25 => 10..250 fps, step 26 => 0 (无限制)
    float get_fps_ratio() const {
        if (max_fps <= 0 || max_fps > 250) return 1.0f;
        int step = std::max(1, std::min(25, (max_fps + 5) / 10));
        return (float)(step - 1) / 25.0f;
    }

    void set_fps_from_ratio(float r) {
        r = std::max(0.0f, std::min(1.0f, r));
        int step = 1 + (int)std::round(r * 25.0f);
        if (step >= 26) max_fps = 0;
        else max_fps = step * 10;
    }

    std::string get_fps_slider_text() const {
        if (max_fps <= 0) return (const char*)u8"最大帧率：无限制";
        return std::string((const char*)u8"最大帧率：") + std::to_string(max_fps) + " fps";
    }

    std::string get_vsync_btn_text() const {
        return vsync ? (const char*)u8"垂直同步：开" : (const char*)u8"垂直同步：关";
    }

    std::string get_shadows_btn_text() const {
        return shadows ? (const char*)u8"平滑光照：开" : (const char*)u8"平滑光照：关";
    }

    std::string get_sun_moon_btn_text() const {
        return show_sun_moon ? (const char*)u8"显示太阳/月亮：开" : (const char*)u8"显示太阳/月亮：关";
    }

    std::string get_lighting_mode_btn_text() const {
        return bright_lighting ? (const char*)u8"光照模式：高亮夜视" : (const char*)u8"光照模式：原版昼夜";
    }

    std::string get_anim_textures_btn_text() const {
        return anim_textures ? (const char*)u8"动态纹理：开" : (const char*)u8"动态纹理：关";
    }

    void cycle_gui_scale() {
        gui_scale = (gui_scale + 1) % 6;
    }

    std::string get_gui_scale_btn_text() const {
        if (gui_scale <= 0) return (const char*)u8"界面尺寸：自动";
        return std::string((const char*)u8"界面尺寸：") + std::to_string(gui_scale);
    }

    // Render distance slider: 2..24 chunks
    float get_dist_ratio() const {
        return std::max(0.0f, std::min(1.0f, (float)(render_distance - 2) / 22.0f));
    }

    void set_dist_from_ratio(float r) {
        r = std::max(0.0f, std::min(1.0f, r));
        render_distance = 2 + (int)std::round(r * 22.0f);
    }

    std::string get_dist_slider_text() const {
        return std::string((const char*)u8"渲染距离：") + std::to_string(render_distance) + (const char*)u8"个区块";
    }

    // FOV slider: 30..110 degrees
    float get_fov_ratio() const {
        return std::max(0.0f, std::min(1.0f, (fov - 30.0f) / 80.0f));
    }

    void set_fov_from_ratio(float r) {
        r = std::max(0.0f, std::min(1.0f, r));
        fov = std::round(30.0f + r * 80.0f);
    }

    std::string get_fov_slider_text() const {
        int iv = (int)std::round(fov);
        if (iv == 70) return (const char*)u8"视野：普通 (70°)";
        if (iv == 110) return (const char*)u8"视野：广角 (110°)";
        return std::string((const char*)u8"视野：") + std::to_string(iv) + (const char*)u8"°";
    }

    // Compact ASCII-friendly F3 & chat labels
    std::string get_fps_label() const {
        if (max_fps <= 0) return (const char*)u8"无限制";
        return std::to_string(max_fps) + " fps";
    }

    std::string get_dist_label() const {
        return std::to_string(render_distance) + (const char*)u8"个区块";
    }

    std::string get_fov_label() const {
        return std::to_string((int)fov) + (const char*)u8"°";
    }

    void cycle_fps(int dir = 1) {
        int idx = 3;
        for (size_t i = 0; i < fps_presets.size(); i++) {
            if (fps_presets[i] == max_fps) { idx = (int)i; break; }
        }
        idx = (idx + dir + (int)fps_presets.size()) % (int)fps_presets.size();
        max_fps = fps_presets[idx];
        save();
    }

    void cycle_dist(int dir = 1) {
        render_distance = std::max(2, std::min(24, render_distance + dir * 2));
        save();
    }

    void cycle_fov(int dir = 1) {
        int idx = 1;
        for (size_t i = 0; i < fov_presets.size(); i++) {
            if (std::abs(fov_presets[i] - fov) < 1.0f) { idx = (int)i; break; }
        }
        idx = (idx + dir + (int)fov_presets.size()) % (int)fov_presets.size();
        fov = fov_presets[idx];
        save();
    }
};

inline Settings g_settings;
