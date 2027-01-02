#pragma once
// World storage + Minecraft native network client (version decoupled in protocol_version.hpp).
#include "platform.hpp"
#include "assets_vfs.hpp"
#include "protocol_version.hpp"
#include <zlib.h>
#ifdef __ANDROID__
  #include <android/log.h>
#endif
#ifndef MC_NO_OPENSSL
  #include <openssl/evp.h>
  #include <openssl/rand.h>
  #include <openssl/rsa.h>
  #include <openssl/x509.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

inline bool g_debug_log_enabled = false;

inline void log_debug(const std::string& line) {
#ifdef __ANDROID__
    if (g_debug_log_enabled ||
        line.rfind("[MAIN]", 0) == 0 ||
        line.rfind("[FAIL]", 0) == 0 ||
        line.rfind("[ANDROID]", 0) == 0 ||
        line.rfind("[GLES]", 0) == 0) {
        __android_log_print(ANDROID_LOG_INFO, "MC_NATIVE", "%s", line.c_str());
    }
#endif
    if (!g_debug_log_enabled) return;
    static std::mutex s_log_mtx;
    struct LogFileHolder {
        FILE* f = nullptr;
        int lines_since_flush = 0;
        ~LogFileHolder() {
            if (f) {
                fflush(f);
                fclose(f);
                f = nullptr;
            }
        }
    };
    static LogFileHolder s_holder;
    std::lock_guard<std::mutex> l(s_log_mtx);
    if (!s_holder.f) {
        s_holder.f = fopen("debug_movement.log", "a");
        if (s_holder.f) setvbuf(s_holder.f, nullptr, _IOFBF, 16384);
    }
    if (s_holder.f) {
        // timestamp at the end so existing [TAG] prefixes still parse
        long long ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        fprintf(s_holder.f, "%s |%lld\n", line.c_str(), ms);
        if (++s_holder.lines_since_flush >= 64 ||
            line.rfind("[MAIN]", 0) == 0 ||
            line.rfind("[FAIL]", 0) == 0 ||
            line.rfind("[RECV_TELEPORT]", 0) == 0) {
            fflush(s_holder.f);
            s_holder.lines_since_flush = 0;
        }
    }
}

// ------------------------------------------------------------------ world
struct Chunk {
    int cx, cz, minY, nsec;
    std::shared_ptr<std::vector<uint16_t>> blocks; // Copy-on-Write buffer: [(y*16+z)*16+x], y relative to minY
    std::shared_ptr<std::vector<uint16_t>> biomes; // 64 entries per section (4x4x4): ((y*4+z)*4+x)
    std::shared_ptr<std::vector<uint8_t>> light; // Copy-on-Write buffer: high nibble = sky (0..15), low nibble = block (0..15)
    std::vector<uint32_t> meshOpaque;       // GL vbo per section (solid, no discard)
    std::vector<uint32_t> meshCutout;       // GL vbo per section (cutout: leaves/grass/flowers)
    std::vector<uint32_t> meshTrans;        // GL vbo per section (translucent: water/ice/glass)
    std::vector<uint32_t> vaoOpaque;        // GL vao per section (pre-bound VBO+EBO+attribs)
    std::vector<uint32_t> vaoCutout;
    std::vector<uint32_t> vaoTrans;
    std::vector<int> cntOpaque, cntCutout, cntTrans;
    uint32_t maskOpaque = 0, maskCutout = 0, maskTrans = 0;
    std::vector<uint8_t> dirty;
    Chunk(int x, int z, int minY_, int n)
        : cx(x), cz(z), minY(minY_), nsec(n),
          blocks(std::make_shared<std::vector<uint16_t>>((size_t)n * 4096, 0)),
          biomes(std::make_shared<std::vector<uint16_t>>((size_t)n * 64, 0)),
          light(std::make_shared<std::vector<uint8_t>>((size_t)n * 4096, 0xF0)),
          meshOpaque(n, 0), meshCutout(n, 0), meshTrans(n, 0),
          vaoOpaque(n, 0), vaoCutout(n, 0), vaoTrans(n, 0),
          cntOpaque(n, 0), cntCutout(n, 0), cntTrans(n, 0),
          dirty(n, 1) {}
    inline void detach_light() {
        if (light.use_count() > 1) light = std::make_shared<std::vector<uint8_t>>(*light);
    }
    inline uint16_t get(int x, int y, int z) const {   // local x,z 0..15, world y
        int ry = y - minY;
        if (ry < 0 || ry >= nsec * 16) return 0;
        return (*blocks)[((size_t)ry * 16 + z) * 16 + x];
    }
    inline uint16_t get_biome(int x, int y, int z) const {
        if (!biomes) return 0;
        int ry = y - minY;
        if (ry < 0) ry = 0;
        if (ry >= nsec * 16) ry = nsec * 16 - 1;
        int bx = (x >> 2) & 3;
        int bz = (z >> 2) & 3;
        int by = ry >> 2;
        size_t idx = (size_t)((by * 4 + bz) * 4 + bx);
        return (idx < biomes->size()) ? (*biomes)[idx] : 0;
    }
    inline uint8_t get_light(int x, int y, int z) const {
        if (!light) return 0xF0;
        int ry = y - minY;
        if (ry < 0) return 0x00;
        if (ry >= nsec * 16) return 0xF0;
        return (*light)[((size_t)ry * 16 + z) * 16 + x];
    }
};

struct SignTextSide {
    std::string lines[4];
    std::string color = "black";
    bool glowing = false;
};

struct SignData {
    SignTextSide front;
    SignTextSide back;
};

struct BlockBreakStage {
    int x = 0, y = 0, z = 0;
    int stage = 0;
};

struct World {
    mutable std::shared_mutex mtx;
    std::unordered_map<int64_t, std::shared_ptr<Chunk>> chunks;
    std::map<std::tuple<int, int, int>, SignData> signs;
    std::unordered_map<int, BlockBreakStage> block_breaks;
    std::set<std::tuple<int, int, int>> dirtySections;   // cx, cz, sy
    std::vector<std::shared_ptr<Chunk>> graveyard;       // chunks whose GL buffers need freeing
    std::atomic<uint64_t> epoch{1};
    int minY = -64, height = 384;

    static int64_t key(int cx, int cz) { return ((int64_t)cx << 32) ^ (uint32_t)cz; }

    // 4-slot thread-local/stack chunk read cache to avoid per-block shared_mutex locking
    struct ChunkCache {
        struct Entry {
            bool valid = false;
            int64_t key = 0;
            int minY = -64, nsec = 0;
            std::shared_ptr<const std::vector<uint16_t>> blocks;
        };
        World& world;
        Entry slots[4];
        int next_slot = 0;

        explicit ChunkCache(World& w) : world(w) {}

        inline const Entry* fetch(int cx, int cz) {
            int64_t k = World::key(cx, cz);
            for (int i = 0; i < 4; i++) {
                if (slots[i].valid && slots[i].key == k) return &slots[i];
            }
            Entry& dst = slots[next_slot];
            next_slot = (next_slot + 1) & 3;
            dst.valid = true;
            dst.key = k;
            dst.blocks.reset();
            std::shared_lock<std::shared_mutex> l(world.mtx);
            auto it = world.chunks.find(k);
            if (it != world.chunks.end() && it->second) {
                dst.minY = it->second->minY;
                dst.nsec = it->second->nsec;
                dst.blocks = it->second->blocks;
            }
            return &dst;
        }

        inline uint16_t get(int x, int y, int z, bool* loaded = nullptr) {
            const Entry* e = fetch(x >> 4, z >> 4);
            if (!e->blocks) { if (loaded) *loaded = false; return 0; }
            if (loaded) *loaded = true;
            int ry = y - e->minY;
            if (ry < 0 || ry >= e->nsec * 16) return 0;
            return (*e->blocks)[((size_t)ry * 16 + (z & 15)) * 16 + (x & 15)];
        }
    };

    void erase_chunk_signs_locked(int cx, int cz) {
        int x0 = cx * 16, x1 = x0 + 16;
        int z0 = cz * 16, z1 = z0 + 16;
        for (auto it = signs.begin(); it != signs.end(); ) {
            int sx = std::get<0>(it->first);
            int sz = std::get<2>(it->first);
            if (sx >= x0 && sx < x1 && sz >= z0 && sz < z1) {
                it = signs.erase(it);
            } else {
                ++it;
            }
        }
    }

    void set_sign(int x, int y, int z, const SignData& sd) {
        std::unique_lock<std::shared_mutex> l(mtx);
        signs[{x, y, z}] = sd;
    }

    std::shared_ptr<Chunk> find(int cx, int cz) {
        std::shared_lock<std::shared_mutex> l(mtx);
        auto it = chunks.find(key(cx, cz));
        return it == chunks.end() ? nullptr : it->second;
    }
    // returns 0 (air) and sets loaded=false when chunk absent
    uint16_t get(int x, int y, int z, bool* loaded = nullptr) {
        int cx = x >> 4, cz = z >> 4;
        std::shared_lock<std::shared_mutex> l(mtx);
        auto it = chunks.find(key(cx, cz));
        if (it == chunks.end() || !it->second) { if (loaded) *loaded = false; return 0; }
        if (loaded) *loaded = true;
        return it->second->get(x & 15, y, z & 15);
    }
    void mark_dirty_locked(int cx, int cz, int sy) {
        auto it = chunks.find(key(cx, cz));
        if (it == chunks.end()) return;
        if (sy < 0 || sy >= it->second->nsec) return;
        dirtySections.insert({cx, cz, sy});
    }
    uint8_t get_light_locked(int x, int y, int z) const {
        int cx = x >> 4, cz = z >> 4;
        auto it = chunks.find(key(cx, cz));
        if (it == chunks.end()) return 0xF0;
        return it->second->get_light(x & 15, y, z & 15);
    }

    void set(int x, int y, int z, uint16_t st) {
        std::unique_lock<std::shared_mutex> l(mtx);
        if (st == 0) signs.erase({x, y, z});
        int cx = x >> 4, cz = z >> 4;
        auto it = chunks.find(key(cx, cz));
        if (it == chunks.end()) return;
        Chunk& c = *it->second;
        int ry = y - c.minY;
        if (ry < 0 || ry >= c.nsec * 16) return;
        size_t idx = ((size_t)ry * 16 + (z & 15)) * 16 + (x & 15);
        // Copy-on-Write: if background pathfinder snapshot shares this block buffer, detach cleanly
        if (c.blocks.use_count() > 1) {
            c.blocks = std::make_shared<std::vector<uint16_t>>(*c.blocks);
        }
        (*c.blocks)[idx] = st;
        if (st == 0) {
            // Propagate local sky/block light from 6 neighbors so broken hillside pockets never go pitch-black
            uint8_t up_l = get_light_locked(x, y + 1, z);
            int up_sky = (up_l >> 4) & 15;
            int max_sky = up_sky;
            int max_blk = up_l & 15;
            static const int d6[5][3] = {{0,-1,0}, {-1,0,0}, {1,0,0}, {0,0,-1}, {0,0,1}};
            for (int k = 0; k < 5; k++) {
                uint8_t nl = get_light_locked(x + d6[k][0], y + d6[k][1], z + d6[k][2]);
                max_sky = std::max(max_sky, (nl >> 4) & 15);
                max_blk = std::max(max_blk, nl & 15);
            }
            int new_sky = (up_sky == 15) ? 15 : std::max(0, max_sky - 1);
            int new_blk = std::max(0, max_blk - 1);
            c.detach_light();
            uint8_t cur_l = (*c.light)[idx];
            int cur_sky = (cur_l >> 4) & 15;
            int cur_blk = cur_l & 15;
            (*c.light)[idx] = (uint8_t)((std::max(cur_sky, new_sky) << 4) | std::max(cur_blk, new_blk));
            // Check upward up to 16 air blocks for direct skylight (15) and propagate down into contiguous air below
            bool has_sky15_above = (up_sky == 15);
            if (!has_sky15_above) {
                for (int dy = 1; dy <= 16; dy++) {
                    int nry = ry + dy;
                    if (nry >= c.nsec * 16) { has_sky15_above = true; break; }
                    size_t nidx = ((size_t)nry * 16 + (z & 15)) * 16 + (x & 15);
                    if ((*c.blocks)[nidx] != 0) break;
                    if ((((*c.light)[nidx] >> 4) & 15) == 15) { has_sky15_above = true; break; }
                }
            }
            if (has_sky15_above) {
                (*c.light)[idx] = (uint8_t)(((*c.light)[idx] & 0x0F) | 0xF0);
                for (int dy = 1; dy <= 16; dy++) {
                    int nry = ry - dy;
                    if (nry < 0) break;
                    size_t nidx = ((size_t)nry * 16 + (z & 15)) * 16 + (x & 15);
                    if ((*c.blocks)[nidx] != 0) break;
                    if ((((*c.light)[nidx] >> 4) & 15) != 15) {
                        (*c.light)[nidx] = (uint8_t)(((*c.light)[nidx] & 0x0F) | 0xF0);
                        int nsy = nry >> 4;
                        mark_dirty_locked(cx, cz, nsy);
                        if ((x & 15) == 0) mark_dirty_locked(cx - 1, cz, nsy);
                        if ((x & 15) == 15) mark_dirty_locked(cx + 1, cz, nsy);
                        if ((z & 15) == 0) mark_dirty_locked(cx, cz - 1, nsy);
                        if ((z & 15) == 15) mark_dirty_locked(cx, cz + 1, nsy);
                    }
                }
            }
        }
        int sy = ry >> 4;
        mark_dirty_locked(cx, cz, sy);
        int lx = x & 15, lz = z & 15, ly = ry & 15;
        if (lx == 0) mark_dirty_locked(cx - 1, cz, sy);
        if (lx == 15) mark_dirty_locked(cx + 1, cz, sy);
        if (lz == 0) mark_dirty_locked(cx, cz - 1, sy);
        if (lz == 15) mark_dirty_locked(cx, cz + 1, sy);
        if (lx == 0 && lz == 0) mark_dirty_locked(cx - 1, cz - 1, sy);
        if (lx == 0 && lz == 15) mark_dirty_locked(cx - 1, cz + 1, sy);
        if (lx == 15 && lz == 0) mark_dirty_locked(cx + 1, cz - 1, sy);
        if (lx == 15 && lz == 15) mark_dirty_locked(cx + 1, cz + 1, sy);
        if (ly == 0) mark_dirty_locked(cx, cz, sy - 1);
        if (ly == 15) mark_dirty_locked(cx, cz, sy + 1);
    }
    void add_chunk(std::shared_ptr<Chunk> c) {
        std::unique_lock<std::shared_mutex> l(mtx);
        auto old = chunks.find(key(c->cx, c->cz));
        if (old != chunks.end()) graveyard.push_back(old->second);
        erase_chunk_signs_locked(c->cx, c->cz);
        chunks[key(c->cx, c->cz)] = c;
        for (int s = 0; s < c->nsec; s++) {
            for (int dx = -1; dx <= 1; dx++) {
                for (int dz = -1; dz <= 1; dz++) {
                    if (dx == 0 && dz == 0) dirtySections.insert({c->cx, c->cz, s});
                    else mark_dirty_locked(c->cx + dx, c->cz + dz, s);
                }
            }
        }
    }
    void remove_chunk(int cx, int cz) {
        std::unique_lock<std::shared_mutex> l(mtx);
        auto it = chunks.find(key(cx, cz));
        if (it == chunks.end()) return;
        erase_chunk_signs_locked(cx, cz);
        graveyard.push_back(it->second);
        chunks.erase(it);
    }
    void prune_far_chunks(int pcx, int pcz, int max_dist) {
        std::unique_lock<std::shared_mutex> l(mtx);
        int limit_sq = (max_dist + 6) * (max_dist + 6);
        for (auto it = chunks.begin(); it != chunks.end(); ) {
            int dx = it->second->cx - pcx;
            int dz = it->second->cz - pcz;
            if (dx * dx + dz * dz > limit_sq) {
                erase_chunk_signs_locked(it->second->cx, it->second->cz);
                graveyard.push_back(it->second);
                it = chunks.erase(it);
            } else {
                ++it;
            }
        }
    }
    void clear() {
        std::unique_lock<std::shared_mutex> l(mtx);
        epoch.fetch_add(1, std::memory_order_relaxed);
        for (auto& kv : chunks) graveyard.push_back(kv.second);
        chunks.clear();
        signs.clear();
        block_breaks.clear();
        dirtySections.clear();
    }
};

// ------------------------------------------------------------------ buffer helpers
struct Reader {
    const uint8_t* p; size_t n, o = 0; bool ok = true;
    Reader(const uint8_t* p_, size_t n_) : p(p_), n(n_) {}
    size_t left() const { return n - o; }
    uint8_t u8() { if (o + 1 > n) { ok = false; return 0; } return p[o++]; }
    uint16_t u16() { uint16_t a = u8(); return (a << 8) | u8(); }
    uint32_t u32() { uint32_t a = u16(); return (a << 16) | u16(); }
    uint64_t u64() { uint64_t a = u32(); return (a << 32) | u32(); }
    int32_t i32() { return (int32_t)u32(); }
    float f32() { uint32_t v = u32(); float f; memcpy(&f, &v, 4); return f; }
    double f64() { uint64_t v = u64(); double d; memcpy(&d, &v, 8); return d; }
    int32_t varint() {
        uint32_t r = 0; int s = 0;
        while (true) { uint8_t b = u8(); if (!ok) return 0; r |= (uint32_t)(b & 0x7F) << s; if (!(b & 0x80)) break; s += 7; if (s >= 35) { ok = false; return 0; } }
        return (int32_t)r;
    }
    int64_t varlong() {
        uint64_t r = 0; int s = 0;
        while (true) { uint8_t b = u8(); if (!ok) return 0; r |= (uint64_t)(b & 0x7F) << s; if (!(b & 0x80)) break; s += 7; if (s >= 70) { ok = false; return 0; } }
        return (int64_t)r;
    }
    std::string str() {
        int l = varint(); if (!ok || l < 0 || o + l > n) { ok = false; return ""; }
        std::string s((const char*)p + o, l); o += l; return s;
    }
    void lp_vec3(double& ox, double& oy, double& oz) {
        uint8_t a = u8();
        if (!ok || a == 0) { ox = oy = oz = 0.0; return; }
        uint8_t b = u8();
        uint32_t c = u32(); // big-endian u32
        if (!ok) { ox = oy = oz = 0.0; return; }
        uint64_t packed = ((uint64_t)c << 16) | ((uint64_t)b << 8) | (uint64_t)a;
        uint64_t scale = a & 3;
        if ((a & 4) != 0) {
            int32_t extra = varint();
            scale |= ((uint64_t)(uint32_t)extra << 2);
        }
        auto unpack = [](uint64_t v) -> double {
            uint64_t q = std::min<uint64_t>(v & 0x7FFF, 32766);
            return ((double)q * 2.0) / 32766.0 - 1.0;
        };
        ox = unpack(packed >> 3) * (double)scale;
        oy = unpack(packed >> 18) * (double)scale;
        oz = unpack(packed >> 33) * (double)scale;
    }
    void skip(size_t k) { if (o + k > n) { ok = false; o = n; } else o += k; }
};

struct Writer {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { u8(v >> 8); u8(v & 255); }
    void u32(uint32_t v) { u16(v >> 16); u16(v & 0xFFFF); }
    void u64(uint64_t v) { u32((uint32_t)(v >> 32)); u32((uint32_t)v); }
    void f32(float f) { uint32_t v; memcpy(&v, &f, 4); u32(v); }
    void f64(double d) { uint64_t v; memcpy(&v, &d, 8); u64(v); }
    void varint(int32_t v) {
        uint32_t u = (uint32_t)v;
        while (u & ~0x7Fu) { u8((u & 0x7F) | 0x80); u >>= 7; }
        u8((uint8_t)u);
    }
    void str(const std::string& s) { varint((int)s.size()); b.insert(b.end(), s.begin(), s.end()); }
    void bytes(const uint8_t* d, size_t n) { b.insert(b.end(), d, d + n); }
    void lp_vec3(double x, double y, double z) {
        auto sanitize = [](double v) { return std::isfinite(v) ? std::clamp(v, -1.7179869183e10, 1.7179869183e10) : 0.0; };
        auto pack = [](double v) -> uint64_t {
            return (uint64_t)std::llround((std::clamp(v, -1.0, 1.0) * 0.5 + 0.5) * 32766.0) & 0x7FFFULL;
        };
        x = sanitize(x); y = sanitize(y); z = sanitize(z);
        double max_abs = std::max({std::abs(x), std::abs(y), std::abs(z)});
        if (max_abs < 3.051944088384301e-5) { u8(0); return; }
        int64_t scale = (int64_t)std::ceil(max_abs);
        bool cont = (scale & 3) != scale;
        uint64_t hdr = cont ? ((uint64_t)(scale & 3) | 4ULL) : (uint64_t)scale;
        uint64_t bits = hdr | (pack(x / (double)scale) << 3) | (pack(y / (double)scale) << 18) | (pack(z / (double)scale) << 33);
        u8((uint8_t)(bits & 0xFF));
        u8((uint8_t)((bits >> 8) & 0xFF));
        u32((uint32_t)(bits >> 16));
        if (cont) varint((int32_t)(scale >> 2));
    }
};

// network NBT (nameless root) -> plain text of a chat component
inline void nbt_skip(Reader& r, int t, int depth = 0);
inline std::string nbt_component(Reader& r, int t, const std::string& inherited_color = "", int depth = 0);

inline void nbt_skip(Reader& r, int t, int depth) {
    if (depth > 64) { r.ok = false; return; }
    switch (t) {
        case 1: r.skip(1); break;
        case 2: r.skip(2); break;
        case 3: r.skip(4); break;
        case 4: r.skip(8); break;
        case 5: r.skip(4); break;
        case 6: r.skip(8); break;
        case 7: { int n = r.i32(); if (n > 0) r.skip(n); break; }
        case 8: { int n = r.u16(); r.skip(n); break; }
        case 9: { int et = r.u8(); int n = r.i32(); for (int i = 0; i < n && r.ok; i++) nbt_skip(r, et, depth + 1); break; }
        case 10: {
            while (r.ok) { int tt = r.u8(); if (tt == 0) break; int nl = r.u16(); r.skip(nl); nbt_skip(r, tt, depth + 1); }
            break;
        }
        case 11: { int n = r.i32(); if (n > 0) r.skip((size_t)n * 4); break; }
        case 12: { int n = r.i32(); if (n > 0) r.skip((size_t)n * 8); break; }
        default: r.ok = false;
    }
}

inline std::string nbt_string_payload(Reader& r) { int n = r.u16(); if (r.o + n > r.n) { r.ok = false; return ""; } std::string s((const char*)r.p + r.o, n); r.o += n; return s; }

inline std::string format_component_args(const std::string& pat, const std::vector<std::string>& a) {
    std::string out;
    size_t next_idx = 0;
    for (size_t i = 0; i < pat.size(); i++) {
        if (pat[i] != '%' || i + 1 >= pat.size()) {
            out.push_back(pat[i]);
            continue;
        }
        if (pat[i + 1] == '%') {
            out.push_back('%');
            i++;
            continue;
        }
        if (pat[i + 1] == 's') {
            if (next_idx < a.size()) out += a[next_idx];
            next_idx++;
            i++;
            continue;
        }
        size_t j = i + 1;
        while (j < pat.size() && pat[j] >= '0' && pat[j] <= '9') j++;
        if (j > i + 1 && j + 1 < pat.size() && pat[j] == '$' && pat[j + 1] == 's') {
            size_t idx = (size_t)std::atoi(pat.substr(i + 1, j - (i + 1)).c_str());
            if (idx >= 1 && idx - 1 < a.size()) out += a[idx - 1];
            i = j + 1;
            continue;
        }
        out.push_back(pat[i]);
    }
    return out;
}

