#pragma once
// Persistent client startup config (mc_client.ini) and saved multiplayer server list (servers_native.txt).
#include "protocol_version.hpp"
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

struct ServerEntry {
    std::string name;
    std::string address;
    std::string username;
    std::string login_cmd;
};

struct ClientConfig {
    bool connect_last_on_start = false; // false: open server selection on startup, true: connect to last server directly
    std::string last_server = "127.0.0.1:25565";
    std::string last_user = "Steve";
    std::string last_login_cmd;
    int protocol_override = 0; // 0=Auto, else mc_proto::ProtocolProfile::protocol_version
    std::vector<ServerEntry> servers;

    static std::string trim(const std::string& s) {
        std::string src = s;
        if (src.size() >= 3 && (unsigned char)src[0] == 0xEF &&
            (unsigned char)src[1] == 0xBB && (unsigned char)src[2] == 0xBF) {
            src.erase(0, 3);
        }
        size_t a = src.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) return "";
        size_t b = src.find_last_not_of(" \t\r\n");
        return src.substr(a, b - a + 1);
    }

    static void parse_host_port(const std::string& addr, std::string& out_host, int& out_port) {
        std::string s = trim(addr);
        out_host = "127.0.0.1";
        out_port = 25565;
        if (s.empty()) return;
        size_t colon = s.rfind(':');
        if (colon != std::string::npos && colon > 0 && s.find(']') == std::string::npos) {
            out_host = trim(s.substr(0, colon));
            try {
                int p = std::stoi(trim(s.substr(colon + 1)));
                if (p > 0 && p <= 65535) out_port = p;
            } catch (...) {}
        } else {
            out_host = s;
        }
        if (out_host.empty()) out_host = "127.0.0.1";
    }

    static std::string mask_login_cmd(const std::string& cmd) {
        std::string c = trim(cmd);
        if (c.empty()) return (const char*)u8"未设置";
        size_t sp = c.find(' ');
        if (sp != std::string::npos && sp > 0) {
            std::string prefix = c.substr(0, sp);
            if (prefix == "/login" || prefix == "/l" || prefix == "/register" || prefix == "/reg") {
                return prefix + " ***";
            }
        }
        return (const char*)u8"已设置";
    }

    bool load_config(const std::string& dir) {
        std::string path = dir + "\\mc_client.ini";
        std::ifstream in(path.c_str());
        if (!in) {
            save_config(dir);
            return true;
        }
        std::string legacy_pw;
        bool has_startup_mode = false;
        bool legacy_autologin = false;
        bool has_login_cmd = false;

        std::string line;
        while (std::getline(in, line)) {
            line = trim(line);
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = trim(line.substr(0, eq));
            std::string v = trim(line.substr(eq + 1));
            if (k == "startup_mode") {
                has_startup_mode = true;
                connect_last_on_start = (v == "last" || v == "direct" || v == "1" || v == "true");
            } else if (k == "autologin") {
                legacy_autologin = !(v == "0" || v == "false" || v == "no");
            } else if (k == "server" && !v.empty()) {
                last_server = v;
            } else if (k == "user" && !v.empty()) {
                last_user = v;
            } else if (k == "login_cmd") {
                has_login_cmd = true;
                last_login_cmd = v;
            } else if (k == "protocol") {
                try {
                    int pv = std::stoi(v);
                    if (pv == 0 || mc_proto::is_supported_protocol(pv)) protocol_override = pv;
                } catch (...) {}
            } else if (k == "password") {
                legacy_pw = v;
            }
        }
        if (!has_startup_mode) {
            connect_last_on_start = legacy_autologin;
        }
        if (!has_login_cmd && !legacy_pw.empty()) {
            last_login_cmd = "/login " + legacy_pw;
        }
        if (last_user.empty()) last_user = "Steve";
        if (last_server.empty()) last_server = "127.0.0.1:25565";
        return true;
    }

    bool save_config(const std::string& dir) const {
        std::string path = dir + "\\mc_client.ini";
        std::ofstream out(path.c_str());
        if (!out) return false;
        out << "; mc_native client settings\n"
               "; startup_mode = menu (open server selection) | last (direct connect last server)\n"
               "; server       = host:port\n"
               "; user         = player name\n"
               "; login_cmd    = optional command sent after joining (e.g. /login your_password)\n"
               "startup_mode=" << (connect_last_on_start ? "last" : "menu") << "\n"
               "server=" << last_server << "\n"
               "user=" << last_user << "\n"
               "login_cmd=" << last_login_cmd << "\n"
               "protocol=" << protocol_override << "\n";
        return (bool)out;
    }

    bool load_servers(const std::string& dir) {
        servers.clear();
        std::string path = dir + "\\servers_native.txt";
        std::ifstream in(path.c_str());
        if (!in) {
            if (!last_server.empty()) {
                ServerEntry def;
                def.name = (const char*)u8"默认服务器";
                def.address = last_server;
                def.username = last_user.empty() ? std::string("Steve") : last_user;
                def.login_cmd = last_login_cmd;
                servers.push_back(std::move(def));
                save_servers(dir);
            }
            return true;
        }

        ServerEntry cur;
        bool in_entry = false;
        std::string line;
        auto flush_cur = [&]() {
            if (in_entry && !cur.address.empty()) {
                if (cur.name.empty()) cur.name = cur.address;
                if (cur.username.empty()) cur.username = "Steve";
                servers.push_back(cur);
            }
            cur = ServerEntry{};
        };

        while (std::getline(in, line)) {
            line = trim(line);
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;
            if (line == "[server]") {
                flush_cur();
                in_entry = true;
                continue;
            }
            if (!in_entry) continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = trim(line.substr(0, eq));
            std::string v = trim(line.substr(eq + 1));
            if (k == "name") cur.name = v;
            else if (k == "address") cur.address = v;
            else if (k == "user") cur.username = v;
            else if (k == "login_cmd") cur.login_cmd = v;
        }
        flush_cur();
        return true;
    }

    bool save_servers(const std::string& dir) const {
        std::string path = dir + "\\servers_native.txt";
        std::ofstream out(path.c_str());
        if (!out) return false;
        out << "; Saved multiplayer servers for mc_native\n";
        for (const auto& s : servers) {
            out << "\n[server]\n"
                << "name=" << s.name << "\n"
                << "address=" << s.address << "\n"
                << "user=" << s.username << "\n"
                << "login_cmd=" << s.login_cmd << "\n";
        }
        return (bool)out;
    }
};
