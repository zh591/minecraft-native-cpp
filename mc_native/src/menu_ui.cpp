#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "automation_bridge.hpp"
#include "menu_ui.hpp"
#include "input_wndproc.hpp"
#include "game_tick.hpp"
#include "world_render.hpp"
#include "hud_and_inventory.hpp"

void connect_to_server(const std::string& addr, const std::string& user,
                              const std::string& login_cmd, bool persist_last) {
    std::string h;
    int p = 25565;
    ClientConfig::parse_host_port(addr, h, p);
    std::string u = ClientConfig::trim(user);
    if (u.empty()) u = "Steve";
    std::string cmd = ClientConfig::trim(login_cmd);

    g_target_host = h;
    g_target_port = p;
    g_target_user = u;
    g_active_login_cmd = cmd;
    g_auto_login_sent = false;
    g_spawned_elapsed = 0.0f;

    if (persist_last) {
        std::string norm_addr = h + ":" + std::to_string(p);
        g_client_cfg.last_server = norm_addr;
        g_client_cfg.last_user = u;
        g_client_cfg.last_login_cmd = cmd;
        sync_config_form_from_cfg();
        g_client_cfg.save_config(exe_dir());
    }

    bool skip_loading_ui = !g_test_loading_flag &&
                           (g_test_meteor_tabs_flag || g_test_recipe_open_inv_flag || g_test_use_items_flag ||
                            g_test_baritone_has_goal || g_test_altoclef_flag || g_test_altoclef_get_flag ||
                            g_test_altoclef_shelter_flag || g_test_singleplayer_flag || g_test_pause_flag ||
                            g_test_options_flag || g_test_sky_clouds_flag || g_test_chat_suggest_flag ||
                            g_test_flight_flag || g_test_water_swim_flag || g_test_mob_dodge_flag ||
                            g_test_util_ui_flag || g_test_meteor_gui_flag || !g_test_meteor_settings_id.empty() ||
                            g_test_meteor_esp_flag || g_test_meteor_xray_flag || g_test_manual_mine_flag ||
                            g_test_freecam_pick_flag || g_test_open_pos_flag || g_test_creative_flag ||
                            g_test_f5_f3_flag || g_test_gm_switcher_flag || g_test_pause_quit_flag ||
                            g_test_item_arc_flag || g_test_combat_feel_flag || g_test_night_break_flag ||
                            g_test_visual_fixes_flag || g_test_polish11_flag || g_test_hurt_hands_flag);

    if (!g_world_loading.active && !skip_loading_ui) {
        g_world_loading.begin_multiplayer(h + ":" + std::to_string(p));
    } else if (g_world_loading.active) {
        g_world_loading.connect_started = true;
    }

    // If joining an external server, stop any running embedded singleplayer world
    if (persist_last && g_embedded_srv.is_running()) {
        g_client.disconnect();
        g_embedded_srv.stop_world();
    }
    ensure_gameplay_assets_ready();
    g_client.protocol_override = (h == "127.0.0.1" && g_embedded_srv.is_running() && p == g_embedded_srv.active_port())
                                     ? 776 : g_client_cfg.protocol_override;
    g_client.connect_to(g_target_host, (uint16_t)g_target_port, g_target_user);
    g_menu_open = false;
    g_focused_field = 0;
    lock_mouse(!g_world_loading.active);
}
TitleMenuRects get_title_menu_rects() {
    TitleMenuRects T{};
    float gs = get_gui_scale();
    float W = (float)g_win_w / gs;
    float H = (float)g_win_h / gs;
    T.gs = gs;
    T.logo = { std::floor((W * 0.5f - 128.0f) * gs), std::floor(30.0f * gs),
               std::floor(256.0f * gs), std::floor(44.0f * gs) };
    T.edition = { std::floor((W * 0.5f - 64.0f) * gs), std::floor(67.0f * gs),
                  std::floor(128.0f * gs), std::floor(14.0f * gs) };
    T.splash_cx = (W * 0.5f + 123.0f) * gs;
    T.splash_cy = 69.0f * gs;
    float y0 = std::max(std::floor(H * 0.25f + 48.0f), 96.0f);
    float x0 = std::floor((W * 0.5f - 100.0f) * gs);
    float w = std::floor(200.0f * gs);
    float hw = std::floor(98.0f * gs);
    float bh = std::floor(20.0f * gs);
    T.singleplayer = { x0, std::floor(y0 * gs), w, bh };
    T.multiplayer  = { x0, std::floor((y0 + 24.0f) * gs), w, bh };
    T.config       = { x0, std::floor((y0 + 48.0f) * gs), w, bh };
    T.options      = { x0, std::floor((y0 + 84.0f) * gs), hw, bh };
    T.quit         = { std::floor((W * 0.5f + 2.0f) * gs), std::floor((y0 + 84.0f) * gs), hw, bh };
    return T;
}
PauseMenuRects get_pause_menu_rects(const MenuLayout& L) {
    // Vanilla 26.x pause screen: 204x20 full buttons, 98x20 half buttons, 8px column gap, 4px row gap
    (void)L;
    PauseMenuRects P{};
    float gs = get_gui_scale();
    float w = 204.0f * gs, hw = 98.0f * gs, gap = 8.0f * gs, bh = 20.0f * gs, rg = 4.0f * gs;
    float total = 3.0f * bh + 2.0f * rg;
    float x0 = std::floor(((float)g_win_w - w) * 0.5f);
    // Vertically centre the (title + buttons) block so the screen looks balanced
    float block = total + 24.0f * gs;
    float y0 = std::floor(((float)g_win_h - block) * 0.5f + 24.0f * gs);
    y0 = std::max(y0, 24.0f * gs);
    float y = y0;
    P.gs = gs;
    P.title_y = std::floor(y0 - 24.0f * gs);
    P.resume = { x0, y, w, bh }; y += bh + rg;

    P.options = { x0, y, hw, bh };
    P.servers = { x0 + hw + gap, y, hw, bh }; y += bh + rg;
    P.disconnect = { x0, y, w, bh };
    return P;
}
OptionsMenuRects get_options_menu_rects(const MenuLayout& L) {
    OptionsMenuRects O{};
    float row_step = std::floor(52.0f * L.s);
    float total_h = 3.0f * row_step + L.btn_h;
    float y0 = std::floor(L.hdr_h + ((L.ftr_y - L.hdr_h) - total_h) * 0.5f);
    O.fov    = { L.left_x,  y0,                  L.col_w,  L.btn_h };
    O.fps    = { L.right_x, y0,                  L.col_w,  L.btn_h };
    O.video  = { L.left_x,  y0 + row_step,       L.col_w,  L.btn_h };
    O.config = { L.right_x, y0 + row_step,       L.col_w,  L.btn_h };
    O.f3     = { L.left_x,  y0 + row_step * 2.0f, L.col_w, L.btn_h };
    O.fs     = { L.right_x, y0 + row_step * 2.0f, L.col_w, L.btn_h };
    O.meteor = { L.left_x,  y0 + row_step * 3.0f, L.full_w, L.btn_h };
    O.done   = { L.done_x,  L.done_y, L.done_w, L.btn_h };
    return O;
}
float get_server_row_stride(const MenuLayout& L) {
    return std::floor(80.0f * L.s);
}
MenuRect server_row_rect(const MenuLayout& L, int vis_idx) {
    float pad = std::floor(10.0f * L.s);
    float stride = get_server_row_stride(L);
    float row_h = std::floor(72.0f * L.s);
    return { L.left_x + pad, L.list_y + pad * 0.6f + vis_idx * stride, L.full_w - pad * 2.0f, row_h };
}
void get_server_footer_rects(const MenuLayout& L, MenuRect r1[3], MenuRect r2[4]) {
    float bh = std::floor(40.0f * L.s);
    float vgap = std::floor(8.0f * L.s);
    float hgap = std::floor(10.0f * L.s);
    float y1 = L.ftr_y + std::floor(12.0f * L.s);
    float y2 = y1 + bh + vgap;

    float w1 = std::floor((L.full_w - 2.0f * hgap) / 3.0f);
    for (int i = 0; i < 3; i++) {
        r1[i] = { L.left_x + i * (w1 + hgap), y1, (i == 2) ? (L.full_w - 2.0f * (w1 + hgap)) : w1, bh };
    }
    float w2 = std::floor((L.full_w - 3.0f * hgap) / 4.0f);
    for (int i = 0; i < 4; i++) {
        r2[i] = { L.left_x + i * (w2 + hgap), y2, (i == 3) ? (L.full_w - 3.0f * (w2 + hgap)) : w2, bh };
    }
}
MenuRect get_server_options_rect(const MenuLayout& L) {
    float bw = std::floor(118.0f * L.s);
    float bh = std::floor(34.0f * L.s);
    return { (float)g_win_w - bw - std::floor(14.0f * L.s), std::floor((L.hdr_h - bh) * 0.5f), bw, bh };
}
MenuRect get_server_singleplayer_rect(const MenuLayout& L) {
    float bw = std::floor(126.0f * L.s);
    float bh = std::floor(34.0f * L.s);
    return { std::floor(14.0f * L.s), std::floor((L.hdr_h - bh) * 0.5f), bw, bh };
}
void get_sp_footer_rects(const MenuLayout& L, MenuRect r1[2], MenuRect r2[3]) {
    float bh = std::floor(40.0f * L.s);
    float vgap = std::floor(8.0f * L.s);
    float hgap = std::floor(10.0f * L.s);
    float y1 = L.ftr_y + std::floor(12.0f * L.s);
    float y2 = y1 + bh + vgap;

    float w1 = std::floor((L.full_w - hgap) / 2.0f);
    r1[0] = { L.left_x, y1, w1, bh };
    r1[1] = { L.left_x + w1 + hgap, y1, L.full_w - w1 - hgap, bh };

    float w2 = std::floor((L.full_w - 2.0f * hgap) / 3.0f);
    for (int i = 0; i < 3; i++) {
        r2[i] = { L.left_x + i * (w2 + hgap), y2, (i == 2) ? (L.full_w - 2.0f * (w2 + hgap)) : w2, bh };
    }
}
void get_sp_delete_modal_rects(MenuRect& del_btn, MenuRect& cancel_btn, float& gs) {
    gs = get_gui_scale();
    float bw = std::floor(std::min(150.0f * gs, ((float)g_win_w - 28.0f * gs) * 0.5f));
    float bh = std::floor(20.0f * gs);
    float gap = std::floor(8.0f * gs);
    float total_w = bw * 2.0f + gap;
    float x0 = std::floor(((float)g_win_w - total_w) * 0.5f);
    float y0 = std::floor((float)g_win_h * 0.5f + 22.0f * gs);
    del_btn = { x0, y0, bw, bh };
    cancel_btn = { x0 + bw + gap, y0, bw, bh };
}
void refresh_sp_world_icons() {
    for (auto& kv : g_sp_world_icon_tex) {
        if (kv.second) glDeleteTextures(1, &kv.second);
    }
    g_sp_world_icon_tex.clear();
    for (const auto& w : g_sp_worlds) {
        if (w.icon_path.empty()) continue;
        std::ifstream f(std::filesystem::u8path(w.icon_path), std::ios::binary);
        if (!f) continue;
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (bytes.empty()) continue;
        int iw = 0, ih = 0;
        std::vector<uint8_t> rgba;
        if (!mc_png::decode_rgba(bytes, iw, ih, rgba, 512) || iw <= 0 || ih <= 0) continue;
        GLuint tid = 0;
        glGenTextures(1, &tid);
        glBindTexture(GL_TEXTURE_2D, tid);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, iw, ih, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        g_sp_world_icon_tex[w.name] = tid;
    }
}
void get_create_world_tab_rects(const MenuLayout& L, MenuRect tabs[3]) {
    float gap = std::floor(8.0f * L.s);
    float th = std::floor(34.0f * L.s);
    float tw = std::floor(std::min(180.0f * L.s, (L.full_w - 2.0f * gap) / 3.0f));
    float total = tw * 3.0f + gap * 2.0f;
    float x0 = std::floor(L.cx - total * 0.5f);
    float y0 = L.hdr_h + std::floor(14.0f * L.s);
    for (int i = 0; i < 3; i++) {
        tabs[i] = { x0 + i * (tw + gap), y0, tw, th };
    }
}
void get_create_world_rects(const MenuLayout& L, MenuRect& name_r, MenuRect& seed_r, MenuRect grid[8]) {
    float cy0 = L.hdr_h + std::floor(76.0f * L.s);
    float row_step = std::floor(52.0f * L.s);
    name_r = { L.left_x, cy0 + std::floor(22.0f * L.s), L.full_w, L.btn_h };
    seed_r = { L.left_x, cy0 + std::floor(22.0f * L.s), L.full_w, L.btn_h };
    if (g_sp_create_tab == 2) {
        float gy0 = cy0 + std::floor(10.0f * L.s);
        for (int i = 0; i < 8; i++) {
            int col = i % 2, row = i / 2;
            grid[i] = { (col == 0) ? L.left_x : L.right_x, gy0 + row * row_step, L.col_w, L.btn_h };
        }
    } else {
        float gy0 = cy0 + std::floor(92.0f * L.s);
        for (int i = 0; i < 8; i++) {
            int col = i % 2, row = i / 2;
            grid[i] = { (col == 0) ? L.left_x : L.right_x, gy0 + row * row_step, L.col_w, L.btn_h };
        }
    }
}
int sp_cycle_random_tick_speed(int cur) {
    static const int kVals[6] = { 0, 1, 3, 10, 30, 100 };
    for (int i = 0; i < 6; i++) {
        if (kVals[i] == cur) return kVals[(i + 1) % 6];
    }
    return 3;
}
void open_singleplayer_page() {
    g_sp_worlds = g_embedded_srv.scan_worlds(exe_dir());
    refresh_sp_world_icons();
    if (g_sp_selected >= (int)g_sp_worlds.size()) g_sp_selected = std::max(0, (int)g_sp_worlds.size() - 1);
    g_sp_delete_confirm_idx = -1;
    g_sp_delete_modal_open = false;
    g_sp_status_msg.clear();
    g_menu_page = MenuPage::SINGLEPLAYER;
    g_focused_field = 0;
}
void open_create_world_page() {
    g_sp_new_name = "New World";
    g_sp_new_seed.clear();
    g_sp_new_opts = SingleplayerWorldOptions{};
    g_sp_create_tab = 0;
    g_sp_status_msg.clear();
    g_menu_page = MenuPage::CREATE_WORLD;
    g_focused_field = 1;
    g_field_cursor = std::string::npos;
    g_field_scroll = 0;
}
static void start_and_join_embedded_world(const std::string& wname, const std::string& seed, const SingleplayerWorldOptions& opts) {
    std::string user = ClientConfig::trim(g_client_cfg.last_user);
    if (user.empty()) user = "Steve";
    g_sp_pending_icon_rgba.clear();
    g_sp_capture_icon_now = false;
    g_sp_icon_captured_once = false;
    g_world_loading.begin_singleplayer(wname, user);
    g_menu_open = false;
    g_focused_field = 0;
    lock_mouse(false);

    std::string bdir = exe_dir();
    g_world_loading.sp_boot_thread = std::thread([bdir, wname, seed, opts]() {
        int port = 0;
        std::string err;
        bool ok = g_embedded_srv.start_world_ex(bdir, wname, seed, opts, port, err);
        if (ok && port > 0) {
            log_debug("[SP] started embedded world '" + wname + "' on 127.0.0.1:" + std::to_string(port));
            g_world_loading.sp_ready_port.store(port);
            g_world_loading.sp_boot_state.store(2);
        } else {
            {
                std::lock_guard<std::mutex> lk(g_world_loading.sp_mtx);
                g_world_loading.sp_boot_err = err.empty() ? "Embedded server failed to start" : err;
            }
            log_debug("[SP] failed to start world: " + err);
            g_world_loading.sp_boot_state.store(3);
        }
    });
}
void join_selected_world() {
    if (g_sp_selected < 0 || g_sp_selected >= (int)g_sp_worlds.size()) return;
    const auto& we = g_sp_worlds[g_sp_selected];
    start_and_join_embedded_world(we.name, "", we.opts);
}
void create_and_join_world() {
    std::string raw = ClientConfig::trim(g_sp_new_name);
    if (raw.empty()) raw = "New World";
    std::string unique_name = EmbeddedServerManager::make_unique_world_folder(raw);
    start_and_join_embedded_world(unique_name, ClientConfig::trim(g_sp_new_seed), g_sp_new_opts);
}
void get_modal_footer_rects(const MenuLayout& L, MenuRect& primary, MenuRect& cancel) {
    float gap = std::floor(20.0f * L.s);
    float bw = std::floor(std::min(220.0f * L.s, (L.full_w - gap) * 0.5f));
    float tot = bw * 2.0f + gap;
    float x0 = std::floor(L.cx - tot * 0.5f);
    float y0 = L.ftr_y + std::floor((L.ftr_h - L.btn_h) * 0.5f);
    primary = { x0, y0, bw, L.btn_h };
    cancel = { x0 + bw + gap, y0, bw, L.btn_h };
}
int get_form_field_count(MenuPage page) {
    if (page == MenuPage::DIRECT_CONNECT || page == MenuPage::CONFIG) return 3;
    if (page == MenuPage::ADD_EDIT_SERVER) return 4;
    if (page == MenuPage::CREATE_WORLD) return 2;
    return 0;
}
void get_form_field_rects(const MenuLayout& L, MenuPage page, MenuRect out[4]) {
    if (page == MenuPage::ADD_EDIT_SERVER) {
        float top_y = L.hdr_h + std::floor(46.0f * L.s);
        float step = std::floor(82.0f * L.s);
        for (int i = 0; i < 4; i++) out[i] = { L.left_x, top_y + i * step, L.full_w, L.btn_h };
    } else if (page == MenuPage::DIRECT_CONNECT) {
        float top_y = L.hdr_h + std::floor(64.0f * L.s);
        float step = std::floor(92.0f * L.s);
        for (int i = 0; i < 3; i++) out[i] = { L.left_x, top_y + i * step, L.full_w, L.btn_h };
    } else if (page == MenuPage::CONFIG) {
        float top_y = L.sec1_y + std::floor(96.0f * L.s);
        float step = std::floor(80.0f * L.s);
        for (int i = 0; i < 3; i++) out[i] = { L.left_x, top_y + i * step, L.full_w, L.btn_h };
    } else if (page == MenuPage::CREATE_WORLD) {
        MenuRect nr, sr, grid[8];
        get_create_world_rects(L, nr, sr, grid);
        out[0] = nr; out[1] = sr;
    }
}
std::string* active_input_field() {
    if (g_menu_page == MenuPage::DIRECT_CONNECT) {
        if (g_focused_field == 1) return &g_form_address;
        if (g_focused_field == 2) return &g_form_user;
        if (g_focused_field == 3) return &g_form_login_cmd;
    } else if (g_menu_page == MenuPage::ADD_EDIT_SERVER) {
        if (g_focused_field == 1) return &g_form_name;
        if (g_focused_field == 2) return &g_form_address;
        if (g_focused_field == 3) return &g_form_user;
        if (g_focused_field == 4) return &g_form_login_cmd;
    } else if (g_menu_page == MenuPage::CONFIG) {
        if (g_focused_field == 1) return &g_cfg_form_server;
        if (g_focused_field == 2) return &g_cfg_form_user;
        if (g_focused_field == 3) return &g_cfg_form_login_cmd;
    } else if (g_menu_page == MenuPage::CREATE_WORLD) {
        if (g_focused_field == 1) return &g_sp_new_name;
        if (g_focused_field == 2) return &g_sp_new_seed;
    }
    return nullptr;
}
void open_direct_connect_page() {
    g_form_address = g_client_cfg.last_server;
    g_form_user = g_client_cfg.last_user;
    g_form_login_cmd = g_client_cfg.last_login_cmd;
    g_menu_page = MenuPage::DIRECT_CONNECT;
    g_focused_field = 1;
    g_field_cursor = std::string::npos;
    g_field_scroll = 0;
}
void open_add_server_page(int edit_idx) {
    g_editing_server_idx = edit_idx;
    if (edit_idx >= 0 && edit_idx < (int)g_client_cfg.servers.size()) {
        const auto& s = g_client_cfg.servers[edit_idx];
        g_form_name = s.name;
        g_form_address = s.address;
        g_form_user = s.username;
        g_form_login_cmd = s.login_cmd;
    } else {
        g_form_name = (const char*)u8"我的世界服务器";
        g_form_address = "127.0.0.1:25565";
        g_form_user = g_client_cfg.last_user.empty() ? std::string("Steve") : g_client_cfg.last_user;
        g_form_login_cmd.clear();
    }
    g_menu_page = MenuPage::ADD_EDIT_SERVER;
    g_focused_field = 1;
    g_field_cursor = std::string::npos;
    g_field_scroll = 0;
}
void join_selected_server() {
    if (g_selected_server < 0 || g_selected_server >= (int)g_client_cfg.servers.size()) return;
    const auto& s = g_client_cfg.servers[g_selected_server];
    connect_to_server(s.address, s.username, s.login_cmd, true);
}
void save_config_form() {
    std::string h;
    int p = 25565;
    ClientConfig::parse_host_port(g_cfg_form_server, h, p);
    g_client_cfg.last_server = h + ":" + std::to_string(p);
    std::string u = ClientConfig::trim(g_cfg_form_user);
    g_client_cfg.last_user = u.empty() ? std::string("Steve") : u;
    g_client_cfg.last_login_cmd = ClientConfig::trim(g_cfg_form_login_cmd);
    sync_config_form_from_cfg();
    g_client_cfg.save_config(exe_dir());
    g_cfg_save_msg = (const char*)u8"已保存到 mc_client.ini";
    g_cfg_save_msg_timer = 2.5f;
}
void submit_server_form() {
    if (g_menu_page == MenuPage::DIRECT_CONNECT) {
        std::string addr = ClientConfig::trim(g_form_address);
        if (addr.empty()) addr = "127.0.0.1:25565";
        connect_to_server(addr, g_form_user, g_form_login_cmd, true);
    } else if (g_menu_page == MenuPage::ADD_EDIT_SERVER) {
        std::string addr = ClientConfig::trim(g_form_address);
        if (addr.empty()) return;
        ServerEntry entry;
        entry.name = ClientConfig::trim(g_form_name);
        if (entry.name.empty()) entry.name = addr;
        entry.address = addr;
        entry.username = ClientConfig::trim(g_form_user);
        if (entry.username.empty()) entry.username = "Steve";
        entry.login_cmd = ClientConfig::trim(g_form_login_cmd);
        if (g_editing_server_idx >= 0 && g_editing_server_idx < (int)g_client_cfg.servers.size()) {
            g_client_cfg.servers[g_editing_server_idx] = entry;
            g_selected_server = g_editing_server_idx;
        } else {
            g_client_cfg.servers.push_back(entry);
            g_selected_server = (int)g_client_cfg.servers.size() - 1;
        }
        g_client_cfg.save_servers(exe_dir());
        g_pinger.refresh_all(g_client_cfg.servers);
        g_menu_page = MenuPage::SERVER_LIST;
        g_focused_field = 0;
    } else if (g_menu_page == MenuPage::CONFIG) {
        save_config_form();
    }
}
static inline size_t clamp_utf8_boundary(const std::string& s, size_t pos) {
    if (pos > s.size()) pos = s.size();
    while (pos > 0 && pos < s.size() && (((unsigned char)s[pos] & 0xC0) == 0x80)) pos--;
    return pos;
}

