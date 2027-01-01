#ifndef MC_PROTOCOL_HPP
#define MC_PROTOCOL_HPP

#include <string>
#include <vector>
#include <cstdint>
#include <cstring>
#include <chrono>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <zlib.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

namespace mc {

inline void write_varint(std::vector<uint8_t>& buf, int32_t value) {
    uint32_t uval = static_cast<uint32_t>(value);
    while (true) {
        if ((uval & ~0x7Fu) == 0) {
            buf.push_back(static_cast<uint8_t>(uval));
            return;
        }
        buf.push_back(static_cast<uint8_t>((uval & 0x7Fu) | 0x80u));
        uval >>= 7;
    }
}

inline bool read_varint(const uint8_t* buf, size_t len, size_t& offset, int32_t& out) {
    int32_t result = 0;
    int shift = 0;
    while (offset < len) {
        uint8_t b = buf[offset++];
        result |= (b & 0x7F) << shift;
        if ((b & 0x80) == 0) {
            out = result;
            return true;
        }
        shift += 7;
        if (shift >= 35) return false;
    }
    return false;
}

inline bool read_exact(SOCKET sock, uint8_t* buf, size_t count, EVP_CIPHER_CTX* dec_ctx = nullptr) {
    size_t received = 0;
    while (received < count) {
        int r = recv(sock, reinterpret_cast<char*>(buf + received), static_cast<int>(count - received), 0);
        if (r <= 0) return false;
        if (dec_ctx) {
            int outl = 0;
            EVP_DecryptUpdate(dec_ctx, buf + received, &outl, buf + received, r);
        }
        received += r;
    }
    return true;
}

inline bool read_varint_sock(SOCKET sock, int32_t& out, EVP_CIPHER_CTX* dec_ctx = nullptr) {
    int32_t result = 0;
    int shift = 0;
    while (true) {
        uint8_t b = 0;
        if (!read_exact(sock, &b, 1, dec_ctx)) return false;
        result |= (b & 0x7F) << shift;
        if ((b & 0x80) == 0) {
            out = result;
            return true;
        }
        shift += 7;
        if (shift >= 35) return false;
    }
}

inline void write_string(std::vector<uint8_t>& buf, const std::string& str) {
    write_varint(buf, static_cast<int32_t>(str.size()));
    buf.insert(buf.end(), str.begin(), str.end());
}

inline bool read_string(const uint8_t* buf, size_t len, size_t& offset, std::string& out) {
    int32_t slen = 0;
    if (!read_varint(buf, len, offset, slen)) return false;
    if (slen < 0 || offset + slen > len) return false;
    out.assign(reinterpret_cast<const char*>(buf + offset), slen);
    offset += slen;
    return true;
}

inline void write_be16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

inline void write_be64(std::vector<uint8_t>& buf, uint64_t v) {
    for (int i = 7; i >= 0; i--) {
        buf.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
    }
}

inline uint64_t read_be64(const uint8_t* buf, size_t len, size_t& offset) {
    if (offset + 8 > len) return 0;
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) {
        v = (v << 8) | buf[offset++];
    }
    return v;
}

inline bool decompress_data(const uint8_t* src, size_t src_len, size_t uncompressed_len, std::vector<uint8_t>& out) {
    out.resize(uncompressed_len);
    uLongf dest_len = static_cast<uLongf>(uncompressed_len);
    int res = uncompress(out.data(), &dest_len, src, static_cast<uLong>(src_len));
    if (res != Z_OK) return false;
    out.resize(dest_len);
    return true;
}

inline bool compress_data(const uint8_t* src, size_t src_len, std::vector<uint8_t>& out) {
    uLongf dest_len = compressBound(static_cast<uLong>(src_len));
    out.resize(dest_len);
    int res = compress(out.data(), &dest_len, src, static_cast<uLong>(src_len));
    if (res != Z_OK) return false;
    out.resize(dest_len);
    return true;
}

struct Packet {
    int32_t id = 0;
    std::vector<uint8_t> data;
};

inline std::vector<uint8_t> frame_packet(int32_t packet_id, const std::vector<uint8_t>& payload, int compression_threshold = -1) {
    std::vector<uint8_t> uncompressed;
    write_varint(uncompressed, packet_id);
    uncompressed.insert(uncompressed.end(), payload.begin(), payload.end());

    if (compression_threshold < 0) {
        std::vector<uint8_t> framed;
        write_varint(framed, static_cast<int32_t>(uncompressed.size()));
        framed.insert(framed.end(), uncompressed.begin(), uncompressed.end());
        return framed;
    }

    if (static_cast<int>(uncompressed.size()) >= compression_threshold) {
        std::vector<uint8_t> compressed;
        compress_data(uncompressed.data(), uncompressed.size(), compressed);

        std::vector<uint8_t> inner;
        write_varint(inner, static_cast<int32_t>(uncompressed.size()));
        inner.insert(inner.end(), compressed.begin(), compressed.end());

        std::vector<uint8_t> framed;
        write_varint(framed, static_cast<int32_t>(inner.size()));
        framed.insert(framed.end(), inner.begin(), inner.end());
        return framed;
    } else {
        std::vector<uint8_t> inner;
        write_varint(inner, 0); // 0 means uncompressed
        inner.insert(inner.end(), uncompressed.begin(), uncompressed.end());

        std::vector<uint8_t> framed;
        write_varint(framed, static_cast<int32_t>(inner.size()));
        framed.insert(framed.end(), inner.begin(), inner.end());
        return framed;
    }
}

