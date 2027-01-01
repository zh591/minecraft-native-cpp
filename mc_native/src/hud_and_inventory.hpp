#pragma once
// 2D HUD, survival bars, F3 debug overlay, chat, nametags, Meteor HUD/ClickGUI, and Inventory
#include "game_tick.hpp"

void render_2d_hud(const GameLoopState& gs, float ex, float ey, float ez,
                          bool render_world, bool underwater, const RaycastResult& hit, double dt);

void render_hud_overlays(const GameLoopState& gs, const Mat4& proj, const Mat4& view,
                                float ex, float ey, float ez, bool render_world);

void render_inventory_screen();