size_t hit_test_text_input_cursor(const MenuRect& r, float s, float ts, const std::string& value, float click_x, size_t scroll) {
    float text_x = r.x + 10.0f * s;
    float rel = click_x - text_x;
    size_t st = clamp_utf8_boundary(value, scroll);
    if (rel <= 0.0f) return st;
    size_t best_pos = st;
    float best_dist = rel;
    size_t pos = st;
    while (pos < value.size()) {
        size_t nxt = chat_next_utf8(value, pos);
        float w = g_ui.text_width(value.substr(st, nxt - st), ts);
        float dist = std::fabs(w - rel);
        if (dist <= best_dist) {
            best_dist = dist;
            best_pos = nxt;
        } else {
            break;
        }
        pos = nxt;
    }
    return best_pos;
}

static void draw_text_input(const MenuRect& r, float s, float ts, const std::string& label,
                            const std::string& value, bool focused) {
    float bw = std::max(2.0f, std::floor(r.h / 18.0f));
    g_ui.draw_string(label, r.x, r.y - std::floor(28.0f * s), ts, 0.85f, 0.85f, 0.85f, 1.0f, true);
    float bc = focused ? 1.0f : 0.62f;
    g_ui.draw_rect(r.x, r.y, r.w, r.h, bc, bc, bc, 1.0f);
    g_ui.draw_rect(r.x + bw, r.y + bw, r.w - 2.0f * bw, r.h - 2.0f * bw, 0.0f, 0.0f, 0.0f, 1.0f);

    float max_w = std::max(16.0f, r.w - 22.0f * s);
    float text_x = r.x + 10.0f * s;
    float text_y = r.y + std::floor((r.h - 8.0f * ts) * 0.5f);

    if (focused) {
        g_field_cursor = clamp_utf8_boundary(value, g_field_cursor);
        if (g_field_scroll > value.size()) g_field_scroll = 0;
        g_field_scroll = clamp_utf8_boundary(value, g_field_scroll);
        if (g_field_cursor < g_field_scroll) g_field_scroll = g_field_cursor;
        while (g_field_scroll < g_field_cursor &&
               g_ui.text_width(value.substr(g_field_scroll, g_field_cursor - g_field_scroll), ts) > max_w) {
            g_field_scroll = chat_next_utf8(value, g_field_scroll);
        }
        size_t end = g_field_scroll;
        while (end < value.size()) {
            size_t nxt = chat_next_utf8(value, end);
            if (g_ui.text_width(value.substr(g_field_scroll, nxt - g_field_scroll), ts) > max_w) break;
            end = nxt;
        }
        std::string vis = value.substr(g_field_scroll, end - g_field_scroll);
        g_ui.draw_string(vis, text_x, text_y, ts, 1.0f, 1.0f, 1.0f, 1.0f, true);

        if (((mc_plat::ticks_ms() / 400ULL) & 1ULL) == 0ULL) {
            float caret_x = text_x + g_ui.text_width(value.substr(g_field_scroll, g_field_cursor - g_field_scroll), ts);
            float caret_h = std::max(10.0f, 9.0f * ts);
            float caret_y = r.y + std::floor((r.h - caret_h) * 0.5f);
            g_ui.draw_rect(std::floor(caret_x), caret_y, 2.0f, caret_h, 1.0f, 1.0f, 1.0f, 1.0f);
        }
    } else {
        std::string disp = value;
        size_t end = 0;
        while (end < disp.size()) {
            size_t nxt = chat_next_utf8(disp, end);
            if (g_ui.text_width(disp.substr(0, nxt), ts) > max_w) break;
            end = nxt;
        }
        if (end < disp.size()) disp = disp.substr(0, end);
        g_ui.draw_string(disp, text_x, text_y, ts, 1.0f, 1.0f, 1.0f, 1.0f, true);
    }
}
void render_menu_screens(bool render_world) {
        // Pause / Server Selection / Settings Screens
        if (g_menu_open) {
            MenuLayout L = get_menu_layout();
            float mx = (float)g_mouse_cur_x;
            float my = (float)g_mouse_cur_y;
            float ts = L.txt_s;
            float small_ts = std::max(1.0f, std::min(ts, 2.0f));

            // Fullscreen Vanilla 3D cubemap panorama (already rendered in main.cpp when ready) or 2D fallback
            if (!render_world && g_panorama.ready()) {
                // Rendered before render_menu_screens() with optional frosted backdrop blur for sub-pages
            } else if (!render_world && g_tex_panorama != 0) {
                float u0 = std::fmod((float)(mc_plat::ticks_ms() % 120000ULL) / 120000.0f, 1.0f);
                g_ui.draw_tex_quad(g_tex_panorama, 0.0f, 0.0f, (float)g_win_w, (float)g_win_h,
                                   u0, 0.0f, u0 + 0.30f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f);
            } else if (!render_world) {
                g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.05f, 0.05f, 0.06f, 0.96f);
            } else {
                g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.04f, 0.04f, 0.05f, 0.08f);
            }

            if (g_menu_page == MenuPage::TITLE) {
                TitleMenuRects T = get_title_menu_rects();
                float pts = T.gs;
                if (g_tex_title_logo) {
                    g_ui.draw_tex_quad(g_tex_title_logo, T.logo.x, T.logo.y, T.logo.w, T.logo.h,
                                       0.0f, 0.0f, 1.0f, 44.0f / 64.0f);
                }
                if (g_tex_title_edition) {
                    g_ui.draw_tex_quad(g_tex_title_edition, T.edition.x, T.edition.y, T.edition.w, T.edition.h,
                                       0.0f, 0.0f, 1.0f, 14.0f / 16.0f);
                }
                if (!g_title_splash.empty()) {
                    float t_s = g_test_title_flag ? 0.25f : ((float)(mc_plat::ticks_ms() % 1000ULL) / 1000.0f);
                    float pulse = 1.8f - std::fabs(std::sin(t_s * 6.2831853f) * 0.1f);
                    float tw_gui = std::max(1.0f, g_ui.text_width(g_title_splash, pts) / T.gs);
                    float splash_s = std::clamp(pts * (pulse * 100.0f / (tw_gui + 32.0f)), 0.70f * pts, 1.65f * pts);
                    g_ui.draw_string_rotated(g_title_splash, T.splash_cx, T.splash_cy, -0.34906584f,
                                             splash_s, 1.0f, 1.0f, 0.0f, 1.0f, true);
                }
                bool sp_ok = EmbeddedServerManager::is_available();
                g_ui.draw_vanilla_button(T.singleplayer.x, T.singleplayer.y, T.singleplayer.w, T.singleplayer.h,
                                         (const char*)u8"单人游戏", rect_hit(mx, my, T.singleplayer), pts, false, !sp_ok);
                g_ui.draw_vanilla_button(T.multiplayer.x, T.multiplayer.y, T.multiplayer.w, T.multiplayer.h,
                                         (const char*)u8"多人游戏", rect_hit(mx, my, T.multiplayer), pts);
                g_ui.draw_vanilla_button(T.config.x, T.config.y, T.config.w, T.config.h,
                                         (const char*)u8"启动与连接配置...", rect_hit(mx, my, T.config), pts);
                g_ui.draw_vanilla_button(T.options.x, T.options.y, T.options.w, T.options.h,
                                         (const char*)u8"选项...", rect_hit(mx, my, T.options), pts);
                g_ui.draw_vanilla_button(T.quit.x, T.quit.y, T.quit.w, T.quit.h,
                                         (const char*)u8"退出游戏", rect_hit(mx, my, T.quit), pts);

                float foot_y = std::floor((float)g_win_h - 10.0f * T.gs);
                std::string ver_txt = "Minecraft 1.20.1~26.4 (Native)";
                g_ui.draw_string(ver_txt, std::floor(2.0f * T.gs), foot_y, pts, 1.0f, 1.0f, 1.0f, 1.0f, true);
                std::string copy_txt = (const char*)u8"© Mojang AB 请勿二次分发！";
                float cw = g_ui.text_width(copy_txt, pts);
                g_ui.draw_string(copy_txt, std::floor((float)g_win_w - cw - 2.0f * T.gs), foot_y, pts, 1.0f, 1.0f, 1.0f, 1.0f, true);
            } else if (g_menu_page == MenuPage::PAUSE) {
                PauseMenuRects P = get_pause_menu_rects(L);
                std::string ptitle = (const char*)u8"游戏菜单";
                float pts = P.gs;
                g_ui.draw_string(ptitle, std::floor(L.cx - g_ui.text_width(ptitle, pts) * 0.5f),
                                 P.title_y, pts, 1.0f, 1.0f, 1.0f, 1.0f, true);
                g_ui.draw_vanilla_button(P.resume.x, P.resume.y, P.resume.w, P.resume.h, (const char*)u8"回到游戏", rect_hit(mx, my, P.resume), pts);
                g_ui.draw_vanilla_button(P.options.x, P.options.y, P.options.w, P.options.h, (const char*)u8"选项...", rect_hit(mx, my, P.options), pts);
                g_ui.draw_vanilla_button(P.servers.x, P.servers.y, P.servers.w, P.servers.h, (const char*)u8"多人游戏", rect_hit(mx, my, P.servers), pts);
                const char* disc_lbl = g_embedded_srv.is_running()
                    ? (const char*)u8"保存并退回到标题屏幕"
                    : (const char*)u8"断开连接";
                g_ui.draw_vanilla_button(P.disconnect.x, P.disconnect.y, P.disconnect.w, P.disconnect.h, disc_lbl, rect_hit(mx, my, P.disconnect), pts);
            } else {
                // Vanilla translucent header/list/footer bands with header & footer separator textures
                float sep_h = std::max(2.0f, std::floor(2.0f * L.s));
                g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, L.hdr_h, 0.0f, 0.0f, 0.0f, 0.45f);
                g_ui.draw_rect(0.0f, L.hdr_h, (float)g_win_w, L.ftr_y - L.hdr_h, 0.0f, 0.0f, 0.0f,
                               (g_menu_page == MenuPage::SERVER_LIST) ? 0.56f : 0.30f);
                g_ui.draw_rect(0.0f, L.ftr_y, (float)g_win_w, L.ftr_h, 0.0f, 0.0f, 0.0f, 0.45f);
                if (g_tex_header_sep) {
                    g_ui.draw_tex_quad(g_tex_header_sep, 0.0f, L.hdr_h, (float)g_win_w, sep_h,
                                       0.0f, 0.0f, (float)g_win_w / 16.0f, 1.0f);
                } else {
                    g_ui.draw_rect(0.0f, L.hdr_h, (float)g_win_w, sep_h, 0.35f, 0.35f, 0.35f, 0.85f);
                }
                if (g_tex_footer_sep) {
                    g_ui.draw_tex_quad(g_tex_footer_sep, 0.0f, L.ftr_y - sep_h, (float)g_win_w, sep_h,
                                       0.0f, 0.0f, (float)g_win_w / 16.0f, 1.0f);
                } else {
                    g_ui.draw_rect(0.0f, L.ftr_y - sep_h, (float)g_win_w, sep_h, 0.35f, 0.35f, 0.35f, 0.85f);
                }

                std::string title = (const char*)u8"多人游戏";
                if (g_menu_page == MenuPage::OPTIONS) title = (const char*)u8"选项";
                else if (g_menu_page == MenuPage::VIDEO) title = (const char*)u8"视频设置";
                else if (g_menu_page == MenuPage::CONFIG) title = (const char*)u8"启动与连接配置 (mc_client.ini)";
                else if (g_menu_page == MenuPage::DIRECT_CONNECT) title = (const char*)u8"直接连接";
                else if (g_menu_page == MenuPage::ADD_EDIT_SERVER) {
                    title = (g_editing_server_idx >= 0) ? (const char*)u8"编辑服务器信息" : (const char*)u8"添加服务器";
                } else if (g_menu_page == MenuPage::SINGLEPLAYER) {
                    title = (const char*)u8"单人游戏 (内置 Pumpkin 26.2)";
                } else if (g_menu_page == MenuPage::CREATE_WORLD) {
                    title = (const char*)u8"创建新的世界";
                }
                float title_y = std::floor((L.hdr_h - 8.0f * ts) * 0.5f);
                g_ui.draw_string(title, std::floor(L.cx - g_ui.text_width(title, ts) * 0.5f), title_y, ts, 1.0f, 1.0f, 1.0f, 1.0f, true);
            }

            if (g_menu_page == MenuPage::SERVER_LIST || g_menu_page == MenuPage::SINGLEPLAYER) {
                ensure_server_list_assets();
            }
            if (g_menu_page == MenuPage::OPTIONS) {
                OptionsMenuRects O = get_options_menu_rects(L);
                g_ui.draw_vanilla_slider(O.fov.x, O.fov.y, O.fov.w, O.fov.h, g_settings.get_fov_ratio(), g_settings.get_fov_slider_text(),
                                         rect_hit(mx, my, O.fov) || (g_dragging_slider == 3), ts);
                g_ui.draw_vanilla_slider(O.fps.x, O.fps.y, O.fps.w, O.fps.h, g_settings.get_fps_ratio(), g_settings.get_fps_slider_text(),
                                         rect_hit(mx, my, O.fps) || (g_dragging_slider == 1), ts);
                g_ui.draw_vanilla_button(O.video.x, O.video.y, O.video.w, O.video.h, (const char*)u8"视频设置...", rect_hit(mx, my, O.video), ts);
                g_ui.draw_vanilla_button(O.config.x, O.config.y, O.config.w, O.config.h, (const char*)u8"启动与连接配置...", rect_hit(mx, my, O.config), ts);
                std::string f3_lbl = std::string((const char*)u8"调试信息 (F3)：") + (g_show_f3 ? (const char*)u8"显示" : (const char*)u8"隐藏");
                g_ui.draw_vanilla_button(O.f3.x, O.f3.y, O.f3.w, O.f3.h, f3_lbl, rect_hit(mx, my, O.f3), ts);
                std::string fs_lbl = std::string((const char*)u8"全屏：") + (g_fullscreen ? (const char*)u8"开" : (const char*)u8"关");
                g_ui.draw_vanilla_button(O.fs.x, O.fs.y, O.fs.w, O.fs.h, fs_lbl, rect_hit(mx, my, O.fs), ts);
                g_ui.draw_vanilla_button(O.meteor.x, O.meteor.y, O.meteor.w, O.meteor.h, (const char*)u8"彗星端 (Meteor) 模块设置...", rect_hit(mx, my, O.meteor), ts);
                g_ui.draw_vanilla_button(O.done.x, O.done.y, O.done.w, O.done.h, (const char*)u8"完成", rect_hit(mx, my, O.done), ts);
            } else if (g_menu_page == MenuPage::SERVER_LIST) {
                g_pinger.ensure_pinged(g_client_cfg.servers);
                g_pinger.upload_pending();

                MenuRect opt_btn = get_server_options_rect(L);
                g_ui.draw_vanilla_button(opt_btn.x, opt_btn.y, opt_btn.w, opt_btn.h,
                                         (const char*)u8"选项...", rect_hit(mx, my, opt_btn), small_ts);

                int total = (int)g_client_cfg.servers.size();
                int max_vis = std::max(1, (int)(L.list_h / get_server_row_stride(L)));
                g_server_scroll = std::max(0, std::min(g_server_scroll, std::max(0, total - max_vis)));

                if (total == 0) {
                    std::string empty_msg = (const char*)u8"暂无已保存服务器，点击下方“添加服务器”或“直接连接”";
                    g_ui.draw_string(empty_msg, std::floor(L.cx - g_ui.text_width(empty_msg, ts) * 0.5f),
                                     std::floor(L.list_y + L.list_h * 0.45f), ts, 0.70f, 0.70f, 0.70f, 1.0f, true);
                } else {
                    for (int vis = 0; vis < max_vis && (g_server_scroll + vis) < total; vis++) {
                        int idx = g_server_scroll + vis;
                        const auto& srv = g_client_cfg.servers[idx];
                        MenuRect rr = server_row_rect(L, vis);
                        if (rr.y + rr.h > L.list_y + L.list_h) break;

                        bool sel = (idx == g_selected_server);
                        bool hov = rect_hit(mx, my, rr);
                        if (sel) {
                            g_ui.draw_rect(rr.x, rr.y, rr.w, rr.h, 0.80f, 0.80f, 0.80f, 0.95f);
                            g_ui.draw_rect(rr.x + 2.0f * L.s, rr.y + 2.0f * L.s, rr.w - 4.0f * L.s, rr.h - 4.0f * L.s, 0.0f, 0.0f, 0.0f, 0.82f);
                        } else if (hov) {
                            g_ui.draw_rect(rr.x, rr.y, rr.w, rr.h, 0.45f, 0.45f, 0.48f, 0.35f);
                        }

                        std::string pkey = ServerPinger::make_key(srv);
                        ServerPinger::PingInfo pinfo;
                        g_pinger.get_copy(pkey, pinfo);

                        // Server favicon (decoded Base64 PNG or Vanilla unknown_server.png)
                        float icon_sz = std::floor(rr.h - 10.0f * L.s);
                        float ix = rr.x + 8.0f * L.s;
                        float iy = rr.y + 5.0f * L.s;
                        GLuint icon_t = (pinfo.has_icon && pinfo.icon_tex) ? pinfo.icon_tex : g_tex_unknown_srv;
                        if (icon_t) {
                            g_ui.draw_tex_quad(icon_t, ix, iy, icon_sz, icon_sz);
                        } else {
                            g_ui.draw_rect(ix, iy, icon_sz, icon_sz, 0.25f, 0.25f, 0.25f, 1.0f);
                        }
                        if (hov || sel) {
                            bool icon_hov = rect_hit(mx, my, { ix, iy, icon_sz, icon_sz });
                            GLuint join_t = (icon_hov && g_tex_srv_join_hl) ? g_tex_srv_join_hl : g_tex_srv_join;
                            if (hov && join_t) {
                                g_ui.draw_rect(ix, iy, icon_sz, icon_sz, 0.0f, 0.0f, 0.0f, 0.35f);
                                g_ui.draw_tex_quad(join_t, ix, iy, icon_sz, icon_sz);
                            }
                        }

                        float tx = ix + icon_sz + 12.0f * L.s;
                        std::string disp_name = srv.name.empty() ? srv.address : srv.name;
                        g_ui.draw_string(disp_name, tx, iy + 1.0f * L.s, ts, 1.0f, 1.0f, 1.0f, 1.0f, true);

                        // Top-right Ping Signal Bars + Player Count + Active tag
                        float ping_w = std::floor(20.0f * L.s);
                        float ping_h = std::floor(16.0f * L.s);
                        float ping_x = rr.x + rr.w - ping_w - 10.0f * L.s;
                        float ping_y = iy + 1.0f * L.s;
                        GLuint sig_t = g_tex_ping_unreach;
                        if (pinfo.status == ServerPinger::PingInfo::PINGING) {
                            sig_t = g_tex_pinging[(mc_plat::ticks_ms() / 150ULL) % 5];
                        } else if (pinfo.status == ServerPinger::PingInfo::ONLINE) {
                            int ms = pinfo.latency_ms;
                            int idx_p = (ms < 150) ? 4 : (ms < 300) ? 3 : (ms < 600) ? 2 : (ms < 1000) ? 1 : 0;
                            sig_t = g_tex_ping[idx_p];
                        }
                        if (sig_t) g_ui.draw_tex_quad(sig_t, ping_x, ping_y, ping_w, ping_h);

                        float right_cursor = ping_x - 8.0f * L.s;
                        if (pinfo.status == ServerPinger::PingInfo::ONLINE && pinfo.players_online >= 0) {
                            std::string pop = std::to_string(pinfo.players_online) + "/" + std::to_string(std::max(0, pinfo.players_max));
                            float pw = g_ui.text_width(pop, small_ts);
                            g_ui.draw_string(pop, right_cursor - pw, iy + 2.0f * L.s, small_ts, 0.67f, 0.67f, 0.67f, 1.0f, true);
                            right_cursor -= (pw + 10.0f * L.s);
                        }

                        std::string sh;
                        int sp = 25565;
                        ClientConfig::parse_host_port(srv.address, sh, sp);
                        if (has_active_session() && sh == g_target_host && sp == g_target_port && srv.username == g_target_user) {
                            std::string tag = (const char*)u8"[当前连接]";
                            float tw = g_ui.text_width(tag, small_ts);
                            g_ui.draw_string(tag, right_cursor - tw, iy + 2.0f * L.s, small_ts, 0.35f, 0.95f, 0.45f, 1.0f, true);
                        }

                        // MOTD lines or status lines + right-aligned server version compatibility badge
                        float motd_y1 = iy + std::floor(22.0f * L.s);
                        float motd_y2 = iy + std::floor(40.0f * L.s);
                        std::string info_sub = srv.address + (const char*)u8"  |  玩家：" + srv.username;
                        auto clip_utf8_to_w = [&](const std::string& src, float max_w) -> std::string {
                            if (max_w <= 0.0f) return "";
                            if (g_ui.text_width(src, small_ts) <= max_w) return src;
                            const std::string ell = "...";
                            float ell_w = g_ui.text_width(ell, small_ts);
                            if (ell_w >= max_w) return "";
                            std::string out = src;
                            while (!out.empty() && g_ui.text_width(out, small_ts) + ell_w > max_w) {
                                size_t cut = out.size() - 1;
                                while (cut > 0 && ((unsigned char)out[cut] & 0xC0) == 0x80) cut--;
                                out.resize(cut);
                            }
                            return out + ell;
                        };
                        float row_right_edge = rr.x + rr.w - 10.0f * L.s;
                        float motd_y2_max_w = std::max(0.0f, row_right_edge - tx);
                        if (pinfo.status == ServerPinger::PingInfo::ONLINE && !pinfo.version_name.empty()) {
                            bool ver_ok = mc_proto::is_supported_protocol(pinfo.protocol_version);
                            std::string ver_tag = ver_ok ? (const char*)u8"兼容" : (const char*)u8"未适配";
                            float tag_w = g_ui.text_width(ver_tag, small_ts);
                            float sp_w = g_ui.text_width(" ", small_ts);
                            float max_ver_area = std::max(60.0f * L.s, (row_right_edge - tx) * 0.45f);
                            std::string ver_str = clip_utf8_to_w(pinfo.version_name, std::max(0.0f, max_ver_area - tag_w - sp_w));
                            float ver_w = ver_str.empty() ? 0.0f : g_ui.text_width(ver_str, small_ts);
                            float tag_x = row_right_edge - tag_w;
                            if (ver_ok) {
                                g_ui.draw_string(ver_tag, tag_x, motd_y2, small_ts, 0.35f, 0.95f, 0.45f, 1.0f, true);
                            } else {
                                g_ui.draw_string(ver_tag, tag_x, motd_y2, small_ts, 0.95f, 0.35f, 0.35f, 1.0f, true);
                            }
                            float badge_left = tag_x;
                            if (!ver_str.empty()) {
                                float ver_x = tag_x - sp_w - ver_w;
                                g_ui.draw_string(ver_str, ver_x, motd_y2, small_ts, 0.68f, 0.72f, 0.78f, 1.0f, true);
                                badge_left = ver_x;
                            }
                            motd_y2_max_w = std::max(0.0f, badge_left - tx - 10.0f * L.s);
                        }
                        if (pinfo.status == ServerPinger::PingInfo::ONLINE && !pinfo.motd.empty()) {
                            size_t nl = pinfo.motd.find('\n');
                            std::string l1 = (nl == std::string::npos) ? pinfo.motd : pinfo.motd.substr(0, nl);
                            std::string l2 = (nl == std::string::npos) ? std::string() : pinfo.motd.substr(nl + 1);
                            size_t nl2 = l2.find('\n');
                            if (nl2 != std::string::npos) l2 = l2.substr(0, nl2);
                            g_ui.draw_string(l1, tx, motd_y1, small_ts, 0.72f, 0.72f, 0.72f, 1.0f, true);
                            if (!l2.empty()) {
                                g_ui.draw_string(clip_utf8_to_w(l2, motd_y2_max_w), tx, motd_y2, small_ts, 0.72f, 0.72f, 0.72f, 1.0f, true);
                            } else {
                                g_ui.draw_string(clip_utf8_to_w(info_sub, motd_y2_max_w), tx, motd_y2, small_ts, 0.56f, 0.60f, 0.68f, 1.0f, true);
                            }
                        } else if (pinfo.status == ServerPinger::PingInfo::PINGING) {
                            g_ui.draw_string((const char*)u8"正在检测...", tx, motd_y1, small_ts, 0.65f, 0.65f, 0.68f, 1.0f, true);
                            g_ui.draw_string(clip_utf8_to_w(info_sub, motd_y2_max_w), tx, motd_y2, small_ts, 0.52f, 0.55f, 0.62f, 1.0f, true);
                        } else {
                            g_ui.draw_string((const char*)u8"无法连接到服务器", tx, motd_y1, small_ts, 0.88f, 0.30f, 0.30f, 1.0f, true);
                            g_ui.draw_string(clip_utf8_to_w(info_sub, motd_y2_max_w), tx, motd_y2, small_ts, 0.52f, 0.55f, 0.62f, 1.0f, true);
                        }
                    }
                }

                // Bottom 2-row Vanilla multiplayer action bar
                MenuRect r1[3], r2[4];
                get_server_footer_rects(L, r1, r2);
                bool has_sel = (g_selected_server >= 0 && g_selected_server < total);
                g_ui.draw_vanilla_button(r1[0].x, r1[0].y, r1[0].w, r1[0].h, (const char*)u8"加入服务器", rect_hit(mx, my, r1[0]), ts, false, !has_sel);
                g_ui.draw_vanilla_button(r1[1].x, r1[1].y, r1[1].w, r1[1].h, (const char*)u8"直接连接", rect_hit(mx, my, r1[1]), ts);
                g_ui.draw_vanilla_button(r1[2].x, r1[2].y, r1[2].w, r1[2].h, (const char*)u8"添加服务器", rect_hit(mx, my, r1[2]), ts);

                g_ui.draw_vanilla_button(r2[0].x, r2[0].y, r2[0].w, r2[0].h, (const char*)u8"编辑", rect_hit(mx, my, r2[0]), ts, false, !has_sel);
                g_ui.draw_vanilla_button(r2[1].x, r2[1].y, r2[1].w, r2[1].h, (const char*)u8"删除", rect_hit(mx, my, r2[1]), ts, false, !has_sel);
                g_ui.draw_vanilla_button(r2[2].x, r2[2].y, r2[2].w, r2[2].h, (const char*)u8"刷新", rect_hit(mx, my, r2[2]), ts);
                g_ui.draw_vanilla_button(r2[3].x, r2[3].y, r2[3].w, r2[3].h, (const char*)u8"返回", rect_hit(mx, my, r2[3]), ts);
            } else if (g_menu_page == MenuPage::SINGLEPLAYER) {
                int total = (int)g_sp_worlds.size();
                int max_vis = std::max(1, (int)(L.list_h / get_server_row_stride(L)));
                g_sp_scroll = std::max(0, std::min(g_sp_scroll, std::max(0, total - max_vis)));
                bool modal_open = g_sp_delete_modal_open && (g_sp_selected >= 0 && g_sp_selected < total);
                if (total == 0) {
                    std::string empty_msg = (const char*)u8"暂无本地存档，点击下方“创建新的世界”开始游玩";
                    g_ui.draw_string(empty_msg, std::floor(L.cx - g_ui.text_width(empty_msg, ts) * 0.5f),
                                     std::floor(L.list_y + L.list_h * 0.45f), ts, 0.72f, 0.72f, 0.72f, 1.0f, true);
                } else {
                    for (int vis = 0; vis < max_vis && (g_sp_scroll + vis) < total; vis++) {
                        int idx = g_sp_scroll + vis;
                        const auto& w = g_sp_worlds[idx];
                        MenuRect rr = server_row_rect(L, vis);
                        if (rr.y + rr.h > L.list_y + L.list_h) break;
                        bool sel = (idx == g_sp_selected);
                        bool hov = !modal_open && rect_hit(mx, my, rr);
                        if (sel) {
                            g_ui.draw_rect(rr.x, rr.y, rr.w, rr.h, 0.80f, 0.80f, 0.80f, 0.95f);
                            g_ui.draw_rect(rr.x + 2.0f * L.s, rr.y + 2.0f * L.s, rr.w - 4.0f * L.s, rr.h - 4.0f * L.s, 0.0f, 0.0f, 0.0f, 0.82f);
                        } else if (hov) {
                            g_ui.draw_rect(rr.x, rr.y, rr.w, rr.h, 0.45f, 0.45f, 0.48f, 0.35f);
                        }
                        float icon_sz = std::floor(rr.h - 10.0f * L.s);
                        float ix = rr.x + 8.0f * L.s, iy = rr.y + 5.0f * L.s;
                        GLuint icon_t = g_tex_unknown_srv;
                        auto it_ic = g_sp_world_icon_tex.find(w.name);
                        if (it_ic != g_sp_world_icon_tex.end() && it_ic->second) icon_t = it_ic->second;
                        if (icon_t) {
                            g_ui.draw_tex_quad(icon_t, ix, iy, icon_sz, icon_sz);
                        } else {
                            g_ui.draw_rect(ix, iy, icon_sz, icon_sz, 0.25f, 0.25f, 0.25f, 1.0f);
                        }
                        if (hov || sel) {
                            bool icon_hov = !modal_open && rect_hit(mx, my, { ix, iy, icon_sz, icon_sz });
                            GLuint join_t = (icon_hov && g_tex_srv_join_hl) ? g_tex_srv_join_hl : g_tex_srv_join;
                            if (hov && join_t) {
                                g_ui.draw_rect(ix, iy, icon_sz, icon_sz, 0.0f, 0.0f, 0.0f, 0.35f);
                                g_ui.draw_tex_quad(join_t, ix, iy, icon_sz, icon_sz);
                            }
                        }
                        float tx = ix + icon_sz + 12.0f * L.s;
                        std::string line2 = w.name + (w.mtime_str.empty() ? "" : (" (" + w.mtime_str + ")"));
                        g_ui.draw_string(w.name, tx, iy + 2.0f * L.s, ts, 1.0f, 1.0f, 1.0f, 1.0f, true);
                        g_ui.draw_string(line2, tx, iy + std::floor(24.0f * L.s), small_ts, 0.56f, 0.58f, 0.62f, 1.0f, true);
                        g_ui.draw_string(w.has_meta ? w.opts.summary_label() : std::string((const char*)u8"生存模式，普通，默认地形，版本：26.2"),
                                         tx, iy + std::floor(42.0f * L.s), small_ts, 0.56f, 0.58f, 0.62f, 1.0f, true);
                    }
                    // Clean gray Vanilla-style scrollbar when overflowing
                    if (total > max_vis) {
                        float sb_w = std::max(6.0f, std::floor(6.0f * L.s));
                        float sb_x = L.left_x + L.full_w + std::floor(6.0f * L.s);
                        if (sb_x + sb_w > (float)g_win_w - 4.0f) sb_x = L.left_x + L.full_w - sb_w - 2.0f;
                        float sb_y = L.list_y + 4.0f * L.s;
                        float sb_h = L.list_h - 8.0f * L.s;
                        g_ui.draw_rect(sb_x, sb_y, sb_w, sb_h, 0.0f, 0.0f, 0.0f, 0.45f);
                        float frac = (float)max_vis / (float)total;
                        float thumb_h = std::max(24.0f * L.s, sb_h * frac);
                        float pos_frac = (float)g_sp_scroll / (float)std::max(1, total - max_vis);
                        float thumb_y = sb_y + pos_frac * (sb_h - thumb_h);
                        g_ui.draw_rect(sb_x, thumb_y, sb_w, thumb_h, 0.55f, 0.55f, 0.55f, 0.90f);
                        g_ui.draw_rect(sb_x, thumb_y, sb_w - 1.0f, thumb_h - 1.0f, 0.78f, 0.78f, 0.78f, 0.95f);
                    }
                }
                if (!g_sp_status_msg.empty()) {
                    g_ui.draw_string(g_sp_status_msg, std::floor(L.cx - g_ui.text_width(g_sp_status_msg, small_ts) * 0.5f),
                                     L.ftr_y - std::floor(22.0f * L.s), small_ts, 1.0f, 0.40f, 0.40f, 1.0f, true);
                }
                MenuRect sr1[2], sr2[3];
                get_sp_footer_rects(L, sr1, sr2);
                bool has_sel = (g_sp_selected >= 0 && g_sp_selected < total);
                g_ui.draw_vanilla_button(sr1[0].x, sr1[0].y, sr1[0].w, sr1[0].h, (const char*)u8"进入选中的世界", !modal_open && rect_hit(mx, my, sr1[0]), ts, false, !has_sel);
                g_ui.draw_vanilla_button(sr1[1].x, sr1[1].y, sr1[1].w, sr1[1].h, (const char*)u8"创建新的世界", !modal_open && rect_hit(mx, my, sr1[1]), ts);
                g_ui.draw_vanilla_button(sr2[0].x, sr2[0].y, sr2[0].w, sr2[0].h, (const char*)u8"删除", !modal_open && rect_hit(mx, my, sr2[0]), ts, false, !has_sel);
                g_ui.draw_vanilla_button(sr2[1].x, sr2[1].y, sr2[1].w, sr2[1].h, (const char*)u8"刷新", !modal_open && rect_hit(mx, my, sr2[1]), ts);
                g_ui.draw_vanilla_button(sr2[2].x, sr2[2].y, sr2[2].w, sr2[2].h, (const char*)u8"返回", !modal_open && rect_hit(mx, my, sr2[2]), ts);

                // Vanilla Modal Delete Confirmation Overlay
                if (modal_open) {
                    g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.0f, 0.0f, 0.0f, 0.78f);
                    MenuRect del_b, can_b;
                    float mgs = 1.0f;
                    get_sp_delete_modal_rects(del_b, can_b, mgs);
                    const std::string& wname = g_sp_worlds[g_sp_selected].name;
                    std::string q1 = (const char*)u8"你确定要删除这个世界吗？";
                    std::string q2 = std::string("'") + wname + (const char*)u8"' 将会永远消失！（真的很久！）";
                    float y_mid = (float)g_win_h * 0.5f;
                    g_ui.draw_string(q1, std::floor(L.cx - g_ui.text_width(q1, mgs * 1.15f) * 0.5f),
                                     std::floor(y_mid - 32.0f * mgs), mgs * 1.15f, 1.0f, 1.0f, 1.0f, 1.0f, true);
                    g_ui.draw_string(q2, std::floor(L.cx - g_ui.text_width(q2, mgs) * 0.5f),
                                     std::floor(y_mid - 8.0f * mgs), mgs, 0.85f, 0.85f, 0.85f, 1.0f, true);
                    g_ui.draw_vanilla_button(del_b.x, del_b.y, del_b.w, del_b.h, (const char*)u8"删除", rect_hit(mx, my, del_b), mgs);
                    g_ui.draw_vanilla_button(can_b.x, can_b.y, can_b.w, can_b.h, (const char*)u8"取消", rect_hit(mx, my, can_b), mgs);
                }
            } else if (g_menu_page == MenuPage::CREATE_WORLD) {
                MenuRect tabs[3];
                get_create_world_tab_rects(L, tabs);
                static const char* kTabNames[3] = {
                    (const char*)u8"游戏", (const char*)u8"世界", (const char*)u8"游戏规则"
                };
                for (int i = 0; i < 3; i++) {
                    bool active = (g_sp_create_tab == i);
                    g_ui.draw_vanilla_button(tabs[i].x, tabs[i].y, tabs[i].w, tabs[i].h, kTabNames[i],
                                             active || rect_hit(mx, my, tabs[i]), ts, active);
                    if (active) {
                        g_ui.draw_rect(tabs[i].x + 2.0f * L.s, tabs[i].y + tabs[i].h - 3.0f * L.s,
                                       tabs[i].w - 4.0f * L.s, 3.0f * L.s, 1.0f, 1.0f, 1.0f, 0.95f);
                    }
                }

                MenuRect nr, sr, grid[8];
                get_create_world_rects(L, nr, sr, grid);
                auto& O = g_sp_new_opts;
                auto on_off = [](int v) -> const char* { return v ? (const char*)u8"开" : (const char*)u8"关"; };
                static const char* kDiffs[4] = {
                    (const char*)u8"和平", (const char*)u8"简单", (const char*)u8"普通", (const char*)u8"困难"
                };
                static const char* kWorldTypes[3] = {
                    (const char*)u8"默认", (const char*)u8"超平坦 (草地)", (const char*)u8"超平坦 (红石)"
                };

                if (g_sp_create_tab == 0) {
                    draw_text_input(nr, L.s, ts, (const char*)u8"世界名称：", g_sp_new_name, g_focused_field == 1);
                    std::string preview_dir = EmbeddedServerManager::make_unique_world_folder(ClientConfig::trim(g_sp_new_name).empty() ? "New World" : ClientConfig::trim(g_sp_new_name));
                    std::string dir_hint = std::string((const char*)u8"将保存于：worlds/") + preview_dir;
                    g_ui.draw_string(dir_hint, nr.x, nr.y + nr.h + std::floor(4.0f * L.s), small_ts * 0.9f, 0.62f, 0.65f, 0.70f, 1.0f, true);
                    std::string gm_lbl = std::string((const char*)u8"游戏模式：") +
                        (O.hardcore ? (const char*)u8"极限"
                                    : (O.gamemode == 1 ? (const char*)u8"创造"
                                                       : (O.gamemode == 2 ? (const char*)u8"冒险"
                                                                          : (O.gamemode == 3 ? (const char*)u8"旁观"
                                                                                             : (const char*)u8"生存"))));
                    std::string diff_lbl = std::string((const char*)u8"难度：") +
                        (O.hardcore ? (const char*)u8"困难 (锁定)" : kDiffs[std::clamp(O.difficulty, 0, 3)]);
                    std::string cheat_lbl = std::string((const char*)u8"允许命令 (作弊)：") + on_off(O.allow_cheats);
                    g_ui.draw_vanilla_button(grid[0].x, grid[0].y, grid[0].w, grid[0].h, gm_lbl, rect_hit(mx, my, grid[0]), ts);
                    g_ui.draw_vanilla_button(grid[1].x, grid[1].y, grid[1].w, grid[1].h, diff_lbl, rect_hit(mx, my, grid[1]), ts, false, O.hardcore != 0);
                    g_ui.draw_vanilla_button(grid[2].x, grid[2].y, grid[2].w, grid[2].h, cheat_lbl, rect_hit(mx, my, grid[2]), ts);
                    g_ui.draw_vanilla_button(grid[3].x, grid[3].y, grid[3].w, grid[3].h, (const char*)u8"重置为默认设置", rect_hit(mx, my, grid[3]), ts);

                    std::string tip = O.hardcore
                        ? (const char*)u8"极限模式锁定困难难度，且默认关闭命令。"
                        : (const char*)u8"提示：创建后世界规则与地形设置将写入 level.dat 与 world_options.ini。";
                    g_ui.draw_string(tip, std::floor(L.cx - g_ui.text_width(tip, small_ts) * 0.5f),
                                     grid[2].y + L.btn_h + std::floor(18.0f * L.s), small_ts, 0.78f, 0.80f, 0.84f, 1.0f, true);
                } else if (g_sp_create_tab == 1) {
                    float cp_w = std::floor(78.0f * L.s);
                    float cp_gap = std::floor(8.0f * L.s);
                    MenuRect sr_in = { sr.x, sr.y, sr.w - cp_w - cp_gap, sr.h };
                    MenuRect cp_btn = { sr_in.x + sr_in.w + cp_gap, sr.y, cp_w, sr.h };
                    draw_text_input(sr_in, L.s, ts, (const char*)u8"世界种子 (留空随机，支持文字/数字，可 Ctrl+C 复制)：", g_sp_new_seed, g_focused_field == 2);
                    bool copied_now = (mc_plat::ticks_ms() < g_sp_seed_copied_until_ms);
                    g_ui.draw_vanilla_button(cp_btn.x, cp_btn.y, cp_btn.w, cp_btn.h,
                                             copied_now ? (const char*)u8"已复制" : (const char*)u8"复制",
                                             copied_now || rect_hit(mx, my, cp_btn), small_ts, copied_now);
                    std::string wt_lbl = std::string((const char*)u8"世界类型：") + kWorldTypes[std::clamp(O.world_type, 0, 2)];
                    std::string n_lbl = std::string((const char*)u8"允许下界：") + on_off(O.allow_nether);
                    std::string e_lbl = std::string((const char*)u8"允许末地：") + on_off(O.allow_end);
                    std::string rts_lbl = std::string((const char*)u8"随机刻速度：") + std::to_string(O.random_tick_speed) +
                                          (O.random_tick_speed == 3 ? (const char*)u8" (默认)" : "");
                    g_ui.draw_vanilla_button(grid[0].x, grid[0].y, grid[0].w, grid[0].h, wt_lbl, rect_hit(mx, my, grid[0]), ts);
                    g_ui.draw_vanilla_button(grid[1].x, grid[1].y, grid[1].w, grid[1].h, n_lbl, rect_hit(mx, my, grid[1]), ts);
                    g_ui.draw_vanilla_button(grid[2].x, grid[2].y, grid[2].w, grid[2].h, e_lbl, rect_hit(mx, my, grid[2]), ts);
                    g_ui.draw_vanilla_button(grid[3].x, grid[3].y, grid[3].w, grid[3].h, rts_lbl, rect_hit(mx, my, grid[3]), ts);

                    std::string tip = (O.world_type == 1)
                        ? (const char*)u8"超平坦(草地)：平原群系，基岩 + 2 层泥土 + 1 层草方块。"
                        : (O.world_type == 2)
                              ? (const char*)u8"超平坦(红石)：沙漠群系，基岩 + 3 层石头 + 52 层砂岩。"
                              : (const char*)u8"默认地形：与原版 26.2 噪声算法和生物群系分布一致。";
                    g_ui.draw_string(tip, std::floor(L.cx - g_ui.text_width(tip, small_ts) * 0.5f),
                                     grid[2].y + L.btn_h + std::floor(18.0f * L.s), small_ts, 0.78f, 0.80f, 0.84f, 1.0f, true);
                } else {
                    std::string lbls[8] = {
                        std::string((const char*)u8"死亡不掉落：") + on_off(O.keep_inventory),
                        std::string((const char*)u8"昼夜更替：") + on_off(O.advance_time),
                        std::string((const char*)u8"天气更替：") + on_off(O.advance_weather),
                        std::string((const char*)u8"生物生成：") + on_off(O.spawn_mobs),
                        std::string((const char*)u8"生物破坏方块：") + on_off(O.mob_griefing),
                        std::string((const char*)u8"自然生命恢复：") + on_off(O.natural_regen),
                        std::string((const char*)u8"立即重生：") + on_off(O.immediate_respawn),
                        std::string((const char*)u8"随机刻速度：") + std::to_string(O.random_tick_speed),
                    };
                    for (int i = 0; i < 8; i++) {
                        g_ui.draw_vanilla_button(grid[i].x, grid[i].y, grid[i].w, grid[i].h, lbls[i], rect_hit(mx, my, grid[i]), ts);
                    }
                }

                if (!g_sp_status_msg.empty()) {
                    g_ui.draw_string(g_sp_status_msg, std::floor(L.cx - g_ui.text_width(g_sp_status_msg, small_ts) * 0.5f),
                                     L.ftr_y - std::floor(22.0f * L.s), small_ts, 1.0f, 0.40f, 0.40f, 1.0f, true);
                }
                MenuRect pri, can;
                get_modal_footer_rects(L, pri, can);
                g_ui.draw_vanilla_button(pri.x, pri.y, pri.w, pri.h, (const char*)u8"创建新的世界", rect_hit(mx, my, pri), ts);
                g_ui.draw_vanilla_button(can.x, can.y, can.w, can.h, (const char*)u8"取消", rect_hit(mx, my, can), ts);
            } else if (g_menu_page == MenuPage::DIRECT_CONNECT) {
                MenuRect frects[4];
                get_form_field_rects(L, MenuPage::DIRECT_CONNECT, frects);
                draw_text_input(frects[0], L.s, ts, (const char*)u8"服务器地址 (IP:端口)：", g_form_address, g_focused_field == 1);
                draw_text_input(frects[1], L.s, ts, (const char*)u8"进入的玩家名称：", g_form_user, g_focused_field == 2);
                draw_text_input(frects[2], L.s, ts, (const char*)u8"登录命令 (连接后自动发送，可选，如 /login 密码)：", g_form_login_cmd, g_focused_field == 3);

                std::string tip = (const char*)u8"提示：支持 Tab 切换输入框、Ctrl+V 粘贴，按 Enter 直接加入";
                g_ui.draw_string(tip, std::floor(L.cx - g_ui.text_width(tip, small_ts) * 0.5f),
                                 frects[2].y + L.btn_h + std::floor(18.0f * L.s), small_ts, 0.72f, 0.72f, 0.76f, 1.0f, true);

                MenuRect pri, can;
                get_modal_footer_rects(L, pri, can);
                g_ui.draw_vanilla_button(pri.x, pri.y, pri.w, pri.h, (const char*)u8"加入服务器", rect_hit(mx, my, pri), ts);
                g_ui.draw_vanilla_button(can.x, can.y, can.w, can.h, (const char*)u8"取消", rect_hit(mx, my, can), ts);
            } else if (g_menu_page == MenuPage::ADD_EDIT_SERVER) {
                MenuRect frects[4];
                get_form_field_rects(L, MenuPage::ADD_EDIT_SERVER, frects);
                draw_text_input(frects[0], L.s, ts, (const char*)u8"服务器名称：", g_form_name, g_focused_field == 1);
                draw_text_input(frects[1], L.s, ts, (const char*)u8"服务器地址 (IP:端口)：", g_form_address, g_focused_field == 2);
                draw_text_input(frects[2], L.s, ts, (const char*)u8"进入的玩家名称：", g_form_user, g_focused_field == 3);
                draw_text_input(frects[3], L.s, ts, (const char*)u8"登录命令 (连接后自动发送，可选，如 /login 密码)：", g_form_login_cmd, g_focused_field == 4);

                MenuRect pri, can;
                get_modal_footer_rects(L, pri, can);
                bool valid_addr = !ClientConfig::trim(g_form_address).empty();
                g_ui.draw_vanilla_button(pri.x, pri.y, pri.w, pri.h, (const char*)u8"完成", rect_hit(mx, my, pri), ts, false, !valid_addr);
                g_ui.draw_vanilla_button(can.x, can.y, can.w, can.h, (const char*)u8"取消", rect_hit(mx, my, can), ts);
            } else if (g_menu_page == MenuPage::CONFIG) {
                MenuRect mode_btn = { L.left_x, L.sec1_y + std::floor(12.0f * L.s), L.col_w, L.btn_h };
                MenuRect proto_btn = { L.right_x, L.sec1_y + std::floor(12.0f * L.s), L.col_w, L.btn_h };
                std::string mode_lbl = g_client_cfg.connect_last_on_start
                    ? (const char*)u8"启动：直连上次服务器"
                    : (const char*)u8"启动：进入主菜单";
                std::string pv_lbl;
                if (const auto* prof = (g_client_cfg.protocol_override != 0)
                        ? mc_proto::find_profile(g_client_cfg.protocol_override)
                        : nullptr) {
                    pv_lbl = std::string((const char*)u8"协议版本：") + prof->name +
                             " (" + std::to_string(prof->protocol_version) + ")";
                } else {
                    pv_lbl = (const char*)u8"协议版本：自动探测";
                }
                g_ui.draw_vanilla_button(mode_btn.x, mode_btn.y, mode_btn.w, mode_btn.h, mode_lbl, rect_hit(mx, my, mode_btn), ts);
                g_ui.draw_vanilla_button(proto_btn.x, proto_btn.y, proto_btn.w, proto_btn.h, pv_lbl, rect_hit(mx, my, proto_btn), ts);

                MenuRect frects[4];
                get_form_field_rects(L, MenuPage::CONFIG, frects);
                draw_text_input(frects[0], L.s, ts, (const char*)u8"默认 / 上次服务器地址 (mc_client.ini)：", g_cfg_form_server, g_focused_field == 1);
                draw_text_input(frects[1], L.s, ts, (const char*)u8"默认 / 上次玩家名称：", g_cfg_form_user, g_focused_field == 2);
                draw_text_input(frects[2], L.s, ts, (const char*)u8"默认 / 上次登录命令 (连接后自动发送)：", g_cfg_form_login_cmd, g_focused_field == 3);

                float act_y = frects[2].y + L.btn_h + std::floor(14.0f * L.s);
                MenuRect save_btn = { L.left_x, act_y, L.col_w, L.btn_h };
                MenuRect conn_btn = { L.right_x, act_y, L.col_w, L.btn_h };
                g_ui.draw_vanilla_button(save_btn.x, save_btn.y, save_btn.w, save_btn.h, (const char*)u8"保存配置", rect_hit(mx, my, save_btn), ts);
                g_ui.draw_vanilla_button(conn_btn.x, conn_btn.y, conn_btn.w, conn_btn.h, (const char*)u8"立即连接此服务器", rect_hit(mx, my, conn_btn), ts);

                std::string cur_status = g_client.get_status();
                if (cur_status.empty()) cur_status = (const char*)u8"未连接";
                std::string info_line = (g_cfg_save_msg_timer > 0.0f && !g_cfg_save_msg.empty())
                    ? g_cfg_save_msg
                    : (std::string((const char*)u8"当前状态：") + cur_status);
                float cr = (g_cfg_save_msg_timer > 0.0f) ? 0.35f : 0.75f;
                float cg = (g_cfg_save_msg_timer > 0.0f) ? 0.95f : 0.75f;
                float cb = (g_cfg_save_msg_timer > 0.0f) ? 0.45f : 0.75f;
                g_ui.draw_string(info_line, std::floor(L.cx - g_ui.text_width(info_line, small_ts) * 0.5f),
                                 act_y + L.btn_h + std::floor(12.0f * L.s), small_ts, cr, cg, cb, 1.0f, true);

                std::string done_lbl = (const char*)u8"完成";
                g_ui.draw_vanilla_button(L.done_x, L.done_y, L.done_w, L.btn_h, done_lbl,
                                         mx >= L.done_x && mx <= L.done_x + L.done_w && my >= L.done_y && my <= L.done_y + L.btn_h, ts);
            } else if (g_menu_page == MenuPage::VIDEO) {
                // MenuPage::VIDEO
                std::string sec1 = (const char*)u8"显示";
                g_ui.draw_string(sec1, std::floor(L.cx - g_ui.text_width(sec1, ts) * 0.5f), L.sec1_y, ts, 1.0f, 1.0f, 1.0f, 1.0f, true);

                bool hov_fps = (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row1_y && my <= L.row1_y + L.btn_h) || (g_dragging_slider == 1);
                g_ui.draw_vanilla_slider(L.left_x, L.row1_y, L.col_w, L.btn_h, g_settings.get_fps_ratio(), g_settings.get_fps_slider_text(), hov_fps, ts);

                bool hov_vsync = (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row1_y && my <= L.row1_y + L.btn_h);
                g_ui.draw_vanilla_button(L.right_x, L.row1_y, L.col_w, L.btn_h, g_settings.get_vsync_btn_text(), hov_vsync, ts);

                bool hov_fov = (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row2_y && my <= L.row2_y + L.btn_h) || (g_dragging_slider == 3);
                g_ui.draw_vanilla_slider(L.left_x, L.row2_y, L.col_w, L.btn_h, g_settings.get_fov_ratio(), g_settings.get_fov_slider_text(), hov_fov, ts);

                bool hov_fs = (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row2_y && my <= L.row2_y + L.btn_h);
                std::string fs_txt = std::string((const char*)u8"全屏：") + (g_fullscreen ? (const char*)u8"开" : (const char*)u8"关");
                g_ui.draw_vanilla_button(L.right_x, L.row2_y, L.col_w, L.btn_h, fs_txt, hov_fs, ts);

                std::string sec2 = (const char*)u8"画面与光影";
                g_ui.draw_string(sec2, std::floor(L.cx - g_ui.text_width(sec2, ts) * 0.5f), L.sec2_y, ts, 1.0f, 1.0f, 1.0f, 1.0f, true);

                bool hov_dist = (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row3_y && my <= L.row3_y + L.btn_h) || (g_dragging_slider == 2);
                g_ui.draw_vanilla_slider(L.left_x, L.row3_y, L.col_w, L.btn_h, g_settings.get_dist_ratio(), g_settings.get_dist_slider_text(), hov_dist, ts);

                bool hov_f3 = (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row3_y && my <= L.row3_y + L.btn_h);
                std::string f3_txt = std::string((const char*)u8"调试信息 (F3)：") + (g_show_f3 ? (const char*)u8"显示" : (const char*)u8"隐藏");
                g_ui.draw_vanilla_button(L.right_x, L.row3_y, L.col_w, L.btn_h, f3_txt, hov_f3, ts);

                bool hov_sh = (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row4_y && my <= L.row4_y + L.btn_h);
                g_ui.draw_vanilla_button(L.left_x, L.row4_y, L.col_w, L.btn_h, g_settings.get_shadows_btn_text(), hov_sh, ts);

                bool hov_sm = (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row4_y && my <= L.row4_y + L.btn_h);
                g_ui.draw_vanilla_button(L.right_x, L.row4_y, L.col_w, L.btn_h, g_settings.get_sun_moon_btn_text(), hov_sm, ts);

                bool hov_lm = (mx >= L.left_x && mx <= L.left_x + L.col_w && my >= L.row5_y && my <= L.row5_y + L.btn_h);
                g_ui.draw_vanilla_button(L.left_x, L.row5_y, L.col_w, L.btn_h, g_settings.get_lighting_mode_btn_text(), hov_lm, ts);

                bool hov_gs = (mx >= L.right_x && mx <= L.right_x + L.col_w && my >= L.row5_y && my <= L.row5_y + L.btn_h);
                g_ui.draw_vanilla_button(L.right_x, L.row5_y, L.col_w, L.btn_h, g_settings.get_gui_scale_btn_text(), hov_gs, ts);

                bool hov_done = (mx >= L.done_x && mx <= L.done_x + L.done_w && my >= L.done_y && my <= L.done_y + L.btn_h);
                g_ui.draw_vanilla_button(L.done_x, L.done_y, L.done_w, L.btn_h, (const char*)u8"完成", hov_done, ts);
            }

            // On Android, when soft keyboard covers most of the landscape viewport, pin a crisp live-input preview strip at top
            if (g_touch_mode && g_android_ime_inset.load() > 0 && g_focused_field != 0) {
                std::string* af = active_input_field();
                if (af) {
                    float px_pad = 10.0f * L.s;
                    float bh = std::max(38.0f, std::floor(44.0f * L.s));
                    MenuRect bar = { px_pad, 6.0f, (float)g_win_w - 2.0f * px_pad, bh };
                    g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, bh + 12.0f, 0.05f, 0.05f, 0.07f, 0.94f);
                    draw_text_input(bar, L.s, ts, "", *af, true);
                }
            }
        }
}

