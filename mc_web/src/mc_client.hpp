#ifndef MC_CLIENT_HPP
#define MC_CLIENT_HPP

#include "mc_protocol.hpp"
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <functional>
#include <iostream>
#include <sstream>

namespace mc {

enum class ClientState {
    IDLE,
    CONNECTING,
    HANDSHAKING,
    LOGIN,
    CONFIGURATION,
    PLAY,
    DISCONNECTED
};

class MinecraftClient {
private:
    std::string host;
    uint16_t port;
    std::string username;
    SOCKET sock = INVALID_SOCKET;
    std::atomic<ClientState> state{ClientState::IDLE};
    std::atomic<bool> running{false};
    int compression_threshold = -1;
    std::thread worker;

    EVP_CIPHER_CTX* enc_ctx = nullptr;
    EVP_CIPHER_CTX* dec_ctx = nullptr;

    std::function<void(const std::string&)> on_message_cb;

    std::string escape_json(const std::string& s) {
        std::string res;
        for (unsigned char c : s) {
            if (c == '\"') res += "\\\"";
            else if (c == '\\') res += "\\\\";
            else if (c == '\n') res += "\\n";
            else if (c == '\r') res += "\\r";
            else if (c == '\t') res += "\\t";
            else if (c >= 32 && c <= 126) res += c;
            else if (c > 127) res += c;
            else {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                res += buf;
            }
        }
        return res;
    }

    void emit_status(const std::string& st, const std::string& msg, bool is_error = false) {
        if (!on_message_cb) return;
        std::ostringstream ss;
        ss << "{\"type\":\"server_status\",\"state\":\"" << st 
           << "\",\"message\":\"" << escape_json(msg) 
           << "\",\"isError\":" << (is_error ? "true" : "false") << "}";
        on_message_cb(ss.str());
    }

    void emit_chat(const std::string& sender, const std::string& text) {
        if (!on_message_cb) return;
        std::ostringstream ss;
        ss << "{\"type\":\"chat\",\"sender\":\"" << escape_json(sender) 
           << "\",\"text\":\"" << escape_json(text) << "\"}";
        on_message_cb(ss.str());
    }

    void emit_spawn(double x, double y, double z, float yaw, float pitch) {
        if (!on_message_cb) return;
        std::ostringstream ss;
        ss << "{\"type\":\"player_spawn\",\"x\":" << x << ",\"y\":" << y << ",\"z\":" << z 
           << ",\"yaw\":" << yaw << ",\"pitch\":" << pitch << "}";
        on_message_cb(ss.str());
    }

    void cleanup_crypto() {
        if (enc_ctx) {
            EVP_CIPHER_CTX_free(enc_ctx);
            enc_ctx = nullptr;
        }
        if (dec_ctx) {
            EVP_CIPHER_CTX_free(dec_ctx);
            dec_ctx = nullptr;
        }
    }

public:
    MinecraftClient(std::function<void(const std::string&)> cb) : on_message_cb(cb) {}

    ~MinecraftClient() {
        disconnect();
    }

    bool is_connected() const {
        return running.load() && sock != INVALID_SOCKET;
    }

