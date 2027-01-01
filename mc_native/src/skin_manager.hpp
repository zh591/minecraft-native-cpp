#pragma once
// Asynchronous HTTP/HTTPS player skin downloader and RGBA OpenGL texture cache (Windows & Linux)
#include "platform.hpp"
#include "gl.hpp"
#include "png_decode.hpp"
#include "protocol_version.hpp"

#ifndef MC_NO_OPENSSL
#include <openssl/ssl.h>
#include <openssl/err.h>
#endif

#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class SkinManager {
public:
    struct CachedTex {
        GLuint id = 0;
        float w = 64.0f;
        float h = 64.0f;
        bool failed = false;
    };

private:
    struct PendingUpload {
        std::string url;
        int w = 0;
        int h = 0;
        std::vector<uint8_t> rgba;
        bool failed = false;
    };

    std::mutex mtx;
    std::condition_variable cv;
    std::deque<std::string> fetch_queue;
    std::unordered_set<std::string> in_flight;
    std::deque<PendingUpload> upload_queue;
    std::unordered_map<std::string, CachedTex> cache;
    std::thread worker;
    std::atomic<bool> running{false};

    static bool is_allowed_host(const std::string& host) {
        std::string hlow = host;
        for (char& ch : hlow) ch = (char)std::tolower((unsigned char)ch);
        auto ends_with = [&](const char* suf) {
            size_t sl = std::strlen(suf);
            return hlow.size() >= sl && hlow.compare(hlow.size() - sl, sl, suf) == 0;
        };
        return (hlow == "textures.minecraft.net") ||
               ends_with(".minecraft.net") ||
               ends_with(".mojang.com");
    }

    static bool parse_url(const std::string& url, bool& is_https, std::string& host, int& port, std::string& path) {
        is_https = false;
        size_t pos = 0;
        if (url.compare(0, 8, "https://") == 0) { is_https = true; pos = 8; }
        else if (url.compare(0, 7, "http://") == 0) { is_https = false; pos = 7; }
        else return false;

        size_t slash = url.find('/', pos);
        std::string authority = (slash == std::string::npos) ? url.substr(pos) : url.substr(pos, slash - pos);
        path = (slash == std::string::npos) ? "/" : url.substr(slash);
        if (authority.empty()) return false;

        size_t colon = authority.rfind(':');
        if (colon != std::string::npos && authority.find(']') == std::string::npos) {
            host = authority.substr(0, colon);
            try { port = std::stoi(authority.substr(colon + 1)); } catch (...) { return false; }
        } else {
            host = authority;
            port = is_https ? 443 : 80;
        }
        return !host.empty() && port > 0 && port <= 65535;
    }

    static bool decode_chunked(const std::string& body, std::vector<uint8_t>& out) {
        out.clear();
        size_t pos = 0;
        while (pos < body.size()) {
            size_t crlf = body.find("\r\n", pos);
            if (crlf == std::string::npos) return false;
            std::string hex = body.substr(pos, crlf - pos);
            size_t semi = hex.find(';');
            if (semi != std::string::npos) hex.resize(semi);
            size_t chunk_sz = 0;
            try { chunk_sz = std::stoul(hex, nullptr, 16); } catch (...) { return false; }
            pos = crlf + 2;
            if (chunk_sz == 0) return !out.empty();
            if (pos + chunk_sz > body.size() || out.size() + chunk_sz > 512u * 1024u) return false;
            out.insert(out.end(), body.data() + pos, body.data() + pos + chunk_sz);
            pos += chunk_sz;
            if (pos + 2 <= body.size() && body[pos] == '\r' && body[pos + 1] == '\n') pos += 2;
        }
        return !out.empty();
    }

    static bool download_bytes(const std::string& url, std::vector<uint8_t>& out_bytes) {
        bool is_https = false;
        std::string host, path;
        int port = 80;
        if (!parse_url(url, is_https, host, port, path)) return false;
        // SSRF protection: restrict skin fetches strictly to official Minecraft/Mojang texture domains
        if (!is_allowed_host(host)) return false;

#ifdef __ANDROID__
        return mc_plat::android_http_get(url, out_bytes);
#elif defined(MC_NO_OPENSSL)
        (void)out_bytes;
        return false;
#else
        mc_plat::net_init();
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        char port_str[16];
        std::snprintf(port_str, sizeof(port_str), "%d", port);
        if (getaddrinfo(host.c_str(), port_str, &hints, &res) != 0 || !res) return false;

        mc_plat::Socket sock = mc_plat::INVALID_SOCK;
        for (addrinfo* p = res; p; p = p->ai_next) {
            mc_plat::Socket s = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (s == mc_plat::INVALID_SOCK) continue;
            mc_plat::set_nonblocking(s, true);
            int rc = ::connect(s, p->ai_addr, (int)p->ai_addrlen);
            if (rc != 0 && !mc_plat::last_net_would_block()) {
                mc_plat::close_socket(s);
                continue;
            }
            if (rc != 0) {
                int sel = mc_plat::select_write_ready(s, 5000);
                int err = 0;
                socklen_t errlen = sizeof(err);
                if (sel <= 0 || getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &errlen) != 0 || err != 0) {
                    mc_plat::close_socket(s);
                    continue;
                }
            }
            mc_plat::set_nonblocking(s, false);
            mc_plat::set_socket_timeout(s, SO_RCVTIMEO, 8000);
            mc_plat::set_socket_timeout(s, SO_SNDTIMEO, 5000);
            sock = s;
            break;
        }
        freeaddrinfo(res);
        if (sock == mc_plat::INVALID_SOCK) return false;

        SSL_CTX* ctx = nullptr;
        SSL* ssl = nullptr;
        auto cleanup = [&]() {
            if (ssl) { SSL_shutdown(ssl); SSL_free(ssl); ssl = nullptr; }
            if (ctx) { SSL_CTX_free(ctx); ctx = nullptr; }
            mc_plat::close_socket(sock);
            sock = mc_plat::INVALID_SOCK;
        };

        if (is_https) {
            ctx = SSL_CTX_new(TLS_client_method());
            if (!ctx) { cleanup(); return false; }
            SSL_CTX_set_default_verify_paths(ctx);
            ssl = SSL_new(ctx);
            if (!ssl) { cleanup(); return false; }
            SSL_set_tlsext_host_name(ssl, host.c_str());
            SSL_set_fd(ssl, (int)sock);
            if (SSL_connect(ssl) != 1) { cleanup(); return false; }
        }

        std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + host +
                          "\r\nUser-Agent: MinecraftNative/" + mc_proto::VERSION_NAME +
                          "\r\nConnection: close\r\n\r\n";

        auto write_all = [&](const char* buf, size_t len) -> bool {
            size_t off = 0;
            while (off < len) {
                int n = ssl ? SSL_write(ssl, buf + off, (int)(len - off))
                            : (int)::send(sock, buf + off, (int)(len - off), 0);
                if (n <= 0) return false;
                off += (size_t)n;
            }
            return true;
        };
        if (!write_all(req.data(), req.size())) { cleanup(); return false; }

        std::string resp;
        resp.reserve(8192);
        char tmp[4096];
        constexpr size_t kMaxResp = 512u * 1024u + 16384u;
        while (resp.size() < kMaxResp) {
            int n = ssl ? SSL_read(ssl, tmp, (int)sizeof(tmp))
                        : (int)::recv(sock, tmp, (int)sizeof(tmp), 0);
            if (n <= 0) break;
            resp.append(tmp, (size_t)n);
        }
        cleanup();

        size_t hdr_end = resp.find("\r\n\r\n");
        if (hdr_end == std::string::npos) return false;
        std::string hdrs = resp.substr(0, hdr_end);
        std::string body = resp.substr(hdr_end + 4);

        // Verify HTTP 200 OK
        size_t sp1 = hdrs.find(' ');
        if (sp1 == std::string::npos || hdrs.compare(sp1 + 1, 3, "200") != 0) return false;

        std::string hlow = hdrs;
        for (char& ch : hlow) ch = (char)std::tolower((unsigned char)ch);
        if (hlow.find("transfer-encoding: chunked") != std::string::npos) {
            return decode_chunked(body, out_bytes);
        }
        if (body.empty() || body.size() > 512u * 1024u) return false;
        out_bytes.assign(body.begin(), body.end());
        return true;
