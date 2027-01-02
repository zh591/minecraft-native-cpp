#pragma once
#include "app_state.hpp"

// Shared PC & Android camera view-bob (GameRenderer.bobView) and hurt tilt (GameRenderer.bobHurt).
inline void apply_camera_bob_and_hurt(Mat4& view) {
    if (g_freecam.active) return;

    float roll = 0.0f, pitch_bob = 0.0f, bob_y_cam = 0.0f, bob_x_cam = 0.0f;
    if (g_camera_mode == 0 && g_walk_bob > 0.005f) {
        bob_x_cam = std::sin(g_walk_dist * PI_F) * g_walk_bob * 0.05f;
        bob_y_cam = -std::abs(std::cos(g_walk_dist * PI_F) * g_walk_bob * 0.08f);
        roll += std::sin(g_walk_dist * PI_F) * g_walk_bob * 0.0052f;
        pitch_bob = std::abs(std::cos(g_walk_dist * PI_F - 0.2f) * g_walk_bob) * 0.0087f;
    }
    if (g_hurt_tilt_timer > 0.0f) {
        // Vanilla GameRenderer.bobHurt roll: 0.5s duration, 14 degrees peak
        float ht = std::clamp(g_hurt_tilt_timer / 0.5f, 0.0f, 1.0f);
        float ht4 = ht * ht * ht * ht;
        roll += -std::sin(ht4 * PI_F) * 0.244346f;
    }
    if (std::abs(roll) > 1e-4f || std::abs(pitch_bob) > 1e-4f ||
        std::abs(bob_x_cam) > 1e-4f || std::abs(bob_y_cam) > 1e-4f) {
        Mat4 rz = Mat4::identity();
        float cr = std::cos(roll), sr = std::sin(roll);
        rz.m[0] = cr; rz.m[1] = sr;
        rz.m[4] = -sr; rz.m[5] = cr;
        Mat4 rx = Mat4::identity();
        float cp = std::cos(pitch_bob), sp = std::sin(pitch_bob);
        rx.m[5] = cp; rx.m[6] = sp;
        rx.m[9] = -sp; rx.m[10] = cp;
        Mat4 tr = Mat4::identity();
        tr.m[12] = bob_x_cam;
        tr.m[13] = bob_y_cam;
        view = tr * rz * rx * view;
    }
}
