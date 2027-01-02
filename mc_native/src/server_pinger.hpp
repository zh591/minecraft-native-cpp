#pragma once
// Asynchronous Minecraft Server List Ping (SLP), MOTD, and Base64 PNG favicon decoder (Windows & Linux).
// Expects client.hpp, server_config.hpp, and gl.hpp to be included before this header.
#include "platform.hpp"
#include "png_decode.hpp"

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

class ServerPinger {
public:
    struct PingInfo {
        enum Status { IDLE, PINGING, ONLINE, OFFLINE };
        Status status = IDLE;
        std::string motd;
        std::string version_name;
        int protocol_version = 0;
        int players_online = -1;
        int players_max = -1;
        int latency_ms = -1;
        GLuint icon_tex = 0;
        bool has_icon = false;
    };

private:
    struct PendingIcon {
        std::string key;
        int w = 0;
        int h = 0;
        std::vector<uint8_t> rgba;
    };

    struct SharedState {
        std::mutex mtx;
        std::unordered_map<std::string, PingInfo> states;
        std::deque<PendingIcon> pending_icons;
        std::atomic<uint64_t> generation{1};
        std::atomic<bool> shutting_down{false};
    };

    std::shared_ptr<SharedState> shared = std::make_shared<SharedState>();

    static void write_varint(std::vector<uint8_t>& out, int val) {
        uint32_t v = (uint32_t)val;
        while (true) {
            if ((v & ~0x7Fu) == 0) {
                out.push_back((uint8_t)v);
                return;
            }
            out.push_back((uint8_t)((v & 0x7Fu) | 0x80u));
            v >>= 7;
        }
    }

    static bool read_varint_buf(const uint8_t* data, size_t len, size_t& off, int& out) {
        uint32_t res = 0;
        int shift = 0;
        while (off < len && shift < 35) {
            uint8_t b = data[off++];
            res |= (uint32_t)(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0) {
                out = (int)res;
                return true;
            }
            shift += 7;
        }
        return false;
    }

    static bool send_all(mc_plat::Socket s, const uint8_t* buf, size_t len) {
        size_t sent = 0;
        while (sent < len) {
            int n = ::send(s, (const char*)(buf + sent), (int)(len - sent), 0);
            if (n <= 0) return false;
            sent += (size_t)n;
        }
        return true;
    }

    static bool recv_all(mc_plat::Socket s, uint8_t* dst, size_t len) {
        size_t got = 0;
        while (got < len) {
            int n = ::recv(s, (char*)(dst + got), (int)(len - got), 0);
            if (n <= 0) return false;
            got += (size_t)n;
        }
        return true;
    }

    static bool recv_varint(mc_plat::Socket s, int& out) {
        uint32_t res = 0;
        int shift = 0;
        for (int i = 0; i < 5; i++) {
            uint8_t b = 0;
            if (!recv_all(s, &b, 1)) return false;
            res |= (uint32_t)(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0) {
                out = (int)res;
                return true;
            }
            shift += 7;
        }
        return false;
    }

    static bool send_packet(mc_plat::Socket s, const std::vector<uint8_t>& payload) {
        std::vector<uint8_t> pkt;
        pkt.reserve(payload.size() + 5);
        write_varint(pkt, (int)payload.size());
        pkt.insert(pkt.end(), payload.begin(), payload.end());
        return send_all(s, pkt.data(), pkt.size());
    }

    static bool recv_packet(mc_plat::Socket s, std::vector<uint8_t>& payload) {
        int len = 0;
        if (!recv_varint(s, len) || len <= 0 || len > 512 * 1024) return false;
        payload.resize((size_t)len);
        return recv_all(s, payload.data(), (size_t)len);
    }