#endif
    }

    static bool decode_png_rgba(const std::vector<uint8_t>& png, int& out_w, int& out_h, std::vector<uint8_t>& out_rgba) {
        if (png.empty() || png.size() > 512u * 1024u) return false;
        bool ok = mc_png::decode_rgba(png, out_w, out_h, out_rgba, 1024);
        if (!ok || out_w < 16 || out_h < 16) return false;

        // Upgrade legacy 64x32 skins (no separate left limb / 2nd layer) to 64x64 modern format
        if (out_w == 64 && out_h == 32) {
            std::vector<uint8_t> up(64 * 64 * 4, 0);
            std::memcpy(up.data(), out_rgba.data(), 64 * 32 * 4);
            auto copy_area = [&](int sx, int sy, int dx, int dy, int cw, int ch) {
                for (int y = 0; y < ch; y++) {
                    for (int x = 0; x < cw; x++) {
                        const uint8_t* s = &out_rgba[((sy + y) * 64 + (sx + x)) * 4];
                        uint8_t* d = &up[((dy + y) * 64 + (dx + x)) * 4];
                        d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3];
                    }
                }
            };
            copy_area(0, 16, 16, 48, 16, 16);
            copy_area(40, 16, 32, 48, 16, 16);
            out_h = 64;
            out_rgba.swap(up);
        }
        return true;
    }

    void ensure_started_locked() {
        if (running) return;
        running = true;
        worker = std::thread(&SkinManager::worker_loop, this);
    }

    void worker_loop() {
        while (running) {
            std::string url;
            {
                std::unique_lock<std::mutex> l(mtx);
                cv.wait(l, [&] { return !running || !fetch_queue.empty(); });
                if (!running) break;
                url = std::move(fetch_queue.front());
                fetch_queue.pop_front();
            }

            PendingUpload pu;
            pu.url = url;
            std::vector<uint8_t> raw;
            bool ok = download_bytes(url, raw);
            if (ok) ok = decode_png_rgba(raw, pu.w, pu.h, pu.rgba);
            if (!ok) pu.failed = true;
            {
                std::lock_guard<std::mutex> l(mtx);
                upload_queue.push_back(std::move(pu));
            }
        }
    }