inline bool send_packet(SOCKET sock, const std::vector<uint8_t>& framed, EVP_CIPHER_CTX* enc_ctx = nullptr) {
    if (!enc_ctx) {
        int r = send(sock, reinterpret_cast<const char*>(framed.data()), static_cast<int>(framed.size()), 0);
        return r == static_cast<int>(framed.size());
    }

    std::vector<uint8_t> enc(framed.size());
    int outl = 0;
    EVP_EncryptUpdate(enc_ctx, enc.data(), &outl, framed.data(), static_cast<int>(framed.size()));
    int r = send(sock, reinterpret_cast<const char*>(enc.data()), outl, 0);
    return r == outl;
}

inline bool read_next_packet(SOCKET sock, Packet& pkt, int compression_threshold = -1, EVP_CIPHER_CTX* dec_ctx = nullptr) {
    int32_t pkt_len = 0;
    if (!read_varint_sock(sock, pkt_len, dec_ctx)) return false;
    if (pkt_len <= 0 || pkt_len > 10 * 1024 * 1024) return false;

    std::vector<uint8_t> raw_buf(pkt_len);
    if (!read_exact(sock, raw_buf.data(), pkt_len, dec_ctx)) return false;

    size_t offset = 0;
    if (compression_threshold >= 0) {
        int32_t data_len = 0;
        if (!read_varint(raw_buf.data(), raw_buf.size(), offset, data_len)) return false;
        if (data_len == 0) {
            // Uncompressed payload
            if (!read_varint(raw_buf.data(), raw_buf.size(), offset, pkt.id)) return false;
            pkt.data.assign(raw_buf.begin() + offset, raw_buf.end());
            return true;
        } else {
            // Compressed payload
            std::vector<uint8_t> decomp;
            if (!decompress_data(raw_buf.data() + offset, raw_buf.size() - offset, data_len, decomp)) return false;
            size_t dec_offset = 0;
            if (!read_varint(decomp.data(), decomp.size(), dec_offset, pkt.id)) return false;
            pkt.data.assign(decomp.begin() + dec_offset, decomp.end());
            return true;
        }
    } else {
        if (!read_varint(raw_buf.data(), raw_buf.size(), offset, pkt.id)) return false;
        pkt.data.assign(raw_buf.begin() + offset, raw_buf.end());
        return true;
    }
}

struct ServerPingResult {
    bool success = false;
    int latency_ms = -1;
    std::string version_name;
    int protocol_version = 0;
    int online_players = 0;
    int max_players = 0;
    std::string motd;
    std::string raw_json;
    std::string error;
};

inline ServerPingResult ping_server(const std::string& host, uint16_t port = 25565, int timeout_ms = 3000) {
    ServerPingResult res;
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        res.error = "Socket error";
        return res;
    }

    DWORD tv = timeout_ms;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));

    struct addrinfo hints{}, *servinfo = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &servinfo) != 0 || !servinfo) {
        closesocket(sock);
        res.error = "DNS failed";
        return res;
    }

    auto start_time = std::chrono::steady_clock::now();
    if (connect(sock, servinfo->ai_addr, static_cast<int>(servinfo->ai_addrlen)) != 0) {
        freeaddrinfo(servinfo);
        closesocket(sock);
        res.error = "Connection failed";
        return res;
    }
    freeaddrinfo(servinfo);

    // Handshake
    std::vector<uint8_t> hs_payload;
    write_varint(hs_payload, 776);
    write_string(hs_payload, host);
    write_be16(hs_payload, port);
    write_varint(hs_payload, 1);
    std::vector<uint8_t> hs_pkt = frame_packet(0x00, hs_payload);
    send(sock, reinterpret_cast<const char*>(hs_pkt.data()), static_cast<int>(hs_pkt.size()), 0);

    // Status Request
    std::vector<uint8_t> req_pkt = frame_packet(0x00, {});
    send(sock, reinterpret_cast<const char*>(req_pkt.data()), static_cast<int>(req_pkt.size()), 0);

    Packet resp_pkt;
    if (!read_next_packet(sock, resp_pkt)) {
        closesocket(sock);
        res.error = "Read response failed";
        return res;
    }
    auto end_time = std::chrono::steady_clock::now();
    res.latency_ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count());

    closesocket(sock);

    size_t offset = 0;
    std::string json_str;
    if (read_string(resp_pkt.data.data(), resp_pkt.data.size(), offset, json_str)) {
        res.success = true;
        res.raw_json = json_str;
        
        auto extract_int = [&](const std::string& key) -> int {
            size_t p = json_str.find("\"" + key + "\"");
            if (p == std::string::npos) return 0;
            size_t col = json_str.find(':', p);
            if (col == std::string::npos) return 0;
            return std::atoi(json_str.c_str() + col + 1);
        };
        auto extract_str = [&](const std::string& key) -> std::string {
            size_t p = json_str.find("\"" + key + "\"");
            if (p == std::string::npos) return "";
            size_t col = json_str.find(':', p);
            if (col == std::string::npos) return "";
            size_t q1 = json_str.find('\"', col);
            if (q1 == std::string::npos) return "";
            size_t q2 = json_str.find('\"', q1 + 1);
            if (q2 == std::string::npos) return "";
            return json_str.substr(q1 + 1, q2 - q1 - 1);
        };

        res.protocol_version = extract_int("protocol");
        res.version_name = extract_str("name");
        res.online_players = extract_int("online");
        res.max_players = extract_int("max");
        res.motd = extract_str("text");
        if (res.motd.empty()) {
            res.motd = extract_str("description");
        }
    } else {
        res.error = "Malformed status";
    }

    return res;
}

} // namespace mc

#endif
