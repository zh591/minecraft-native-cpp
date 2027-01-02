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
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string>
#include <thread>
#include <tuple>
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

// ------------------------------------------------------------------ NBT / JSON text helpers (client_chunks_items.cpp)
void nbt_skip(Reader& r, int t, int depth = 0);
std::string nbt_string_payload(Reader& r);
std::string format_component_args(const std::string& pat, const std::vector<std::string>& a);
std::string translate_key(const std::string& key, const std::vector<std::string>& a, const std::string& fallback = "");
std::string map_component_color(const std::string& color);
std::string nbt_scalar_text(Reader& r, int t);
std::string nbt_component(Reader& r, int t, const std::string& inherited_color = "", int depth = 0);
std::string read_nbt_text(Reader& r);
std::string read_text_component(Reader& r);
void append_utf8_cp(std::string& out, uint32_t cp);
std::string parse_json_str_at(const std::string& s, size_t& i);
void skip_json_ws(const std::string& s, size_t& i);
void skip_json_value(const std::string& s, size_t& i);
std::string parse_json_component(const std::string& s, size_t& i, const std::string& inherited_color = "");
std::string unwrap_json_text(const std::string& raw);
void parse_sign_text_compound(Reader& r, SignTextSide& side);
void parse_sign_nbt(Reader& r, SignData& out);

// ------------------------------------------------------------------ inventory & slot data
struct SlotItem {
    int id = 0;
    int count = 0;
    int damage = 0;
    int max_damage = 0;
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
    int8_t creeper_swell = -1;
    float creeper_fuse = 0.0f;
    bool is_baby = false;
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
    struct ChatMessage {
        std::string text;
        double added_t = 0.0;
        bool is_system = true;
    };
    struct CommandSuggestion {
        std::string text;
        std::string tooltip;
    };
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
    struct BreakFx { int x, y, z; uint16_t st; };
    struct LevelFx { int event_id, x, y, z, data; };
    struct BossBarInfo {
        std::string title;
        float health = 1.0f;
        int color = 0;
        int divisions = 0;
        uint8_t flags = 0;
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
    std::mutex chatMtx;
    std::deque<ChatMessage> chat;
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

    std::atomic<int> gameMode{0};
    std::atomic<bool> mayFly{false};
    std::atomic<float> moveSpeed{0.1f};
    std::atomic<bool> moveSpeedFromServer{false};
    std::atomic<bool> moveSpeedHasEffectMod{false};
    std::atomic<int> speedAmp{-1};          // minecraft:speed, -1 = absent
    std::atomic<int> slowAmp{-1};           // minecraft:slowness
    std::atomic<int> hasteAmp{-1};          // minecraft:haste, -1 = absent
    std::atomic<int> miningFatigueAmp{-1};  // minecraft:mining_fatigue, -1 = absent
    std::atomic<int> jumpAmp{-1};           // minecraft:jump_boost, -1 = absent
    std::atomic<float> health{20.f};
    std::atomic<int> food{20};
    std::atomic<float> xp_progress{0.f};
    std::atomic<int> xp_level{0};
    std::atomic<int> xp_total{0};
    std::atomic<bool> is_hardcore{false};
    std::atomic<bool> self_hurt_pulse{false};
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
    std::atomic<int> chunksLoaded{0};
    std::mutex fxMtx;
    std::vector<BreakFx> breakFx;
    std::vector<LevelFx> levelFx;
    std::atomic<int> packetsIn{0};
    std::string host, user;
    uint16_t port = 25565;
    int protocol_override = 0; // 0 = auto-detect via SLP, else explicit protocol version
    std::string dimension = "minecraft:overworld";
    std::atomic<int> dimension_kind{0}; // 0=overworld, 1=the_nether, 2=the_end
    std::atomic<int> view_distance{8};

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

    NetClient(World* w) : world(w) {}
    ~NetClient() { disconnect(); }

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