public:
    void init() {}

    void shutdown() {
        if (running) {
            running = false;
            cv.notify_all();
            if (worker.joinable()) worker.join();
        }
        for (auto& kv : cache) {
            if (kv.second.id != 0) glDeleteTextures(1, &kv.second.id);
        }
        cache.clear();
    }

    ~SkinManager() { shutdown(); }

    void poll_uploads() {
        std::deque<PendingUpload> local;
        {
            std::lock_guard<std::mutex> l(mtx);
            if (upload_queue.empty()) return;
            local.swap(upload_queue);
        }
        for (const auto& pu : local) {
            CachedTex ct;
            if (pu.failed || pu.rgba.empty()) {
                ct.failed = true;
            } else {
                GLuint tex = 0;
                glGenTextures(1, &tex);
                glBindTexture(GL_TEXTURE_2D, tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pu.w, pu.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pu.rgba.data());
                ct.id = tex;
                ct.w = (float)pu.w;
                ct.h = (float)pu.h;
            }
            cache[pu.url] = ct;
        }
    }

    bool get_skin(const std::string& url, GLuint& out_id, float& out_w, float& out_h) {
        if (url.empty()) return false;
        auto it = cache.find(url);
        if (it != cache.end()) {
            if (it->second.failed || it->second.id == 0) return false;
            out_id = it->second.id;
            out_w = it->second.w;
            out_h = it->second.h;
            return true;
        }
        {
            std::lock_guard<std::mutex> l(mtx);
            ensure_started_locked();
            if (in_flight.insert(url).second) {
                fetch_queue.push_back(url);
                cv.notify_one();
            }
        }
        return false;
    }

    static bool fetch_and_decode_test(const std::string& url, int& out_w, int& out_h) {
        std::vector<uint8_t> raw, rgba;
        return download_bytes(url, raw) && decode_png_rgba(raw, out_w, out_h, rgba);
    }
};
