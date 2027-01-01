#ifndef SERVERS_PARSER_HPP
#define SERVERS_PARSER_HPP

#include "mc_protocol.hpp"
#include <string>
#include <vector>
#include <fstream>
#include <cstdint>
#include <iostream>

struct ServerEntry {
    std::string name;
    std::string ip;
};

inline std::vector<ServerEntry> parse_servers_dat(const std::string& path = "servers.dat") {
    std::vector<ServerEntry> servers;

    // 1. 自动探测本机开放的 Minecraft 局域网服务 (例如 25525, 25565)
    for (uint16_t lan_port : {25525, 25565}) {
        auto ping_res = mc::ping_server("127.0.0.1", lan_port, 400);
        if (ping_res.success) {
            std::string motd = ping_res.motd;
            if (motd.empty()) motd = "Minecraft 26.2";
            servers.push_back({"🎮 本机局域网: " + motd, "127.0.0.1:" + std::to_string(lan_port)});
        }
    }

    // 2. 读取 servers.dat
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return servers;

    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (data.size() < 10) return servers;

    std::string current_name;
    std::string current_ip;

    size_t i = 0;
    while (i + 4 < data.size()) {
        uint8_t tag = data[i];
        if (tag == 8) { // TAG_String
            uint16_t name_len = (data[i + 1] << 8) | data[i + 2];
            size_t name_start = i + 3;
            if (name_start + name_len + 2 <= data.size()) {
                std::string tag_name(reinterpret_cast<char*>(&data[name_start]), name_len);
                size_t val_len_start = name_start + name_len;
                uint16_t val_len = (data[val_len_start] << 8) | data[val_len_start + 1];
                size_t val_start = val_len_start + 2;
                if (val_start + val_len <= data.size()) {
                    std::string val(reinterpret_cast<char*>(&data[val_start]), val_len);
                    if (tag_name == "ip") {
                        if (!current_ip.empty() && !current_name.empty()) {
                            servers.push_back({current_name, current_ip});
                            current_name.clear();
                        }
                        current_ip = val;
                    } else if (tag_name == "name") {
                        current_name = val;
                        if (!current_ip.empty()) {
                            servers.push_back({current_name, current_ip});
                            current_name.clear();
                            current_ip.clear();
                        }
                    }
                    i = val_start + val_len;
                    continue;
                }
            }
        }
        i++;
    }

    if (!current_ip.empty()) {
        servers.push_back({current_name.empty() ? current_ip : current_name, current_ip});
    }

    return servers;
}

#endif