inline std::string translate_key(const std::string& key, const std::vector<std::string>& a, const std::string& fallback = "") {
    static std::unordered_map<std::string, std::string> s_zh_map;
    static bool s_zh_loaded = false;
    if (!s_zh_loaded) {
        s_zh_loaded = true;
        std::vector<std::string> lines;
        if (read_text_lines_asset("mc_native/data/zh_cn.tsv", lines)) {
            s_zh_map.reserve(lines.size());
            for (const std::string& ln : lines) {
                size_t tab = ln.find('\t');
                if (tab != std::string::npos && tab > 0) {
                    s_zh_map.emplace(ln.substr(0, tab), ln.substr(tab + 1));
                }
            }
        }
    }
    auto it = s_zh_map.find(key);
    if (it != s_zh_map.end()) return format_component_args(it->second, a);
    auto arg = [&](size_t i) { return i < a.size() ? a[i] : std::string(); };
    if (key == "chat.type.text") return "<" + arg(0) + "> " + arg(1);
    if (key == "chat.type.announcement") return "[" + arg(0) + "] " + arg(1);
    if (key == "chat.type.emote") return "* " + arg(0) + " " + arg(1);
    if (key == "multiplayer.player.joined") return arg(0) + " joined the game";
    if (key == "multiplayer.player.left") return arg(0) + " left the game";
    if (!fallback.empty()) return format_component_args(fallback, a);
    if (key.find("%s") != std::string::npos || key.find("$s") != std::string::npos) {
        return format_component_args(key, a);
    }
    std::string s = key;
    for (auto& x : a) if (!x.empty()) s += " " + x;
    return s;
}

inline std::string map_component_color(const std::string& color) {
    if (color.empty()) return "";
    if (color == "black") return "\xC2\xA7" "0";
    if (color == "dark_blue") return "\xC2\xA7" "1";
    if (color == "dark_green") return "\xC2\xA7" "2";
    if (color == "dark_aqua") return "\xC2\xA7" "3";
    if (color == "dark_red") return "\xC2\xA7" "4";
    if (color == "dark_purple") return "\xC2\xA7" "5";
    if (color == "gold") return "\xC2\xA7" "6";
    if (color == "gray") return "\xC2\xA7" "7";
    if (color == "dark_gray") return "\xC2\xA7" "8";
    if (color == "blue") return "\xC2\xA7" "9";
    if (color == "green") return "\xC2\xA7" "a";
    if (color == "aqua") return "\xC2\xA7" "b";
    if (color == "red") return "\xC2\xA7" "c";
    if (color == "light_purple") return "\xC2\xA7" "d";
    if (color == "yellow") return "\xC2\xA7" "e";
    if (color == "white") return "\xC2\xA7" "f";
    if (color.size() == 7 && color[0] == '#') {
        bool valid_hex = true;
        for (int i = 1; i < 7; i++) {
            char c = color[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
                valid_hex = false;
                break;
            }
        }
        if (valid_hex) return "\xC2\xA7" + color;
    }
    return "";
}

inline std::string nbt_scalar_text(Reader& r, int t) {
    switch (t) {
        case 1: return std::to_string((int)(int8_t)r.u8());
        case 2: return std::to_string((int)(int16_t)r.u16());
        case 3: return std::to_string(r.i32());
        case 4: return std::to_string((long long)r.u64());
        case 5: { float v = r.f32(); std::string s = std::to_string(v); return s; }
        case 6: { double v = r.f64(); std::string s = std::to_string(v); return s; }
        default: nbt_skip(r, t); return "";
    }
}

inline std::string nbt_component(Reader& r, int t, const std::string& inherited_color, int depth) {
    if (depth > 64) { r.ok = false; return ""; }
    if (t == 8) return nbt_string_payload(r);
    if (t == 9) {   // list of components
        int et = r.u8(); int n = r.i32(); std::string out;
        if (et == 0 || n <= 0) return out;
        for (int i = 0; i < n && r.ok; i++) out += nbt_component(r, et, inherited_color, depth + 1);
        return out;
    }
    if (t >= 1 && t <= 6) return nbt_scalar_text(r, t);
    if (t != 10) { nbt_skip(r, t, depth + 1); return ""; }

    std::string text, translate, fallback, color, wrapped;
    struct SubSpan { size_t off; size_t end; int tt; };
    std::vector<SubSpan> with_spans, extra_spans, wrapped_spans;

    while (r.ok) {
        int tt = r.u8(); if (tt == 0) break;
        std::string name = nbt_string_payload(r);
        if (name.empty()) {
            // Minecraft 1.21.5+ / 26.2 wraps heterogeneous list elements in { "": <value> }
            size_t so = r.o;
            nbt_skip(r, tt, depth + 1);
            if (r.ok) wrapped_spans.push_back({so, r.o, tt});
        } else if (name == "text") {
            if (tt == 8) text = nbt_string_payload(r);
            else if (tt >= 1 && tt <= 6) text = nbt_scalar_text(r, tt);
            else nbt_skip(r, tt, depth + 1);
        } else if (name == "color" && tt == 8) {
            color = nbt_string_payload(r);
        } else if (name == "translate" && tt == 8) {
            translate = nbt_string_payload(r);
        } else if (name == "fallback" && tt == 8) {
            fallback = nbt_string_payload(r);
        } else if (name == "with") {
            size_t so = r.o;
            nbt_skip(r, tt, depth + 1);
            if (r.ok) with_spans.push_back({so, r.o, tt});
        } else if (name == "extra") {
            size_t so = r.o;
            nbt_skip(r, tt, depth + 1);
            if (r.ok) extra_spans.push_back({so, r.o, tt});
        } else {
            nbt_skip(r, tt, depth + 1);
        }
    }

    std::string prefix = map_component_color(color);
    std::string active_color = !prefix.empty() ? prefix : inherited_color;

    std::vector<std::string> with;
    for (const auto& sp : with_spans) {
        Reader sub(r.p, sp.end);
        sub.o = sp.off;
        if (sp.tt == 9) {
            int et = sub.u8(); int n = sub.i32();
            if (et != 0 && n > 0) {
                for (int i = 0; i < n && sub.ok; i++) with.push_back(nbt_component(sub, et, active_color, depth + 1));
            }
        } else {
            with.push_back(nbt_component(sub, sp.tt, active_color, depth + 1));
        }
    }

    for (const auto& sp : wrapped_spans) {
        Reader sub(r.p, sp.end);
        sub.o = sp.off;
        wrapped += nbt_component(sub, sp.tt, active_color, depth + 1);
    }

    std::string extra;
    for (const auto& sp : extra_spans) {
        Reader sub(r.p, sp.end);
        sub.o = sp.off;
        extra += nbt_component(sub, sp.tt, active_color, depth + 1);
    }

    std::string body = !translate.empty()
        ? translate_key(translate, with, fallback)
        : (!text.empty() ? text : wrapped);
    if (body.empty() && extra.empty()) return "";
    if (!prefix.empty()) {
        std::string reset = inherited_color.empty() ? std::string("\xC2\xA7r") : inherited_color;
        return prefix + body + extra + reset;
    }
    return body + extra;
}

inline std::string read_nbt_text(Reader& r) {
    if (r.left() == 0 || !r.ok) return "";
    size_t saved_o = r.o;
    int t = r.u8();
    if (t == 0) return "";
    if (t >= 1 && t <= 12) {
        std::string res = nbt_component(r, t);
        if (r.ok) return res;
    }
    // Fallback: try reading as varint-prefixed string (JSON or raw text)
    r.o = saved_o;
    r.ok = true;
    int len = r.varint();
    if (r.ok && len > 0 && r.left() >= (size_t)len) {
        std::string s((const char*)r.p + r.o, len);
        r.skip(len);
        return s;
    }
    return "";
}

inline void append_utf8_cp(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back((char)cp);
    } else if (cp < 0x800) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