    float effectSpeedMul() const {
        float m = 1.0f;
        int s = speedAmp.load(); if (s >= 0) m *= 1.0f + 0.2f * (float)(s + 1);
        int w = slowAmp.load();  if (w >= 0) m *= 1.0f - 0.15f * (float)(w + 1);
        return m;
    }
    float effectJumpVelocityAdd() const {
        int j = jumpAmp.load();
        return (j >= 0) ? 0.1f * (float)(j + 1) : 0.0f;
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
        last_sent_sneak_ = false;
        self_hurt_pulse.store(false, std::memory_order_release);
        reset_movement_attributes();
    }

    void tick_day_time() {
        if (state.load() != PLAY) return;
        float r = dayTimeRate.load();
        if (r == 0.0f) return;
        double nxt = dayTimeExact.load() + (double)r;
        dayTimeExact.store(nxt);
        dayTime.store((int64_t)std::floor(nxt));
    }

    void push_break_fx(int x, int y, int z, uint16_t st) {
        std::lock_guard<std::mutex> l(fxMtx);
        if (breakFx.size() < 256) breakFx.push_back({x, y, z, st});
    }
    void push_level_fx(int ev, int x, int y, int z, int data) {
        std::lock_guard<std::mutex> l(fxMtx);
        if (levelFx.size() < 128) levelFx.push_back({ev, x, y, z, data});
    }
    void set_status(const std::string& s) { std::lock_guard<std::mutex> l(statusMtx); status = s; }
    std::string get_status() { std::lock_guard<std::mutex> l(statusMtx); return status; }
    void add_chat(const std::string& s, bool is_system = true) {
        log_debug("[CHAT] " + s);
        std::lock_guard<std::mutex> l(chatMtx);
        chat.push_back({s, monotonic_now_sec(), is_system});
        if (chat.size() > 200) chat.pop_front();
    }
    std::string get_death_cause() { std::lock_guard<std::mutex> l(overlayMtx); return death_cause; }
    void clear_death_cause() { std::lock_guard<std::mutex> l(overlayMtx); death_cause.clear(); }

    static float wrap_deg(float a) {
        while (a > 180.0f) a -= 360.0f;
        while (a < -180.0f) a += 360.0f;
        return a;
    }
    static double apply_vec_delta(double base, int16_t d) {
        if (d == 0) return base;
        int64_t enc = (int64_t)std::llround(base * 4096.0);
        return (double)(enc + (int64_t)d) / 4096.0;
    }
    static uint64_t pack_pos(int x, int y, int z) {
        return ((uint64_t)(x & 0x3FFFFFF) << 38) | ((uint64_t)(z & 0x3FFFFFF) << 12) | (uint64_t)(y & 0xFFF);
    }
    bool playing() const { return state == PLAY; }
    void send_play(int id, const Writer& w) { send_packet(id, w.b); }

    template <typename IsSolidFn>
    void tick_entities(IsSolidFn&& is_solid) {
        const float rad_to_deg = 180.0f / 3.14159265f;
        std::lock_guard<std::mutex> l(entitiesMtx);
        for (auto it = entities.begin(); it != entities.end(); ) {
            Entity& e = it->second;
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

                if (std::abs(e.mvx) > 1e-7) {
                    double nx = e.tick_x + e.mvx;
                    if (box_solid(nx, e.tick_y + 0.01, e.tick_z) && !box_solid(e.tick_x, e.tick_y + 0.01, e.tick_z)) {
                        e.mvx = 0.0;
                    } else {
                        e.tick_x = nx;
                    }
                }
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
            if (e.creeper_swell > 0) {
                e.creeper_fuse = std::min(1.5f, e.creeper_fuse + 0.05f);
            } else {
                e.creeper_fuse = std::max(0.0f, e.creeper_fuse - 0.05f);
            }
            if (e.death_time > 0.0f) {
                e.death_time += 0.05f;
                if (!e.is_player && e.death_time >= 2.5f) {
                    it = entities.erase(it);
                    continue;
                }
            }
            ++it;
        }
    }