void cancel_world_loading() {
    if (!g_world_loading.active) return;
    bool was_sp = g_world_loading.is_singleplayer;
    g_world_loading.join_boot_thread();
    g_client.disconnect();
    g_client.sync.has_spawned = false;
    if (was_sp) g_embedded_srv.stop_world();
    g_world_loading.finish();
    g_menu_open = true;
    g_menu_page = was_sp ? MenuPage::SINGLEPLAYER : MenuPage::SERVER_LIST;
    g_focused_field = 0;
    lock_mouse(false);
}

void update_world_loading_screen() {
    if (!g_world_loading.active) return;

    if (g_world_loading.is_saving) {
        double elapsed = NetClient::monotonic_now_sec() - g_world_loading.start_t;
        if (g_world_loading.sp_stop_state.load() == 2 && elapsed >= 0.35) {
            g_world_loading.join_stop_thread();
            g_world_loading.is_saving = false;
            g_world_loading.finish();
            g_sp_worlds = g_embedded_srv.scan_worlds(exe_dir());
            refresh_sp_world_icons();
            g_menu_open = true;
            g_menu_page = MenuPage::TITLE;
            g_focused_field = 0;
            lock_mouse(false);
        }
        return;
    }

    int boot_st = g_world_loading.sp_boot_state.load();
    if (g_world_loading.is_singleplayer && !g_world_loading.connect_started) {
        if (boot_st == 2) {
            g_world_loading.join_boot_thread();
            int port = g_world_loading.sp_ready_port.load();
            std::string user;
            {
                std::lock_guard<std::mutex> lk(g_world_loading.sp_mtx);
                user = g_world_loading.sp_user;
            }
            if (user.empty()) user = "Steve";
            g_world_loading.sp_boot_state.store(0);
            g_world_loading.connect_started = true;
            g_world_loading.title_zh = u8"正在加载地形...";
            connect_to_server("127.0.0.1:" + std::to_string(port), user, "", false);
            return;
        }
        if (boot_st == 3) {
            g_world_loading.join_boot_thread();
            {
                std::lock_guard<std::mutex> lk(g_world_loading.sp_mtx);
                g_sp_status_msg = g_world_loading.sp_boot_err;
            }
            g_world_loading.finish();
            g_menu_open = true;
            g_menu_page = MenuPage::SINGLEPLAYER;
            lock_mouse(false);
            return;
        }
        return;
    }

    int cst = g_client.state.load();
    if (g_world_loading.connect_started && cst == NetClient::DISCONNECTED && !g_client.sync.has_spawned) {
        bool was_sp = g_world_loading.is_singleplayer;
        if (was_sp) g_embedded_srv.stop_world();
        g_world_loading.finish();
        g_menu_open = true;
        g_menu_page = was_sp ? MenuPage::SINGLEPLAYER : MenuPage::SERVER_LIST;
        lock_mouse(false);
        return;
    }

    if (g_client.sync.has_spawned) {
        double now_t = NetClient::monotonic_now_sec();
        if (g_world_loading.spawned_t < 0.0) g_world_loading.spawned_t = now_t;

        int pcx = (int)std::floor(g_player.x) >> 4;
        int pcz = (int)std::floor(g_player.z) >> 4;
        int r = std::min(2, std::max(1, g_settings.render_distance - 1));
        int inner_total = (2 * r + 1) * (2 * r + 1);
        int inner_ready = 0;
        bool self_loaded = false;
        {
            std::shared_lock<std::shared_mutex> l(g_world.mtx);
            for (int dz = -r; dz <= r; dz++) {
                for (int dx = -r; dx <= r; dx++) {
                    auto it = g_world.chunks.find(World::key(pcx + dx, pcz + dz));
                    if (it != g_world.chunks.end() && it->second && it->second->blocks) {
                        if (dx == 0 && dz == 0) self_loaded = true;
                        inner_ready++;
                    }
                }
            }
        }
        double elapsed_sp = now_t - g_world_loading.spawned_t;
        bool done = (self_loaded && inner_ready >= (int)(inner_total * 0.72f) && (g_test_loading_flag ? elapsed_sp >= 0.8 : elapsed_sp >= 0.25)) ||
                    (elapsed_sp >= 2.2);
        if (done) {
            g_world_loading.finish();
            if (!g_menu_open && !g_inventory_open && !g_chat_open && !g_meteor.gui_open) {
                lock_mouse(true);
            }
        }
    }
}

