#ifndef WEBSOCKET_HPP
#define WEBSOCKET_HPP

#include "crypto.hpp"
#include <string>
#include <vector>
#include <functional>
#include <winsock2.h>
#include <cstdint>
#include <iostream>

namespace ws {

inline std::vector<uint8_t> make_text_frame(const std::string& text) {
    std::vector<uint8_t> frame;
    frame.push_back(0x81); // FIN + opcode 1 (text)
    size_t len = text.size();
    if (len <= 125) {
        frame.push_back(static_cast<uint8_t>(len));
    } else if (len <= 65535) {
        frame.push_back(126);
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(len & 0xFF));
    } else {
        frame.push_back(127);
        for (int i = 7; i >= 0; i--) {
            frame.push_back(static_cast<uint8_t>((len >> (i * 8)) & 0xFF));
        }
    }
    frame.insert(frame.end(), text.begin(), text.end());
    return frame;
}

inline bool send_text(SOCKET sock, const std::string& text) {
    std::vector<uint8_t> frame = make_text_frame(text);
    int total = static_cast<int>(frame.size());
    int sent = 0;
    while (sent < total) {
        int r = send(sock, reinterpret_cast<const char*>(frame.data() + sent), total - sent, 0);
        if (r <= 0) return false;
        sent += r;
    }
    return true;
}

inline bool read_exact(SOCKET sock, uint8_t* buf, size_t len) {
    size_t total = 0;
    while (total < len) {
        int r = recv(sock, reinterpret_cast<char*>(buf + total), static_cast<int>(len - total), 0);
        if (r <= 0) return false;
        total += r;
    }
    return true;
}

inline bool read_frame(SOCKET sock, std::string& out_text, uint8_t& out_opcode) {
    uint8_t header[2];
    if (!read_exact(sock, header, 2)) return false;

    // bool fin = (header[0] & 0x80) != 0;
    out_opcode = header[0] & 0x0F;
    bool masked = (header[1] & 0x80) != 0;
    uint64_t payload_len = header[1] & 0x7F;

    if (payload_len == 126) {
        uint8_t ext[2];
        if (!read_exact(sock, ext, 2)) return false;
        payload_len = (ext[0] << 8) | ext[1];
    } else if (payload_len == 127) {
        uint8_t ext[8];
        if (!read_exact(sock, ext, 8)) return false;
        payload_len = 0;
        for (int i = 0; i < 8; i++) {
            payload_len = (payload_len << 8) | ext[i];
        }
    }

    if (payload_len > 16 * 1024 * 1024) return false; // Max 16MB

    uint8_t mask_key[4] = {0, 0, 0, 0};
    if (masked) {
        if (!read_exact(sock, mask_key, 4)) return false;
    }

    std::vector<uint8_t> payload(static_cast<size_t>(payload_len));
    if (payload_len > 0) {
        if (!read_exact(sock, payload.data(), static_cast<size_t>(payload_len))) return false;
    }

    if (masked) {
        for (size_t i = 0; i < payload.size(); i++) {
            payload[i] ^= mask_key[i % 4];
        }
    }

    if (out_opcode == 0x08) {
        // Close frame
        return false;
    } else if (out_opcode == 0x09) {
        // Ping -> respond with Pong (opcode 0x0A)
        std::vector<uint8_t> pong;
        pong.push_back(0x8A);
        pong.push_back(0x00);
        send(sock, reinterpret_cast<const char*>(pong.data()), 2, 0);
        return true;
    } else if (out_opcode == 0x01) {
        // Text
        out_text.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
        return true;
    }

    return true;
}

} // namespace ws

#endif
