#pragma once
// In-process embedded Pumpkin 26.2 server manager (zero extracted binaries; writes only worlds/<name>/)
#include "platform.hpp"
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// Must stay layout-compatible with #[repr(C)] PumpkinWorldOptions in crates/pumpkin-embed/src/lib.rs
struct SingleplayerWorldOptions {
    int gamemode = 0;          // 0=Survival, 1=Creative, 2=Adventure, 3=Spectator
    int difficulty = 2;        // 0=Peaceful, 1=Easy, 2=Normal, 3=Hard
    int hardcore = 0;          // 0/1
    int allow_cheats = 1;      // 0/1
    int world_type = 0;        // 0=Default noise, 1=Superflat Grass, 2=Superflat Redstone
    int allow_nether = 1;      // 0/1
    int allow_end = 1;         // 0/1
    int keep_inventory = 0;    // 0/1
    int advance_time = 1;      // 0/1
    int advance_weather = 1;   // 0/1
    int spawn_mobs = 1;        // 0/1
    int mob_griefing = 1;      // 0/1
    int natural_regen = 1;     // 0/1
    int immediate_respawn = 0; // 0/1
    int random_tick_speed = 3; // >= 0 (default 3)

    void save_to_dir(const std::filesystem::path& wdir) const {
        std::ofstream out(wdir / "world_options.ini");
        if (!out) return;
        out << "gamemode=" << gamemode << "\n"
            << "difficulty=" << difficulty << "\n"
            << "hardcore=" << hardcore << "\n"
            << "allow_cheats=" << allow_cheats << "\n"
            << "world_type=" << world_type << "\n"
            << "allow_nether=" << allow_nether << "\n"
            << "allow_end=" << allow_end << "\n"
            << "keep_inventory=" << keep_inventory << "\n"
            << "advance_time=" << advance_time << "\n"
            << "advance_weather=" << advance_weather << "\n"
            << "spawn_mobs=" << spawn_mobs << "\n"
            << "mob_griefing=" << mob_griefing << "\n"
            << "natural_regen=" << natural_regen << "\n"
            << "immediate_respawn=" << immediate_respawn << "\n"
            << "random_tick_speed=" << random_tick_speed << "\n";
    }

    bool load_from_dir(const std::filesystem::path& wdir) {
        std::ifstream in(wdir / "world_options.ini");
        if (!in) return false;
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            int v = 0;
            try { v = std::stoi(line.substr(eq + 1)); } catch (...) { continue; }
            if (k == "gamemode") gamemode = std::clamp(v, 0, 3);
            else if (k == "difficulty") difficulty = std::clamp(v, 0, 3);
            else if (k == "hardcore") hardcore = v ? 1 : 0;
            else if (k == "allow_cheats") allow_cheats = v ? 1 : 0;
            else if (k == "world_type") world_type = std::clamp(v, 0, 2);
            else if (k == "allow_nether") allow_nether = v ? 1 : 0;
            else if (k == "allow_end") allow_end = v ? 1 : 0;
            else if (k == "keep_inventory") keep_inventory = v ? 1 : 0;
            else if (k == "advance_time") advance_time = v ? 1 : 0;
            else if (k == "advance_weather") advance_weather = v ? 1 : 0;
            else if (k == "spawn_mobs") spawn_mobs = v ? 1 : 0;
            else if (k == "mob_griefing") mob_griefing = v ? 1 : 0;
            else if (k == "natural_regen") natural_regen = v ? 1 : 0;
            else if (k == "immediate_respawn") immediate_respawn = v ? 1 : 0;
            else if (k == "random_tick_speed") random_tick_speed = std::max(0, v);
        }
        return true;
    }

    std::string summary_label() const {
        static const char* kGm[4] = {
            (const char*)u8"生存", (const char*)u8"创造", (const char*)u8"冒险", (const char*)u8"旁观"
        };
        static const char* kDiff[4] = {
            (const char*)u8"和平", (const char*)u8"简单", (const char*)u8"普通", (const char*)u8"困难"
        };
        static const char* kType[3] = {
            (const char*)u8"默认地形", (const char*)u8"超平坦(草地)", (const char*)u8"超平坦(红石)"
        };
        std::string s = hardcore ? std::string((const char*)u8"极限模式")
                                 : std::string(kGm[std::clamp(gamemode, 0, 3)]);
        s += " · ";
        s += hardcore ? (const char*)u8"困难(锁定)" : kDiff[std::clamp(difficulty, 0, 3)];
        s += " · ";
        s += kType[std::clamp(world_type, 0, 2)];
        if (allow_cheats) s += (const char*)u8" · 命令";
        return s;
    }
};

#ifdef MC_EMBED_SERVER
extern "C" {
int pumpkin_embed_start(const char* world_dir, uint16_t preferred_port,
                        const char* seed_str, int gamemode, int difficulty);
int pumpkin_embed_start_ex(const char* world_dir, uint16_t preferred_port,
                           const char* seed_str, const SingleplayerWorldOptions* opts);
int pumpkin_embed_stop();
int pumpkin_embed_is_running();
uint16_t pumpkin_embed_port();
}
#endif