void render_world_loading_screen(float aspect, double dt) {
    if (!g_world_loading.active) return;

    if (g_world_loading.is_saving) {
        if (g_panorama.ready()) {
            g_panorama.render(aspect, (float)dt, false);
            g_ui.apply_backdrop_blur(g_win_w, g_win_h,
                                     (g_headless_mode && g_headless_fbo) ? g_headless_fbo : 0,
                                     0.10f, 0.18f);
        }
        g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.05f, 0.05f, 0.07f, 0.88f);
        float gs = get_gui_scale();
        float ts = std::max(1.0f, std::round(std::min(gs, 2.0f)));
        float cx = (float)g_win_w * 0.5f;
        float cy = (float)g_win_h * 0.45f;
        double elapsed = std::max(0.0, NetClient::monotonic_now_sec() - g_world_loading.start_t);
        int dots = ((int)(elapsed * 3.0)) % 4;
        std::string title = std::string((const char*)u8"正在保存世界") + std::string((size_t)dots, '.');
        g_ui.draw_string(title, std::floor(cx - g_ui.text_width(title, ts) * 0.5f), std::floor(cy - 18.0f * ts), ts, 1.0f, 1.0f, 1.0f, 1.0f, true);
        if (!g_world_loading.detail_zh.empty()) {
            float dts = (ts >= 2.0f) ? 2.0f : 1.0f;
            g_ui.draw_string(g_world_loading.detail_zh, std::floor(cx - g_ui.text_width(g_world_loading.detail_zh, dts) * 0.5f),
                             std::floor(cy + 2.0f * ts), dts, 0.72f, 0.75f, 0.80f, 1.0f, true);
        }
        float bw = std::clamp(std::floor((float)g_win_w * 0.28f), 180.0f, 320.0f);
        float bh = std::max(6.0f, std::floor(6.0f * std::max(1.0f, gs * 0.5f)));
        float bx = std::floor(cx - bw * 0.5f);
        float by = std::floor(cy + 24.0f * ts);
        g_ui.draw_rect(bx, by, bw, bh, 0.18f, 0.18f, 0.22f, 0.95f);
        float prog = (g_world_loading.sp_stop_state.load() == 2) ? 1.0f : std::min(0.88f, 0.15f + (float)elapsed * 0.45f);
        g_world_loading.smooth_pct = std::max(g_world_loading.smooth_pct, prog * 100.0f);
        g_ui.draw_rect(bx, by, bw * std::clamp(g_world_loading.smooth_pct / 100.0f, 0.0f, 1.0f), bh, 0.35f, 0.85f, 0.38f, 1.0f);
        return;
    }

    // Exact Java Edition LevelLoadingScreen ChunkStatus 11-color palette
    static const float kStageRGB[11][3] = {
        { 0.00f, 0.00f, 0.00f }, // 0 EMPTY
        { 0.60f, 0.60f, 0.60f }, // 1 STRUCTURE_STARTS
        { 0.38f, 0.38f, 0.50f }, // 2 STRUCTURE_REFERENCES
        { 0.52f, 0.66f, 0.34f }, // 3 BIOMES
        { 0.82f, 0.82f, 0.82f }, // 4 NOISE
        { 0.46f, 0.59f, 0.29f }, // 5 SURFACE
        { 0.29f, 0.33f, 0.44f }, // 6 CARVERS
        { 0.13f, 0.67f, 0.00f }, // 7 FEATURES
        { 0.80f, 0.80f, 0.80f }, // 8 INITIALIZE_LIGHT
        { 0.86f, 0.91f, 1.00f }, // 9 LIGHT
        { 1.00f, 1.00f, 1.00f }, // 10 FULL
    };

    double now_t = NetClient::monotonic_now_sec();
    double elapsed = std::max(0.0, now_t - g_world_loading.start_t);
    int cst = g_client.state.load();
    bool spawned = g_client.sync.has_spawned.load();

    // Backdrop: blurred panorama when available, else clean dark Vanilla overlay
    if (!spawned && g_panorama.ready()) {
        g_panorama.render(aspect, (float)dt, false);
        g_ui.apply_backdrop_blur(g_win_w, g_win_h,
                                 (g_headless_mode && g_headless_fbo) ? g_headless_fbo : 0,
                                 0.10f, 0.18f);
    }
    g_ui.draw_rect(0.0f, 0.0f, (float)g_win_w, (float)g_win_h, 0.05f, 0.05f, 0.07f, spawned ? 0.88f : 0.90f);

    // 13x13 Java-style chunk status grid
    constexpr int N = 13;
    constexpr int HALF = 6;
    float cell = std::clamp(std::floor(std::min((float)g_win_w, (float)g_win_h) * 0.017f), 8.0f, 15.0f);
    float grid_px = N * cell;
    float gx0 = std::floor(((float)g_win_w - grid_px) * 0.5f);
    float gy0 = std::floor(((float)g_win_h - grid_px) * 0.45f);

    // Subtle outer shadow + crisp black border
    g_ui.draw_rect(gx0 - 4.0f, gy0 - 4.0f, grid_px + 8.0f, grid_px + 8.0f, 0.0f, 0.0f, 0.0f, 0.60f);
    g_ui.draw_rect(gx0 - 2.0f, gy0 - 2.0f, grid_px + 4.0f, grid_px + 4.0f, 0.0f, 0.0f, 0.0f, 0.96f);

    int pcx = (int)std::floor(g_player.x) >> 4;
    int pcz = (int)std::floor(g_player.z) >> 4;
    int r_inner = std::min(2, std::max(1, g_settings.render_distance - 1));
    int inner_total = (2 * r_inner + 1) * (2 * r_inner + 1);
    int inner_ready = 0;

    // Determine target progress fraction & wave radius
    float base_prog = 0.08f;
    std::string caption = g_world_loading.title_zh;
    if (!g_world_loading.connect_started) {
        base_prog = std::min(0.42f, 0.08f + (float)elapsed * 0.14f);
        caption = u8"正在生成世界地形...";
    } else if (!spawned) {
        if (cst == NetClient::CONNECTING) { base_prog = 0.18f; caption = u8"正在连接服务器..."; }
        else if (cst == NetClient::LOGIN) { base_prog = 0.34f; caption = u8"正在验证并登录..."; }
        else if (cst == NetClient::CONFIG) { base_prog = 0.52f; caption = u8"正在同步配置与注册表..."; }
        else { base_prog = 0.60f; caption = u8"正在加载地形..."; }
    }

    int stages[N * N];
    {
        std::shared_lock<std::shared_mutex> l(g_world.mtx);
        float wave_r = spawned ? (4.0f + (float)std::max(0.0, now_t - g_world_loading.spawned_t) * 6.0f)
                               : (1.2f + (float)elapsed * 3.8f + base_prog * 4.5f);
        for (int gz = 0; gz < N; gz++) {
            int dz = gz - HALF;
            for (int gx = 0; gx < N; gx++) {
                int dx = gx - HALF;
                int st = 0;
                if (spawned) {
                    auto it = g_world.chunks.find(World::key(pcx + dx, pcz + dz));
                    if (it != g_world.chunks.end() && it->second && it->second->blocks) {
                        bool is_dirty = false;
                        for (unsigned char df : it->second->dirty) {
                            if (df) { is_dirty = true; break; }
                        }
                        st = is_dirty ? 9 : 10;
                        if (std::abs(dx) <= r_inner && std::abs(dz) <= r_inner) inner_ready++;
                    }
                }
                if (st == 0) {
                    float dist = std::sqrt((float)(dx * dx + dz * dz));
                    uint32_t h = (uint32_t)(dx * 73856093 ^ dz * 19349663);
                    float jitter = ((float)(h & 0xFF) / 255.0f - 0.5f) * 1.4f;
                    float val = wave_r - dist + jitter;
                    if (val > 0.0f) {
                        st = std::clamp((int)std::floor(val * 1.35f), 1, spawned ? 8 : 8);
                    }
                }
                stages[gz * N + gx] = st;
            }
        }
    }

    for (int gz = 0; gz < N; gz++) {
        for (int gx = 0; gx < N; gx++) {
            int st = std::clamp(stages[gz * N + gx], 0, 10);
            g_ui.draw_rect(gx0 + gx * cell, gy0 + gz * cell, cell, cell,
                           kStageRGB[st][0], kStageRGB[st][1], kStageRGB[st][2], 1.0f);
        }
    }

    float target_pct = base_prog * 100.0f;
    if (spawned) {
        float frac = (float)inner_ready / (float)std::max(1, inner_total);
        target_pct = std::clamp(58.0f + frac * 42.0f, 58.0f, 100.0f);
        caption = std::string(u8"正在加载周边区块 (") + std::to_string(inner_ready) + "/" + std::to_string(inner_total) + ")";
    }
    if (target_pct > g_world_loading.smooth_pct) {
        g_world_loading.smooth_pct += (target_pct - g_world_loading.smooth_pct) * std::min(1.0f, (float)dt * 6.0f + 0.08f);
    }
    int pct_i = std::clamp((int)std::round(g_world_loading.smooth_pct), 0, 100);

    float gs = get_gui_scale();
    float ts = std::max(1.0f, std::round(std::min(gs, 2.0f)));
    float cx = (float)g_win_w * 0.5f;

    // Percentage above the square (exact Vanilla placement)
    std::string pct_s = std::to_string(pct_i) + "%";
    float pw = g_ui.text_width(pct_s, ts);
    g_ui.draw_string(pct_s, std::floor(cx - pw * 0.5f), std::floor(gy0 - 16.0f * ts * 0.7f - 10.0f),
                     ts, 1.0f, 1.0f, 1.0f, 1.0f, true);

    // Status caption + detail sub-caption below the square
    float cw = g_ui.text_width(caption, ts);
    g_ui.draw_string(caption, std::floor(cx - cw * 0.5f), std::floor(gy0 + grid_px + 18.0f),
                     ts, 0.96f, 0.97f, 1.0f, 1.0f, true);

    if (!g_world_loading.detail_zh.empty()) {
        float dts = (ts >= 2.0f) ? 2.0f : 1.0f;
        float dw = g_ui.text_width(g_world_loading.detail_zh, dts);
        g_ui.draw_string(g_world_loading.detail_zh, std::floor(cx - dw * 0.5f),
                         std::floor(gy0 + grid_px + 18.0f + 12.0f * ts),
                         dts, 0.65f, 0.68f, 0.75f, 0.95f, true);
    }

    // Cancel button at bottom
    float bw = std::clamp(std::floor(200.0f * std::max(1.0f, gs * 0.5f)), 160.0f, 240.0f);
    float bh = std::clamp(std::floor(40.0f * std::max(1.0f, gs * 0.5f)), 34.0f, 44.0f);
    float bx = std::floor(cx - bw * 0.5f);
    float by = std::min((float)g_win_h - bh - 24.0f, gy0 + grid_px + 72.0f);
    g_world_loading.cancel_x = bx;
    g_world_loading.cancel_y = by;
    g_world_loading.cancel_w = bw;
    g_world_loading.cancel_h = bh;
    MenuRect cr = { bx, by, bw, bh };
    g_ui.draw_vanilla_button(bx, by, bw, bh, (const char*)u8"取消", rect_hit((float)g_mouse_cur_x, (float)g_mouse_cur_y, cr), ts);
}