    static mc_plat::Socket connect_with_timeout(const std::string& host, int port, int timeout_ms) {
        mc_plat::net_init();
        struct addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        char port_str[16];
        snprintf(port_str, sizeof(port_str), "%d", port);

        struct addrinfo* res = nullptr;
        if (getaddrinfo(host.c_str(), port_str, &hints, &res) != 0 || !res) return mc_plat::INVALID_SOCK;

        mc_plat::Socket sock = mc_plat::INVALID_SOCK;
        for (struct addrinfo* p = res; p; p = p->ai_next) {
            mc_plat::Socket s = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (s == mc_plat::INVALID_SOCK) continue;

            mc_plat::set_nonblocking(s, true);
            int rc = ::connect(s, p->ai_addr, (int)p->ai_addrlen);
            if (rc != 0 && !mc_plat::last_net_would_block()) {
                mc_plat::close_socket(s);
                continue;
            }
            if (rc != 0) {
                int sel = mc_plat::select_write_ready(s, timeout_ms);
                int err = 0;
                socklen_t errlen = sizeof(err);
                if (sel <= 0 || getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &errlen) != 0 || err != 0) {
                    mc_plat::close_socket(s);
                    continue;
                }
            }

            mc_plat::set_nonblocking(s, false);
            mc_plat::set_socket_timeout(s, SO_RCVTIMEO, timeout_ms);
            mc_plat::set_socket_timeout(s, SO_SNDTIMEO, timeout_ms);
            sock = s;
            break;
        }
        freeaddrinfo(res);
        return sock;
    }

    static bool parse_json_int(const std::string& s, size_t& i, int& out) {
        skip_json_ws(s, i);
        if (i >= s.size()) return false;
        size_t start = i;
        if (s[i] == '-') i++;
        bool digits = false;
        while (i < s.size() && std::isdigit((unsigned char)s[i])) {
            digits = true;
            i++;
        }
        if (!digits) return false;
        try {
            out = std::stoi(s.substr(start, i - start));
            return true;
        } catch (...) {
            return false;
        }
    }

    static void parse_players_obj(const std::string& s, size_t& i, int& online, int& max_p) {
        skip_json_ws(s, i);
        if (i >= s.size() || s[i] != '{') { skip_json_value(s, i); return; }
        i++;
        while (i < s.size()) {
            skip_json_ws(s, i);
            if (i >= s.size()) break;
            if (s[i] == '}') { i++; break; }
            if (s[i] == ',') { i++; continue; }
            if (s[i] != '"') { i++; continue; }
            std::string key = parse_json_str_at(s, i);
            skip_json_ws(s, i);
            if (i < s.size() && s[i] == ':') i++;
            skip_json_ws(s, i);
            if (key == "online") parse_json_int(s, i, online);
            else if (key == "max") parse_json_int(s, i, max_p);
            else skip_json_value(s, i);
        }
    }

    static void parse_version_obj(const std::string& s, size_t& i, std::string& name, int& proto) {
        skip_json_ws(s, i);
        if (i >= s.size() || s[i] != '{') { skip_json_value(s, i); return; }
        i++;
        while (i < s.size()) {
            skip_json_ws(s, i);
            if (i >= s.size()) break;
            if (s[i] == '}') { i++; break; }
            if (s[i] == ',') { i++; continue; }
            if (s[i] != '"') { i++; continue; }
            std::string key = parse_json_str_at(s, i);
            skip_json_ws(s, i);
            if (i < s.size() && s[i] == ':') i++;
            skip_json_ws(s, i);
            if (key == "name") {
                if (i < s.size() && s[i] == '"') name = parse_json_str_at(s, i);
                else skip_json_value(s, i);
            } else if (key == "protocol") {
                parse_json_int(s, i, proto);
            } else {
                skip_json_value(s, i);
            }
        }
    }

    static void parse_slp_json(const std::string& json, std::string& out_motd,
                               int& out_online, int& out_max, std::string& out_favicon,
                               std::string& out_ver_name, int& out_proto_ver) {
        size_t i = 0;
        skip_json_ws(json, i);
        if (i >= json.size() || json[i] != '{') return;
        i++;
        while (i < json.size()) {
            skip_json_ws(json, i);
            if (i >= json.size()) break;
            if (json[i] == '}') { i++; break; }
            if (json[i] == ',') { i++; continue; }
            if (json[i] != '"') { i++; continue; }
            std::string key = parse_json_str_at(json, i);
            skip_json_ws(json, i);
            if (i < json.size() && json[i] == ':') i++;
            skip_json_ws(json, i);
            if (key == "players") {
                parse_players_obj(json, i, out_online, out_max);
            } else if (key == "version") {
                parse_version_obj(json, i, out_ver_name, out_proto_ver);
            } else if (key == "description") {
                size_t val_start = i;
                skip_json_value(json, i);
                if (i > val_start) {
                    out_motd = unwrap_json_text(json.substr(val_start, i - val_start));
                }
            } else if (key == "favicon") {
                if (i < json.size() && json[i] == '"') {
                    out_favicon = parse_json_str_at(json, i);
                } else {
                    skip_json_value(json, i);
                }
            } else {
                skip_json_value(json, i);
            }
        }
    }

    static bool decode_png_rgba(const std::string& png_bytes, int& out_w, int& out_h, std::vector<uint8_t>& out_rgba) {
        if (png_bytes.empty() || png_bytes.size() > 512 * 1024) return false;
        return mc_png::decode_rgba(png_bytes, out_w, out_h, out_rgba, 512) && out_w >= 16 && out_h >= 16;
    }

    static void ping_worker(std::shared_ptr<SharedState> st, std::string key, std::string host, int port, uint64_t gen) {
        if (st->shutting_down.load()) return;
        uint64_t t_start = mc_plat::ticks_ms();
        mc_plat::Socket s = connect_with_timeout(host, port, 3500);
        if (s == mc_plat::INVALID_SOCK) {
            if (st->shutting_down.load()) return;
            std::lock_guard<std::mutex> l(st->mtx);
            if (!st->shutting_down.load() && gen == st->generation.load()) {
                PingInfo& info = st->states[key];
                info.status = PingInfo::OFFLINE;
                info.motd.clear();
                info.version_name.clear();
                info.protocol_version = 0;
                info.players_online = -1;
                info.players_max = -1;
                info.latency_ms = -1;
            }
            return;
        }

        // 1. Handshake (id=0x00, proto=mc_proto::PROTOCOL_VERSION, host, port, next_state=1)
        std::vector<uint8_t> hs;
        write_varint(hs, 0); // Handshake INTENTION packet ID is always 0x00
        write_varint(hs, mc_proto::PROTOCOL_VERSION);
        write_varint(hs, (int)host.size());
        hs.insert(hs.end(), host.begin(), host.end());
        hs.push_back((uint8_t)((port >> 8) & 0xFF));
        hs.push_back((uint8_t)(port & 0xFF));
        write_varint(hs, 1);

        // 2. Status Request (id=0x00)
        std::vector<uint8_t> req = { 0x00 };
        std::vector<uint8_t> resp;
        bool ok = send_packet(s, hs) && send_packet(s, req) && recv_packet(s, resp);
        int status_rtt = (int)(mc_plat::ticks_ms() - t_start);

        std::string motd;
        std::string favicon;
        std::string ver_name;
        int proto_ver = 0;
        int p_online = -1, p_max = -1;
        bool parsed_ok = false;

        if (ok) {
            size_t off = 0;
            int pid = -1;
            int slen = -1;
            if (read_varint_buf(resp.data(), resp.size(), off, pid) && pid == 0x00 &&
                read_varint_buf(resp.data(), resp.size(), off, slen) &&
                slen > 0 && off + (size_t)slen <= resp.size()) {
                std::string json((const char*)(resp.data() + off), (size_t)slen);
                parse_slp_json(json, motd, p_online, p_max, favicon, ver_name, proto_ver);
                parsed_ok = true;
            }
        }

        int latency = status_rtt;
        if (parsed_ok) {
            // 3. Ping Request (id=0x01 + 8-byte payload)
            mc_plat::set_socket_timeout(s, SO_RCVTIMEO, 1500);
            uint64_t t_ping = mc_plat::ticks_ms();
            std::vector<uint8_t> ping_pkt(9);
            ping_pkt[0] = 0x01;
            uint64_t ts = t_ping;
            for (int b = 0; b < 8; b++) ping_pkt[1 + b] = (uint8_t)((ts >> ((7 - b) * 8)) & 0xFF);
            std::vector<uint8_t> pong;
            if (send_packet(s, ping_pkt) && recv_packet(s, pong) && pong.size() >= 9 && pong[0] == 0x01) {
                latency = (int)std::max<uint64_t>(1ULL, mc_plat::ticks_ms() - t_ping);
            }
        }
        mc_plat::close_socket(s);

        if (parsed_ok) {
            const std::string prefix = "data:image/png;base64,";
            if (favicon.rfind(prefix, 0) == 0) {
                std::string b64;
                b64.reserve(favicon.size() - prefix.size());
                for (size_t k = prefix.size(); k < favicon.size(); k++) {
                    unsigned char c = (unsigned char)favicon[k];
                    if (!std::isspace(c)) b64.push_back((char)c);
                }
                std::string png_raw = NetClient::base64_decode(b64);
                int iw = 0, ih = 0;
                std::vector<uint8_t> rgba;
                if (st->shutting_down.load()) return;
                if (decode_png_rgba(png_raw, iw, ih, rgba)) {
                    std::lock_guard<std::mutex> l(st->mtx);
                    if (!st->shutting_down.load() && gen == st->generation.load()) {
                        st->pending_icons.push_back({ key, iw, ih, std::move(rgba) });
                    }
                }
            }
        }

        if (st->shutting_down.load()) return;
        std::lock_guard<std::mutex> l(st->mtx);
        if (st->shutting_down.load() || gen != st->generation.load()) return;
        PingInfo& info = st->states[key];
        if (parsed_ok) {
            info.status = PingInfo::ONLINE;
            info.motd = std::move(motd);
            info.version_name = std::move(ver_name);
            info.protocol_version = proto_ver;
            info.players_online = p_online;
            info.players_max = p_max;
            info.latency_ms = std::max(0, latency);
        } else {
            info.status = PingInfo::OFFLINE;
            info.motd.clear();
            info.version_name.clear();
            info.protocol_version = 0;
            info.players_online = -1;
            info.players_max = -1;
            info.latency_ms = -1;
        }
    }