    void disconnect() {
        running.store(false);
        if (sock != INVALID_SOCKET) {
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
        if (worker.joinable() && std::this_thread::get_id() != worker.get_id()) {
            worker.join();
        }
        cleanup_crypto();
        state.store(ClientState::DISCONNECTED);
    }

    bool connect_to(const std::string& target_host, uint16_t target_port, const std::string& player_name) {
        disconnect();

        host = target_host;
        port = target_port;
        username = player_name.empty() ? "WebGuest" : player_name;
        compression_threshold = -1;
        running.store(true);
        state.store(ClientState::CONNECTING);

        worker = std::thread([this]() {
            run_client_loop();
        });
        return true;
    }

    void send_chat(const std::string& msg) {
        if (!is_connected() || state.load() != ClientState::PLAY) return;
        if (msg.empty()) return;

        std::vector<uint8_t> payload;
        if (msg[0] == '/') {
            write_string(payload, msg.substr(1));
            auto pkt = frame_packet(0x08, payload, compression_threshold);
            send_packet(sock, pkt, enc_ctx);
        } else {
            write_string(payload, msg);
            write_be64(payload, 0); // timestamp
            write_be64(payload, 0); // salt
            payload.push_back(0);   // signature count
            write_varint(payload, 0); // ack
            auto pkt = frame_packet(0x09, payload, compression_threshold);
            send_packet(sock, pkt, enc_ctx);
        }
    }

    void send_position(double x, double y, double z, float yaw, float pitch, bool onGround) {
        if (!is_connected() || state.load() != ClientState::PLAY) return;

        std::vector<uint8_t> payload;
        union { double d; uint64_t u; } ux, uy, uz;
        ux.d = x; uy.d = y; uz.d = z;
        write_be64(payload, ux.u);
        write_be64(payload, uy.u);
        write_be64(payload, uz.u);

        union { float f; uint32_t u; } uyaw, upitch;
        uyaw.f = yaw; upitch.f = pitch;
        payload.push_back(static_cast<uint8_t>((uyaw.u >> 24) & 0xFF));
        payload.push_back(static_cast<uint8_t>((uyaw.u >> 16) & 0xFF));
        payload.push_back(static_cast<uint8_t>((uyaw.u >> 8) & 0xFF));
        payload.push_back(static_cast<uint8_t>(uyaw.u & 0xFF));

        payload.push_back(static_cast<uint8_t>((upitch.u >> 24) & 0xFF));
        payload.push_back(static_cast<uint8_t>((upitch.u >> 16) & 0xFF));
        payload.push_back(static_cast<uint8_t>((upitch.u >> 8) & 0xFF));
        payload.push_back(static_cast<uint8_t>(upitch.u & 0xFF));

        payload.push_back(onGround ? 1 : 0);

        auto pkt = frame_packet(0x1B, payload, compression_threshold);
        send_packet(sock, pkt, enc_ctx);
    }

private:
    void run_client_loop() {
        emit_status("connecting", "正在连接服务器 " + host + ":" + std::to_string(port) + " ...");

        sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == INVALID_SOCKET) {
            emit_status("disconnected", "创建Socket失败", true);
            return;
        }

        DWORD tv = 6000;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));

        struct addrinfo hints{}, *servinfo = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;