inline std::string parse_json_str_at(const std::string& s, size_t& i) {
    if (i >= s.size() || s[i] != '"') return "";
    i++;
    std::string out;
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return out;
        if (c == '\\' && i < s.size()) {
            char e = s[i++];
            if (e == '"' || e == '\\' || e == '/') out.push_back(e);
            else if (e == 'n') out.push_back('\n');
            else if (e == 'r') {}
            else if (e == 't') out.push_back('\t');
            else if (e == 'u' && i + 4 <= s.size()) {
                uint32_t cp = 0;
                for (int k = 0; k < 4; k++) {
                    char h = s[i + k];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (uint32_t)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (uint32_t)(10 + h - 'a');
                    else if (h >= 'A' && h <= 'F') cp |= (uint32_t)(10 + h - 'A');
                }
                i += 4;
                append_utf8_cp(out, cp);
            } else {
                out.push_back(e);
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

inline void skip_json_ws(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
}

inline void skip_json_value(const std::string& s, size_t& i) {
    skip_json_ws(s, i);
    if (i >= s.size()) return;
    if (s[i] == '"') { parse_json_str_at(s, i); return; }
    if (s[i] == '{' || s[i] == '[') {
        char open_ch = s[i], close_ch = (open_ch == '{') ? '}' : ']';
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') parse_json_str_at(s, i);
            else if (s[i] == open_ch) { depth++; i++; }
            else if (s[i] == close_ch) { i++; if (--depth <= 0) break; }
            else i++;
        }
        return;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']') i++;
}

inline std::string parse_json_component(const std::string& s, size_t& i, const std::string& inherited_color = "") {
    skip_json_ws(s, i);
    if (i >= s.size()) return "";
    if (s[i] == '"') return parse_json_str_at(s, i);
    if (s[i] == '[') {
        i++;
        std::string out;
        std::string first_col = inherited_color;
        bool first = true;
        while (i < s.size()) {
            skip_json_ws(s, i);
            if (i < s.size() && s[i] == ']') { i++; break; }
            if (i < s.size() && s[i] == ',') { i++; continue; }
            std::string part = parse_json_component(s, i, first ? inherited_color : first_col);
            out += part;
            first = false;
        }
        return out;
    }
    if (s[i] != '{') { skip_json_value(s, i); return ""; }
    i++;
    std::string text, translate, fallback, color, extra, prefix;
    std::vector<std::string> with_args;
    while (i < s.size()) {
        skip_json_ws(s, i);
        if (i < s.size() && s[i] == '}') { i++; break; }
        if (i < s.size() && s[i] == ',') { i++; continue; }
        if (i >= s.size() || s[i] != '"') { i++; continue; }
        std::string key = parse_json_str_at(s, i);
        skip_json_ws(s, i);
        if (i < s.size() && s[i] == ':') i++;
        skip_json_ws(s, i);
        if (key == "text") {
            if (i < s.size() && s[i] == '"') text = parse_json_str_at(s, i);
            else skip_json_value(s, i);
        } else if (key == "translate") {
            if (i < s.size() && s[i] == '"') translate = parse_json_str_at(s, i);
            else skip_json_value(s, i);
        } else if (key == "fallback") {
            if (i < s.size() && s[i] == '"') fallback = parse_json_str_at(s, i);
            else skip_json_value(s, i);
        } else if (key == "color") {
            if (i < s.size() && s[i] == '"') color = parse_json_str_at(s, i);
            else skip_json_value(s, i);
        } else if (key == "extra") {
            extra = parse_json_component(s, i, color.empty() ? inherited_color : map_component_color(color));
        } else if (key == "with" && i < s.size() && s[i] == '[') {
            i++;
            while (i < s.size()) {
                skip_json_ws(s, i);
                if (i < s.size() && s[i] == ']') { i++; break; }
                if (i < s.size() && s[i] == ',') { i++; continue; }
                with_args.push_back(parse_json_component(s, i, inherited_color));
            }
        } else {
            skip_json_value(s, i);
        }
    }
    prefix = map_component_color(color);
    std::string body = !translate.empty() ? translate_key(translate, with_args, fallback) : text;
    if (body.empty() && extra.empty()) return "";
    if (!prefix.empty()) {
        std::string reset = inherited_color.empty() ? std::string("\xC2\xA7r") : inherited_color;
        return prefix + body + extra + reset;
    }
    return body + extra;
}

inline std::string unwrap_json_text(const std::string& raw) {
    if (raw.empty()) return raw;
    size_t i = 0;
    skip_json_ws(raw, i);
    if (i < raw.size() && (raw[i] == '{' || raw[i] == '"' || raw[i] == '[')) {
        return parse_json_component(raw, i);
    }
    return raw;
}

inline void parse_sign_text_compound(Reader& r, SignTextSide& side) {
    while (r.ok) {
        int tt = r.u8();
        if (tt == 0 || !r.ok) break;
        std::string k = nbt_string_payload(r);
        if (k == "messages" && tt == 9) {
            int et = r.u8();
            int n = r.i32();
            if (n < 0 || !r.ok) { r.ok = false; break; }
            for (int i = 0; i < n && r.ok; i++) {
                std::string line = unwrap_json_text(nbt_component(r, et));
                if (i < 4) side.lines[i] = line;
            }
        } else if (k == "color" && tt == 8) {
            side.color = nbt_string_payload(r);
        } else if (k == "has_glowing_text" && tt == 1) {
            side.glowing = (r.u8() != 0);
        } else {
            nbt_skip(r, tt);
        }
    }
}

inline void parse_sign_nbt(Reader& r, SignData& out) {
    while (r.ok) {
        int tt = r.u8();
        if (tt == 0 || !r.ok) break;
        std::string k = nbt_string_payload(r);
        if (k == "front_text" && tt == 10) {
            parse_sign_text_compound(r, out.front);
        } else if (k == "back_text" && tt == 10) {
            parse_sign_text_compound(r, out.back);
        } else if ((k == "Text1" || k == "Text2" || k == "Text3" || k == "Text4") && (tt == 8 || tt == 10 || tt == 9)) {
            int idx = k[4] - '1';
            if (idx >= 0 && idx < 4) out.front.lines[idx] = unwrap_json_text(nbt_component(r, tt));
            else nbt_skip(r, tt);
        } else if (k == "Color" && tt == 8) {
            out.front.color = nbt_string_payload(r);
        } else if (k == "GlowingText" && tt == 1) {
            out.front.glowing = (r.u8() != 0);
        } else {
            nbt_skip(r, tt);
        }
    }
}

// ------------------------------------------------------------------ inventory & slot data
struct SlotItem {
    int id = 0;
    int count = 0;
};

// ------------------------------------------------------------------ entities
struct Entity {
    struct PosSnapshot {
        double t = 0.0;
        double x = 0.0, y = 0.0, z = 0.0;
        float yaw = 0.0f, pitch = 0.0f;
    };
    int id = 0;
    uint8_t uuid[16] = {0};
    int type = 0;
    double x = 0.0, y = 0.0, z = 0.0;
    double prev_x = 0.0, prev_y = 0.0, prev_z = 0.0;
    float yaw = 0.0f, pitch = 0.0f, head_yaw = 0.0f;
    double mvx = 0.0, mvy = 0.0, mvz = 0.0;
    double tick_prev_x = 0.0, tick_prev_y = 0.0, tick_prev_z = 0.0;
    double tick_x = 0.0, tick_y = 0.0, tick_z = 0.0;
    float tick_prev_yaw = 0.0f, tick_yaw = 0.0f;
    float tick_prev_pitch = 0.0f, tick_pitch = 0.0f;
    float tick_prev_head_yaw = 0.0f, tick_head_yaw = 0.0f;
    float tick_prev_body_yaw = 0.0f, tick_body_yaw = 0.0f;
    float prev_limb_swing = 0.0f, prev_limb_swing_amount = 0.0f;
    float render_limb_swing = 0.0f, render_limb_swing_amount = 0.0f;
    int lerp_steps = 0;
    int head_lerp_steps = 0;
    double render_x = 0.0, render_y = 0.0, render_z = 0.0;
    float render_yaw = 0.0f, render_pitch = 0.0f, render_head_yaw = 0.0f, body_yaw = 0.0f;
    bool render_inited = false;
    std::deque<PosSnapshot> snaps;
    double last_pos_arr_t = -1.0;
    double est_cadence = 0.150;     // 0.100 for players, 0.150 for mobs
    double recent_max_iv = 0.150;
    double peak_jitter = 0.012;
    double render_delay = 0.180;    // 0.130 for players, 0.180 for mobs
    float limb_swing = 0.0f;
    float limb_swing_amount = 0.0f;
    float age = 0.0f;
    float swing_progress = 0.0f;
    float hurt_time = 0.0f;
    float hurt_dir = 0.0f;
    float bow_draw_time = 0.0f;
    float death_time = 0.0f;
    bool death_fx_spawned = false;
    int data = 0;
    int frame_bx = 0, frame_by = 0, frame_bz = 0;
    int item_frame_rotation = 0;
    static void compute_item_frame_center(int bx, int by, int bz, int dir, double& ox, double& oy, double& oz) {
        double nx = 0.0, ny = 0.0, nz = 0.0;
        if (dir == 0) ny = -1.0;
        else if (dir == 1) ny = 1.0;
        else if (dir == 2) nz = -1.0;
        else if (dir == 3) nz = 1.0;
        else if (dir == 4) nx = -1.0;
        else if (dir == 5) nx = 1.0;
        ox = (double)bx + 0.5 - nx * 0.46875;
        oy = (double)by + 0.5 - ny * 0.46875;
        oz = (double)bz + 0.5 - nz * 0.46875;
    }
    int vx = 0, vy = 0, vz = 0;
    std::string name;
    std::string skin_url;
    bool is_slim = false;
    SlotItem item; // For dropped items
    SlotItem main_hand{};
    SlotItem off_hand{};
    SlotItem armor[4]{}; // 0=boots(FEET), 1=leggings(LEGS), 2=chestplate(CHEST), 3=helmet(HEAD)
    uint8_t entity_flags = 0;
    uint8_t living_flags = 0;
    uint8_t mob_flags = 0;
    bool in_ground = false;
    bool is_projectile = false;
    float width = 0.6f;
    float height = 1.8f;
    bool is_player = false;
    bool is_item = false;
};

struct PlayerSkinInfo {
    std::string url;
    bool is_slim = false;
};

// ------------------------------------------------------------------ client
struct PlayerSync {   // live state & spawn tracking
    std::mutex m;
    std::atomic<bool> has_spawned{false};
    double cur_x = 0, cur_y = 70, cur_z = 0;
    float cur_yaw = 0, cur_pitch = 0;
};

class NetClient {
public:
    enum State { IDLE, CONNECTING, LOGIN, CONFIG, PLAY, DISCONNECTED };
    struct TeleportData {
        int tid;
        double x, y, z;
        double vx, vy, vz;
        float yaw, pitch;
        int flags;
    };
    struct QueuedPacket {
        int id;
        std::vector<uint8_t> data;
        double recv_t = 0.0;
    };
    static double monotonic_now_sec() {
        static const auto t0 = std::chrono::steady_clock::now();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    }
    std::atomic<int> state{IDLE};
    World* world = nullptr;
    PlayerSync sync;
    std::mutex playQueueMtx;
    std::deque<QueuedPacket> playQueue;
    struct ChatMessage {
        std::string text;
        double added_t = 0.0;
        bool is_system = true;
    };
    std::mutex chatMtx;
    std::deque<ChatMessage> chat;
    struct CommandSuggestion {
        std::string text;
        std::string tooltip;
    };
    std::mutex suggestMtx;
    int suggest_next_id = 0;
    int suggest_resp_id = -1;
    int suggest_start = 0;
    int suggest_length = 0;
    std::string suggest_query;
    std::string suggest_resp_query;
    std::vector<CommandSuggestion> server_suggestions;
    std::vector<std::string> server_root_commands;
    std::vector<std::string> custom_chat_completions;
    std::unordered_map<int, std::string> suggest_id_to_query;
    std::atomic<uint32_t> suggest_version{0};
    std::mutex statusMtx;
    std::string status;
    std::mutex slotsMtx;
    std::array<SlotItem, 46> player_slots{};
    SlotItem carried_item{};
    std::atomic<uint32_t> carried_version{0};
    std::atomic<int> open_container_id{0};
    std::atomic<int> open_container_type{0};
    std::atomic<int> open_container_state_id{0};
    std::atomic<int> player_state_id{0};
    std::string open_container_title;
    std::vector<SlotItem> open_container_slots;
    std::atomic<int> open_container_slot_count{0};
    std::atomic<bool> inventory_requested{false};
    std::atomic<bool> container_close_requested{false};
    std::atomic<int> container_prop_lit_time{0};      // Furnace property 0: litTimeRemaining
    std::atomic<int> container_prop_lit_duration{0};  // Furnace property 1: litTotalTime
    std::atomic<int> container_prop_cook_time{0};     // Furnace property 2: cookingProgress
    std::atomic<int> container_prop_cook_total{200};  // Furnace property 3: cookingTotalTime

    void reset_container_props() {
        container_prop_lit_time = 0;
        container_prop_lit_duration = 0;
        container_prop_cook_time = 0;
        container_prop_cook_total = 200;
    }

    void sync_open_container_to_player_locked() {
        int n = open_container_slot_count.load();
        if (n < 36 || (int)open_container_slots.size() < n) return;
        int base = n - 36;
        for (int i = 0; i < 36; i++) {
            player_slots[9 + i] = open_container_slots[base + i];
        }
    }
    std::atomic<int> gameMode{0};
    std::atomic<bool> mayFly{false};
    // Attribute "movement_speed" (base 0.1 + modifiers excluding sprint).
    std::atomic<float> moveSpeed{0.1f};
    std::atomic<bool> moveSpeedFromServer{false};
    std::atomic<bool> moveSpeedHasEffectMod{false};
    // Speed/Slowness mob effects modify MOVEMENT_SPEED on the vanilla client too.
    std::atomic<int> speedAmp{-1};   // minecraft:speed, -1 = absent
    std::atomic<int> slowAmp{-1};    // minecraft:slowness
    std::atomic<int> hasteAmp{-1};   // minecraft:haste, -1 = absent
    std::atomic<int> miningFatigueAmp{-1}; // minecraft:mining_fatigue, -1 = absent
    std::atomic<int> jumpAmp{-1};    // minecraft:jump_boost, -1 = absent
    float effectSpeedMul() const {
        float m = 1.0f;
        int s = speedAmp.load(); if (s >= 0) m *= 1.0f + 0.2f * (float)(s + 1);
        int w = slowAmp.load();  if (w >= 0) m *= 1.0f - 0.15f * (float)(w + 1);
        return m;
    }
    float effectJumpVelocityAdd() const {
        int j = jumpAmp.load();
        return (j >= 0) ? 0.1f * (float)(j + 1) : 0.0f;   // vanilla getJumpBoostPower()
    }
    float effectiveMoveSpeed(bool sprinting) const {
        float s = moveSpeed.load();
        if (!moveSpeedHasEffectMod.load()) s *= effectSpeedMul();
        if (sprinting) s *= 1.3f;
        return s;
    }
    void reset_movement_attributes() {
        moveSpeed = 0.1f;
        moveSpeedFromServer = false;
        moveSpeedHasEffectMod = false;
        speedAmp = -1;
        slowAmp = -1;
        hasteAmp = -1;
        miningFatigueAmp = -1;
        jumpAmp = -1;
    }
    struct PendingEquip {
        SlotItem main_hand{};
        SlotItem off_hand{};
        SlotItem armor[4]{};
        bool has_main = false;
        bool has_off = false;
        bool has_armor[4] = {false, false, false, false};
    };
    struct PickupAnim {
        int id = 0;
        bool is_xp = false;
        SlotItem item{};
        double start_x = 0.0, start_y = 0.0, start_z = 0.0;
        int collector_eid = 0;
        float age = 0.0f;
        float duration = 0.16f;
        float spin_off = 0.0f;
    };
    void clear_entities_state() {
        std::lock_guard<std::mutex> l(entitiesMtx);
        entities.clear();
        pickup_anims.clear();
        pending_entity_items.clear();
        pending_entity_equipment.clear();
    }
    void reset_for_server_switch() {
        {
            std::lock_guard<std::mutex> l(sync.m);
            sync.has_spawned = false;
        }
        {
            std::lock_guard<std::mutex> l(playQueueMtx);
            playQueue.clear();
        }
        clear_entities_state();
        if (world) world->clear();
        chunksLoaded = 0;
        reset_movement_attributes();
    }
    void send_config_client_setup() {
        Writer ci;
        ci.str("zh_cn"); ci.u8((uint8_t)std::clamp(view_distance.load(), 2, 32)); ci.varint(0); ci.u8(1); ci.u8(0x7F); ci.varint(1); ci.u8(0); ci.u8(1); ci.varint(0);
        send_packet(mc_proto::active().c2s_cfg_client_info, ci.b);
        Writer br; br.str("minecraft:brand"); br.str("vanilla");
        send_packet(mc_proto::active().c2s_cfg_custom_payload, br.b);
        flush_out();
    }
    std::atomic<float> health{20.f};
    std::atomic<int> food{20};
    std::atomic<float> xp_progress{0.f};
    std::atomic<int> xp_level{0};
    std::atomic<int> xp_total{0};
    std::atomic<bool> is_hardcore{false};
    std::atomic<int> entityId{0};
    std::mutex entitiesMtx;
    std::unordered_map<int, Entity> entities;
    std::vector<PickupAnim> pickup_anims;
    std::unordered_map<int, SlotItem> pending_entity_items;
    std::unordered_map<int, PendingEquip> pending_entity_equipment;
    std::atomic<int> server_held_slot{-1};
    std::atomic<uint32_t> server_held_slot_ver{0};
    std::mutex skinsMtx;
    std::unordered_map<std::string, PlayerSkinInfo> player_skins;
    std::atomic<int64_t> dayTime{1000};
    std::atomic<double> dayTimeExact{1000.0};
    std::atomic<float> dayTimeRate{1.0f};
    std::atomic<int> air_ticks{300};
    std::mutex biomeMtx;
    std::vector<std::string> biome_registry;
    std::atomic<uint32_t> biome_reg_ver{0};
    std::atomic<int> overworld_clock_id{0};
    std::atomic<bool> has_overworld_clock_id{false};
    bool has_time_sync = false;

    void tick_day_time() {
        if (state.load() != PLAY) return;
        float r = dayTimeRate.load();
        if (r == 0.0f) return;
        double nxt = dayTimeExact.load() + (double)r;
        dayTimeExact.store(nxt);
        dayTime.store((int64_t)std::floor(nxt));
    }

    static std::string base64_decode(const std::string& in) {
        static const int T[256] = {
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
            52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
            -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
            15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
            -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
            41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
        };
        std::string out;
        int val = 0, valb = -8;
        for (unsigned char c : in) {
            int d = T[c];
            if (d == -1) continue;
            val = (val << 6) + d;
            valb += 6;
            if (valb >= 0) {
                out.push_back((char)((val >> valb) & 0xFF));
                valb -= 8;
            }
        }
        return out;
    }

    static bool parse_skin_property(const std::string& b64, PlayerSkinInfo& out) {
        std::string json = base64_decode(b64);
        if (json.empty()) return false;
        size_t skin_pos = json.find("\"SKIN\"");
        if (skin_pos == std::string::npos) return false;
        size_t url_key = json.find("\"url\"", skin_pos);
        if (url_key == std::string::npos) return false;
        size_t colon = json.find(':', url_key + 5);
        if (colon == std::string::npos) return false;
        size_t q1 = json.find('"', colon + 1);
        if (q1 == std::string::npos) return false;
        size_t p = q1;
        std::string url = parse_json_str_at(json, p);
        if (url.empty()) return false;
        if (url.rfind("http://textures.minecraft.net/", 0) == 0) {
            url.replace(0, 7, "https://");
        }
        out.url = url;
        size_t cape_pos = json.find("\"CAPE\"", skin_pos);
        size_t search_end = (cape_pos != std::string::npos) ? cape_pos : json.size();
        size_t slim_pos = json.find("\"slim\"", skin_pos);
        out.is_slim = (slim_pos != std::string::npos && slim_pos < search_end);
        return true;
    }
    std::atomic<int> chunksLoaded{0};
    struct BreakFx { int x, y, z; uint16_t st; };
    struct LevelFx { int event_id, x, y, z, data; };
    std::mutex fxMtx;
    std::vector<BreakFx> breakFx;
    std::vector<LevelFx> levelFx;
    void push_break_fx(int x, int y, int z, uint16_t st) { std::lock_guard<std::mutex> l(fxMtx); if (breakFx.size() < 256) breakFx.push_back({x, y, z, st}); }
    void push_level_fx(int ev, int x, int y, int z, int data) { std::lock_guard<std::mutex> l(fxMtx); if (levelFx.size() < 128) levelFx.push_back({ev, x, y, z, data}); }
    std::atomic<int> packetsIn{0};
    std::string host, user;
    uint16_t port = 25565;
    int protocol_override = 0; // 0 = auto-detect, else 776 / 777 / 778
    std::string dimension = "minecraft:overworld";
    std::atomic<int> dimension_kind{0}; // 0=overworld, 1=the_nether, 2=the_end

    NetClient(World* w) : world(w) {}
    ~NetClient() { disconnect(); }

    void set_status(const std::string& s) { std::lock_guard<std::mutex> l(statusMtx); status = s; }
    std::string get_status() { std::lock_guard<std::mutex> l(statusMtx); return status; }
    void add_chat(const std::string& s, bool is_system = true) {
        log_debug("[CHAT] " + s);
        std::lock_guard<std::mutex> l(chatMtx);
        chat.push_back({s, monotonic_now_sec(), is_system});
        if (chat.size() > 200) chat.pop_front();
    }

    struct BossBarInfo {
        std::string title;
        float health = 1.0f;
        int color = 0;
        int divisions = 0;
        uint8_t flags = 0;
    };
    std::mutex overlayMtx;
    std::string action_bar_text;
    float action_bar_timer = 0.0f;
    std::string title_text;
    std::string subtitle_text;
    float title_timer = 0.0f;
    int title_fade_in = 10;
    int title_stay = 70;
    int title_fade_out = 20;
    std::map<std::string, BossBarInfo> boss_bars;
    std::string tab_header;
    std::string tab_footer;
    std::string death_cause;

    std::string get_death_cause() {
        std::lock_guard<std::mutex> l(overlayMtx);
        return death_cause;
    }
    void clear_death_cause() {
        std::lock_guard<std::mutex> l(overlayMtx);
        death_cause.clear();
    }

    static float wrap_deg(float a) {
        while (a > 180.0f) a -= 360.0f;
        while (a < -180.0f) a += 360.0f;
        return a;
    }

    static void init_entity_dimensions(Entity& e) {
        int t = e.type;
        e.is_player = (t == 156);
        e.is_item = (t == 71);
        e.is_projectile = false;
        e.width = 0.6f;
        e.height = 1.8f;
        switch (t) {
            // Projectiles
            case 6:   // arrow
            case 123: // spectral_arrow
            case 136: // trident
                e.is_projectile = true; e.width = 0.5f; e.height = 0.5f; break;
            case 39:  // egg
            case 48:  // experience_bottle
            case 44:  // ender_pearl
            case 120: // snowball
            case 79:  // llama_spit
            case 113: // shulker_bullet
                e.is_projectile = true; e.width = 0.25f; e.height = 0.25f; break;
            case 118: // small_fireball
            case 148: // wither_skull
            case 144: // wind_charge
            case 18:  // breeze_wind_charge
                e.is_projectile = true; e.width = 0.3125f; e.height = 0.3125f; break;
            case 52:  // fireball
            case 37:  // dragon_fireball
                e.is_projectile = true; e.width = 1.0f; e.height = 1.0f; break;
            // Skeletons & Tall Humanoids
            case 115: // skeleton
            case 128: // stray
            case 16:  // bogged
            case 97:  // parched
                e.width = 0.6f; e.height = 1.99f; break;
            case 147: // wither_skeleton
                e.width = 0.7f; e.height = 2.4f; break;
            case 151: // zombie
            case 67:  // husk
            case 38:  // drowned
            case 154: // zombie_villager
            case 101: // piglin
            case 102: // piglin_brute
            case 155: // zombified_piglin
            case 140: // villager
            case 142: // wandering_trader
            case 103: // pillager
            case 141: // vindicator
            case 46:  // evoker
            case 68:  // illusioner
            case 145: // witch
                e.width = 0.6f; e.height = 1.95f; break;
            case 32:  // creeper
                e.width = 0.6f; e.height = 1.7f; break;
            case 124: // spider
                e.width = 1.4f; e.height = 0.9f; break;
            case 22:  // cave_spider
                e.width = 0.7f; e.height = 0.5f; break;
            case 41:  // enderman
                e.width = 0.6f; e.height = 2.9f; break;
            case 70:  // iron_golem
                e.width = 1.4f; e.height = 2.7f; break;
            case 143: // warden
                e.width = 0.9f; e.height = 2.9f; break;
            case 30:  // cow
            case 86:  // mooshroom
                e.width = 0.9f; e.height = 1.4f; break;
            case 100: // pig
                e.width = 0.9f; e.height = 0.9f; break;
            case 111: // sheep
                e.width = 0.9f; e.height = 1.3f; break;
            case 26:  // chicken
                e.width = 0.4f; e.height = 0.7f; break;
            case 149: // wolf
                e.width = 0.6f; e.height = 0.85f; break;
            case 21:  // cat
            case 91:  // ocelot
            case 54:  // fox
                e.width = 0.6f; e.height = 0.7f; break;
            case 66:  // horse
            case 36:  // donkey
            case 87:  // mule
            case 116: // skeleton_horse
            case 152: // zombie_horse
                e.width = 1.3964844f; e.height = 1.6f; break;
            case 117: // slime
            case 80:  // magma_cube
            case 112: // shulker
                e.width = 1.0f; e.height = 1.0f; break;
            case 14:  // blaze
                e.width = 0.6f; e.height = 1.8f; break;
            case 57:  // ghast
                e.width = 4.0f; e.height = 4.0f; break;
            case 99:  // phantom
                e.width = 0.9f; e.height = 0.5f; break;
            case 114: // silverfish
            case 42:  // endermite
                e.width = 0.4f; e.height = 0.3f; break;
            case 43:  // ender_dragon
                e.width = 8.0f; e.height = 4.5f; break;
            case 45:  // end_crystal
                e.width = 2.0f; e.height = 2.0f; break;
            case 71:  // item
                e.width = 0.25f; e.height = 0.25f; break;
            case 156: // player
                e.width = 0.6f; e.height = 1.8f; break;
            default: break;
        }
        if (e.is_player) {
            e.est_cadence = 0.100;
            e.recent_max_iv = 0.100;
            e.render_delay = 0.130;
        } else {
            e.est_cadence = 0.150;
            e.recent_max_iv = 0.150;
            e.render_delay = 0.180;
        }
    }

    void skip_particle_options(Reader& r) {
        int pt = r.varint();
        if (!r.ok) return;
        switch (pt) {
            case 1:   // block
            case 2:   // block_marker
            case 36:  // falling_dust
            case 118: // dust_pillar
            case 122: // block_crumble
            case 112: // shriek
                r.varint();
                break;
            case 21:  // dust
                r.i32(); r.f32();
                break;
            case 22:  // dust_color_transition
                r.i32(); r.i32(); r.f32();
                break;
            case 28:  // entity_effect
            case 43:  // tinted_leaves
            case 49:  // flash
                r.i32();
                break;
            case 23:  // effect
            case 53:  // instant_effect
                r.i32(); r.f32();
                break;
            case 15:  // dragon_breath
            case 45:  // sculk_charge
                r.f32();
                break;
            case 54:  // item
                (void)read_item_stack(r);
                break;
            case 55: { // vibration
                int ps = r.varint();
                if (ps == 0) r.u64();
                else if (ps == 1) { r.varint(); r.f32(); }
                r.varint();
                break;
            }
            case 56:  // trail
                r.f64(); r.f64(); r.f64(); r.i32(); r.varint();
                break;
            default:
                break;
        }
    }

    static double apply_vec_delta(double base, int16_t d) {
        if (d == 0) return base;
        int64_t enc = (int64_t)std::llround(base * 4096.0);
        return (double)(enc + (int64_t)d) / 4096.0;
    }

    static void push_entity_snapshot(Entity& ent, double arr_t, bool teleport_snap) {
        if (teleport_snap) {
            ent.snaps.clear();
            ent.snaps.push_back({arr_t, ent.x, ent.y, ent.z, ent.yaw, ent.pitch});
            ent.last_pos_arr_t = -1.0;
            ent.tick_prev_x = ent.tick_x = ent.render_x = ent.x;
            ent.tick_prev_y = ent.tick_y = ent.render_y = ent.y;
            ent.tick_prev_z = ent.tick_z = ent.render_z = ent.z;
            ent.tick_prev_yaw = ent.tick_yaw = ent.render_yaw = ent.yaw;
            ent.tick_prev_pitch = ent.tick_pitch = ent.render_pitch = ent.pitch;
            ent.tick_prev_head_yaw = ent.tick_head_yaw = ent.render_head_yaw = ent.head_yaw;
            ent.tick_prev_body_yaw = ent.tick_body_yaw = ent.body_yaw = ent.yaw;
            ent.lerp_steps = 0;
            ent.render_inited = true;
            return;
        }

        double d2_last = 1.0;
        if (!ent.snaps.empty()) {
            const auto& back = ent.snaps.back();
            double dx = ent.x - back.x, dy = ent.y - back.y, dz = ent.z - back.z;
            d2_last = dx * dx + dy * dy + dz * dz;
            if (d2_last < 1e-10) {
                ent.snaps.back().yaw = ent.yaw;
                ent.snaps.back().pitch = ent.pitch;
                return;
            }
        }

        double nominal = ent.is_player ? 0.065 : 0.085;
        double ticks_per_cadence = ent.is_player ? 2.0 : 3.0;
        if (ent.snaps.empty() || ent.last_pos_arr_t < 0.0 || (arr_t - ent.last_pos_arr_t) > 0.40) {
            double t0 = arr_t - ent.est_cadence;
            if (!ent.snaps.empty() && t0 < ent.snaps.back().t) t0 = ent.snaps.back().t;
            ent.snaps.clear();
            ent.snaps.push_back({t0, ent.render_x, ent.render_y, ent.render_z, ent.render_yaw, ent.render_pitch});
            ent.snaps.push_back({arr_t, ent.x, ent.y, ent.z, ent.yaw, ent.pitch});
        } else if ((arr_t - ent.last_pos_arr_t) < 0.012 && d2_last < 0.04) {
            ent.snaps.back().x = ent.x;
            ent.snaps.back().y = ent.y;
            ent.snaps.back().z = ent.z;
            ent.snaps.back().yaw = ent.yaw;
            ent.snaps.back().pitch = ent.pitch;
        } else {
            double arr_dt = arr_t - ent.last_pos_arr_t;
            if (arr_dt > 0.04 && arr_dt < 0.35) {
                if (arr_dt > ent.recent_max_iv) ent.recent_max_iv = ent.recent_max_iv * 0.35 + arr_dt * 0.65;
                else ent.recent_max_iv = ent.recent_max_iv * 0.96 + arr_dt * 0.04;
                if (arr_dt >= nominal * 0.82) ent.est_cadence = ent.est_cadence * 0.85 + arr_dt * 0.15;
            }
            double tick_dur = std::max(0.035, ent.est_cadence / ticks_per_cadence);
            double seg_dt;
            if (std::fabs(arr_dt - ent.est_cadence) <= 0.038) {
                seg_dt = ent.est_cadence;
            } else {
                int k = std::max(1, (int)std::llround(arr_dt / tick_dur));
                double q_dt = (double)k * tick_dur;
                seg_dt = (std::fabs(arr_dt - q_dt) <= 0.024) ? q_dt : std::max(0.030, arr_dt);
            }
            double snap_t = ent.snaps.back().t + seg_dt;
            double phase_err = arr_t - snap_t;
            snap_t += std::clamp(phase_err * 0.10, -0.008, 0.008);
            if (snap_t <= ent.snaps.back().t + 0.025) snap_t = ent.snaps.back().t + 0.025;

            double late = std::fabs(arr_t - snap_t);
            if (late > ent.peak_jitter) ent.peak_jitter = ent.peak_jitter * 0.4 + late * 0.6;
            else ent.peak_jitter = ent.peak_jitter * 0.96 + late * 0.04;

            ent.snaps.push_back({snap_t, ent.x, ent.y, ent.z, ent.yaw, ent.pitch});
            while (ent.snaps.size() > 14) ent.snaps.pop_front();
        }
        ent.last_pos_arr_t = arr_t;
    }

    template <typename IsSolidFn>
    void tick_entities(IsSolidFn&& is_solid) {
        const float rad_to_deg = 180.0f / 3.14159265f;
        std::lock_guard<std::mutex> l(entitiesMtx);
        for (auto& kv : entities) {
            Entity& e = kv.second;
            if (e.is_projectile) {
                e.tick_prev_x = e.tick_x;
                e.tick_prev_y = e.tick_y;
                e.tick_prev_z = e.tick_z;
                e.tick_prev_yaw = e.tick_yaw;
                e.tick_prev_pitch = e.tick_pitch;
                e.tick_prev_head_yaw = e.tick_head_yaw;
                e.tick_prev_body_yaw = e.tick_body_yaw;
                e.prev_limb_swing = e.limb_swing;
                e.prev_limb_swing_amount = e.limb_swing_amount;

                if (!e.in_ground) {
                    double vx = e.mvx, vy = e.mvy, vz = e.mvz;
                    bool hit_blk = false;
                    if (vx * vx + vy * vy + vz * vz > 1e-8) {
                        const int SUB = 4;
                        double cx = e.tick_x, cy = e.tick_y, cz = e.tick_z;
                        for (int s = 1; s <= SUB; s++) {
                            double nx = e.tick_x + vx * ((double)s / (double)SUB);
                            double ny = e.tick_y + vy * ((double)s / (double)SUB);
                            double nz = e.tick_z + vz * ((double)s / (double)SUB);
                            if (is_solid((int)std::floor(nx), (int)std::floor(ny), (int)std::floor(nz))) {
                                hit_blk = true;
                                e.tick_x = cx;
                                e.tick_y = cy;
                                e.tick_z = cz;
                                break;
                            }
                            cx = nx; cy = ny; cz = nz;
                        }
                        if (!hit_blk) {
                            e.tick_x += vx;
                            e.tick_y += vy;
                            e.tick_z += vz;
                        }
                    }
                    if (hit_blk) {
                        e.in_ground = true;
                        e.mvx = e.mvy = e.mvz = 0.0;
                    } else {
                        e.x = e.tick_x; e.y = e.tick_y; e.z = e.tick_z;
                        bool is_arrow_type = (e.type == 6 || e.type == 123 || e.type == 136);
                        bool is_throwable = (e.type == 39 || e.type == 48 || e.type == 44 || e.type == 120);
                        if (is_arrow_type) {
                            e.mvx *= 0.99; e.mvy *= 0.99; e.mvz *= 0.99;
                            e.mvy -= 0.05;
                        } else if (is_throwable) {
                            e.mvx *= 0.99; e.mvy *= 0.99; e.mvz *= 0.99;
                            e.mvy -= 0.03;
                        }
                        double spd_sq = e.mvx * e.mvx + e.mvy * e.mvy + e.mvz * e.mvz;
                        if (spd_sq > 1e-8) {
                            double h = std::hypot(e.mvx, e.mvz);
                            float nyaw = (float)(std::atan2(e.mvx, e.mvz) * (double)rad_to_deg);
                            float npitch = (float)(std::atan2(e.mvy, h) * (double)rad_to_deg);
                            e.tick_yaw = wrap_deg(e.tick_yaw + wrap_deg(nyaw - e.tick_yaw));
                            e.tick_pitch = npitch;
                            e.yaw = e.tick_yaw;
                            e.pitch = e.tick_pitch;
                        }
                    }
                } else if (e.lerp_steps > 0) {
                    double f = 1.0 / (double)e.lerp_steps;
                    e.tick_x += (e.x - e.tick_x) * f;
                    e.tick_y += (e.y - e.tick_y) * f;
                    e.tick_z += (e.z - e.tick_z) * f;
                    e.lerp_steps--;
                }
            } else if (e.is_item) {
                // Vanilla 26.2 ItemEntity.tick(): gravity -0.04, axis-separated solid collision (hw=0.125, h=0.25),
                // air drag 0.98, ground friction 0.6*0.98=0.588, gentle bounce & smooth server reconciliation.
                e.tick_prev_x = e.tick_x;
                e.tick_prev_y = e.tick_y;
                e.tick_prev_z = e.tick_z;
                e.tick_prev_yaw = e.tick_yaw;
                e.tick_prev_pitch = e.tick_pitch;
                e.tick_prev_head_yaw = e.tick_head_yaw;
                e.tick_prev_body_yaw = e.tick_body_yaw;
                e.prev_limb_swing = e.limb_swing;
                e.prev_limb_swing_amount = e.limb_swing_amount;

                constexpr double hw = 0.125;
                constexpr double ih = 0.25;
                auto box_solid = [&](double cx, double cy, double cz) -> bool {
                    int x0 = (int)std::floor(cx - hw), x1 = (int)std::floor(cx + hw);
                    int y0 = (int)std::floor(cy),      y1 = (int)std::floor(cy + ih);
                    int z0 = (int)std::floor(cz - hw), z1 = (int)std::floor(cz + hw);
                    for (int bx = x0; bx <= x1; bx++)
                        for (int by = y0; by <= y1; by++)
                            for (int bz = z0; bz <= z1; bz++)
                                if (is_solid(bx, by, bz)) return true;
                    return false;
                };

                e.mvy -= 0.04;
                bool on_ground = false;

                // Y axis first
                double ny = e.tick_y + e.mvy;
                if (e.mvy < 0.0 && box_solid(e.tick_x, ny, e.tick_z)) {
                    int hit_by = (int)std::floor(ny);
                    e.tick_y = (double)(hit_by + 1);
                    e.mvy = 0.0;
                    on_ground = true;
                } else if (e.mvy > 0.0 && box_solid(e.tick_x, ny, e.tick_z)) {
                    int hit_by = (int)std::floor(ny + ih);
                    e.tick_y = (double)hit_by - ih - 1e-4;
                    e.mvy = 0.0;
                } else {
                    e.tick_y = ny;
                }

                // X axis
                if (std::abs(e.mvx) > 1e-7) {
                    double nx = e.tick_x + e.mvx;
                    if (box_solid(nx, e.tick_y + 0.01, e.tick_z) && !box_solid(e.tick_x, e.tick_y + 0.01, e.tick_z)) {
                        e.mvx = 0.0;
                    } else {
                        e.tick_x = nx;
                    }
                }
                // Z axis
                if (std::abs(e.mvz) > 1e-7) {
                    double nz = e.tick_z + e.mvz;
                    if (box_solid(e.tick_x, e.tick_y + 0.01, nz) && !box_solid(e.tick_x, e.tick_y + 0.01, e.tick_z)) {
                        e.mvz = 0.0;
                    } else {
                        e.tick_z = nz;
                    }
                }

                double drag = on_ground ? 0.588 : 0.98;
                e.mvx *= drag;
                e.mvy *= 0.98;
                e.mvz *= drag;
                if (on_ground && e.mvy < 0.0) e.mvy *= -0.5;
                e.in_ground = on_ground;

                // Smooth server reconciliation
                if (e.lerp_steps > 0) {
                    double f = 1.0 / (double)e.lerp_steps;
                    e.tick_x += (e.x - e.tick_x) * f;
                    e.tick_y += (e.y - e.tick_y) * f;
                    e.tick_z += (e.z - e.tick_z) * f;
                    e.lerp_steps--;
                }
            }

            bool aiming = (((e.living_flags & 1) != 0) || ((e.mob_flags & 4) != 0));
            if (aiming) {
                e.bow_draw_time = std::min(1.0f, e.bow_draw_time + 0.05f);
            } else {
                e.bow_draw_time = std::max(0.0f, e.bow_draw_time - 0.15f);
            }
            if (e.death_time > 0.0f) {
                e.death_time = std::min(1.0f, e.death_time + 0.05f);
            }
        }
    }

    void interpolate_entities(float partial_tick, float dt, double now_t = -1.0) {
        dt = std::clamp(dt, 0.0f, 0.1f);
        float a = std::clamp(partial_tick, 0.0f, 1.0f);
        if (now_t < 0.0) now_t = monotonic_now_sec();
        std::lock_guard<std::mutex> l(entitiesMtx);
        for (auto& kv : entities) {
            Entity& e = kv.second;
            e.age += dt;
            if (!e.render_inited) {
                e.tick_prev_x = e.tick_x = e.render_x = e.x;
                e.tick_prev_y = e.tick_y = e.render_y = e.y;
                e.tick_prev_z = e.tick_z = e.render_z = e.z;
                e.tick_prev_yaw = e.tick_yaw = e.render_yaw = e.yaw;
                e.tick_prev_pitch = e.tick_pitch = e.render_pitch = e.pitch;
                e.tick_prev_head_yaw = e.tick_head_yaw = e.render_head_yaw = e.head_yaw;
                e.tick_prev_body_yaw = e.tick_body_yaw = e.body_yaw = e.yaw;
                e.render_inited = true;
            }
            if (e.is_projectile || e.is_item) {
                e.render_x = e.tick_prev_x + (e.tick_x - e.tick_prev_x) * (double)a;
                e.render_y = e.tick_prev_y + (e.tick_y - e.tick_prev_y) * (double)a;
                e.render_z = e.tick_prev_z + (e.tick_z - e.tick_prev_z) * (double)a;
                e.render_yaw = wrap_deg(e.tick_prev_yaw + wrap_deg(e.tick_yaw - e.tick_prev_yaw) * a);
                e.render_pitch = e.tick_prev_pitch + (e.tick_pitch - e.tick_prev_pitch) * a;
                e.render_head_yaw = wrap_deg(e.tick_prev_head_yaw + wrap_deg(e.tick_head_yaw - e.tick_prev_head_yaw) * a);
                e.body_yaw = wrap_deg(e.tick_prev_body_yaw + wrap_deg(e.tick_body_yaw - e.tick_prev_body_yaw) * a);
                e.render_limb_swing = e.prev_limb_swing + (e.limb_swing - e.prev_limb_swing) * a;
                e.render_limb_swing_amount = e.prev_limb_swing_amount + (e.limb_swing_amount - e.prev_limb_swing_amount) * a;
            } else {
                double prev_rx = e.render_x;
                double prev_rz = e.render_z;

                double nominal = e.is_player ? 0.065 : 0.085;
                double target_delay = std::clamp(
                    e.recent_max_iv + std::max(0.015, e.peak_jitter * 1.2 + 0.008),
                    nominal + 0.015, 0.160);
                double delay_rate = (target_delay > e.render_delay) ? 10.0 : 2.5;
                e.render_delay += (target_delay - e.render_delay) * std::min(1.0, (double)dt * delay_rate);

                double rt = now_t - e.render_delay;
                while (e.snaps.size() > 2 && e.snaps[1].t < rt) {
                    e.snaps.pop_front();
                }

                float target_yaw = e.yaw;
                float target_pitch = e.pitch;
                if (e.snaps.empty()) {
                    e.render_x = e.x;
                    e.render_y = e.y;
                    e.render_z = e.z;
                } else if (rt <= e.snaps.front().t) {
                    const auto& s0 = e.snaps.front();
                    e.render_x = s0.x;
                    e.render_y = s0.y;
                    e.render_z = s0.z;
                    target_yaw = s0.yaw;
                    target_pitch = s0.pitch;
                } else if (rt >= e.snaps.back().t) {
                    const auto& s1 = e.snaps.back();
                    e.render_x = s1.x;
                    e.render_y = s1.y;
                    e.render_z = s1.z;
                    target_yaw = e.yaw;
                    target_pitch = e.pitch;
                } else {
                    for (size_t i = 0; i + 1 < e.snaps.size(); i++) {
                        const auto& s0 = e.snaps[i];
                        const auto& s1 = e.snaps[i + 1];
                        if (s0.t <= rt && rt <= s1.t) {
                            double f = (rt - s0.t) / std::max(s1.t - s0.t, 1e-6);
                            e.render_x = s0.x + (s1.x - s0.x) * f;
                            e.render_y = s0.y + (s1.y - s0.y) * f;
                            e.render_z = s0.z + (s1.z - s0.z) * f;
                            target_yaw = wrap_deg(s0.yaw + wrap_deg(s1.yaw - s0.yaw) * (float)f);
                            target_pitch = s0.pitch + (s1.pitch - s0.pitch) * (float)f;
                            break;
                        }
                    }
                }

                float rot_a = 1.0f - std::exp(-dt * 22.0f);
                float head_a = 1.0f - std::exp(-dt * 18.0f);
                e.render_yaw = wrap_deg(e.render_yaw + wrap_deg(target_yaw - e.render_yaw) * rot_a);
                e.render_pitch += (target_pitch - e.render_pitch) * rot_a;
                e.render_head_yaw = wrap_deg(e.render_head_yaw + wrap_deg(e.head_yaw - e.render_head_yaw) * head_a);

                if (dt > 1e-5f) {
                    double dx = e.render_x - prev_rx;
                    double dz = e.render_z - prev_rz;
                    double tick_scale = (double)dt * 20.0;
                    double dist_h = std::hypot(dx, dz);
                    double bpt = dist_h / std::max(tick_scale, 1e-4);
                    if (dist_h > 3.0) bpt = 0.0;

                    float target_body = e.body_yaw;
                    if (bpt > 0.035) {
                        float move_yaw = (float)(std::atan2(-dx, dz) * (180.0 / 3.14159265358979323846));
                        float diff = wrap_deg(move_yaw - e.render_yaw);
                        target_body = (std::fabs(diff) > 95.0f) ? wrap_deg(move_yaw + 180.0f) : move_yaw;
                    } else if (e.swing_progress > 0.0f) {
                        target_body = e.render_yaw;
                    }
                    float body_a = 1.0f - std::pow(0.7f, (float)tick_scale);
                    e.body_yaw = wrap_deg(e.body_yaw + wrap_deg(target_body - e.body_yaw) * body_a);
                    float head_rel = wrap_deg(e.render_head_yaw - e.body_yaw);
                    if (head_rel > 50.0f) e.body_yaw = wrap_deg(e.render_head_yaw - 50.0f);
                    else if (head_rel < -50.0f) e.body_yaw = wrap_deg(e.render_head_yaw + 50.0f);

                    float target_amp = std::min(1.0f, (float)(bpt * 4.0));
                    float amp_a = 1.0f - std::pow(0.6f, (float)tick_scale);
                    e.limb_swing_amount += (target_amp - e.limb_swing_amount) * amp_a;
                    e.limb_swing += e.limb_swing_amount * (float)tick_scale;
                    e.render_limb_swing_amount = std::min(1.0f, e.limb_swing_amount);
                    e.render_limb_swing = e.limb_swing;
                }
            }
            if (e.swing_progress > 0.0f) e.swing_progress = std::max(0.0f, e.swing_progress - dt * 3.5f);
            if (e.hurt_time > 0.0f) e.hurt_time = std::max(0.0f, e.hurt_time - dt);
        }
        for (size_t i = 0; i < pickup_anims.size();) {
            pickup_anims[i].age += dt;
            if (pickup_anims[i].age >= pickup_anims[i].duration) {
                pickup_anims[i] = pickup_anims.back();
                pickup_anims.pop_back();
            } else {
                i++;
            }
        }
    }

    void connect_to(const std::string& h, uint16_t p, const std::string& name) {
        disconnect();
        reset_movement_attributes();
        {
            std::lock_guard<std::mutex> l(sync.m);
            sync.has_spawned = false;
        }
        {
            std::lock_guard<std::mutex> l(playQueueMtx);
            playQueue.clear();
        }
        host = h; port = p; user = name;
        {
            std::lock_guard<std::mutex> l(entitiesMtx);
            entities.clear();
        }
        running = true;
        state = CONNECTING;
        worker = std::thread([this] { run(); });
    }

    void disconnect() {
        running = false;
        {
            std::lock_guard<std::mutex> l(sync.m);
            sync.has_spawned = false;
        }
        {
            std::lock_guard<std::mutex> l(playQueueMtx);
            playQueue.clear();
        }
        {
            std::lock_guard<std::mutex> l(entitiesMtx);
            entities.clear();
        }
        {
            std::lock_guard<std::mutex> l(overlayMtx);
            action_bar_text.clear();
            action_bar_timer = 0.0f;
            title_text.clear();
            subtitle_text.clear();
            title_timer = 0.0f;
            title_fade_in = 10;
            title_stay = 70;
            title_fade_out = 20;
            boss_bars.clear();
            tab_header.clear();
            tab_footer.clear();
            death_cause.clear();
        }
        is_hardcore.store(false);
        xp_total.store(0);
        {
            std::lock_guard<std::mutex> l(sendMtx);
            outBuf.clear();
            if (sock != mc_plat::INVALID_SOCK) { mc_plat::shutdown_socket(sock); }
        }
        if (worker.joinable() && std::this_thread::get_id() != worker.get_id()) worker.join();
        {
            std::lock_guard<std::mutex> l(sendMtx);
            outBuf.clear();
            if (sock != mc_plat::INVALID_SOCK) { mc_plat::close_socket(sock); sock = mc_plat::INVALID_SOCK; }
            free_crypto();
        }
        if (state != DISCONNECTED) state = IDLE;
    }

    void drain_play_packets(const std::function<void(const TeleportData&)>& on_teleport,
                            const std::function<void(double, double, double, bool)>& on_velocity) {
        std::deque<QueuedPacket> batch;
        {
            std::lock_guard<std::mutex> l(playQueueMtx);
            if (playQueue.empty()) return;
            batch.swap(playQueue);
        }
        for (const auto& pkt : batch) {
            Reader r(pkt.data.data(), pkt.data.size());
            on_play(pkt.id, r, pkt.recv_t, on_teleport, on_velocity);
        }
        flush_out();
    }

    bool playing() const { return state == PLAY; }
    std::atomic<int> view_distance{8};

    // ---- serverbound play packets (thread-safe)
    void send_play(int id, const Writer& w) { send_packet(id, w.b); }
    void send_client_information(int dist) {
        int clamped = std::clamp(dist, 2, 32);
        view_distance.store(clamped);
        if (state == PLAY) {
            Writer ci;
            ci.str("zh_cn"); ci.u8((uint8_t)clamped); ci.varint(0); ci.u8(1); ci.u8(0x7F); ci.varint(1); ci.u8(0); ci.u8(1); ci.varint(0);
            send_play(mc_proto::active().c2s_play_client_info, ci);
        }
    }

    void send_move(double x, double y, double z, float yaw, float pitch, bool onGround, bool hcol) {
        if (state != PLAY) return;
        {
            std::lock_guard<std::mutex> l(sync.m);
            sync.cur_x = x; sync.cur_y = y; sync.cur_z = z;
            sync.cur_yaw = yaw; sync.cur_pitch = pitch;
        }
        log_debug("[SEND_MOVE] pos=(" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) +
                  ") yaw=" + std::to_string(yaw) + " pitch=" + std::to_string(pitch) + " ground=" + std::to_string(onGround));
        Writer w; w.f64(x); w.f64(y); w.f64(z); w.f32(yaw); w.f32(pitch); w.u8((onGround ? 1 : 0) | (hcol ? 2 : 0));
        send_play(mc_proto::active().c2s_play_move_pos_rot, w);
    }
    void send_tick_end() { if (state == PLAY) { Writer w; send_play(mc_proto::active().c2s_play_client_tick_end, w); } }

    void send_teleport_ack(int tid, double x, double y, double z, float yaw, float pitch) {
        if (state != PLAY) return;
        { Writer w; w.varint(tid); send_packet(mc_proto::active().c2s_play_accept_tp, w.b); }
        Writer mw;
        mw.f64(x); mw.f64(y); mw.f64(z);
        mw.f32(yaw); mw.f32(pitch);
        mw.u8(0);   // onGround=false, horizontalCollision=false (vanilla echo)
        send_play(mc_proto::active().c2s_play_move_pos_rot, mw);
        log_debug("[SEND_ACCEPT] tid=" + std::to_string(tid));
        log_debug("[SEND_TELEPORT_CONFIRM] pos=(" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) + ")");
        flush_out();   // accept + echo must leave immediately, in that order
    }

    void send_move_ex(double x, double y, double z, float yaw, float pitch, bool onGround, bool hcol, bool hasPos, bool hasRot) {
        if (state != PLAY) return;
        {
            std::lock_guard<std::mutex> l(sync.m);
            if (hasPos) { sync.cur_x = x; sync.cur_y = y; sync.cur_z = z; }
            if (hasRot) { sync.cur_yaw = yaw; sync.cur_pitch = pitch; }
        }
        Writer w;
        uint8_t fl = (onGround ? 1 : 0) | (hcol ? 2 : 0);
        int id;
        if (hasPos && hasRot) { w.f64(x); w.f64(y); w.f64(z); w.f32(yaw); w.f32(pitch); id = mc_proto::active().c2s_play_move_pos_rot; }
        else if (hasPos)      { w.f64(x); w.f64(y); w.f64(z); id = mc_proto::active().c2s_play_move_pos; }
        else if (hasRot)      { w.f32(yaw); w.f32(pitch); id = mc_proto::active().c2s_play_move_rot; }
        else                  { id = mc_proto::active().c2s_play_move_status; }
        w.u8(fl);
        send_play(id, w);
        log_debug("[SEND_MOVE_EX] id=" + std::to_string(id) + " pos=(" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) +
                  ") yaw=" + std::to_string(yaw) + " pitch=" + std::to_string(pitch) + " ground=" + std::to_string(onGround));
    }
    // ServerboundPlayerInput: 1 fwd, 2 back, 4 left, 8 right, 16 jump, 32 shift, 64 sprint
    void send_input(uint8_t flags) { if (state != PLAY) return; Writer w; w.u8(flags); send_play(mc_proto::active().c2s_play_player_input, w); }
    // ServerboundPlayerCommand: 1 start sprinting, 2 stop sprinting
    void send_player_command(int action) { if (state != PLAY) return; Writer w; w.varint(entityId); w.varint(action); w.varint(0); send_play(mc_proto::active().c2s_play_player_cmd, w); }
    void send_abilities(bool flying) { if (state != PLAY) return; Writer w; w.u8(flying ? 2 : 0); send_play(mc_proto::active().c2s_play_abilities, w); }
    void send_chat(const std::string& msg) {
        if (state != PLAY || msg.empty()) return;
        Writer w;
        if (msg[0] == '/') {
            w.str(msg.substr(1));
            send_play(mc_proto::active().c2s_play_chat_cmd, w);
        } else {
            w.str(msg);
            w.u64((uint64_t)time(nullptr) * 1000); w.u64(0);
            w.u8(0);          // no signature
            w.varint(0);      // last seen offset
            w.u8(0); w.u8(0); w.u8(0);   // acknowledged bitset (20 bits)
            send_play(mc_proto::active().c2s_play_chat_msg, w);
        }
    }
    int send_command_suggestion(const std::string& cmd) {
        if (state != PLAY) return -1;
        int id = 0;
        {
            std::lock_guard<std::mutex> l(suggestMtx);
            id = ++suggest_next_id;
            suggest_query = cmd;
            suggest_id_to_query[id] = cmd;
            if (suggest_id_to_query.size() > 64) {
                auto it = suggest_id_to_query.begin();
                suggest_id_to_query.erase(it);
            }
        }
        Writer w;
        w.varint(id);
        w.str(cmd);
        send_play(mc_proto::active().c2s_play_cmd_suggest, w);
        return id;
    }
    void send_swing() {
        if (state != PLAY) return;
        Writer w;
        if (!mc_proto::active().c2s_punch_is_zero_bytes) w.varint(0);
        send_play(mc_proto::active().c2s_play_swing, w);
    }
    void send_block_action(int action, int x, int y, int z, int face) {
        if (state != PLAY) return;
        Writer w; w.varint(action); w.u64(pack_pos(x, y, z)); w.u8((uint8_t)face); w.varint(++sequence);
        send_play(mc_proto::active().c2s_play_action, w);
    }
    void send_place(int x, int y, int z, int face, float cx, float cy, float cz, int hand = 0) {
        if (state != PLAY) return;
        Writer w; w.varint(hand); w.u64(pack_pos(x, y, z)); w.varint(face);
        w.f32(cx); w.f32(cy); w.f32(cz); w.u8(0); w.u8(0); w.varint(++sequence);
        send_play(mc_proto::active().c2s_play_use_item_on, w);
    }
    void send_use_item(int hand = 0, float y_rot = 0.0f, float x_rot = 0.0f) {
        if (state != PLAY) return;
        Writer w;
        w.varint(hand);          // 0 = MAIN_HAND, 1 = OFF_HAND
        w.varint(++sequence);    // sequence ID
        w.f32(y_rot);            // yRot (yaw in degrees)
        w.f32(x_rot);            // xRot (pitch in degrees)
        send_play(mc_proto::active().c2s_play_use_item, w);
    }
    void send_held_slot(int slot) { if (state != PLAY) return; Writer w; w.u16((uint16_t)slot); send_play(mc_proto::active().c2s_play_set_carried, w); }
    void send_drop_held(bool full_stack) { send_block_action(full_stack ? 3 : 4, 0, 0, 0, 0); }
    void send_swap_offhand() { send_block_action(6, 0, 0, 0, 0); }
    void send_change_game_mode(int mode) {
        if (state != PLAY) return;
        Writer w;
        w.varint(std::clamp(mode, 0, 3)); // 0=survival, 1=creative, 2=adventure, 3=spectator
        send_play(mc_proto::active().c2s_play_change_gamemode, w);
        log_debug("[SEND_CHANGE_GAMEMODE] mode=" + std::to_string(mode));
    }
    void send_pick_item_from_block(int x, int y, int z, bool include_data) {
        if (state != PLAY) return;
        Writer w;
        w.u64(pack_pos(x, y, z));
        w.u8(include_data ? 1 : 0);
        send_play(mc_proto::active().c2s_play_pick_block, w);
    }
    void send_set_creative_slot(int slot, const SlotItem& item) {
        if (state != PLAY) return;
        Writer w;
        w.u16((uint16_t)(int16_t)slot);
        if (item.id > 0 && item.count > 0) {
            w.varint(item.count);
            w.varint(mc_proto::remap().item_c2s(item.id));
            w.varint(0); // added data components
            w.varint(0); // removed data components
        } else {
            w.varint(0); // empty stack
        }
        send_play(mc_proto::active().c2s_play_set_creative_slot, w);
    }
    void send_attack(int target_eid) {
        if (state != PLAY) return;
        Writer w;
        w.varint(target_eid);
        send_play(mc_proto::active().c2s_play_attack, w);
        send_swing();
        log_debug("[SEND_ATTACK] eid=" + std::to_string(target_eid));
    }
    void send_interact_entity(int target_eid, int hand, double lx, double ly, double lz, bool sneaking) {
        if (state != PLAY) return;
        Writer w;
        w.varint(target_eid);
        w.varint(hand);
        w.lp_vec3(lx, ly, lz);
        w.u8(sneaking ? 1 : 0);
        send_play(mc_proto::active().c2s_play_interact, w);
        log_debug("[SEND_INTERACT] eid=" + std::to_string(target_eid) + " hand=" + std::to_string(hand) +
                  " loc=(" + std::to_string(lx) + "," + std::to_string(ly) + "," + std::to_string(lz) + ")");
    }
    void send_respawn() {
        if (state != PLAY) return;
        Writer w;
        w.varint(0); // PERFORM_RESPAWN action (0)
        send_play(mc_proto::active().c2s_play_client_cmd, w);
        log_debug("[SEND_RESPAWN]");
    }
    void send_container_click(int cid, int stateId, int slot, int button, int mode, const SlotItem& item,
                              const std::vector<std::pair<short, SlotItem>>& changed = {}) {
        if (state != PLAY) return;
        Writer w;
        if (mc_proto::Features::container_id_is_varint) w.varint(cid); else w.u8((uint8_t)cid);
        w.varint(stateId);
        w.u16((uint16_t)slot);
        w.u8((uint8_t)button);
        w.varint(mode); // ContainerInput enum: 0 PICKUP, 1 QUICK_MOVE, 2 SWAP, 3 CLONE, 4 THROW, 5 QUICK_CRAFT, 6 PICKUP_ALL
        w.varint((int32_t)changed.size()); // changedSlots count
        for (const auto& kv : changed) {
            w.u16((uint16_t)kv.first);
            if (kv.second.id > 0 && kv.second.count > 0) {
                w.u8(1);
                w.varint(mc_proto::remap().item_c2s(kv.second.id));
                w.varint(kv.second.count);
                w.varint(0);
                w.varint(0);
            } else {
                w.u8(0);
            }
        }
        // HashedStack STREAM_CODEC: Optional<ActualItem>
        if (item.id > 0 && item.count > 0) {
            w.u8(1);            // present = true
            w.varint(mc_proto::remap().item_c2s(item.id));  // Holder<Item>: VarInt item registry id
            w.varint(item.count);// count: VarInt
            w.varint(0);        // added components map count = 0
            w.varint(0);        // removed components set count = 0
        } else {
            w.u8(0);            // present = false (HashedStack.EMPTY)
        }
        send_play(mc_proto::active().c2s_play_container_click, w);
        log_debug("[SEND_CONTAINER_CLICK] cid=" + std::to_string(cid) + " state=" + std::to_string(stateId) +
                  " slot=" + std::to_string(slot) + " btn=" + std::to_string(button) + " mode=" + std::to_string(mode) +
                  " changed=" + std::to_string(changed.size()) + " carried_id=" + std::to_string(item.id) + " carried_cnt=" + std::to_string(item.count));
    }
    void send_close_container(int cid) {
        if (state == PLAY) {
            Writer w;
            if (mc_proto::Features::container_id_is_varint) w.varint(cid); else w.u8((uint8_t)cid);
            send_play(mc_proto::active().c2s_play_container_close, w);
        }
        if (cid == open_container_id.load() || open_container_id.load() > 0) {
            {
                std::lock_guard<std::mutex> l(slotsMtx);
                sync_open_container_to_player_locked();
                open_container_slots.clear();
            }
            open_container_slot_count = 0;
            open_container_id = 0;
            open_container_type = 0;
            open_container_title.clear();
            reset_container_props();
            container_close_requested = true;
        }
    }

    std::vector<std::string> get_player_names() {
        std::lock_guard<std::mutex> l(skinsMtx);
        std::vector<std::string> out;
        out.reserve(names.size());
        for (const auto& kv : names) out.push_back(kv.second);
        return out;
    }

    bool get_player_skin_by_name(const std::string& target_name, std::string& out_url, bool& out_slim) {
        std::lock_guard<std::mutex> l(skinsMtx);
        for (const auto& nm : names) {
            if (nm.second == target_name) {
                auto sit = player_skins.find(nm.first);
                if (sit != player_skins.end()) {
                    out_url = sit->second.url;
                    out_slim = sit->second.is_slim;
                    return true;
                }
                break;
            }
        }
        if (player_skins.size() == 1) {
            const auto& ps = player_skins.begin()->second;
            out_url = ps.url;
            out_slim = ps.is_slim;
            return true;
        }
        return false;
    }

    static uint64_t pack_pos(int x, int y, int z) {
        return ((uint64_t)(x & 0x3FFFFFF) << 38) | ((uint64_t)(z & 0x3FFFFFF) << 12) | (uint64_t)(y & 0xFFF);
    }