class EmbeddedServerManager {
public:
    struct WorldEntry {
        std::string name;
        std::string path;
        uint64_t mtime = 0;
        SingleplayerWorldOptions opts;
        bool has_meta = false;
    };

    static bool is_available() {
#ifdef MC_EMBED_SERVER
        return true;
#else
        return false;
#endif
    }

    static std::string sanitize_folder_name(const std::string& raw) {
        std::string out;
        out.reserve(raw.size());
        for (unsigned char c : raw) {
            if (c < 32 || c == '<' || c == '>' || c == ':' || c == '"' ||
                c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
                out.push_back('_');
            } else {
                out.push_back((char)c);
            }
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
        while (!out.empty() && out.front() == ' ') out.erase(out.begin());
        if (out.empty()) out = "New World";
        return out;
    }

    static std::filesystem::path exe_worlds_root_path() {
        return mc_plat::exe_dir_path() / "worlds";
    }

    static std::string worlds_root_dir(const std::string&) {
        return exe_worlds_root_path().u8string();
    }

    std::vector<WorldEntry> scan_worlds(const std::string&) const {
        std::vector<WorldEntry> res;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path root = exe_worlds_root_path();
        if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) return res;

        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (ec) break;
            if (!entry.is_directory(ec)) continue;
            WorldEntry we;
            we.name = entry.path().filename().u8string();
            we.path = entry.path().u8string();
            we.has_meta = we.opts.load_from_dir(entry.path());
            auto ft = entry.last_write_time(ec);
            if (!ec) {
                we.mtime = (uint64_t)ft.time_since_epoch().count();
            }
            res.push_back(std::move(we));
        }
        std::sort(res.begin(), res.end(), [](const WorldEntry& a, const WorldEntry& b) {
            if (a.mtime != b.mtime) return a.mtime > b.mtime;
            return a.name < b.name;
        });
        return res;
    }

    bool start_world_ex(const std::string&, const std::string& world_name,
                        const std::string& seed, const SingleplayerWorldOptions& opts,
                        int& out_port, std::string& out_err) {
        out_port = 0;
        out_err.clear();
#ifdef MC_EMBED_SERVER
        stop_world();
        namespace fs = std::filesystem;
        std::string safe = sanitize_folder_name(world_name);
        fs::path wpath = exe_worlds_root_path() / fs::u8path(safe);
        std::error_code ec;
        bool is_new = !fs::exists(wpath / "level.dat", ec);
        fs::create_directories(wpath, ec);
        if (ec) {
            out_err = "Failed to create world directory";
            return false;
        }
        std::string wdir_utf8 = wpath.u8string();
        int port = pumpkin_embed_start_ex(wdir_utf8.c_str(), 0, seed.c_str(), &opts);
        if (port <= 0) {
            out_err = "Embedded server start error code " + std::to_string(port);
            return false;
        }
        if (is_new || !fs::exists(wpath / "world_options.ini", ec)) {
            opts.save_to_dir(wpath);
        }
        m_running = true;
        m_port = port;
        m_active_world = safe;
        m_active_path = wdir_utf8;
        out_port = port;
        return true;
#else
        (void)world_name; (void)seed; (void)opts;
        out_err = "Embedded server not compiled into this build";
        return false;
#endif
    }

    bool start_world(const std::string& base_dir, const std::string& world_name,
                     const std::string& seed, int gamemode, int difficulty,
                     int& out_port, std::string& out_err) {
        SingleplayerWorldOptions opts;
        opts.gamemode = gamemode;
        opts.difficulty = difficulty;
        return start_world_ex(base_dir, world_name, seed, opts, out_port, out_err);
    }

    bool delete_world(const std::string& world_name) {
        namespace fs = std::filesystem;
        std::string safe = sanitize_folder_name(world_name);
        if (is_running() && m_active_world == safe) return false;
        fs::path wpath = exe_worlds_root_path() / fs::u8path(safe);
        std::error_code ec;
        if (!fs::exists(wpath, ec)) return false;
        fs::remove_all(wpath, ec);
        return !ec;
    }

    void stop_world() {
#ifdef MC_EMBED_SERVER
        if (m_running || pumpkin_embed_is_running()) {
            pumpkin_embed_stop();
        }
#endif
        m_running = false;
        m_port = 0;
        m_active_world.clear();
        m_active_path.clear();
    }

    bool is_running() const {
#ifdef MC_EMBED_SERVER
        return m_running || pumpkin_embed_is_running() != 0;
#else
        return false;
#endif
    }

    int active_port() const { return m_port; }
    const std::string& active_world() const { return m_active_world; }
    const std::string& active_path() const { return m_active_path; }

private:
    bool m_running = false;
    int m_port = 0;
    std::string m_active_world;
    std::string m_active_path;
};
