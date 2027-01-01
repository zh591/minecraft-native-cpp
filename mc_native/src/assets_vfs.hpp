#pragma once
// Dual-mode asset reader: reads from embedded "MCPK" resource under MC_EMBED_ASSETS
// (Win32 RCDATA(101) on Windows, AAssetManager on Android, .incbin rodata symbols on Linux), with disk fallback.

#include "platform.hpp"
#include <zlib.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets_vfs_detail {

inline std::string normalize_asset_path(const std::string& p) {
    std::string s = p;
    for (char& c : s) {
        if (c == '\\') c = '/';
    }
    while (s.size() >= 2 && s[0] == '.' && s[1] == '/') {
        s.erase(0, 2);
    }
    return s;
}

#ifdef MC_EMBED_ASSETS
struct PackedEntry {
    uint32_t offset = 0;
    uint32_t comp_size = 0;
    uint32_t raw_size = 0;
};

struct PackIndex {
    std::mutex mtx;
    bool initialized = false;
    const uint8_t* base = nullptr;
    size_t total_size = 0;
    std::unordered_map<std::string, PackedEntry> map;
};

inline PackIndex& get_pack_index() {
    static PackIndex idx;
    return idx;
}

inline uint16_t read_le16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

inline uint32_t read_le32(const uint8_t* p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

#if !defined(_WIN32) && !defined(__ANDROID__)
extern "C" {
extern const uint8_t _binary_assets_pack_start[];
extern const uint8_t _binary_assets_pack_end[];
}
#endif

inline void ensure_pack_loaded() {
    PackIndex& idx = get_pack_index();
    std::lock_guard<std::mutex> lock(idx.mtx);
    if (idx.initialized) return;
    idx.initialized = true;

    const void* ptr = nullptr;
    size_t sz = 0;
#ifdef _WIN32
    HRSRC res = FindResourceA(NULL, MAKEINTRESOURCEA(101), RT_RCDATA);
    if (!res) return;
    HGLOBAL loaded = LoadResource(NULL, res);
    if (!loaded) return;
    sz = (size_t)SizeofResource(NULL, res);
    ptr = LockResource(loaded);
#elif defined(__ANDROID__)
    if (!mc_plat::android_load_asset_pack(ptr, sz)) return;
#else
    if (_binary_assets_pack_end > _binary_assets_pack_start) {
        ptr = _binary_assets_pack_start;
        sz = (size_t)(_binary_assets_pack_end - _binary_assets_pack_start);
    }
#endif
    if (!ptr || sz < 8) return;

    const uint8_t* base = (const uint8_t*)ptr;
    if (std::memcmp(base, "MCPK", 4) != 0) return;

    uint32_t count = read_le32(base + 4);
    size_t pos = 8;
    std::unordered_map<std::string, PackedEntry> parsed;
    parsed.reserve(count);

    for (uint32_t i = 0; i < count; i++) {
        if (pos + 2 > sz) return;
        uint16_t path_len = read_le16(base + pos);
        pos += 2;
        if (pos + path_len + 12 > sz) return;
        std::string key((const char*)(base + pos), path_len);
        pos += path_len;

        PackedEntry e;
        e.offset = read_le32(base + pos);
        e.comp_size = read_le32(base + pos + 4);
        e.raw_size = read_le32(base + pos + 8);
        pos += 12;

        if ((uint64_t)e.offset + (uint64_t)e.comp_size > (uint64_t)sz) return;
        parsed.emplace(std::move(key), e);
    }

    idx.base = base;
    idx.total_size = (size_t)sz;
    idx.map = std::move(parsed);
}
#endif

} // namespace assets_vfs_detail

inline bool read_asset_file(const std::string& raw_path, std::vector<uint8_t>& out) {
    out.clear();

#ifdef MC_EMBED_ASSETS
    assets_vfs_detail::ensure_pack_loaded();
    auto& idx = assets_vfs_detail::get_pack_index();
    if (idx.base) {
        std::string key = assets_vfs_detail::normalize_asset_path(raw_path);
        auto it = idx.map.find(key);
        if (it != idx.map.end()) {
            const auto& e = it->second;
            out.resize(e.raw_size);
            if (e.raw_size == 0) return true;
            uLongf dest_len = (uLongf)e.raw_size;
            int zres = uncompress(out.data(), &dest_len, idx.base + e.offset, (uLong)e.comp_size);
            if (zres == Z_OK && dest_len == (uLongf)e.raw_size) {
                return true;
            }
            out.clear();
        }
    }
#endif

    FILE* f = std::fopen(raw_path.c_str(), "rb");
    if (!f) return false;
    if (std::fseek(f, 0, SEEK_END) != 0) {
        std::fclose(f);
        return false;
    }
    long fsz = std::ftell(f);
    if (fsz < 0) {
        std::fclose(f);
        return false;
    }
    if (std::fseek(f, 0, SEEK_SET) != 0) {
        std::fclose(f);
        return false;
    }
    out.resize((size_t)fsz);
    if (fsz > 0 && std::fread(out.data(), 1, (size_t)fsz, f) != (size_t)fsz) {
        std::fclose(f);
        out.clear();
        return false;
    }
    std::fclose(f);
    return true;
}

inline bool read_rgba_asset(const std::string& path, uint32_t& out_w, uint32_t& out_h,
                            std::vector<uint8_t>& out_rgba, uint32_t max_dim = 4096) {
    out_w = out_h = 0;
    out_rgba.clear();
    std::vector<uint8_t> raw;
    if (!read_asset_file(path, raw) || raw.size() < 8) return false;
    uint32_t w = 0, h = 0;
    std::memcpy(&w, raw.data(), 4);
    std::memcpy(&h, raw.data() + 4, 4);
    if (w == 0 || h == 0 || w > max_dim || h > max_dim) return false;
    uint64_t expected = (uint64_t)w * (uint64_t)h * 4ULL;
    if ((uint64_t)(raw.size() - 8) < expected) return false;
    out_w = w;
    out_h = h;
    out_rgba.assign(raw.begin() + 8, raw.begin() + 8 + (size_t)expected);
    return true;
}

inline bool read_text_lines_asset(const std::string& path, std::vector<std::string>& out_lines) {
    out_lines.clear();
    std::vector<uint8_t> raw;
    if (!read_asset_file(path, raw)) return false;
    size_t start = 0;
    while (start < raw.size()) {
        size_t end = start;
        while (end < raw.size() && raw[end] != '\n') end++;
        std::string line((const char*)raw.data() + start, end - start);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) out_lines.push_back(std::move(line));
        start = end + 1;
    }
    return true;
}
