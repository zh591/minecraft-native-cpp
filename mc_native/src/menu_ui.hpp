#pragma once
// Pause, Server List, Options, Video, Startup Config, and Direct/Add Server menus

void connect_to_server(const std::string& addr, const std::string& user,
                              const std::string& login_cmd, bool persist_last);

struct MenuRect { float x = 0, y = 0, w = 0, h = 0; };

inline bool rect_hit(float mx, float my, const MenuRect& r) {
    return mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h;
}

struct TitleMenuRects {
    float gs = 1.0f;
    MenuRect logo, edition;
    MenuRect singleplayer, multiplayer, config, options, quit;
    float splash_cx = 0.0f, splash_cy = 0.0f;
};

TitleMenuRects get_title_menu_rects();

struct PauseMenuRects {
    MenuRect resume, options, servers, freecam, disconnect;
    
    float title_y = 0.0f, gs = 1.0f;
};

PauseMenuRects get_pause_menu_rects(const MenuLayout& L);

struct OptionsMenuRects {
    MenuRect fov, fps, video, config, f3, fs, meteor, done;
};

OptionsMenuRects get_options_menu_rects(const MenuLayout& L);

float get_server_row_stride(const MenuLayout& L);

MenuRect server_row_rect(const MenuLayout& L, int vis_idx);

void get_server_footer_rects(const MenuLayout& L, MenuRect r1[3], MenuRect r2[4]);

MenuRect get_server_options_rect(const MenuLayout& L);
MenuRect get_server_singleplayer_rect(const MenuLayout& L);
void open_singleplayer_page();
void open_create_world_page();
void join_selected_world();
void create_and_join_world();
void refresh_sp_world_icons();
void get_sp_footer_rects(const MenuLayout& L, MenuRect r1[2], MenuRect r2[3]);
void get_sp_delete_modal_rects(MenuRect& del_btn, MenuRect& cancel_btn, float& gs);
void get_create_world_tab_rects(const MenuLayout& L, MenuRect tabs[3]);
void get_create_world_rects(const MenuLayout& L, MenuRect& name_r, MenuRect& seed_r, MenuRect grid[8]);
int sp_cycle_random_tick_speed(int cur);

void get_modal_footer_rects(const MenuLayout& L, MenuRect& primary, MenuRect& cancel);

int get_form_field_count(MenuPage page);

void get_form_field_rects(const MenuLayout& L, MenuPage page, MenuRect out[4]);

std::string* active_input_field();
size_t hit_test_text_input_cursor(const MenuRect& r, float s, float ts, const std::string& value, float click_x, size_t scroll);

void open_direct_connect_page();

void open_add_server_page(int edit_idx);

void join_selected_server();

void save_config_form();

void submit_server_form();



void render_menu_screens(bool render_world);
void update_world_loading_screen();
void render_world_loading_screen(float aspect, double dt);
void cancel_world_loading();

struct DeathScreenRects {
    float gs = 2.0f;
    float title_y = 0.0f;
    float cause_y = 0.0f;
    float score_y = 0.0f;
    MenuRect btn_respawn;
    MenuRect btn_title;
    float confirm_title_y = 0.0f;
    MenuRect btn_confirm_quit;
    MenuRect btn_confirm_respawn;
};
DeathScreenRects get_death_screen_rects();
void render_death_screen(double dt);
void disconnect_to_title_screen();
