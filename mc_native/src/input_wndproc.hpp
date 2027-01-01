#pragma once
// Cross-platform window event handlers (mouse, raw look, keyboard, chat, menu, and inventory input)
#include "platform.hpp"

void on_window_resize(int w, int h);
void on_window_focus_lost();
void on_window_focus_gained();
void on_raw_mouse_delta(int dx, int dy);
void on_key_down(int vk, bool is_repeat, bool is_rshift);
void on_key_up(int vk);
void on_char_input(uint32_t cp);
void on_mouse_move(int mx, int my, bool lmb_held);
void on_mouse_lbutton_down(int mx, int my);
void on_mouse_lbutton_up();
void on_mouse_rbutton_down(int mx, int my);
void on_mouse_rbutton_up();
void on_mouse_mbutton_down();
void on_mouse_wheel(int delta);

#ifdef _WIN32
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
#endif
bool place_recipe_into_container(int recipe_idx, bool shift_max);
void perform_right_click_action(bool is_repeat);