private:
    mc_plat::Socket sock = mc_plat::INVALID_SOCK;
    std::thread worker;
    std::atomic<bool> running{false};
    std::mutex sendMtx;
    std::vector<uint8_t> outBuf;   // per-tick outgoing buffer (flushed once per tick)
    std::atomic<int> compression{-1};
#ifndef MC_NO_OPENSSL
    EVP_CIPHER_CTX* enc = nullptr;
    EVP_CIPHER_CTX* dec = nullptr;
#endif
    int sequence = 0;
    std::map<std::string, std::string> names;   // uuid(16 raw bytes) -> name
    bool loadedSent = false;

    void free_crypto() {
#ifndef MC_NO_OPENSSL
        if (enc) { EVP_CIPHER_CTX_free(enc); enc = nullptr; }
        if (dec) { EVP_CIPHER_CTX_free(dec); dec = nullptr; }
#endif
    }

    // ---- framing
    std::vector<uint8_t> build_frame(int id, const std::vector<uint8_t>& payload) {
        Writer body; body.varint(id); body.bytes(payload.data(), payload.size());
        Writer frame;
        int comp_thr = compression.load();
        if (comp_thr < 0) {
            frame.varint((int)body.b.size()); frame.bytes(body.b.data(), body.b.size());
        } else if ((int)body.b.size() >= comp_thr) {
            uLongf cl = compressBound((uLong)body.b.size());
            std::vector<uint8_t> comp(cl);
            compress(comp.data(), &cl, body.b.data(), (uLong)body.b.size());
            Writer inner; inner.varint((int)body.b.size()); inner.bytes(comp.data(), cl);
            frame.varint((int)inner.b.size()); frame.bytes(inner.b.data(), inner.b.size());
        } else {
            Writer inner; inner.varint(0); inner.bytes(body.b.data(), body.b.size());
            frame.varint((int)inner.b.size()); frame.bytes(inner.b.data(), inner.b.size());
        }
        return frame.b;
    }

    void encrypt_and_send_locked(const std::vector<uint8_t>& plain) {
        if (sock == mc_plat::INVALID_SOCK || plain.empty()) return;
        std::vector<uint8_t> out = plain;
#ifndef MC_NO_OPENSSL
        if (enc) {
            int outl = 0;
            std::vector<uint8_t> e(plain.size() + 16);
            EVP_EncryptUpdate(enc, e.data(), &outl, plain.data(), (int)plain.size());
            out.assign(e.begin(), e.begin() + outl);
        }
#endif
        size_t sent = 0;
        while (sent < out.size()) {
            int r = send(sock, (const char*)out.data() + sent, (int)(out.size() - sent), 0);
            if (r <= 0) return;
            sent += r;
        }
    }

    void send_packet(int id, const std::vector<uint8_t>& payload) {
        std::vector<uint8_t> frame = build_frame(id, payload);
        std::lock_guard<std::mutex> l(sendMtx);
        if (sock == mc_plat::INVALID_SOCK) return;
        if (state == PLAY) {
            // Buffer plaintext frames belonging to the same tick and encrypt+flush in ONE send().
            // Writing them separately can split input & move across a server tick boundary.
            outBuf.insert(outBuf.end(), frame.begin(), frame.end());
            return;
        }
        encrypt_and_send_locked(frame);
    }

    void send_immediate(int id, const std::vector<uint8_t>& payload) {
        std::vector<uint8_t> frame = build_frame(id, payload);
        std::lock_guard<std::mutex> l(sendMtx);
        encrypt_and_send_locked(frame);
    }

    // Encrypt and send everything buffered since the last flush in a single write.
    // (public: the game loop flushes once per tick and after draining incoming packets)
