#pragma once
#include <chrono>

// Shared background CPU preload hooks defined in main.cpp (used by both PC and Android).
void start_bg_cpu_preload();
void join_bg_cpu_preload();

#ifndef __ANDROID__
// Runs CLI headless/smoke test hooks once per PC frame.
int run_headless_cli_tests(bool render_world, double dt, int menu_frame_idx,
                           const std::chrono::high_resolution_clock::time_point& frame_start,
                           bool s_auto_snap);
#endif
