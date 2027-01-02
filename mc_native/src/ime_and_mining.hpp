#pragma once
// Windows IME enforcement, cursor locking, block breaking, and screenshots

#ifndef MC_NI_COMPOSITIONSTR
#define MC_NI_COMPOSITIONSTR 0x0015
#endif
#ifndef MC_CPS_CANCEL
#define MC_CPS_CANCEL 0x0004
#endif
#ifndef MC_IACE_DEFAULT
#define MC_IACE_DEFAULT 0x0010
#endif
#ifndef MC_ISC_SHOWUIALL
#define MC_ISC_SHOWUIALL 0xC000000FUL
#endif
#ifndef WM_IME_SETCONTEXT
#define WM_IME_SETCONTEXT 0x0281
#endif
#ifndef WM_IME_STARTCOMPOSITION
#define WM_IME_STARTCOMPOSITION 0x010D
#endif
#ifndef WM_INPUTLANGCHANGEREQUEST
#define WM_INPUTLANGCHANGEREQUEST 0x0050
#endif




#ifdef _WIN32
void switch_to_english_ime(HWND hwnd);
#endif

void set_ime_enabled(bool enable);

class BlockBreakRenderer {
    GLuint prog = 0, vao = 0, tex = 0;
    DynamicVBO dyn_vbo;
    GLint u_proj = -1, u_view = -1, u_tex = -1;
public:
    void init();
    void render_stage(const Mat4& proj, const Mat4& view, int bx, int by, int bz, const Model* m, int stage);
};
inline BlockBreakRenderer g_break_renderer;

std::string get_held_item_name();

float calc_break_progress_per_tick(const std::string& bn, const std::string& item_name,
                                          bool on_ground, bool in_water);


void lock_mouse(bool lock);


void start_mining_block(const RaycastResult& block_res);

void tick_survival_mining(bool hold_mine, bool started_this_tick = false);


void save_screenshot_bmp(const char* filename);
bool save_rgba_to_png_file(const std::filesystem::path& out_path, int w, int h, const uint8_t* rgba);
void capture_world_thumbnail_64x64();

void append_utf8(std::string& s, uint32_t cp);
void pop_utf8(std::string& s);