public:
    void flush_out() {
        std::lock_guard<std::mutex> l(sendMtx);
        if (sock == mc_plat::INVALID_SOCK || outBuf.empty()) return;
        encrypt_and_send_locked(outBuf);
        outBuf.clear();
    }

private:
    bool recv_exact(uint8_t* buf, size_t n) {
        size_t got = 0;
        while (got < n) {
            int r = recv(sock, (char*)buf + got, (int)(n - got), 0);
            if (r <= 0) return false;
#ifndef MC_NO_OPENSSL
            if (dec) { int ol = 0; EVP_DecryptUpdate(dec, buf + got, &ol, buf + got, r); }
#endif
            got += r;
        }
        return true;
    }
    bool recv_varint(int32_t& out) {
        int32_t r = 0; int s = 0;
        while (true) {
            uint8_t b; if (!recv_exact(&b, 1)) return false;
            r |= (b & 0x7F) << s; if (!(b & 0x80)) break; s += 7; if (s >= 35) return false;
        }
        out = r; return true;
    }
    bool read_packet(int& id, std::vector<uint8_t>& data) {
        int32_t len;
        if (!recv_varint(len) || len <= 0 || len > 32 * 1024 * 1024) return false;
        std::vector<uint8_t> raw(len);
        if (!recv_exact(raw.data(), len)) return false;
        Reader r(raw.data(), raw.size());
        std::vector<uint8_t> dec_buf;
        if (compression.load() >= 0) {
            int ulen = r.varint();
            if (!r.ok || ulen < 0 || ulen > 32 * 1024 * 1024) return false;
            if (ulen > 0) {
                dec_buf.resize((size_t)ulen);
                uLongf dl = (uLongf)ulen;
                if (uncompress(dec_buf.data(), &dl, raw.data() + r.o, (uLong)(raw.size() - r.o)) != Z_OK) return false;
                Reader r2(dec_buf.data(), dl);
                id = r2.varint();
                data.assign(dec_buf.begin() + r2.o, dec_buf.begin() + dl);
                return r2.ok;
            }
        }
        id = r.varint();
        data.assign(raw.begin() + r.o, raw.end());
        return r.ok;
    }

    // ---- main loop
    void fail(const std::string& msg) {
        log_debug("[FAIL] " + msg);
        set_status(msg);
        add_chat("[disconnect] " + msg);
        state = DISCONNECTED;
        running = false;
    }

    static int probe_server_protocol(const std::string& h, uint16_t p) {
        mc_plat::Socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == mc_plat::INVALID_SOCK) return -1;
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(h.c_str(), std::to_string(p).c_str(), &hints, &res) != 0 || !res) {
            mc_plat::close_socket(s);
            return -1;
        }
        mc_plat::set_socket_timeout(s, SO_RCVTIMEO, 1500);
        mc_plat::set_socket_timeout(s, SO_SNDTIMEO, 1500);
        mc_plat::set_nonblocking(s, true);
        int cres = connect(s, res->ai_addr, (int)res->ai_addrlen);
        freeaddrinfo(res);
        bool ok = (cres == 0);
        if (!ok && mc_plat::last_net_would_block()) {
            int sr = mc_plat::select_write_ready(s, 1500);
            if (sr > 0) {
                int so_err = 0; socklen_t err_len = sizeof(so_err);
                getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&so_err, &err_len);
                ok = (so_err == 0);
            }
        }
        if (!ok) { mc_plat::close_socket(s); return -1; }
        mc_plat::set_nonblocking(s, false);

        auto write_raw_pkt = [&](int pid, const std::vector<uint8_t>& body) -> bool {
            Writer inner; inner.varint(pid); inner.bytes(body.data(), body.size());
            Writer frame; frame.varint((int)inner.b.size()); frame.bytes(inner.b.data(), inner.b.size());
            size_t sent = 0;
            while (sent < frame.b.size()) {
                int n = (int)send(s, (const char*)frame.b.data() + sent, (int)(frame.b.size() - sent), 0);
                if (n <= 0) return false;
                sent += (size_t)n;
            }
            return true;
        };
        auto read_varint_sock = [&](int& out) -> bool {
            out = 0; int shift = 0;
            for (int i = 0; i < 5; i++) {
                uint8_t b = 0;
                if (recv(s, (char*)&b, 1, 0) != 1) return false;
                out |= (int)(b & 0x7F) << shift;
                if (!(b & 0x80)) return true;
                shift += 7;
            }
            return false;
        };
        Writer hs; hs.varint(776); hs.str(h); hs.u16(p); hs.varint(1);
        std::vector<uint8_t> empty;
        int detected = -1;
        if (write_raw_pkt(0, hs.b) && write_raw_pkt(0, empty)) {
            int plen = 0;
            if (read_varint_sock(plen) && plen > 0 && plen < 262144) {
                std::vector<uint8_t> buf((size_t)plen);
                size_t got = 0;
                while (got < (size_t)plen) {
                    int n = (int)recv(s, (char*)buf.data() + got, (int)((size_t)plen - got), 0);
                    if (n <= 0) break;
                    got += (size_t)n;
                }
                if (got == (size_t)plen) {
                    Reader r(buf.data(), buf.size());
                    int rid = r.varint();
                    if (rid == 0) {
                        std::string js = r.str();
                        size_t pos = js.find("\"protocol\"");
                        if (pos != std::string::npos) {
                            pos = js.find(':', pos);
                            if (pos != std::string::npos) {
                                pos++;
                                while (pos < js.size() && (js[pos] == ' ' || js[pos] == '\t')) pos++;
                                bool neg = (pos < js.size() && js[pos] == '-');
                                if (neg) pos++;
                                int val = 0; bool any = false;
                                while (pos < js.size() && js[pos] >= '0' && js[pos] <= '9') {
                                    val = val * 10 + (js[pos] - '0');
                                    any = true; pos++;
                                }
                                if (any) detected = neg ? -val : val;
                            }
                        }
                    }
                }
            }
        }
        mc_plat::close_socket(s);
        return detected;
    }

    void run() {
        log_debug("[RUN] Starting client thread to " + host + ":" + std::to_string(port) + " user=" + user);
        mc_plat::net_init();

        int chosen_pv = 776;
        if (protocol_override != 0) {
            chosen_pv = mc_proto::is_supported_protocol(protocol_override) ? protocol_override : 776;
        } else if (host == "127.0.0.1") {
            chosen_pv = 776;
        } else {
            int det = probe_server_protocol(host, port);
            if (det > 0 && mc_proto::is_supported_protocol(det)) {
                chosen_pv = det;
            } else {
                if (det > 0) log_debug("[PROTO] server reported unsupported protocol " + std::to_string(det) + ", falling back to 776");
                chosen_pv = 776;
            }
        }
        bool proto_ok = mc_proto::select_protocol(chosen_pv);
        log_debug("[PROTO] selected " + std::string(mc_proto::active().name) + " (pv=" + std::to_string(mc_proto::active().protocol_version) + ", ok=" + std::to_string((int)proto_ok) + ")");

        set_status("Connecting to " + host + ":" + std::to_string(port) + " ...");
        mc_plat::Socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
        if (s == mc_plat::INVALID_SOCK || getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
            mc_plat::close_socket(s); fail("DNS lookup failed: " + host); return;
        }
        mc_plat::set_socket_timeout(s, SO_RCVTIMEO, 15000);
        mc_plat::set_socket_timeout(s, SO_SNDTIMEO, 5000);
        int nd = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nd, sizeof(nd));
        // Non-blocking cancellable connect so disconnect()/worker.join() never stalls UI for 20s+
        mc_plat::set_nonblocking(s, true);
        int cres = connect(s, res->ai_addr, (int)res->ai_addrlen);
        freeaddrinfo(res);
        bool connected = (cres == 0);
        if (!connected && mc_plat::last_net_would_block()) {
            for (int i = 0; i < 60 && running.load(); i++) {
                int sr = mc_plat::select_write_ready(s, 100);
                if (sr > 0) {
                    int so_err = 0;
                    socklen_t err_len = sizeof(so_err);
                    getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&so_err, &err_len);
                    connected = (so_err == 0);
                    break;
                }
                if (sr < 0) break;
            }
        }
        if (!connected || !running.load()) {
            mc_plat::close_socket(s);
            if (running.load()) fail("Cannot connect to " + host + ":" + std::to_string(port));
            return;
        }
        mc_plat::set_nonblocking(s, false);
        { std::lock_guard<std::mutex> l(sendMtx); sock = s; compression.store(-1); outBuf.clear(); free_crypto(); }
        sequence = 0; loadedSent = false;
        { std::lock_guard<std::mutex> sl(skinsMtx); names.clear(); }
        chunksLoaded = 0;

        state = LOGIN;
        { Writer w; w.varint(mc_proto::active().protocol_version); w.str(host); w.u16(port); w.varint(2); send_packet(0, w.b); }
        { Writer w; w.str(user);
          uint8_t uuid[16];
#ifndef MC_NO_OPENSSL
          RAND_bytes(uuid, 16);
#else
          mc_plat::fill_random_bytes(uuid, 16);
#endif
          uuid[6] = (uuid[6] & 0x0F) | 0x30; uuid[8] = (uuid[8] & 0x3F) | 0x80;
          w.bytes(uuid, 16); send_packet(mc_proto::active().c2s_login_hello, w.b); }
        set_status("Logging in as " + user + " ...");

        bool in_bundle = false;
        std::vector<QueuedPacket> bundle_buf;
        while (running) {
            int id; std::vector<uint8_t> data;
            if (!read_packet(id, data)) { if (running) fail("Connection closed by server"); break; }
            double pkt_t = monotonic_now_sec();
            packetsIn++;
            Reader r(data.data(), data.size());
            int st = state;
            if (st == LOGIN) { in_bundle = false; bundle_buf.clear(); on_login(id, r); }
            else if (st == CONFIG) { in_bundle = false; bundle_buf.clear(); on_config(id, r, data); }
            else if (st == PLAY) {
                static int s_logged_packets = 0;
                if (id == mc_proto::active().s2c_play_set_action_bar || id == mc_proto::active().s2c_play_system_chat) {
                    log_debug("[RECV_ACTION_OR_CHAT] id=" + std::to_string(id) + " len=" + std::to_string(data.size()));
                } else if (id != mc_proto::active().s2c_play_chunk && id != mc_proto::active().s2c_play_section_blocks_update &&
                           id != mc_proto::active().s2c_play_block_update && id != mc_proto::active().s2c_play_keep_alive && s_logged_packets < 200) {
                    s_logged_packets++;
                    log_debug("[RECV_PLAY_PACKET] id=" + std::to_string(id) + " len=" + std::to_string(data.size()));
                }
                if (id == mc_proto::active().s2c_play_bundle) {
                    if (!in_bundle) {
                        in_bundle = true;
                        bundle_buf.clear();
                    } else {
                        in_bundle = false;
                        if (!bundle_buf.empty()) {
                            std::lock_guard<std::mutex> ql(playQueueMtx);
                            for (auto& bp : bundle_buf) {
                                bp.recv_t = pkt_t;
                                playQueue.push_back(std::move(bp));
                            }
                            bundle_buf.clear();
                        }
                    }
                } else if (id == mc_proto::active().s2c_play_keep_alive) {
                    Writer w; w.u64(r.u64());
                    if (r.ok) send_immediate(mc_proto::active().c2s_play_keep_alive, w.b);
                } else if (id == mc_proto::active().s2c_play_disconnect) {
                    in_bundle = false; bundle_buf.clear();
                    fail("Kicked: " + read_nbt_text(r));
                } else if (id == mc_proto::active().s2c_play_start_config) {
                    in_bundle = false; bundle_buf.clear();
                    reset_for_server_switch();
                    Writer w; send_immediate(mc_proto::active().c2s_play_cfg_ack, w.b);
                    state = CONFIG;
                    set_status("Switching server ...");
                    send_config_client_setup();
                } else if (in_bundle) {
                    bundle_buf.push_back({id, std::move(data), pkt_t});
                    if (bundle_buf.size() >= 4096) {
                        in_bundle = false;
                        std::lock_guard<std::mutex> ql(playQueueMtx);
                        for (auto& bp : bundle_buf) playQueue.push_back(std::move(bp));
                        bundle_buf.clear();
                    }
                } else {
                    std::lock_guard<std::mutex> ql(playQueueMtx);
                    playQueue.push_back({id, std::move(data), pkt_t});
                }
            }
        }
        std::lock_guard<std::mutex> l(sendMtx);
        if (sock != mc_plat::INVALID_SOCK) { mc_plat::close_socket(sock); sock = mc_plat::INVALID_SOCK; }
    }

    void on_login(int id, Reader& r) {
        if (id == mc_proto::active().s2c_login_disconnect) { fail("Login refused: " + r.str()); }
        else if (id == mc_proto::active().s2c_login_hello) {   // encryption request
#ifdef MC_NO_OPENSSL
            (void)r;
            fail("Online-mode encryption requires OpenSSL build");
            return;
#else
            std::string serverId = r.str();
            int pl = r.varint();
            if (!r.ok || pl <= 0 || pl > 4096 || r.left() < (size_t)pl) { fail("Invalid server public key"); return; }
            const uint8_t* pk = r.p + r.o; r.skip(pl);
            int tl = r.varint();
            if (!r.ok || tl < 0 || tl > 4096 || r.left() < (size_t)tl) { fail("Invalid verify token"); return; }
            const uint8_t* tk = r.p + r.o; r.skip(tl);
            bool auth = r.left() ? r.u8() != 0 : false;
            if (auth) add_chat("[warn] server is in online-mode; offline login will probably be refused");
            const unsigned char* pp = pk;
            EVP_PKEY* key = d2i_PUBKEY(nullptr, &pp, pl);
            if (!key) { fail("Bad server public key"); return; }
            uint8_t secret[16];
            if (RAND_bytes(secret, 16) != 1) { EVP_PKEY_free(key); fail("Encryption handshake failed"); return; }
            EVP_PKEY_CTX* c = EVP_PKEY_CTX_new(key, nullptr);
            if (!c || EVP_PKEY_encrypt_init(c) <= 0 || EVP_PKEY_CTX_set_rsa_padding(c, RSA_PKCS1_PADDING) <= 0) {
                if (c) EVP_PKEY_CTX_free(c);
                EVP_PKEY_free(key); fail("Encryption handshake failed"); return;
            }
            size_t l1 = 0, l2 = 0;
            if (EVP_PKEY_encrypt(c, nullptr, &l1, secret, 16) <= 0 || l1 > 4096) {
                EVP_PKEY_CTX_free(c); EVP_PKEY_free(key); fail("Encryption handshake failed"); return;
            }
            std::vector<uint8_t> e1(l1);
            if (EVP_PKEY_encrypt(c, e1.data(), &l1, secret, 16) <= 0) {
                EVP_PKEY_CTX_free(c); EVP_PKEY_free(key); fail("Encryption handshake failed"); return;
            }
            e1.resize(l1);
            if (EVP_PKEY_encrypt(c, nullptr, &l2, tk, tl) <= 0 || l2 > 4096) {
                EVP_PKEY_CTX_free(c); EVP_PKEY_free(key); fail("Encryption handshake failed"); return;
            }
            std::vector<uint8_t> e2(l2);
            if (EVP_PKEY_encrypt(c, e2.data(), &l2, tk, tl) <= 0) {
                EVP_PKEY_CTX_free(c); EVP_PKEY_free(key); fail("Encryption handshake failed"); return;
            }
            e2.resize(l2);
            EVP_PKEY_CTX_free(c); EVP_PKEY_free(key);
            Writer w; w.varint((int)e1.size()); w.bytes(e1.data(), e1.size()); w.varint((int)e2.size()); w.bytes(e2.data(), e2.size());
            send_packet(mc_proto::active().c2s_login_key, w.b);   // unencrypted, then switch on
            std::lock_guard<std::mutex> l(sendMtx);
            free_crypto();
            enc = EVP_CIPHER_CTX_new();
            dec = EVP_CIPHER_CTX_new();
            if (!enc || !dec ||
                EVP_EncryptInit_ex(enc, EVP_aes_128_cfb8(), nullptr, secret, secret) != 1 ||
                EVP_DecryptInit_ex(dec, EVP_aes_128_cfb8(), nullptr, secret, secret) != 1) {
                free_crypto();
                fail("Encryption init failed");
                return;
            }
#endif
        } else if (mc_proto::active().has_login_apply_options && id == mc_proto::active().s2c_login_apply_options) {
            (void)r.u8();
            Writer w;
            send_packet(mc_proto::active().c2s_login_options_applied, w.b);
        } else if (id == mc_proto::active().s2c_login_compression) {
            compression.store(r.varint());
        } else if (id == mc_proto::active().s2c_login_finished) {   // login finished
            Writer w; send_packet(mc_proto::active().c2s_login_ack, w.b);
            state = CONFIG;
            overworld_clock_id = 0;
            has_overworld_clock_id = false;
            has_time_sync = false;
            dayTime = 1000;
            dayTimeExact = 1000.0;
            dayTimeRate = 1.0f;
            set_status("Configuring ...");
            send_config_client_setup();
        }
    }

    void on_config(int id, Reader& r, const std::vector<uint8_t>& data) {
        {

            if (id == mc_proto::active().s2c_cfg_disconnect) do {
                fail("Disconnected: " + read_nbt_text(r)); break;
            } while (0);
            else if (id == mc_proto::active().s2c_cfg_finish) do {
                { Writer w; send_packet(mc_proto::active().c2s_cfg_finish, w.b); state = PLAY; set_status("Joined world"); break; }
            } while (0);
            else if (id == mc_proto::active().s2c_cfg_keep_alive) do {
                { Writer w; w.bytes(data.data(), data.size()); send_packet(mc_proto::active().c2s_cfg_keep_alive, w.b); break; }
            } while (0);
            else if (id == mc_proto::active().s2c_cfg_ping) do {
                { Writer w; w.bytes(data.data(), data.size()); send_packet(mc_proto::active().c2s_cfg_pong, w.b); break; }
            } while (0);
            else if (id == mc_proto::active().s2c_cfg_registry_data) do {
                {
                std::string reg = r.str();
                if (r.ok && (reg == "minecraft:world_clock" || reg == "world_clock")) {
                    int n = r.varint();
                    for (int i = 0; i < n && r.ok; i++) {
                        std::string entry_id = r.str();
                        bool has_data = (r.u8() != 0);
                        if (has_data && r.ok) {
                            int t = r.u8();
                            if (t > 0) nbt_skip(r, t);
                        }
                        if (r.ok && (entry_id == "minecraft:overworld" || entry_id == "overworld")) {
                            overworld_clock_id = i;
                            has_overworld_clock_id = true;
                        }
                    }
                    log_debug("[CONFIG_CLOCK] overworld_clock_id=" + std::to_string(overworld_clock_id.load()) + " count=" + std::to_string(n));
                } else if (r.ok && (reg == "minecraft:worldgen/biome" || reg == "worldgen/biome")) {
                    int n = r.varint();
                    std::vector<std::string> bnames;
                    bnames.reserve(n > 0 && n < 1024 ? n : 0);
                    for (int i = 0; i < n && r.ok; i++) {
                        std::string entry_id = r.str();
                        bool has_data = (r.u8() != 0);
                        if (has_data && r.ok) {
                            int t = r.u8();
                            if (t > 0) nbt_skip(r, t);
                        }
                        if (entry_id.rfind("minecraft:", 0) == 0) entry_id = entry_id.substr(10);
                        bnames.push_back(std::move(entry_id));
                    }
                    if (r.ok && !bnames.empty()) {
                        std::lock_guard<std::mutex> bl(biomeMtx);
                        biome_registry = std::move(bnames);
                        biome_reg_ver++;
                    }
                    log_debug("[CONFIG_BIOMES] count=" + std::to_string(n));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_cfg_select_known_packs) do {
                { Writer w; w.bytes(data.data(), data.size()); send_packet(mc_proto::active().c2s_cfg_select_known_packs, w.b); break; }
            } while (0);
            else if (id == mc_proto::active().s2c_cfg_code_of_conduct) do {
                { Writer w; send_packet(mc_proto::active().c2s_cfg_accept_coc, w.b); break; }
            } while (0);
            else do {
                break;
            } while (0);
        }
    }

    // ---- chunk decoding
    static int bits_for(const std::vector<int>& pal) { return 0; }

    bool read_container(Reader& r, int entries, int directMin, int indirectMax, std::vector<uint16_t>* out) {
        if (!r.ok || r.left() == 0) return false;
        int bits = r.u8();
        if (!r.ok) return false;
        if (bits == 0) {
            int v = r.varint();
            if (out) std::fill(out->begin(), out->end(), (uint16_t)v);
            return r.ok;
        }

        std::vector<int> pal;
        bool indirect = (bits <= indirectMax);
        if (indirect) {
            int n = r.varint();
            if (!r.ok || n < 0 || n > 4096) { r.ok = false; return false; }
            pal.resize(n);
            for (int i = 0; i < n; i++) pal[i] = r.varint();
            if (!r.ok) return false;
        }

        int per = 64 / bits;
        if (per <= 0) per = 1;
        int longs = (entries + per - 1) / per;
        if (r.left() < (size_t)longs * 8) { r.ok = false; return false; }

        if (out) {
            const uint8_t* base = r.p + r.o;
            uint64_t mask = (bits >= 64) ? ~0ull : ((1ull << bits) - 1);
            for (int i = 0; i < entries; i++) {
                int li = i / per;
                int sh = (i % per) * bits;
                const uint8_t* lp = base + (size_t)li * 8;
                uint64_t L = 0;
                for (int k = 0; k < 8; k++) L = (L << 8) | lp[k];
                uint32_t v = (uint32_t)((L >> sh) & mask);
                if (indirect) {
                    (*out)[i] = (v < pal.size()) ? (uint16_t)pal[v] : 0;
                } else {
                    (*out)[i] = (uint16_t)v;
                }
            }
        }
        r.skip((size_t)longs * 8);
        return r.ok;
    }

    static void read_bitset(Reader& r, std::vector<uint64_t>& out) {
        int n = r.varint();
        if (!r.ok || n < 0 || n > 64) { r.ok = false; out.clear(); return; }
        out.resize(n);
        for (int i = 0; i < n; i++) out[i] = r.u64();
    }

    static bool bitset_get(const std::vector<uint64_t>& bs, int bit) {
        int w = bit >> 6;
        if (w < 0 || (size_t)w >= bs.size()) return false;
        return ((bs[w] >> (bit & 63)) & 1ull) != 0;
    }

    static void read_light_data(Reader& r, Chunk& c, std::vector<int>* touched_sections = nullptr) {
        std::vector<uint64_t> skyYMask, blockYMask, emptySkyYMask, emptyBlockYMask;
        read_bitset(r, skyYMask);
        read_bitset(r, blockYMask);
        read_bitset(r, emptySkyYMask);
        read_bitset(r, emptyBlockYMask);
        if (!r.ok) return;

        auto mark_touched = [&](int sy) {
            if (!touched_sections || sy < 0 || sy >= c.nsec) return;
            for (int v : *touched_sections) if (v == sy) return;
            touched_sections->push_back(sy);
        };

        c.detach_light();
        int max_bits = std::max({(int)skyYMask.size(), (int)blockYMask.size(),
                                 (int)emptySkyYMask.size(), (int)emptyBlockYMask.size()}) * 64;
        max_bits = std::max(max_bits, c.nsec + 2);

        for (int bit = 0; bit < max_bits; bit++) {
            int sy = bit - 1;
            if (sy >= 0 && sy < c.nsec) {
                if (bitset_get(emptySkyYMask, bit)) {
                    uint8_t* dst = c.light->data() + (size_t)sy * 4096;
                    for (int k = 0; k < 4096; k++) dst[k] &= 0x0F;
                    mark_touched(sy);
                }
                if (bitset_get(emptyBlockYMask, bit)) {
                    uint8_t* dst = c.light->data() + (size_t)sy * 4096;
                    for (int k = 0; k < 4096; k++) dst[k] &= 0xF0;
                    mark_touched(sy);
                }
            }
        }

        int n_sky = r.varint();
        if (!r.ok || n_sky < 0 || n_sky > 256) return;
        int sky_read = 0;
        for (int bit = 0; bit < (int)skyYMask.size() * 64 && sky_read < n_sky && r.ok; bit++) {
            if (!bitset_get(skyYMask, bit)) continue;
            int len = r.varint();
            if (!r.ok || len < 0 || r.left() < (size_t)len) { r.ok = false; return; }
            int sy = bit - 1;
            if (sy >= 0 && sy < c.nsec && len == 2048) {
                const uint8_t* src = r.p + r.o;
                uint8_t* dst = c.light->data() + (size_t)sy * 4096;
                for (int b = 0; b < 2048; b++) {
                    uint8_t byte = src[b];
                    dst[b * 2]     = (uint8_t)((dst[b * 2]     & 0x0F) | ((byte & 0x0F) << 4));
                    dst[b * 2 + 1] = (uint8_t)((dst[b * 2 + 1] & 0x0F) | (byte & 0xF0));
                }
                mark_touched(sy);
            }
            r.skip((size_t)len);
            sky_read++;
        }
        while (sky_read < n_sky && r.ok) {
            int len = r.varint();
            if (!r.ok || len < 0 || r.left() < (size_t)len) { r.ok = false; return; }
            r.skip((size_t)len);
            sky_read++;
        }

        int n_blk = r.varint();
        if (!r.ok || n_blk < 0 || n_blk > 256) return;
        int blk_read = 0;
        for (int bit = 0; bit < (int)blockYMask.size() * 64 && blk_read < n_blk && r.ok; bit++) {
            if (!bitset_get(blockYMask, bit)) continue;
            int len = r.varint();
            if (!r.ok || len < 0 || r.left() < (size_t)len) { r.ok = false; return; }
            int sy = bit - 1;
            if (sy >= 0 && sy < c.nsec && len == 2048) {
                const uint8_t* src = r.p + r.o;
                uint8_t* dst = c.light->data() + (size_t)sy * 4096;
                for (int b = 0; b < 2048; b++) {
                    uint8_t byte = src[b];
                    dst[b * 2]     = (uint8_t)((dst[b * 2]     & 0xF0) | (byte & 0x0F));
                    dst[b * 2 + 1] = (uint8_t)((dst[b * 2 + 1] & 0xF0) | ((byte >> 4) & 0x0F));
                }
                mark_touched(sy);
            }
            r.skip((size_t)len);
            blk_read++;
        }
    }

    void on_chunk(Reader& r) {
        int cx = r.i32(), cz = r.i32();
        int nh = r.varint();                     // heightmaps
        for (int i = 0; i < nh && r.ok; i++) { r.varint(); int n = r.varint(); r.skip((size_t)n * 8); }
        int size = r.varint();
        if (!r.ok || size < 0 || (size_t)size > r.left()) return;
        Reader d(r.p + r.o, size);
        r.skip((size_t)size);
        int minY = world->minY;
        int nsec = world->height / 16;
        std::vector<uint16_t> blocks;
        std::vector<uint16_t> biomes;
        std::vector<uint16_t> sec(4096);
        std::vector<uint16_t> bsec(64);
        while (d.left() > 0) {
            d.u16();   // solid block count
            if constexpr (mc_proto::Features::chunk_section_has_fluid_count) d.u16();
            if (!read_container(d, 4096, 4, 8, &sec)) break;
            if (!read_container(d, 64, 1, 3, &bsec)) break;
            blocks.insert(blocks.end(), sec.begin(), sec.end());
            biomes.insert(biomes.end(), bsec.begin(), bsec.end());
            if (!d.ok) break;
        }
        int got = (int)(blocks.size() / 4096);
        if (got <= 0) return;
        if (mc_proto::remap().loaded_pv != 776) {
            const auto& rm = mc_proto::remap();
            size_t total = (size_t)got * 4096;
            for (size_t i = 0; i < total; i++) {
                blocks[i] = (uint16_t)rm.block_s2c((int)blocks[i]);
            }
        }
        auto c = std::make_shared<Chunk>(cx, cz, minY, got);
        std::copy(blocks.begin(), blocks.begin() + (size_t)got * 4096, c->blocks->begin());
        if (biomes.size() >= (size_t)got * 64) {
            std::copy(biomes.begin(), biomes.begin() + (size_t)got * 64, c->biomes->begin());
        }
        int nbe = r.varint();
        struct PendingSign { int x, y, z; SignData sd; };
        std::vector<PendingSign> parsed_signs;
        for (int i = 0; i < nbe && r.ok; i++) {
            uint8_t packedXZ = r.u8();
            int16_t wy = (int16_t)r.u16();
            int be_type = r.varint();
            int tt = r.u8();
            if ((be_type == 7 || be_type == 8) && tt == 10) {
                SignData sd;
                parse_sign_nbt(r, sd);
                int lx = (packedXZ >> 4) & 15;
                int lz = packedXZ & 15;
                parsed_signs.push_back({cx * 16 + lx, (int)wy, cz * 16 + lz, sd});
            } else if (tt != 0) {
                nbt_skip(r, tt);
            }
        }
        if (r.ok && r.left() > 0) {
            read_light_data(r, *c);
        }
        world->add_chunk(c);
        for (const auto& ps : parsed_signs) {
            world->set_sign(ps.x, ps.y, ps.z, ps.sd);
        }
        chunksLoaded++;
        log_debug("[RECV_CHUNK] (" + std::to_string(cx) + ", " + std::to_string(cz) + ") got=" + std::to_string(got));
        (void)nsec;
    }

    std::string player_name(const std::string& uuid) {
        std::lock_guard<std::mutex> sl(skinsMtx);
        auto it = names.find(uuid);
        return it == names.end() ? std::string("?") : it->second;
    }

    static void skip_nbt_root(Reader& r) {
        int t = r.u8();
        if (r.ok && t > 0) nbt_skip(r, t);
    }

    static void skip_mob_effect_details(Reader& r) {
        r.varint(); // amplifier
        r.varint(); // duration
        r.u8();     // ambient
        r.u8();     // showParticles
        r.u8();     // showIcon
        if (r.u8() && r.ok) skip_mob_effect_details(r); // hiddenEffect
    }

    static void skip_firework_explosion(Reader& r) {
        r.varint(); // shape
        int n1 = r.varint();
        for (int j = 0; j < n1 && r.ok; j++) r.i32();
        int n2 = r.varint();
        for (int j = 0; j < n2 && r.ok; j++) r.i32();
        r.u8(); // hasTrail
        r.u8(); // hasTwinkle
    }

    static SlotItem read_item_stack(Reader& r) {
        SlotItem item;
        item.count = r.varint();
        if (item.count <= 0 || !r.ok) {
            item.count = 0;
            item.id = 0;
            return item;
        }
        item.id = mc_proto::remap().item_s2c(r.varint());
        int num_added = r.varint();
        int num_removed = r.varint();
        for (int i = 0; i < num_added && r.ok; i++) {
            int comp_type = mc_proto::remap().comp_s2c(r.varint());
            if (!r.ok || comp_type < 0) { r.ok = false; break; }
            // Exact Protocol 776 (MC 26.2) DataComponentType IDs
            switch (comp_type) {
            case mc_proto::data_comp::CUSTOM_DATA:
            case mc_proto::data_comp::CUSTOM_NAME:
            case mc_proto::data_comp::ITEM_NAME:
            case mc_proto::data_comp::MAP_DECORATIONS:
            case mc_proto::data_comp::BUCKET_ENTITY_DATA:
            case mc_proto::data_comp::RECIPES:
            case mc_proto::data_comp::LOCK:
            case mc_proto::data_comp::CONTAINER_LOOT:
                skip_nbt_root(r);
                break;
            case mc_proto::data_comp::MAX_STACK_SIZE:
            case mc_proto::data_comp::MAX_DAMAGE:
            case mc_proto::data_comp::DAMAGE:
            case mc_proto::data_comp::RARITY:
            case mc_proto::data_comp::REPAIR_COST:
            case mc_proto::data_comp::ENCHANTABLE:
            case mc_proto::data_comp::ADDITIONAL_TRADE_COST:
            case mc_proto::data_comp::DYE:
            case mc_proto::data_comp::MAP_ID:
            case mc_proto::data_comp::MAP_POST_PROCESSING:
            case mc_proto::data_comp::OMINOUS_BOTTLE_AMPLIFIER:
            case mc_proto::data_comp::BASE_COLOR:
                r.varint();
                break;
            case mc_proto::data_comp::UNBREAKABLE:
            case mc_proto::data_comp::CREATIVE_SLOT_LOCK:
            case mc_proto::data_comp::INTANGIBLE_PROJECTILE:
            case mc_proto::data_comp::GLIDER:
                break;
            case mc_proto::data_comp::USE_EFFECTS:
                r.u8(); r.u8(); r.f32();
                break;
            case mc_proto::data_comp::MINIMUM_ATTACK_CHARGE:
            case mc_proto::data_comp::POTION_DURATION_SCALE:
                r.f32();
                break;
            case mc_proto::data_comp::DAMAGE_TYPE: {
                if (r.u8()) {
                    int h = r.varint();
                    if (h == 0) { r.str(); r.varint(); r.f32(); r.varint(); }
                } else {
                    r.str();
                }
                break;
            }
            case mc_proto::data_comp::ITEM_MODEL:
            case mc_proto::data_comp::DAMAGE_RESISTANT:
            case mc_proto::data_comp::TOOLTIP_STYLE:
            case mc_proto::data_comp::NOTE_BLOCK_SOUND:
                r.str();
                break;
            case mc_proto::data_comp::LORE: {
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) skip_nbt_root(r);
                break;
            }
            case mc_proto::data_comp::ENCHANTMENTS:
            case mc_proto::data_comp::STORED_ENCHANTMENTS: {
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) { r.varint(); r.varint(); }
                break;
            }
            case mc_proto::data_comp::ATTRIBUTE_MODIFIERS: {
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) {
                    r.varint(); // Holder<Attribute>
                    r.str();    // modifier id
                    r.f64();    // amount
                    r.varint(); // operation
                    r.varint(); // EquipmentSlotGroup
                    int dt = r.varint(); // Display type
                    if (dt == 2) skip_nbt_root(r); // override text Component
                }
                break;
            }
            case mc_proto::data_comp::CUSTOM_MODEL_DATA: {
                int nf = r.varint(); for (int j = 0; j < nf && r.ok; j++) r.f32();
                int nb = r.varint(); for (int j = 0; j < nb && r.ok; j++) r.u8();
                int ns = r.varint(); for (int j = 0; j < ns && r.ok; j++) r.str();
                int nc = r.varint(); for (int j = 0; j < nc && r.ok; j++) r.i32();
                break;
            }
            case mc_proto::data_comp::TOOLTIP_DISPLAY: {
                r.u8();
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) r.varint();
                break;
            }
            case mc_proto::data_comp::ENCHANTMENT_GLINT_OVERRIDE:
                r.u8();
                break;
            case mc_proto::data_comp::FOOD:
                r.varint(); r.f32(); r.u8();
                break;
            case mc_proto::data_comp::USE_REMAINDER:
                (void)read_item_stack(r);
                break;
            case mc_proto::data_comp::USE_COOLDOWN:
                r.f32();
                if (r.u8()) r.str();
                break;
            case mc_proto::data_comp::WEAPON:
                r.varint(); r.f32();
                break;
            case mc_proto::data_comp::DYED_COLOR:
            case mc_proto::data_comp::MAP_COLOR:
                r.i32();
                break;
            case mc_proto::data_comp::CHARGED_PROJECTILES:
            case mc_proto::data_comp::BUNDLE_CONTENTS:
            case mc_proto::data_comp::CONTAINER: {
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) (void)read_item_stack(r);
                break;
            }
            case mc_proto::data_comp::POTION_CONTENTS: {
                if (r.u8()) r.varint();
                if (r.u8()) r.i32();
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) {
                    r.varint();
                    skip_mob_effect_details(r);
                }
                if (r.u8()) r.str();
                break;
            }
            case mc_proto::data_comp::WRITABLE_BOOK_CONTENT: {
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) {
                    r.str();
                    if (r.u8()) r.str();
                }
                break;
            }
            case mc_proto::data_comp::WRITTEN_BOOK_CONTENT: {
                r.str();
                if (r.u8()) r.str();
                r.str();
                r.varint();
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) {
                    skip_nbt_root(r);
                    if (r.u8()) skip_nbt_root(r);
                }
                r.u8();
                break;
            }
            case mc_proto::data_comp::ENTITY_DATA:
            case mc_proto::data_comp::BLOCK_ENTITY_DATA:
                r.varint();
                skip_nbt_root(r);
                break;
            case mc_proto::data_comp::FIREWORK_EXPLOSION:
                skip_firework_explosion(r);
                break;
            case mc_proto::data_comp::FIREWORKS: {
                r.varint();
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) skip_firework_explosion(r);
                break;
            }
            case mc_proto::data_comp::POT_DECORATIONS: {
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) r.varint();
                break;
            }
            case mc_proto::data_comp::BLOCK_STATE: {
                int cnt = r.varint();
                for (int j = 0; j < cnt && r.ok; j++) { r.str(); r.str(); }
                break;
            }
            default:
                if (comp_type >= mc_proto::data_comp::VARINT_TRAILING_MIN &&
                    comp_type <= mc_proto::data_comp::VARINT_TRAILING_MAX &&
                    comp_type != mc_proto::data_comp::VARINT_TRAILING_SKIP) {
                    r.varint();
                } else {
                    log_debug("[ITEM_COMP_UNKNOWN] type=" + std::to_string(comp_type));
                    r.ok = false;
                }
                break;
            }
        }
        for (int i = 0; i < num_removed && r.ok; i++) {
            r.varint(); // removed component type id
        }
        return item;
    }

    void on_play(int id, Reader& r, double pkt_t,
                 const std::function<void(const TeleportData&)>& on_teleport = nullptr,
                 const std::function<void(double, double, double, bool)>& on_velocity = nullptr) {
        {

            if (id == mc_proto::active().s2c_play_login) do {
                {
                { int eid = r.i32(); if (r.ok) entityId = eid; }
                int hc = r.u8();
                if (r.ok) is_hardcore.store(hc != 0);
                xp_total.store(0);
                clear_death_cause();
                int nd = r.varint();
                for (int i = 0; i < nd; i++) r.str();
                r.varint(); r.varint(); r.varint(); r.u8(); r.u8(); r.u8();
                r.varint();                      // dimension type
                std::string dim = r.str();
                r.u64();                         // hashed seed
                int gm = r.u8();
                if (r.ok) {
                    dimension = dim; gameMode = gm;
                    if (dim.find("the_nether") != std::string::npos || dim.find("nether") != std::string::npos) {
                        dimension_kind.store(1); world->minY = 0; world->height = 256;
                    } else if (dim.find("the_end") != std::string::npos || dim.find("end") != std::string::npos) {
                        dimension_kind.store(2); world->minY = 0; world->height = 256;
                    } else {
                        dimension_kind.store(0); world->minY = -64; world->height = 384;
                    }
                }
                world->clear(); chunksLoaded = 0;
                clear_entities_state();
                reset_movement_attributes();
                {
                    std::lock_guard<std::mutex> l(suggestMtx);
                    server_suggestions.clear();
                    server_root_commands.clear();
                    custom_chat_completions.clear();
                    suggest_id_to_query.clear();
                    suggest_resp_id = -1;
                }
                suggest_version.fetch_add(1);
                loadedSent = false;
                {
                    std::lock_guard<std::mutex> l(sync.m);
                    sync.has_spawned = false;
                }
                add_chat("[info] joined " + dim + ", gamemode " + std::to_string(gm));
                // Vanilla sends ServerboundPlayerLoadedPacket from ClientPacketListener
                // right after login handling (not with the first teleport confirm).
                if (!loadedSent) { loadedSent = true; Writer pl; send_packet(mc_proto::active().c2s_play_player_loaded, pl.b); }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_respawn) do {
                {
                r.varint();                      // dimension type
                std::string dim = r.str();       // dimension identifier
                r.u64();                         // hashed seed
                int gm = r.u8();                 // gameType
                r.u8();                          // previousGameType
                r.u8();                          // isDebug
                r.u8();                          // isFlat
                if (r.u8()) {                    // has last death location
                    r.str(); r.u64();
                }
                r.varint();                      // portal cooldown
                r.varint();                      // sea level
                r.u8();                          // dataToKeep
                if (r.ok) {
                    dimension = dim; gameMode = gm;
                    if (dim.find("the_nether") != std::string::npos || dim.find("nether") != std::string::npos) {
                        dimension_kind.store(1); world->minY = 0; world->height = 256;
                    } else if (dim.find("the_end") != std::string::npos || dim.find("end") != std::string::npos) {
                        dimension_kind.store(2); world->minY = 0; world->height = 256;
                    } else {
                        dimension_kind.store(0); world->minY = -64; world->height = 384;
                    }
                    world->clear(); chunksLoaded = 0;
                    clear_entities_state();
                    reset_movement_attributes();
                    health = 20.0f;
                    food = 20;
                    xp_total.store(0);
                    clear_death_cause();
                    {
                        std::lock_guard<std::mutex> l(sync.m);
                        sync.has_spawned = false;
                    }
                    add_chat("[info] respawned in " + dim);
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_player_pos) do {
                {
                int tid = r.varint();
                double x = r.f64(), y = r.f64(), z = r.f64(), vx = r.f64(), vy = r.f64(), vz = r.f64();
                float yaw = r.f32(), pitch = r.f32();
                int flags = r.i32();
                if (!r.ok) break;
                if (on_teleport) {
                    on_teleport(TeleportData{tid, x, y, z, vx, vy, vz, yaw, pitch, flags});
                } else {
                    send_teleport_ack(tid, x, y, z, yaw, pitch);
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_entity_motion) do {
                {
                int eid = r.varint();
                double fx = 0.0, fy = 0.0, fz = 0.0;
                r.lp_vec3(fx, fy, fz);
                if (r.ok) {
                    int self = entityId.load();
                    log_debug("[RECV_MOTION] eid=" + std::to_string(eid) + " self=" + std::to_string(self) +
                              " vel=(" + std::to_string(fx) + ", " + std::to_string(fy) + ", " + std::to_string(fz) + ")" +
                              (eid == self ? " APPLIED" : " entity"));
                    if (eid == self && on_velocity) {
                        on_velocity(fx, fy, fz, false);
                    } else {
                        std::lock_guard<std::mutex> l(entitiesMtx);
                        auto it = entities.find(eid);
                        if (it != entities.end()) {
                            it->second.mvx = fx;
                            it->second.mvy = fy;
                            it->second.mvz = fz;
                            it->second.vx = (int)(fx * 8000.0);
                            it->second.vy = (int)(fy * 8000.0);
                            it->second.vz = (int)(fz * 8000.0);
                            if (fx * fx + fy * fy + fz * fz > 1e-8) {
                                it->second.in_ground = false;
                            }
                        }
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_held_slot) do {
                {
                int slot = r.varint();
                if (r.ok && slot >= 0 && slot < 9) {
                    server_held_slot = slot;
                    server_held_slot_ver++;
                    log_debug("[RECV_HELD_SLOT] slot=" + std::to_string(slot));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_equipment) do {
                {
                int eid = r.varint();
                while (r.ok && r.left() > 0) {
                    uint8_t sb = r.u8();
                    if (!r.ok) break;
                    int slot = sb & 0x7F;
                    SlotItem item = read_item_stack(r);
                    if (!r.ok) break;
                    {
                        std::lock_guard<std::mutex> l(entitiesMtx);
                        auto it = entities.find(eid);
                        if (it != entities.end()) {
                            if (slot == 0) it->second.main_hand = item;
                            else if (slot == 1) it->second.off_hand = item;
                            else if (slot >= 2 && slot <= 5) it->second.armor[slot - 2] = item;
                        } else {
                            PendingEquip& pe = pending_entity_equipment[eid];
                            if (slot == 0) { pe.main_hand = item; pe.has_main = true; }
                            else if (slot == 1) { pe.off_hand = item; pe.has_off = true; }
                            else if (slot >= 2 && slot <= 5) { pe.armor[slot - 2] = item; pe.has_armor[slot - 2] = true; }
                        }
                    }
                    if (slot == 0 || slot == 1) {
                        log_debug("[RECV_EQUIPMENT] eid=" + std::to_string(eid) + " slot=" + std::to_string(slot) +
                                  " item=" + std::to_string(item.id) + " cnt=" + std::to_string(item.count));
                    }
                    if ((sb & 0x80) == 0) break;
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_damage_event) do {
                {
                int eid = r.varint();
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        it->second.hurt_time = 0.5f;
                        it->second.limb_swing_amount = 1.5f;
                        it->second.render_limb_swing_amount = 1.0f;
                        it->second.render_delay = std::min(it->second.render_delay, 0.075);
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_entity_event) do {
                {
                int eid = r.i32();
                uint8_t ev = r.u8();
                if (r.ok && (ev == 2 || ev == 3)) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        it->second.hurt_time = 0.5f;
                        it->second.limb_swing_amount = 1.5f;
                        it->second.render_limb_swing_amount = 1.0f;
                        it->second.render_delay = std::min(it->second.render_delay, 0.075);
                        if (ev == 3 && it->second.death_time <= 0.0f) it->second.death_time = 0.001f;
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_explode) do {
                {
                r.f64(); r.f64(); r.f64(); // center
                r.f32();                   // radius
                r.i32();                   // blockCount
                if (r.u8()) {              // playerKnockback present
                    double kx = r.f64(), ky = r.f64(), kz = r.f64();
                    if (r.ok && on_velocity) {
                        log_debug("[RECV_EXPLODE_KB] vel=(" + std::to_string(kx) + ", " + std::to_string(ky) + ", " + std::to_string(kz) + ")");
                        on_velocity(kx, ky, kz, true);
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_chunk) do {
                on_chunk(r); break;
            } while (0);
            else if (id == mc_proto::active().s2c_play_light_update) do {
                {
                int cx = r.varint(), cz = r.varint();
                auto c = world->find(cx, cz);
                if (c && r.ok) {
                    std::vector<int> touched;
                    {
                        std::unique_lock<std::shared_mutex> l(world->mtx);
                        read_light_data(r, *c, &touched);
                        if (!touched.empty()) {
                            for (int s : touched) {
                                world->dirtySections.insert({cx, cz, s});
                                if (s > 0) world->dirtySections.insert({cx, cz, s - 1});
                                if (s + 1 < c->nsec) world->dirtySections.insert({cx, cz, s + 1});
                                world->mark_dirty_locked(cx - 1, cz, s);
                                world->mark_dirty_locked(cx + 1, cz, s);
                                world->mark_dirty_locked(cx, cz - 1, s);
                                world->mark_dirty_locked(cx, cz + 1, s);
                            }
                        } else {
                            for (int s = 0; s < c->nsec; s++) {
                                world->dirtySections.insert({cx, cz, s});
                                world->mark_dirty_locked(cx - 1, cz, s);
                                world->mark_dirty_locked(cx + 1, cz, s);
                                world->mark_dirty_locked(cx, cz - 1, s);
                                world->mark_dirty_locked(cx, cz + 1, s);
                            }
                        }
                    }
                    static int s_light_logs = 0;
                    if (s_light_logs < 40) {
                        s_light_logs++;
                        log_debug("[RECV_LIGHT_UPDATE] cx=" + std::to_string(cx) + " cz=" + std::to_string(cz) +
                                  " ok=" + std::to_string((int)r.ok) + " left=" + std::to_string(r.left()) +
                                  " touched=" + std::to_string(touched.size()));
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_chunk_batch_finished) do {
                {
                r.varint();
                Writer w; w.f32(20.0f); send_play(mc_proto::active().c2s_play_chunk_batch_recv, w);
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_block_destruction) do {
                {
                int breaker_id = r.varint();
                int64_t p = (int64_t)r.u64();
                int wx = (int)(p >> 38), wy = (int)(p << 52 >> 52), wz = (int)(p << 26 >> 38);
                int stage = (int)(int8_t)r.u8();
                if (r.ok) {
                    std::unique_lock<std::shared_mutex> l(world->mtx);
                    if (stage >= 0 && stage <= 9) {
                        world->block_breaks[breaker_id] = {wx, wy, wz, stage};
                    } else {
                        world->block_breaks.erase(breaker_id);
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_block_entity_data) do {
                {
                int64_t p = (int64_t)r.u64();
                int wx = (int)(p >> 38), wy = (int)(p << 52 >> 52), wz = (int)(p << 26 >> 38);
                int be_type = r.varint();
                int tt = r.u8();
                if ((be_type == 7 || be_type == 8) && tt == 10) {
                    SignData sd;
                    parse_sign_nbt(r, sd);
                    if (r.ok) world->set_sign(wx, wy, wz, sd);
                } else if (tt != 0) {
                    nbt_skip(r, tt);
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_block_update) do {
                {
                int64_t p = (int64_t)r.u64(); int st = mc_proto::remap().block_s2c(r.varint());
                int x = (int)(p >> 38), y = (int)(p << 52 >> 52), z = (int)(p << 26 >> 38);
                { uint16_t old_st = world->get(x, y, z); world->set(x, y, z, (uint16_t)st); if (old_st != 0 && st == 0) push_break_fx(x, y, z, old_st); }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_section_blocks_update) do {
                {
                int64_t p = (int64_t)r.u64();
                int sx = (int)(p >> 42), sy = (int)(p << 44 >> 44), sz = (int)(p << 22 >> 42);
                int n = r.varint();
                for (int i = 0; i < n && r.ok; i++) {
                    int64_t v = r.varlong();
                    int st = mc_proto::remap().block_s2c((int)(v >> 12)), l = (int)(v & 0xFFF);
                    { int wx_ = sx * 16 + ((l >> 8) & 15), wy_ = sy * 16 + (l & 15), wz_ = sz * 16 + ((l >> 4) & 15); uint16_t old_st = world->get(wx_, wy_, wz_); world->set(wx_, wy_, wz_, (uint16_t)st); if (old_st != 0 && st == 0 && n <= 64) push_break_fx(wx_, wy_, wz_, old_st); }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_keep_alive) do {
                { Writer w; w.u64(r.u64()); send_play(mc_proto::active().c2s_play_keep_alive, w); break; }
            } while (0);
            else if (id == mc_proto::active().s2c_play_ping) do {
                { Writer w; w.u32(r.u32()); send_play(mc_proto::active().c2s_play_pong, w); break; }
            } while (0);
            else if (id == mc_proto::active().s2c_play_disconnect) do {
                fail("Kicked: " + read_nbt_text(r)); break;
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_action_bar) do {
                {
                std::string t = read_nbt_text(r);
                if (r.ok) {
                    std::lock_guard<std::mutex> l(overlayMtx);
                    if (t.empty()) {
                        action_bar_text.clear();
                        action_bar_timer = 0.0f;
                    } else {
                        action_bar_text = t;
                        action_bar_timer = 3.5f;
                    }
                }
                log_debug("[RECV_ACTION_BAR] ok=" + std::to_string((int)r.ok) + " text=" + t);
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_cmd_suggestions) do {
                {
                int rid = r.varint();
                int start = r.varint();
                int len = r.varint();
                int cnt = r.varint();
                if (!r.ok || cnt < 0 || cnt > 1000) break;
                std::vector<CommandSuggestion> list;
                list.reserve((size_t)cnt);
                for (int i = 0; i < cnt && r.ok; i++) {
                    std::string text = r.str();
                    bool has_tip = (r.u8() != 0);
                    std::string tip = has_tip ? read_nbt_text(r) : std::string();
                    list.push_back({std::move(text), std::move(tip)});
                }
                if (r.ok) {
                    std::lock_guard<std::mutex> l(suggestMtx);
                    std::string q;
                    auto itq = suggest_id_to_query.find(rid);
                    if (itq != suggest_id_to_query.end()) q = itq->second;
                    suggest_resp_id = rid;
                    suggest_start = std::max(0, start);
                    suggest_length = std::max(0, len);
                    suggest_resp_query = q;
                    server_suggestions = std::move(list);
                    if (q == "/") {
                        server_root_commands.clear();
                        for (const auto& s : server_suggestions) {
                            server_root_commands.push_back("/" + s.text);
                        }
                    }
                    log_debug("[RECV_CMD_SUG] id=" + std::to_string(rid) + " q='" + q +
                              "' start=" + std::to_string(start) + " len=" + std::to_string(len) +
                              " cnt=" + std::to_string((int)server_suggestions.size()));
                    suggest_version.fetch_add(1);
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_custom_chat_completions) do {
                {
                int action = r.varint(); // 0=add, 1=remove, 2=set
                int cnt = r.varint();
                if (!r.ok || cnt < 0 || cnt > 2000) break;
                std::vector<std::string> entries;
                entries.reserve((size_t)cnt);
                for (int i = 0; i < cnt && r.ok; i++) entries.push_back(r.str());
                if (r.ok) {
                    std::lock_guard<std::mutex> l(suggestMtx);
                    if (action == 2) {
                        custom_chat_completions = std::move(entries);
                    } else if (action == 0) {
                        for (auto& e : entries) {
                            if (std::find(custom_chat_completions.begin(), custom_chat_completions.end(), e) == custom_chat_completions.end()) {
                                custom_chat_completions.push_back(std::move(e));
                            }
                        }
                    } else if (action == 1) {
                        for (const auto& e : entries) {
                            custom_chat_completions.erase(
                                std::remove(custom_chat_completions.begin(), custom_chat_completions.end(), e),
                                custom_chat_completions.end());
                        }
                    }
                    suggest_version.fetch_add(1);
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_system_chat) do {
                {
                std::string t = read_nbt_text(r);
                bool is_action_bar = (r.ok && r.left() > 0) ? (r.u8() != 0) : false;
                if (r.ok) {
                    if (is_action_bar) {
                        std::lock_guard<std::mutex> l(overlayMtx);
                        if (t.empty()) {
                            action_bar_text.clear();
                            action_bar_timer = 0.0f;
                        } else {
                            action_bar_text = t;
                            action_bar_timer = 3.5f;
                        }
                        log_debug("[RECV_SYS_ACTION_BAR] text=" + t);
                    } else if (!t.empty()) {
                        add_chat(t);
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_title) do {
                {
                std::string t = read_nbt_text(r);
                if (r.ok) {
                    std::lock_guard<std::mutex> l(overlayMtx);
                    title_text = t;
                    float dur = (float)(title_fade_in + title_stay + title_fade_out) / 20.0f;
                    title_timer = std::max(1.5f, dur);
                    log_debug("[RECV_TITLE] text=" + t + " dur=" + std::to_string(title_timer));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_subtitle) do {
                {
                std::string t = read_nbt_text(r);
                if (r.ok) {
                    std::lock_guard<std::mutex> l(overlayMtx);
                    subtitle_text = t;
                    if (!t.empty()) {
                        float dur = (float)(title_fade_in + title_stay + title_fade_out) / 20.0f;
                        title_timer = std::max(1.5f, dur);
                    }
                    log_debug("[RECV_SUBTITLE] text=" + t + " dur=" + std::to_string(title_timer));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_titles_anim) do {
                {
                int fi = r.i32(), st = r.i32(), fo = r.i32(); // fadeIn, stay, fadeOut ticks
                if (r.ok) {
                    std::lock_guard<std::mutex> l(overlayMtx);
                    if (fi >= 0) title_fade_in = fi;
                    if (st >= 0) title_stay = st;
                    if (fo >= 0) title_fade_out = fo;
                    if (title_timer > 0.0f) {
                        float dur = (float)(title_fade_in + title_stay + title_fade_out) / 20.0f;
                        title_timer = std::max(title_timer, dur);
                    }
                    log_debug("[RECV_TITLES_ANIM] fi=" + std::to_string(fi) + " stay=" + std::to_string(st) + " fo=" + std::to_string(fo));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_clear_titles) do {
                {
                bool reset = r.left() ? (r.u8() != 0) : false;
                std::lock_guard<std::mutex> l(overlayMtx);
                title_text.clear();
                subtitle_text.clear();
                title_timer = 0.0f;
                if (reset) {
                    title_fade_in = 10;
                    title_stay = 70;
                    title_fade_out = 20;
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_boss_event) do {
                {
                if (r.left() >= 16) {
                    std::string uuid((const char*)r.p + r.o, 16); r.skip(16);
                    int action = r.varint();
                    std::lock_guard<std::mutex> l(overlayMtx);
                    if (action == 0) { // Add
                        std::string title = read_nbt_text(r);
                        float health = r.f32();
                        int color = r.varint();
                        int div = r.varint();
                        uint8_t flags = r.u8();
                        boss_bars[uuid] = {title, health, color, div, flags};
                    } else if (action == 1) { // Remove
                        boss_bars.erase(uuid);
                    } else if (action == 2) { // Update Progress
                        float health = r.f32();
                        auto it = boss_bars.find(uuid);
                        if (it != boss_bars.end()) it->second.health = health;
                    } else if (action == 3) { // Update Title
                        std::string title = read_nbt_text(r);
                        auto it = boss_bars.find(uuid);
                        if (it != boss_bars.end()) it->second.title = title;
                    } else if (action == 4) { // Update Style
                        int color = r.varint();
                        int div = r.varint();
                        auto it = boss_bars.find(uuid);
                        if (it != boss_bars.end()) { it->second.color = color; it->second.divisions = div; }
                    } else if (action == 5) { // Update Flags
                        uint8_t flags = r.u8();
                        auto it = boss_bars.find(uuid);
                        if (it != boss_bars.end()) it->second.flags = flags;
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_disguised_chat) do {
                {
                std::string t = read_nbt_text(r);
                if (r.ok && !t.empty()) add_chat(t);
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_player_chat) do {
                {
                r.varint();
                if (r.left() < 16) { r.ok = false; break; }
                std::string uuid((const char*)r.p + r.o, 16); r.skip(16);
                r.varint();
                if (r.u8()) r.skip(256);
                std::string content = r.str();
                if (r.ok) add_chat("<" + player_name(uuid) + "> " + content, false);
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_tab_list) do {
                {
                std::string hdr = read_nbt_text(r);
                std::string ftr = read_nbt_text(r);
                std::lock_guard<std::mutex> l(overlayMtx);
                tab_header = hdr;
                tab_footer = ftr;
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_player_info_update) do {
                {
                uint8_t actions = r.u8();
                int n = r.varint();
                for (int i = 0; i < n && r.ok; i++) {
                    if (r.left() < 16) { r.ok = false; break; }
                    std::string uuid((const char*)r.p + r.o, 16); r.skip(16);
                    if (actions & 1) {
                        std::string name = r.str();
                        int np = r.varint();
                        PlayerSkinInfo parsed_skin;
                        bool has_skin = false;
                        for (int k = 0; k < np && r.ok; k++) {
                            std::string pname = r.str();
                            std::string pval = r.str();
                            if (r.u8()) r.str();
                            if (pname == "textures") {
                                PlayerSkinInfo tmp;
                                if (parse_skin_property(pval, tmp)) {
                                    parsed_skin = tmp;
                                    has_skin = true;
                                }
                            }
                        }
                        {
                            std::lock_guard<std::mutex> sl(skinsMtx);
                            names[uuid] = name;
                            if (has_skin) {
                                player_skins[uuid] = parsed_skin;
                            }
                        }
                        {
                            std::lock_guard<std::mutex> el(entitiesMtx);
                            for (auto& kv : entities) {
                                if (memcmp(kv.second.uuid, uuid.data(), 16) == 0) {
                                    kv.second.name = name;
                                    if (has_skin) {
                                        kv.second.skin_url = parsed_skin.url;
                                        kv.second.is_slim = parsed_skin.is_slim;
                                    }
                                }
                            }
                        }
                    }
                    if (actions & 2) { if (r.u8()) { r.skip(8); int kl = r.varint(); r.skip(kl); int sl = r.varint(); r.skip(sl); } }
                    if (actions & 4) r.varint();
                    if (actions & 8) r.u8();
                    if (actions & 16) r.varint();
                    if (actions & 32) { if (r.u8()) read_nbt_text(r); }
                    if (actions & 64) r.varint();
                    if (actions & 128) r.u8();
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_open_screen) do {
                {
                int containerId = r.varint();
                int menuType = mc_proto::remap().menu_s2c(r.varint());
                std::string title = read_nbt_text(r);
                log_debug("[RECV_OPEN_SCREEN] cid=" + std::to_string(containerId) + " type=" + std::to_string(menuType) + " title=" + title);
                open_container_id = containerId;
                open_container_type = menuType;
                open_container_title = title;
                open_container_slot_count = 0;
                reset_container_props();
                {
                    std::lock_guard<std::mutex> l(slotsMtx);
                    open_container_slots.clear();
                }
                inventory_requested = true;
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_abilities) do {
                {
                int fl = r.u8();
                if (r.ok) {
                    mayFly = (fl & 4) != 0;
                    // instabuild flag (0x08) == creative: keep gameMode in sync (hides survival HUD)
                    if (fl & 8) gameMode = 1;
                    else if (gameMode.load() == 1) gameMode = 0;
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_game_event) do {
                {
                int ev = r.u8(); float v = r.f32();
                if (r.ok && ev == 3) gameMode = (int)v;
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_experience) do {
                {
                float prog = r.f32(); int lvl = r.varint(); int tot = r.varint();
                if (r.ok) {
                    xp_progress.store(std::clamp(prog, 0.0f, 1.0f));
                    xp_level.store(std::max(0, lvl));
                    xp_total.store(std::max(0, tot));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_player_combat_kill) do {
                {
                int pid = r.varint();
                std::string msg = read_nbt_text(r);
                if (r.ok && pid == entityId.load()) {
                    {
                        std::lock_guard<std::mutex> l(overlayMtx);
                        death_cause = msg;
                    }
                    log_debug("[RECV_COMBAT_KILL] pid=" + std::to_string(pid) + " msg=" + msg);
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_health) do {
                {
                float h = r.f32(); int fd = r.varint();
                if (r.ok) { health = h; food = fd; }
                log_debug("[RECV_HEALTH] h=" + std::to_string(h) + " food=" + std::to_string(fd));
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_time) do {
                {
                (void)r.u64(); // gameTime
                int n = r.varint();
                if (r.ok && n >= 0 && n <= 64) {
                    for (int i = 0; i < n && r.ok; i++) {
                        int clock_id = r.varint();
                        int64_t total_ticks = r.varlong();
                        float partial_tick = r.f32();
                        float rate = r.f32();
                        (void)partial_tick;
                        if (r.ok && (clock_id == overworld_clock_id || (!has_overworld_clock_id && i == 0))) {
                            dayTimeExact.store((double)total_ticks + (double)partial_tick);
                            dayTimeRate.store(rate);
                            int64_t prev = dayTime.exchange(total_ticks);
                            if (!has_time_sync || std::abs(total_ticks - prev) >= 100) {
                                has_time_sync = true;
                                log_debug("[RECV_TIME] clock=" + std::to_string(clock_id) +
                                          " ticks=" + std::to_string(total_ticks) +
                                          " rate=" + std::to_string(rate));
                            }
                        }
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_update_attributes) do {
                {
                int eid = r.varint();
                int n = r.varint();
                for (int i = 0; i < n && r.ok; i++) {
                    int attr_id = r.varint();
                    double base_val = r.f64();
                    int nm = r.varint();
                    struct AttrMod { std::string id; double amount; int op; };
                    std::vector<AttrMod> mods;
                    mods.reserve(nm > 0 && nm < 64 ? nm : 0);
                    for (int k = 0; k < nm && r.ok; k++) {
                        std::string mod_id = r.str();
                        double amount = r.f64();
                        int op = (int8_t)r.u8();
                        mods.push_back({std::move(mod_id), amount, op});
                    }
                    if (!r.ok) break;
                    if (eid == entityId.load() && attr_id == 26) { // 26 = minecraft:movement_speed in 26.2
                        double v = base_val;
                        bool has_eff_mod = false;
                        for (const auto& m : mods) {
                            if (m.id.find("effect.speed") != std::string::npos || m.id.find("effect.slowness") != std::string::npos) {
                                has_eff_mod = true;
                            }
                            if (m.id == "minecraft:sprinting") continue;
                            if (m.op == 0) v += m.amount;
                        }
                        double mul1 = 1.0;
                        for (const auto& m : mods) {
                            if (m.id == "minecraft:sprinting") continue;
                            if (m.op == 1) mul1 += m.amount;
                        }
                        v *= mul1;
                        for (const auto& m : mods) {
                            if (m.id == "minecraft:sprinting") continue;
                            if (m.op == 2) v *= (1.0 + m.amount);
                        }
                        v = std::max(0.0, v);
                        moveSpeed = (float)v;
                        moveSpeedHasEffectMod = has_eff_mod;
                        moveSpeedFromServer = true;
                        log_debug("[ATTR] movement_speed=" + std::to_string(v) +
                                  " (base=" + std::to_string(base_val) + ", mods=" + std::to_string(nm) +
                                  ", effMod=" + std::to_string((int)has_eff_mod) + ")");
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_update_mob_effect) do {
                {
                int eid = r.varint();
                int eff = r.varint();
                int amp = r.varint();
                r.varint();      // duration ticks
                r.u8();          // flags
                if (!r.ok) break;
                if (eid == entityId.load()) {
                    // 0 = speed, 1 = slowness (registries.json). Vanilla applies these to
                    // the MOVEMENT_SPEED attribute on the client too; ignoring them made us
                    // walk 20%/level slower than Grim's prediction.
                    if (eff == mc_proto::effect_id::SPEED) speedAmp = amp;
                    else if (eff == mc_proto::effect_id::SLOWNESS) slowAmp = amp;
                    else if (eff == mc_proto::effect_id::HASTE) hasteAmp = amp;
                    else if (eff == mc_proto::effect_id::MINING_FATIGUE) miningFatigueAmp = amp;
                    else if (eff == mc_proto::effect_id::JUMP_BOOST) jumpAmp = amp;
                    log_debug("[EFFECT] id=" + std::to_string(eff) + " amp=" + std::to_string(amp) +
                              " speedMul=" + std::to_string(effectSpeedMul()));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_remove_mob_effect) do {
                {
                int eid = r.varint();
                int eff = r.varint();
                if (r.ok && eid == entityId.load()) {
                    if (eff == mc_proto::effect_id::SPEED) speedAmp = -1;
                    else if (eff == mc_proto::effect_id::SLOWNESS) slowAmp = -1;
                    else if (eff == mc_proto::effect_id::HASTE) hasteAmp = -1;
                    else if (eff == mc_proto::effect_id::MINING_FATIGUE) miningFatigueAmp = -1;
                    else if (eff == mc_proto::effect_id::JUMP_BOOST) jumpAmp = -1;
                    log_debug("[EFFECT_REMOVE] id=" + std::to_string(eff) +
                              " speedMul=" + std::to_string(effectSpeedMul()));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_start_config) do {
                {
                Writer w; send_play(mc_proto::active().c2s_play_cfg_ack, w);
                state = CONFIG;
                overworld_clock_id = 0;
                has_overworld_clock_id = false;
                has_time_sync = false;
                dayTime = 1000;
                dayTimeExact = 1000.0;
                dayTimeRate = 1.0f;
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_container_close) do {
                {
                r.varint();
                log_debug("[RECV_CLOSE_WINDOW]");
                {
                    std::lock_guard<std::mutex> l(slotsMtx);
                    sync_open_container_to_player_locked();
                    open_container_slots.clear();
                }
                open_container_slot_count = 0;
                open_container_id = 0;
                open_container_type = 0;
                open_container_title.clear();
                reset_container_props();
                container_close_requested = true;
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_container_set_content) do {
                {
                int containerId = r.varint();
                int stateId = r.varint();
                int count = r.varint();
                std::vector<SlotItem> items;
                items.reserve(count > 0 && count < 256 ? count : 0);
                for (int i = 0; i < count && r.ok; i++) {
                    items.push_back(read_item_stack(r));
                }
                SlotItem carried = read_item_stack(r);
                log_debug("[RECV_CONTAINER_CONTENT] cid=" + std::to_string(containerId) + " state=" + std::to_string(stateId) + " count=" + std::to_string(count) + " ok=" + std::to_string(r.ok));
                if (r.ok) {
                    std::lock_guard<std::mutex> l(slotsMtx);
                    carried_item = carried;
                    carried_version++;
                    if (containerId == 0) {
                        player_state_id = stateId;
                        for (size_t i = 0; i < items.size() && i < player_slots.size(); i++) {
                            player_slots[i] = items[i];
                        }
                    } else if (containerId == open_container_id.load()) {
                        open_container_state_id = stateId;
                        open_container_slots = items;
                        open_container_slot_count = (int)items.size();
                        sync_open_container_to_player_locked();
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_container_set_data) do {
                {
                int containerId = r.varint();
                int prop = (int16_t)r.u16();
                int val = (int16_t)r.u16();
                if (r.ok && containerId == open_container_id.load()) {
                    if (prop == 0) container_prop_lit_time = val;
                    else if (prop == 1) container_prop_lit_duration = val;
                    else if (prop == 2) container_prop_cook_time = val;
                    else if (prop == 3) container_prop_cook_total = (val > 0 ? val : 200);
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_container_set_slot) do {
                {
                int containerId = r.varint();
                int stateId = r.varint();
                int slot = (int16_t)r.u16();
                SlotItem item = read_item_stack(r);
                log_debug("[RECV_CONTAINER_SLOT] cid=" + std::to_string(containerId) + " state=" + std::to_string(stateId) + " slot=" + std::to_string(slot) +
                          " item=" + std::to_string(item.id) + " cnt=" + std::to_string(item.count) + " ok=" + std::to_string(r.ok));
                if (r.ok) {
                    std::lock_guard<std::mutex> l(slotsMtx);
                    if (slot == -1) {
                        carried_item = item;
                        carried_version++;
                    } else if (containerId == 0) {
                        player_state_id = stateId;
                        if (slot >= 0 && slot < (int)player_slots.size()) {
                            player_slots[slot] = item;
                        }
                    } else if (containerId == open_container_id.load()) {
                        open_container_state_id = stateId;
                        if (slot >= 0) {
                            if (slot >= (int)open_container_slots.size()) {
                                open_container_slots.resize(slot + 1);
                            }
                            open_container_slots[slot] = item;
                            sync_open_container_to_player_locked();
                        }
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_cursor_item) do {
                {
                SlotItem item = read_item_stack(r);
                log_debug("[RECV_CURSOR_ITEM] item=" + std::to_string(item.id) + " cnt=" + std::to_string(item.count) + " ok=" + std::to_string(r.ok));
                if (r.ok) {
                    std::lock_guard<std::mutex> l(slotsMtx);
                    carried_item = item;
                    carried_version++;
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_player_inv) do {
                {
                int inv_slot = r.varint();
                SlotItem item = read_item_stack(r);
                log_debug("[RECV_PLAYER_INV] inv_slot=" + std::to_string(inv_slot) + " item=" + std::to_string(item.id) + " cnt=" + std::to_string(item.count) + " ok=" + std::to_string(r.ok));
                if (r.ok) {
                    // Protocol 776: inventory slot mapping: 0..8 is hotbar, 9..35 is main inventory
                    // Maps to container 0 slots: hotbar -> 36..44; main -> 9..35
                    int container_slot = -1;
                    if (inv_slot >= 0 && inv_slot < 9) container_slot = 36 + inv_slot;
                    else if (inv_slot >= 9 && inv_slot < 36) container_slot = inv_slot;
                    if (container_slot >= 0 && container_slot < (int)player_slots.size()) {
                        std::lock_guard<std::mutex> l(slotsMtx);
                        player_slots[container_slot] = item;
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_add_entity) do {
                {
                int eid = r.varint();
                uint8_t uuid[16];
                if (r.left() >= 16) {
                    memcpy(uuid, r.p + r.o, 16);
                    r.skip(16);
                }
                int type = mc_proto::remap().entity_s2c(r.varint());
                double x = r.f64(), y = r.f64(), z = r.f64();
                double evx = 0.0, evy = 0.0, evz = 0.0;
                r.lp_vec3(evx, evy, evz);
                float pitch = (float)(int8_t)r.u8() * (360.0f / 256.0f);
                float yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
                float head_yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
                int data = r.varint();
                int vx = (int)(evx * 8000.0);
                int vy = (int)(evy * 8000.0);
                int vz = (int)(evz * 8000.0);
                if (r.ok) {
                    Entity ent;
                    ent.id = eid;
                    memcpy(ent.uuid, uuid, 16);
                    ent.type = type;
                    if (type == 73 || type == 60) {
                        ent.frame_bx = (int)std::floor(x);
                        ent.frame_by = (int)std::floor(y);
                        ent.frame_bz = (int)std::floor(z);
                        Entity::compute_item_frame_center(ent.frame_bx, ent.frame_by, ent.frame_bz, data, x, y, z);
                    }
                    ent.x = x; ent.y = y; ent.z = z;
                    ent.prev_x = x; ent.prev_y = y; ent.prev_z = z;
                    ent.tick_prev_x = ent.tick_x = ent.render_x = x;
                    ent.tick_prev_y = ent.tick_y = ent.render_y = y;
                    ent.tick_prev_z = ent.tick_z = ent.render_z = z;
                    ent.pitch = pitch; ent.yaw = yaw; ent.head_yaw = head_yaw;
                    ent.tick_prev_pitch = ent.tick_pitch = ent.render_pitch = pitch;
                    ent.tick_prev_yaw = ent.tick_yaw = ent.render_yaw = yaw;
                    ent.tick_prev_head_yaw = ent.tick_head_yaw = ent.render_head_yaw = head_yaw;
                    ent.tick_prev_body_yaw = ent.tick_body_yaw = ent.body_yaw = yaw;
                    ent.render_inited = true;
                    ent.data = data;
                    ent.mvx = evx; ent.mvy = evy; ent.mvz = evz;
                    ent.vx = vx; ent.vy = vy; ent.vz = vz;
                    init_entity_dimensions(ent);
                    push_entity_snapshot(ent, pkt_t, true);
                    if (ent.is_projectile && (evx * evx + evy * evy + evz * evz > 1e-8)) {
                        const double r2d = 180.0 / 3.14159265358979323846;
                        double h = std::hypot(evx, evz);
                        float pyaw = (float)(std::atan2(evx, evz) * r2d);
                        float ppitch = (float)(std::atan2(evy, h) * r2d);
                        ent.yaw = ent.tick_prev_yaw = ent.tick_yaw = ent.render_yaw = pyaw;
                        ent.pitch = ent.tick_prev_pitch = ent.tick_pitch = ent.render_pitch = ppitch;
                    }
                    if (ent.is_player) {
                        std::string ustr((const char*)uuid, 16);
                        ent.name = player_name(ustr);
                        {
                            std::lock_guard<std::mutex> sl(skinsMtx);
                            auto sit = player_skins.find(ustr);
                            if (sit != player_skins.end()) {
                                ent.skin_url = sit->second.url;
                                ent.is_slim = sit->second.is_slim;
                            }
                        }
                    }
                    {
                        std::lock_guard<std::mutex> l(entitiesMtx);
                        if ((ent.is_item || ent.type == 73 || ent.type == 60) && pending_entity_items.count(eid)) {
                            ent.item = pending_entity_items[eid];
                        }
                        pending_entity_items.erase(eid);
                        auto eq_it = pending_entity_equipment.find(eid);
                        if (eq_it != pending_entity_equipment.end()) {
                            if (eq_it->second.has_main) ent.main_hand = eq_it->second.main_hand;
                            if (eq_it->second.has_off) ent.off_hand = eq_it->second.off_hand;
                            for (int ai = 0; ai < 4; ai++) {
                                if (eq_it->second.has_armor[ai]) ent.armor[ai] = eq_it->second.armor[ai];
                            }
                            pending_entity_equipment.erase(eq_it);
                        }
                        entities[eid] = ent;
                    }
                    log_debug("[RECV_ADD_ENTITY] eid=" + std::to_string(eid) + " type=" + std::to_string(type) +
                              " pos=(" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) +
                              ") vel=(" + std::to_string(evx) + ", " + std::to_string(evy) + ", " + std::to_string(evz) +
                              ") proj=" + std::to_string((int)ent.is_projectile) + " name=" + ent.name);
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_animate) do {
                {
                int eid = r.varint();
                int action = r.u8();
                if (r.ok && (action == 0 || action == 2)) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) it->second.swing_progress = 1.0f;
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_hurt_anim) do {
                {
                int eid = r.varint();
                float hyaw = r.f32();
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        it->second.hurt_time = 0.5f;
                        it->second.hurt_dir = hyaw;
                        it->second.limb_swing_amount = 1.5f;
                        it->second.render_limb_swing_amount = 1.0f;
                        it->second.render_delay = std::min(it->second.render_delay, 0.075);
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_move_ent_pos) do {
                {
                int eid = r.varint();
                int16_t dx = (int16_t)r.u16();
                int16_t dy = (int16_t)r.u16();
                int16_t dz = (int16_t)r.u16();
                bool onGround = r.u8() != 0;
                (void)onGround;
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        Entity& ent = it->second;
                        ent.prev_x = ent.x;
                        ent.prev_y = ent.y;
                        ent.prev_z = ent.z;
                        ent.x = apply_vec_delta(ent.x, dx);
                        ent.y = apply_vec_delta(ent.y, dy);
                        ent.z = apply_vec_delta(ent.z, dz);
                        if (ent.is_projectile || ent.is_item) {
                            double d2 = (ent.x - ent.tick_x) * (ent.x - ent.tick_x) +
                                        (ent.y - ent.tick_y) * (ent.y - ent.tick_y) +
                                        (ent.z - ent.tick_z) * (ent.z - ent.tick_z);
                            double snap_d2 = ent.is_item ? 4.0 : 64.0;
                            if (d2 > snap_d2) {
                                ent.tick_prev_x = ent.tick_x = ent.x;
                                ent.tick_prev_y = ent.tick_y = ent.y;
                                ent.tick_prev_z = ent.tick_z = ent.z;
                                ent.lerp_steps = 0;
                            } else {
                                ent.lerp_steps = ent.is_item ? 3 : 2;
                            }
                        } else {
                            double rx_ref = ent.render_inited ? ent.render_x : ent.x;
                            double ry_ref = ent.render_inited ? ent.render_y : ent.y;
                            double rz_ref = ent.render_inited ? ent.render_z : ent.z;
                            double d2 = (ent.x - rx_ref) * (ent.x - rx_ref) +
                                        (ent.y - ry_ref) * (ent.y - ry_ref) +
                                        (ent.z - rz_ref) * (ent.z - rz_ref);
                            push_entity_snapshot(ent, pkt_t, d2 > 64.0);
                        }
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_move_ent_pos_rot) do {
                {
                int eid = r.varint();
                int16_t dx = (int16_t)r.u16();
                int16_t dy = (int16_t)r.u16();
                int16_t dz = (int16_t)r.u16();
                float yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
                float pitch = (float)(int8_t)r.u8() * (360.0f / 256.0f);
                bool onGround = r.u8() != 0;
                (void)onGround;
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        Entity& ent = it->second;
                        ent.prev_x = ent.x;
                        ent.prev_y = ent.y;
                        ent.prev_z = ent.z;
                        ent.x = apply_vec_delta(ent.x, dx);
                        ent.y = apply_vec_delta(ent.y, dy);
                        ent.z = apply_vec_delta(ent.z, dz);
                        ent.yaw = yaw;
                        ent.pitch = pitch;
                        if (ent.is_projectile || ent.is_item) {
                            double d2 = (ent.x - ent.tick_x) * (ent.x - ent.tick_x) +
                                        (ent.y - ent.tick_y) * (ent.y - ent.tick_y) +
                                        (ent.z - ent.tick_z) * (ent.z - ent.tick_z);
                            double snap_d2 = ent.is_item ? 4.0 : 64.0;
                            if (d2 > snap_d2) {
                                ent.tick_prev_x = ent.tick_x = ent.x;
                                ent.tick_prev_y = ent.tick_y = ent.y;
                                ent.tick_prev_z = ent.tick_z = ent.z;
                                ent.tick_prev_yaw = ent.tick_yaw = yaw;
                                ent.tick_prev_pitch = ent.tick_pitch = pitch;
                                ent.lerp_steps = 0;
                            } else {
                                ent.lerp_steps = ent.is_item ? 3 : 2;
                            }
                        } else {
                            double rx_ref = ent.render_inited ? ent.render_x : ent.x;
                            double ry_ref = ent.render_inited ? ent.render_y : ent.y;
                            double rz_ref = ent.render_inited ? ent.render_z : ent.z;
                            double d2 = (ent.x - rx_ref) * (ent.x - rx_ref) +
                                        (ent.y - ry_ref) * (ent.y - ry_ref) +
                                        (ent.z - rz_ref) * (ent.z - rz_ref);
                            push_entity_snapshot(ent, pkt_t, d2 > 64.0);
                        }
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_move_ent_rot) do {
                {
                int eid = r.varint();
                float yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
                float pitch = (float)(int8_t)r.u8() * (360.0f / 256.0f);
                bool onGround = r.u8() != 0;
                (void)onGround;
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        Entity& ent = it->second;
                        ent.yaw = yaw;
                        ent.pitch = pitch;
                        if (ent.is_projectile && ent.lerp_steps <= 0) ent.lerp_steps = 2;
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_rotate_head) do {
                {
                int eid = r.varint();
                float head_yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        it->second.head_yaw = head_yaw;
                        it->second.head_lerp_steps = 3;
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_remove_entities) do {
                {
                int count = r.varint();
                std::lock_guard<std::mutex> l(entitiesMtx);
                for (int i = 0; i < count && r.ok; i++) {
                    int eid = r.varint();
                    entities.erase(eid);
                    pending_entity_items.erase(eid);
                    pending_entity_equipment.erase(eid);
                    log_debug("[RECV_REMOVE_ENTITY] eid=" + std::to_string(eid));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_teleport_entity) do {
                {
                int eid = r.varint();
                double x = r.f64(), y = r.f64(), z = r.f64();
                double vx = r.f64(), vy = r.f64(), vz = r.f64();
                float yaw = r.f32(), pitch = r.f32();
                int relatives = r.i32();
                bool onGround = r.u8() != 0;
                (void)onGround;
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        Entity& ent = it->second;
                        ent.prev_x = ent.x;
                        ent.prev_y = ent.y;
                        ent.prev_z = ent.z;
                        ent.x = (relatives & 1) ? ent.x + x : x;
                        ent.y = (relatives & 2) ? ent.y + y : y;
                        ent.z = (relatives & 4) ? ent.z + z : z;
                        ent.yaw = (relatives & 8) ? ent.yaw + yaw : yaw;
                        ent.pitch = (relatives & 16) ? ent.pitch + pitch : pitch;
                        ent.mvx = (relatives & 32) ? ent.mvx + vx : vx;
                        ent.mvy = (relatives & 64) ? ent.mvy + vy : vy;
                        ent.mvz = (relatives & 128) ? ent.mvz + vz : vz;
                        if (ent.is_projectile || ent.is_item) {
                            double d2 = (ent.x - ent.tick_x) * (ent.x - ent.tick_x) +
                                        (ent.y - ent.tick_y) * (ent.y - ent.tick_y) +
                                        (ent.z - ent.tick_z) * (ent.z - ent.tick_z);
                            double snap_d2 = ent.is_item ? 4.0 : 64.0;
                            if (d2 > snap_d2) {
                                ent.tick_prev_x = ent.tick_x = ent.x;
                                ent.tick_prev_y = ent.tick_y = ent.y;
                                ent.tick_prev_z = ent.tick_z = ent.z;
                                ent.tick_prev_yaw = ent.tick_yaw = ent.yaw;
                                ent.tick_prev_pitch = ent.tick_pitch = ent.pitch;
                                ent.lerp_steps = 0;
                            } else {
                                ent.lerp_steps = ent.is_item ? 3 : 2;
                            }
                        } else {
                            double rx_ref = ent.render_inited ? ent.render_x : ent.x;
                            double ry_ref = ent.render_inited ? ent.render_y : ent.y;
                            double rz_ref = ent.render_inited ? ent.render_z : ent.z;
                            double d2 = (ent.x - rx_ref) * (ent.x - rx_ref) +
                                        (ent.y - ry_ref) * (ent.y - ry_ref) +
                                        (ent.z - rz_ref) * (ent.z - rz_ref);
                            push_entity_snapshot(ent, pkt_t, d2 > 64.0);
                        }
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_entity_pos_sync) do {
                {
                int eid = r.varint();
                double x = r.f64(), y = r.f64(), z = r.f64();
                double vx = r.f64(), vy = r.f64(), vz = r.f64();
                float yaw = r.f32(), pitch = r.f32();
                bool onGround = r.u8() != 0;
                (void)onGround;
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        Entity& ent = it->second;
                        ent.prev_x = ent.x;
                        ent.prev_y = ent.y;
                        ent.prev_z = ent.z;
                        ent.x = x;
                        ent.y = y;
                        ent.z = z;
                        ent.yaw = yaw;
                        ent.pitch = pitch;
                        ent.mvx = vx;
                        ent.mvy = vy;
                        ent.mvz = vz;
                        if (ent.is_projectile || ent.is_item) {
                            double d2 = (ent.x - ent.tick_x) * (ent.x - ent.tick_x) +
                                        (ent.y - ent.tick_y) * (ent.y - ent.tick_y) +
                                        (ent.z - ent.tick_z) * (ent.z - ent.tick_z);
                            double snap_d2 = ent.is_item ? 4.0 : 64.0;
                            if (d2 > snap_d2) {
                                ent.tick_prev_x = ent.tick_x = ent.x;
                                ent.tick_prev_y = ent.tick_y = ent.y;
                                ent.tick_prev_z = ent.tick_z = ent.z;
                                ent.tick_prev_yaw = ent.tick_yaw = yaw;
                                ent.tick_prev_pitch = ent.tick_pitch = pitch;
                                ent.lerp_steps = 0;
                            } else {
                                ent.lerp_steps = ent.is_item ? 3 : 2;
                            }
                        } else {
                            double rx_ref = ent.render_inited ? ent.render_x : ent.x;
                            double ry_ref = ent.render_inited ? ent.render_y : ent.y;
                            double rz_ref = ent.render_inited ? ent.render_z : ent.z;
                            double d2 = (ent.x - rx_ref) * (ent.x - rx_ref) +
                                        (ent.y - ry_ref) * (ent.y - ry_ref) +
                                        (ent.z - rz_ref) * (ent.z - rz_ref);
                            push_entity_snapshot(ent, pkt_t, d2 > 64.0);
                        }
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_level_event) do {
                {
                int ev = r.i32();
                int64_t p = (int64_t)r.u64();
                int data = r.i32();
                (void)r.u8(); // globalEvent
                if (r.ok && (ev == 1505 || ev == 2005)) {
                    int x = (int)(p >> 38), y = (int)(p << 52 >> 52), z = (int)(p << 26 >> 38);
                    push_level_fx(ev, x, y, z, data);
                    log_debug("[RECV_LEVEL_EVENT] ev=" + std::to_string(ev) + " pos=(" +
                              std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z) +
                              ") data=" + std::to_string(data));
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_take_item) do {
                {
                int item_eid = r.varint();
                int collector_eid = r.varint();
                (void)r.varint(); // amount
                if (r.ok) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(item_eid);
                    if (it != entities.end()) {
                        const Entity& e = it->second;
                        if (e.is_item || e.type == 71 || e.type == 49) {
                            if (pickup_anims.size() < 128) {
                                PickupAnim pa;
                                pa.id = e.id;
                                pa.is_xp = (e.type == 49);
                                pa.item = e.item;
                                pa.start_x = e.render_inited ? e.render_x : e.x;
                                pa.start_y = e.render_inited ? e.render_y : e.y;
                                pa.start_z = e.render_inited ? e.render_z : e.z;
                                pa.collector_eid = collector_eid;
                                pa.age = 0.0f;
                                pa.duration = 0.16f;
                                pa.spin_off = e.age;
                                pickup_anims.push_back(pa);
                                log_debug("[PICKUP_ANIM] eid=" + std::to_string(item_eid) +
                                          " collector=" + std::to_string(collector_eid) +
                                          " xp=" + std::to_string((int)pa.is_xp) +
                                          " item=" + std::to_string(pa.item.id));
                            }
                            entities.erase(it);
                        }
                    }
                }
                break;
            }
            } while (0);
            else if (id == mc_proto::active().s2c_play_set_entity_data) do {
                {
                int eid = r.varint();
                while (r.ok && r.left() > 0) {
                    uint8_t index = r.u8();
                    if (index == 0xFF) break;
                    int type_id = r.varint();
                    if (type_id == 7) { // ITEM_STACK
                        SlotItem item = read_item_stack(r);
                        if (!r.ok) break;
                        std::lock_guard<std::mutex> l(entitiesMtx);
                        auto it = entities.find(eid);
                        if (it != entities.end()) {
                            if (it->second.type == 71 || it->second.is_item || it->second.type == 73 || it->second.type == 60) {
                                it->second.item = item;
                                if (it->second.type == 73 || it->second.type == 60) {
                                    log_debug("[FRAME_ITEM] eid=" + std::to_string(eid) + " item=" + std::to_string(item.id) + " cnt=" + std::to_string(item.count));
                                }
                            }
                        } else {
                            pending_entity_items[eid] = item;
                        }
                    } else if (type_id == 0) { // BYTE
                        uint8_t bv = r.u8();
                        if (r.ok && (index == 0 || index == 8 || index == 15)) {
                            std::lock_guard<std::mutex> l(entitiesMtx);
                            auto it = entities.find(eid);
                            if (it != entities.end()) {
                                if (index == 0) it->second.entity_flags = bv;
                                else if (!it->second.is_item && !it->second.is_projectile) {
                                    if (index == 8) it->second.living_flags = bv;
                                    else if (index == 15) it->second.mob_flags = bv;
                                }
                            }
                        }
                    } else if (type_id == 1) { // INT
                        int iv = r.varint();
                        if (r.ok) {
                            if (index == 1 && eid == entityId.load()) {
                                air_ticks = iv;
                            } else if (index == 10) {
                                std::lock_guard<std::mutex> l(entitiesMtx);
                                auto it = entities.find(eid);
                                if (it != entities.end() && (it->second.type == 73 || it->second.type == 60)) {
                                    it->second.item_frame_rotation = iv & 7;
                                }
                            }
                        }
                    } else if (type_id == 2) { // LONG
                        r.varlong();
                    } else if (type_id == 3) { // FLOAT
                        r.f32();
                    } else if (type_id == 4) { // STRING
                        r.str();
                    } else if (type_id == 5) { // COMPONENT
                        read_nbt_text(r);
                    } else if (type_id == 6) { // OPTIONAL_COMPONENT
                        if (r.u8()) {
                            std::string cname = read_nbt_text(r);
                            if (r.ok && index == 2 && !cname.empty()) {
                                std::lock_guard<std::mutex> l(entitiesMtx);
                                auto it = entities.find(eid);
                                if (it != entities.end() && !it->second.is_player) {
                                    it->second.name = cname;
                                }
                            }
                        }
                    } else if (type_id == 8) { // BOOLEAN
                        uint8_t bv = r.u8();
                        if (r.ok && index == 10) {
                            std::lock_guard<std::mutex> l(entitiesMtx);
                            auto it = entities.find(eid);
                            if (it != entities.end() && it->second.is_projectile &&
                                (it->second.type == 6 || it->second.type == 123 || it->second.type == 136)) {
                                it->second.in_ground = (bv != 0);
                                if (it->second.in_ground) {
                                    it->second.mvx = it->second.mvy = it->second.mvz = 0.0;
                                }
                            }
                        }
                    } else if (type_id == 9) { // ROTATIONS
                        r.f32(); r.f32(); r.f32();
                    } else if (type_id == 10) { // BLOCK_POS
                        r.u64();
                    } else if (type_id == 11) { // OPTIONAL_BLOCK_POS
                        if (r.u8()) r.u64();
                    } else if (type_id == 12) { // DIRECTION
                        int dv = r.varint();
                        if (r.ok && index == 8) {
                            std::lock_guard<std::mutex> l(entitiesMtx);
                            auto it = entities.find(eid);
                            if (it != entities.end() && (it->second.type == 73 || it->second.type == 60)) {
                                Entity& e = it->second;
                                e.data = dv;
                                Entity::compute_item_frame_center(e.frame_bx, e.frame_by, e.frame_bz, dv, e.x, e.y, e.z);
                                e.prev_x = e.tick_prev_x = e.tick_x = e.render_x = e.x;
                                e.prev_y = e.tick_prev_y = e.tick_y = e.render_y = e.y;
                                e.prev_z = e.tick_prev_z = e.tick_z = e.render_z = e.z;
                            }
                        }
                    } else if (type_id == 13) { // OPTIONAL_LIVING_ENTITY_REFERENCE (Optional<UUID>)
                        if (r.u8()) r.skip(16);
                    } else if (type_id == 14 || type_id == 15) { // BLOCK_STATE / OPTIONAL_BLOCK_STATE
                        r.varint();
                    } else if (type_id == 16) { // PARTICLE
                        skip_particle_options(r);
                    } else if (type_id == 17) { // PARTICLES (list)
                        int pcnt = r.varint();
                        for (int pi = 0; pi < pcnt && r.ok; pi++) skip_particle_options(r);
                    } else if (type_id == 18) { // VILLAGER_DATA
                        r.varint(); r.varint(); r.varint();
                    } else if (type_id == 19 || type_id == 20 || (type_id >= 21 && type_id <= 32) ||
                               (type_id >= 34 && type_id <= 38) || type_id == 42) {
                        // OPTIONAL_UNSIGNED_INT, POSE, variants, SNIFFER/ARMADILLO/COPPER_GOLEM states, HUMANOID_ARM
                        r.varint();
                    } else if (type_id == 33) { // OPTIONAL_GLOBAL_POS
                        if (r.u8()) { r.str(); r.u64(); }
                    } else if (type_id == 39) { // VECTOR3
                        r.f32(); r.f32(); r.f32();
                    } else if (type_id == 40) { // QUATERNION
                        r.f32(); r.f32(); r.f32(); r.f32();
                    } else {
                        break;
                    }
                }
                break;
            }
            } while (0);
            else do {
                break;
            } while (0);
        }
    }
};