void disconnect_to_title_screen() {
    bool was_sp = g_embedded_srv.is_running();
    std::string sp_wname = was_sp ? g_embedded_srv.active_world() : std::string();
    std::string sp_wpath = was_sp ? g_embedded_srv.active_path() : std::string();
    if (was_sp && !sp_wpath.empty() && g_sp_pending_icon_rgba.size() == 64u * 64u * 4u) {
        save_rgba_to_png_file(std::filesystem::u8path(sp_wpath) / "icon.png", 64, 64, g_sp_pending_icon_rgba.data());
    }
    g_sp_pending_icon_rgba.clear();
    g_sp_capture_icon_now = false;
    g_sp_icon_captured_once = false;

    g_cmd_queue.clear();
    g_cmd_steps_log.clear();
    g_altoclef.stop();
    g_baritone.clear_goal();
    if (g_freecam.active) g_freecam.exit();
    g_client.disconnect();
    g_client.sync.has_spawned = false;
    g_death_screen = {};
    g_inventory_open = false;
    g_chat_open = false;
    g_meteor.gui_open = false;
    set_ime_enabled(false);
    g_menu_open = true;
    g_menu_page = MenuPage::TITLE;
    g_focused_field = 0;
    lock_mouse(false);

    if (was_sp) {
        g_world_loading.begin_saving_world(sp_wname);
        g_world_loading.sp_stop_thread = std::thread([]() {
            g_embedded_srv.stop_world();
            g_world_loading.sp_stop_state.store(2);
        });
    }
}