public:
    ServerPinger() = default;

    ~ServerPinger() {
        if (shared) {
            shared->shutting_down.store(true);
            shared->generation.fetch_add(1);
        }
    }

    static std::string make_key(const ServerEntry& srv) {
        std::string host;
        int port = 25565;
        ClientConfig::parse_host_port(srv.address, host, port);
        if (host.empty()) return "";
        return host + ":" + std::to_string(port);
    }

    void ensure_pinged(const std::vector<ServerEntry>& servers) {
        auto st = shared;
        uint64_t gen = st->generation.load();
        std::vector<std::tuple<std::string, std::string, int>> to_spawn;
        {
            std::lock_guard<std::mutex> l(st->mtx);
            for (const auto& srv : servers) {
                std::string host;
                int port = 25565;
                ClientConfig::parse_host_port(srv.address, host, port);
                if (host.empty()) continue;
                std::string key = host + ":" + std::to_string(port);
                if (st->states.find(key) == st->states.end()) {
                    PingInfo& info = st->states[key];
                    info.status = PingInfo::PINGING;
                    to_spawn.emplace_back(key, host, port);
                }
            }
        }
        for (auto& item : to_spawn) {
            std::string key = std::get<0>(item);
            std::string host = std::get<1>(item);
            int port = std::get<2>(item);
            std::thread(&ServerPinger::ping_worker, st, key, host, port, gen).detach();
        }
    }

    void refresh_all(const std::vector<ServerEntry>& servers) {
        auto st = shared;
        uint64_t gen = st->generation.fetch_add(1) + 1;
        std::vector<std::tuple<std::string, std::string, int>> to_spawn;
        {
            std::lock_guard<std::mutex> l(st->mtx);
            st->pending_icons.clear();
            for (const auto& srv : servers) {
                std::string host;
                int port = 25565;
                ClientConfig::parse_host_port(srv.address, host, port);
                if (host.empty()) continue;
                std::string key = host + ":" + std::to_string(port);
                PingInfo& info = st->states[key];
                info.status = PingInfo::PINGING;
                info.latency_ms = -1;
                to_spawn.emplace_back(key, host, port);
            }
        }
        for (auto& item : to_spawn) {
            std::string key = std::get<0>(item);
            std::string host = std::get<1>(item);
            int port = std::get<2>(item);
            std::thread(&ServerPinger::ping_worker, st, key, host, port, gen).detach();
        }
    }

    void upload_pending() {
        auto st = shared;
        std::deque<PendingIcon> todo;
        {
            std::lock_guard<std::mutex> l(st->mtx);
            if (st->pending_icons.empty()) return;
            todo.swap(st->pending_icons);
        }
        for (const auto& item : todo) {
            GLuint tex = 0;
            {
                std::lock_guard<std::mutex> l(st->mtx);
                tex = st->states[item.key].icon_tex;
            }
            if (!tex) glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, item.w, item.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, item.rgba.data());
            {
                std::lock_guard<std::mutex> l(st->mtx);
                PingInfo& info = st->states[item.key];
                info.icon_tex = tex;
                info.has_icon = true;
            }
        }
    }

    bool get_copy(const std::string& key, PingInfo& out) {
        auto st = shared;
        std::lock_guard<std::mutex> l(st->mtx);
        auto it = st->states.find(key);
        if (it == st->states.end()) return false;
        out = it->second;
        return true;
    }
};