        std::string port_str = std::to_string(port);
        if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &servinfo) != 0 || !servinfo) {
            emit_status("disconnected", "DNS解析失败: " + host, true);
            closesocket(sock);
            sock = INVALID_SOCKET;
            return;
        }

        if (connect(sock, servinfo->ai_addr, static_cast<int>(servinfo->ai_addrlen)) != 0) {
            freeaddrinfo(servinfo);
            emit_status("disconnected", "无法连接到服务器 " + host + ":" + std::to_string(port) + " (连接超时或拒绝)", true);
            closesocket(sock);
            sock = INVALID_SOCKET;
            return;
        }
        freeaddrinfo(servinfo);

        emit_status("handshaking", "TCP连接成功！正在发送 26.2 (协议 776) 握手包...");
        state.store(ClientState::HANDSHAKING);

        // Handshake: Packet ID 0x00, Proto 776, Host, Port, NextState 2 (Login)
        std::vector<uint8_t> hs;
        write_varint(hs, 776);
        write_string(hs, host);
        write_be16(hs, port);
        write_varint(hs, 2); // 2 = Login
        auto hs_framed = frame_packet(0x00, hs);
        send(sock, reinterpret_cast<const char*>(hs_framed.data()), static_cast<int>(hs_framed.size()), 0);

        // Login Start: Packet ID 0x00, Username, UUID
        state.store(ClientState::LOGIN);
        emit_status("login", "发送登录请求: 用户名 [" + username + "] ...");
        std::vector<uint8_t> ls;
        write_string(ls, username);
        // Random UUID
        for (int i = 0; i < 16; i++) {
            ls.push_back(static_cast<uint8_t>(rand() & 0xFF));
        }
        auto ls_framed = frame_packet(0x00, ls);
        send(sock, reinterpret_cast<const char*>(ls_framed.data()), static_cast<int>(ls_framed.size()), 0);

        // Packet handling loop
        while (running.load()) {
            Packet pkt;
            if (!read_next_packet(sock, pkt, compression_threshold, dec_ctx)) {
                if (running.load()) {
                    emit_status("disconnected", "与服务器断开连接", false);
                }
                break;
            }

            ClientState cur_state = state.load();
            if (cur_state == ClientState::LOGIN) {
                handle_login_packet(pkt);
            } else if (cur_state == ClientState::CONFIGURATION) {
                handle_config_packet(pkt);
            } else if (cur_state == ClientState::PLAY) {
                handle_play_packet(pkt);
            }
        }

        if (sock != INVALID_SOCKET) {
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
        cleanup_crypto();
        state.store(ClientState::DISCONNECTED);
    }

    void handle_login_packet(const Packet& pkt) {
        if (pkt.id == 0x00) {
            // Disconnect
            size_t off = 0;
            std::string reason;
            read_string(pkt.data.data(), pkt.data.size(), off, reason);
            emit_status("disconnected", "服务器拒绝连接: " + reason, true);
            running.store(false);
        } else if (pkt.id == 0x01) {
            // Encryption Request
            emit_status("login", "收到服务器加密请求，正在生成 AES 密钥并执行 RSA 握手...");
            size_t off = 0;
            std::string server_id;
            read_string(pkt.data.data(), pkt.data.size(), off, server_id);

            int32_t pk_len = 0;
            read_varint(pkt.data.data(), pkt.data.size(), off, pk_len);
            const uint8_t* pk_bytes = pkt.data.data() + off;
            off += pk_len;

            int32_t tok_len = 0;
            read_varint(pkt.data.data(), pkt.data.size(), off, tok_len);
            const uint8_t* tok_bytes = pkt.data.data() + off;
            off += tok_len;

            // 1. Load RSA public key
            const unsigned char* p = pk_bytes;
            EVP_PKEY* pkey = d2i_PUBKEY(nullptr, &p, pk_len);
            if (!pkey) {
                emit_status("disconnected", "解析服务器 RSA 公钥失败", true);
                running.store(false);
                return;
            }

            // 2. Generate random 16-byte shared secret
            unsigned char shared_secret[16];
            RAND_bytes(shared_secret, 16);

            // 3. Encrypt shared secret and token with RSA PKCS#1 v1.5
            EVP_PKEY_CTX* enc_pctx = EVP_PKEY_CTX_new(pkey, nullptr);
            EVP_PKEY_encrypt_init(enc_pctx);
            EVP_PKEY_CTX_set_rsa_padding(enc_pctx, RSA_PKCS1_PADDING);

            size_t enc_sec_len = 0;
            EVP_PKEY_encrypt(enc_pctx, nullptr, &enc_sec_len, shared_secret, 16);
            std::vector<uint8_t> enc_secret(enc_sec_len);
            EVP_PKEY_encrypt(enc_pctx, enc_secret.data(), &enc_sec_len, shared_secret, 16);
            enc_secret.resize(enc_sec_len);

            size_t enc_tok_len = 0;
            EVP_PKEY_encrypt(enc_pctx, nullptr, &enc_tok_len, tok_bytes, tok_len);
            std::vector<uint8_t> enc_token(enc_tok_len);
            EVP_PKEY_encrypt(enc_pctx, enc_token.data(), &enc_tok_len, tok_bytes, tok_len);
            enc_token.resize(enc_tok_len);

            EVP_PKEY_CTX_free(enc_pctx);
            EVP_PKEY_free(pkey);

            // 4. Send Encryption Response (0x01) UNENCRYPTED
            std::vector<uint8_t> er_payload;
            write_varint(er_payload, static_cast<int32_t>(enc_secret.size()));
            er_payload.insert(er_payload.end(), enc_secret.begin(), enc_secret.end());
            write_varint(er_payload, static_cast<int32_t>(enc_token.size()));
            er_payload.insert(er_payload.end(), enc_token.begin(), enc_token.end());

            auto er_framed = frame_packet(0x01, er_payload);
            send(sock, reinterpret_cast<const char*>(er_framed.data()), static_cast<int>(er_framed.size()), 0);

            // 5. Enable AES-128/CFB8 encryption on both socket streams
            cleanup_crypto();
            enc_ctx = EVP_CIPHER_CTX_new();
            EVP_EncryptInit_ex(enc_ctx, EVP_aes_128_cfb8(), nullptr, shared_secret, shared_secret);

            dec_ctx = EVP_CIPHER_CTX_new();
            EVP_DecryptInit_ex(dec_ctx, EVP_aes_128_cfb8(), nullptr, shared_secret, shared_secret);

            emit_status("login", "AES-128/CFB8 加密信道已建立！等待服务器登录确认...");
        } else if (pkt.id == 0x02) {
            // Login Success
            emit_status("configuring", "登录成功！正在进行 26.2 配置协商阶段 (Configuration)...");
            // Send Login Acknowledged (0x03)
            auto ack = frame_packet(0x03, {}, compression_threshold);
            send_packet(sock, ack, enc_ctx);
            state.store(ClientState::CONFIGURATION);
        } else if (pkt.id == 0x03) {
            // Set Compression
            size_t off = 0;
            read_varint(pkt.data.data(), pkt.data.size(), off, compression_threshold);
            emit_status("login", "启用网络压缩阈值: " + std::to_string(compression_threshold) + " 字节");
        }
    }

    void handle_config_packet(const Packet& pkt) {
        if (pkt.id == 0x02) {
            // Disconnect in Configuration
            size_t off = 0;
            std::string reason;
            read_string(pkt.data.data(), pkt.data.size(), off, reason);
            emit_status("disconnected", "配置阶段断开: " + reason, true);
            emit_chat("[Server]", "断开原因: " + reason);
            running.store(false);
        } else if (pkt.id == 0x03) {
            // Finish Configuration
            emit_status("in_game", "配置完成！已成功加入 26.2 游戏世界！");
            // Send Finish Configuration Acknowledged (0x03)
            auto ack = frame_packet(0x03, {}, compression_threshold);
            send_packet(sock, ack, enc_ctx);
            state.store(ClientState::PLAY);
            emit_chat("[System]", "已加入 26.2 游戏世界！");
        } else if (pkt.id == 0x04) {
            // Keep Alive (Configuration)
            auto resp = frame_packet(0x04, pkt.data, compression_threshold);
            send_packet(sock, resp, enc_ctx);
        } else if (pkt.id == 0x05) {
            // Ping (Configuration)
            auto resp = frame_packet(0x05, pkt.data, compression_threshold);
            send_packet(sock, resp, enc_ctx);
        } else if (pkt.id == 0x0E) {
            // Select Known Packs -> Echo back known packs (0x07)
            auto resp = frame_packet(0x07, pkt.data, compression_threshold);
            send_packet(sock, resp, enc_ctx);
        } else if (pkt.id == 0x01) {
            // Custom Payload in Configuration
            size_t off = 0;
            std::string channel;
            read_string(pkt.data.data(), pkt.data.size(), off, channel);
            if (channel == "minecraft:brand") {
                std::vector<uint8_t> cp;
                write_string(cp, "minecraft:brand");
                write_string(cp, "vanilla");
                auto cp_pkt = frame_packet(0x02, cp, compression_threshold);
                send_packet(sock, cp_pkt, enc_ctx);
            }
        }
    }

    void handle_play_packet(const Packet& pkt) {
        if (pkt.id == 0x44) {
            // Keep Alive (Play)
            auto resp = frame_packet(0x18, pkt.data, compression_threshold);
            send_packet(sock, resp, enc_ctx);
        } else if (pkt.id == 0x72) {
            // Player Position and Look
            if (pkt.data.size() >= 32) {
                size_t off = 0;
                uint64_t ux = read_be64(pkt.data.data(), pkt.data.size(), off);
                uint64_t uy = read_be64(pkt.data.data(), pkt.data.size(), off);
                uint64_t uz = read_be64(pkt.data.data(), pkt.data.size(), off);
                union { uint64_t u; double d; } cx, cy, cz;
                cx.u = ux; cy.u = uy; cz.u = uz;

                // accept teleportation
                int32_t tp_id = 0;
                if (off + 8 <= pkt.data.size()) {
                    off += 8; // yaw, pitch
                    off += 1; // flags
                    read_varint(pkt.data.data(), pkt.data.size(), off, tp_id);
                }

                std::vector<uint8_t> ack_payload;
                write_varint(ack_payload, tp_id);
                auto ack_pkt = frame_packet(0x00, ack_payload, compression_threshold);
                send_packet(sock, ack_pkt, enc_ctx);

                emit_spawn(cx.d, cy.d, cz.d, 0, 0);
            }
        } else if (pkt.id == 0x121 || pkt.id == 0x33) {
            // System Chat / Disguised Chat
            size_t off = 0;
            std::string chat_json;
            if (read_string(pkt.data.data(), pkt.data.size(), off, chat_json)) {
                std::string text = chat_json;
                size_t p = chat_json.find("\"text\":\"");
                if (p != std::string::npos) {
                    size_t q = chat_json.find('\"', p + 8);
                    if (q != std::string::npos) {
                        text = chat_json.substr(p + 8, q - (p + 8));
                    }
                }
                emit_chat("[Server]", text);
            }
        }
    }
};

} // namespace mc

#endif