DeathScreenRects get_death_screen_rects() {
    DeathScreenRects R{};
    float gs = get_gui_scale();
    if (g_touch_mode) {
        gs = std::max(gs, std::floor(std::min((float)g_win_w / 420.0f, (float)g_win_h / 220.0f)));
    }
    float max_gs_w = ((float)g_win_w * 0.86f) / 200.0f;
    float max_gs_h = ((float)g_win_h * 0.90f) / 180.0f;
    gs = std::min(gs, std::min(max_gs_w, max_gs_h));
    if (gs >= 1.0f) gs = std::floor(gs);
    if (gs < 1.0f) gs = 1.0f;
    R.gs = gs;

    float gui_h = (float)g_win_h / gs;
    float cx = (float)g_win_w * 0.5f;

    R.title_y = std::floor(60.0f * gs);
    R.cause_y = std::floor(85.0f * gs);
    R.score_y = std::floor(100.0f * gs);

    float btn1_gui_y = std::max(118.0f, std::floor(gui_h * 0.25f) + 72.0f);
    if ((btn1_gui_y + 44.0f) * gs > (float)g_win_h - 10.0f) {
        float avail_top = 114.0f * gs;
        float avail_bot = (float)g_win_h - 10.0f - 44.0f * gs;
        float by = std::max(avail_top, avail_bot);
        btn1_gui_y = by / gs;
        if (R.title_y > 42.0f * gs && avail_bot < avail_top) {
            float comp = std::clamp((float)g_win_h / (180.0f * gs), 0.55f, 1.0f);
            R.title_y = std::floor(30.0f * gs * comp);
            R.cause_y = std::floor(R.title_y + 24.0f * gs * comp);
            R.score_y = std::floor(R.cause_y + 13.0f * gs * comp);
            btn1_gui_y = std::max((R.score_y + 14.0f * gs) / gs, ((float)g_win_h - 10.0f - 44.0f * gs) / gs);
        }
    }

    float bw = std::floor(200.0f * gs);
    float bh = std::floor(20.0f * gs);
    R.btn_respawn = { std::floor(cx - bw * 0.5f), std::floor(btn1_gui_y * gs), bw, bh };
    R.btn_title   = { std::floor(cx - bw * 0.5f), std::floor((btn1_gui_y + 24.0f) * gs), bw, bh };

    R.confirm_title_y = std::floor(70.0f * gs);
    float cbw = std::floor(std::min(150.0f * gs, ((float)g_win_w - 30.0f * gs) * 0.5f));
    float cgap = std::floor(10.0f * gs);
    float cy = std::floor(std::max(105.0f, gui_h * 0.25f + 96.0f) * gs);
    if (cy + bh > (float)g_win_h - 12.0f) cy = std::floor((float)g_win_h - 12.0f - bh);
    R.btn_confirm_quit    = { std::floor(cx - cbw - cgap * 0.5f), cy, cbw, bh };
    R.btn_confirm_respawn = { std::floor(cx + cgap * 0.5f), cy, cbw, bh };
    return R;
}

