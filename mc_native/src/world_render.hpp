#pragma once
// 3D world rendering: sky, opaque/translucent terrain, signs, entities, Baritone path, ESP, hand
#include "game_tick.hpp"

void render_world_3d(GameLoopState& gs, const Mat4& proj, const Mat4& view,
                            float ex, float ey, float ez, float cam_yaw, float cam_pitch,
                            float eff_fov, float aspect, bool underwater, int64_t cur_day_time,
                            bool eff_bright, const DayNightParams& dn, bool render_world,
                            double dt, RaycastResult& hit);