    // ---- client_conn.cpp
    static std::string base64_decode(const std::string& in);
    static bool parse_skin_property(const std::string& b64, PlayerSkinInfo& out);
    void send_config_client_setup();
    void connect_to(const std::string& h, uint16_t p, const std::string& name);
    void disconnect();
    void drain_play_packets(const std::function<void(const TeleportData&)>& on_teleport,
                            const std::function<void(double, double, double, bool)>& on_velocity);
    void send_client_information(int dist);
    void send_move(double x, double y, double z, float yaw, float pitch, bool onGround, bool hcol);
    void send_tick_end();
    void send_teleport_ack(int tid, double x, double y, double z, float yaw, float pitch);
    void send_move_ex(double x, double y, double z, float yaw, float pitch, bool onGround, bool hcol, bool hasPos, bool hasRot);
    void send_input(uint8_t flags);
    void send_raw_player_command(int raw_action);
    void send_player_command(int action);
    void send_abilities(bool flying);
    void send_chat(const std::string& msg);
    int send_command_suggestion(const std::string& cmd);
    void send_swing();
    void send_block_action(int action, int x, int y, int z, int face);
    void send_place(int x, int y, int z, int face, float cx, float cy, float cz, int hand = 0);
    void send_use_item(int hand = 0, float y_rot = 0.0f, float x_rot = 0.0f);
    void send_held_slot(int slot);
    void send_drop_held(bool full_stack);
    void send_swap_offhand();
    void send_change_game_mode(int mode);
    void send_pick_item_from_block(int x, int y, int z, bool include_data);
    void send_set_creative_slot(int slot, const SlotItem& item);
    void send_attack(int target_eid);
    void send_interact_entity(int target_eid, int hand, double lx, double ly, double lz, bool sneaking);
    void send_respawn();
    void send_container_click(int cid, int stateId, int slot, int button, int mode, const SlotItem& item,
                              const std::vector<std::pair<short, SlotItem>>& changed = {});
    void send_close_container(int cid);
    std::vector<std::string> get_player_names();
    bool get_player_skin_by_name(const std::string& target_name, std::string& out_url, bool& out_slim);
    void flush_out();

    // ---- client_play_packets.cpp
    static void init_entity_dimensions(Entity& e);
    static void push_entity_snapshot(Entity& ent, double arr_t, bool teleport_snap);
    void interpolate_entities(float partial_tick, float dt, double now_t = -1.0);
    void skip_particle_options(Reader& r);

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
    bool last_sent_sneak_ = false;

    // ---- client_conn.cpp
    void free_crypto();
    std::vector<uint8_t> build_frame(int id, const std::vector<uint8_t>& payload);
    void encrypt_and_send_locked(const std::vector<uint8_t>& plain);
    void send_packet(int id, const std::vector<uint8_t>& payload);
    void send_immediate(int id, const std::vector<uint8_t>& payload);
    void send_client_info_packet(int pkt_id, int dist);
    bool recv_exact(uint8_t* buf, size_t n);
    bool recv_varint(int32_t& out);
    bool read_packet(int& id, std::vector<uint8_t>& data);
    void fail(const std::string& msg);
    static int probe_server_protocol(const std::string& h, uint16_t p);
    void run();
    void on_login(int id, Reader& r);
    void on_config(int id, Reader& r, const std::vector<uint8_t>& data);

    // ---- client_chunks_items.cpp
    static int bits_for(const std::vector<int>& pal) { (void)pal; return 0; }
    bool read_container(Reader& r, int entries, int directMin, int indirectMax, std::vector<uint16_t>* out);
    static void read_bitset(Reader& r, std::vector<uint64_t>& out);
    static bool bitset_get(const std::vector<uint64_t>& bs, int bit);
    static void read_light_data(Reader& r, Chunk& c, std::vector<int>* touched_sections = nullptr);
    void on_chunk(Reader& r);
    static void skip_nbt_root(Reader& r);
    static void skip_mob_effect_details(Reader& r);
    static void skip_firework_explosion(Reader& r);
    static SlotItem read_item_stack(Reader& r);
    static void write_nbt_slot(Writer& w, const SlotItem& item);
    static void write_component_slot(Writer& w, const SlotItem& item);

    // ---- client_play_packets.cpp
    std::string player_name(const std::string& uuid);
    void on_play(int id, Reader& r, double pkt_t,
                 const std::function<void(const TeleportData&)>& on_teleport = nullptr,
                 const std::function<void(double, double, double, bool)>& on_velocity = nullptr);
};