void render_death_screen(double dt) {
    (void)dt;
    if (g_menu_open || (!is_player_dead() && !g_test_death_flag)) return;

    // Exact Vanilla 26.2 DeathScreen vertical gradient: 0x60500000 -> 0xA0803030
    g_ui.draw_gradient_v(0.0f, 0.0f, (float)g_win_w, (float)g_win_h,
                         80.0f / 255.0f, 0.0f, 0.0f, 96.0f / 255.0f,
                         128.0f / 255.0f, 48.0f / 255.0f, 48.0f / 255.0f, 160.0f / 255.0f);

    DeathScreenRects R = get_death_screen_rects();
    float mx = (float)g_mouse_cur_x;
    float my = (float)g_mouse_cur_y;
    float cx = (float)g_win_w * 0.5f;
    bool hardcore = g_client.is_hardcore.load();

    if (!g_death_screen.confirm_quit) {
        std::string title = hardcore ? (const char*)u8"游戏结束！" : (const char*)u8"你死了！";
        float title_s = 2.0f * R.gs;
        float tw = g_ui.text_width(title, title_s);
        g_ui.draw_string(title, std::floor(cx - tw * 0.5f), R.title_y, title_s, 1.0f, 1.0f, 1.0f, 1.0f, true);

        std::string cause = g_client.get_death_cause();
        if (g_test_death_flag && cause.empty()) {
            cause = (const char*)u8"Steve 落地过猛";
        }
        if (!cause.empty()) {
            float cw = g_ui.text_width(cause, R.gs);
            g_ui.draw_string(cause, std::floor(cx - cw * 0.5f), R.cause_y, R.gs, 1.0f, 1.0f, 1.0f, 1.0f, true);
        }

        std::string prefix = (const char*)u8"分数：";
        std::string num = std::to_string(g_test_death_flag ? 125 : g_client.xp_total.load());
        float w1 = g_ui.text_width(prefix, R.gs);
        float w2 = g_ui.text_width(num, R.gs);
        float sx = std::floor(cx - (w1 + w2) * 0.5f);
        g_ui.draw_string(prefix, sx, R.score_y, R.gs, 1.0f, 1.0f, 1.0f, 1.0f, true);
        g_ui.draw_string(num, sx + w1, R.score_y, R.gs, 1.0f, 1.0f, 0.333f, 1.0f, true);

        bool disabled = (!g_test_death_flag && g_death_screen.elapsed_sec < 1.0);
        std::string lbl_respawn = hardcore ? (const char*)u8"旁观世界" : (const char*)u8"重生";
        std::string lbl_title = (const char*)u8"标题屏幕";
        g_ui.draw_vanilla_button(R.btn_respawn.x, R.btn_respawn.y, R.btn_respawn.w, R.btn_respawn.h,
                                 lbl_respawn, !disabled && rect_hit(mx, my, R.btn_respawn), R.gs, false, disabled);
        g_ui.draw_vanilla_button(R.btn_title.x, R.btn_title.y, R.btn_title.w, R.btn_title.h,
                                 lbl_title, !disabled && rect_hit(mx, my, R.btn_title), R.gs, false, disabled);
    } else {
        std::string q = (const char*)u8"你确定要退出吗？";
        float qw = g_ui.text_width(q, R.gs);
        g_ui.draw_string(q, std::floor(cx - qw * 0.5f), R.confirm_title_y, R.gs, 1.0f, 1.0f, 1.0f, 1.0f, true);

        bool disabled = (!g_test_death_flag && g_death_screen.confirm_elapsed_sec < 1.0);
        g_ui.draw_vanilla_button(R.btn_confirm_quit.x, R.btn_confirm_quit.y, R.btn_confirm_quit.w, R.btn_confirm_quit.h,
                                 (const char*)u8"标题屏幕", !disabled && rect_hit(mx, my, R.btn_confirm_quit), R.gs, false, disabled);
        g_ui.draw_vanilla_button(R.btn_confirm_respawn.x, R.btn_confirm_respawn.y, R.btn_confirm_respawn.w, R.btn_confirm_respawn.h,
                                 (const char*)u8"重生", !disabled && rect_hit(mx, my, R.btn_confirm_respawn), R.gs, false, disabled);
    }
}
