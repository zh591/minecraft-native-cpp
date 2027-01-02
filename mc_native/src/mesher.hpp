#pragma once
// Chunk meshing engine using baked 26.2 BlockData
#include "gl.hpp"
#include "blockdata.hpp"
#include "client.hpp"
#include <vector>
#include <unordered_set>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <thread>
#include <algorithm>
#include <cstddef>

#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

struct BlockVertex {
    float x, y, z;
    float u, v;
    uint8_t r, g, b, a_pad;
    uint8_t sky, blk, ao, pad2;
};
static_assert(sizeof(BlockVertex) == 28, "BlockVertex must be 28 bytes");

static inline uint8_t pack_unorm8(float v) {
    int iv = (int)(v * 255.0f + 0.5f);
    if (iv < 0) iv = 0;
    else if (iv > 255) iv = 255;
    return (uint8_t)iv;
}

static inline BlockVertex make_bvert(float x, float y, float z, float u, float v,
                                     float r, float g, float b,
                                     float sky, float blk, float ao) {
    return BlockVertex{
        x, y, z,
        u, v,
        pack_unorm8(r), pack_unorm8(g), pack_unorm8(b), 255,
        pack_unorm8(sky), pack_unorm8(blk), pack_unorm8(ao), 0
    };
}

struct DayNightParams {
    float sun_x, sun_y, sun_z;
    float day_frac;
    float horizon_glow;
    float sky_factor;
    float min_light;
    float gamma;
    float sky_tint_r, sky_tint_g, sky_tint_b;
    float fog_r, fog_g, fog_b;
};

class ChunkMesher {
public:
    GLuint terrain_tex = 0;
    GLuint prog = 0;
    GLint u_proj = -1, u_view = -1;
    GLint u_fogColor = -1, u_fogStart = -1, u_fogEnd = -1, u_alphaCutoff = -1;
    GLint u_skyFactor = -1, u_minLight = -1, u_gamma = -1, u_useAO = -1, u_skyTint = -1;
    // Dedicated zero-discard shader for solid terrain blocks (restores mobile TBDR Early-Z / LRZ!)
    GLuint prog_solid = 0;
    GLint u_s_proj = -1, u_s_view = -1;
    GLint u_s_fogColor = -1, u_s_fogStart = -1, u_s_fogEnd = -1;
    GLint u_s_skyFactor = -1, u_s_minLight = -1, u_s_gamma = -1, u_s_useAO = -1, u_s_skyTint = -1;
    GLuint vao = 0;
    GLuint quad_ebo = 0;
    size_t quad_ebo_quads = 0;

    GLuint sky_prog = 0;
    GLuint end_sky_tex = 0;
    GLint u_sky_fwd = -1, u_sky_right = -1, u_sky_up = -1;
    GLint u_sky_aspect = -1, u_sky_tanHalfFov = -1;
    GLint u_sky_sunDir = -1, u_sky_dayFrac = -1, u_sky_horizonGlow = -1;
    GLint u_sky_fogColor = -1, u_sky_showSunMoon = -1;
    GLint u_sky_dim = -1, u_endSkyTex = -1;
    GLuint sky_vao = 0, sky_vbo = 0;

    // Vanilla 3D extruded blocky clouds
    GLuint cloud_prog = 0;
    GLint u_cloud_proj = -1, u_cloud_view = -1;
    GLint u_cloud_color = -1, u_cloud_fogColor = -1, u_cloud_camPos = -1;
    GLint u_cloud_start = -1, u_cloud_end = -1, u_cloud_alpha = -1;
    GLuint cloud_vao = 0, cloud_vbo = 0;
    int cloud_vert_count_ = 0;
    int cloud_w_ = 0, cloud_h_ = 0;
    std::vector<uint8_t> cloud_mask_;
    int last_cloud_cx_ = -999999, last_cloud_cz_ = -999999;

    // Biome colormaps (256x256 RGBA) & biome registry lookup
    std::vector<uint8_t> cm_grass_, cm_foliage_, cm_dry_foliage_;
    struct BiomeColorInfo {
        float temp = 0.8f;
        float down = 0.4f;
        uint8_t mod = 0; // 0=normal, 1=dark_forest, 2=swamp, 3=badlands, 4=pale_garden, 5=mangrove
        float wr = 63.0f / 255.0f, wg = 118.0f / 255.0f, wb = 228.0f / 255.0f;
        float gr = 145.0f / 255.0f, gg = 189.0f / 255.0f, gb = 89.0f / 255.0f;
        float fr = 119.0f / 255.0f, fg = 171.0f / 255.0f, fb = 47.0f / 255.0f;
        float dr = 166.0f / 255.0f, dg = 132.0f / 255.0f, db = 82.0f / 255.0f;
    };
    mutable std::mutex biome_cache_mtx_;
    std::vector<BiomeColorInfo> biome_colors_;
    uint32_t biome_reg_ver_ = 0;
    uint32_t atlas_cols_ = 1, atlas_w_ = 1, atlas_h_ = 1;

    // Animated block/fluid tiles (from anim_tiles.bin)
    struct AnimTile {
        uint32_t tile_idx = 0;
        uint16_t nframes = 0;
        uint16_t frametime = 1;
        uint8_t interpolate = 0;
        std::vector<uint16_t> seq_frame;
        std::vector<uint16_t> seq_time;
        std::vector<uint8_t> frames_rgba; // nframes * 16 * 16 * 4
        uint32_t total_ticks = 1;
        int last_tick_state = -1;
    };
    std::vector<AnimTile> anim_tiles_;
    double anim_clock_ticks_ = 0.0;
    std::unordered_set<uint16_t> lit_furnace_states_;
    std::unordered_set<uint32_t> lit_furnace_quads_;

    struct PreloadedData {
        struct MipLevel {
            int w = 0, h = 0;
            std::vector<uint8_t> rgba;
        };
        int cloud_w = 0, cloud_h = 0;
        std::vector<uint8_t> cloud_mask;
        std::vector<uint8_t> cm_grass, cm_foliage, cm_dry_foliage;
        int end_sky_w = 0, end_sky_h = 0;
        std::vector<uint8_t> end_sky_rgba;
        std::vector<AnimTile> anim_tiles;
        std::unordered_set<uint16_t> lit_furnace_states;
        std::unordered_set<uint32_t> lit_furnace_quads;
        MipLevel mips[3];
    };

    static void preload_cpu_data(const BlockData& bd, PreloadedData& out);

    bool is_lit_furnace_state(uint16_t st) const {
        return lit_furnace_states_.count(st) != 0;
    }

    int get_block_emission_ex(const BlockData& bd, uint16_t st) const {
        int e = get_block_emission(bd, st);
        if (e == 0 && lit_furnace_states_.count(st)) return 13;
        return e;
    }

    static void sample_colormap(const std::vector<uint8_t>& cm, float temp, float down,
                                float& r, float& g, float& b, float fr, float fg, float fb);

    BiomeColorInfo build_biome_color(const std::string& name) const;

    void sync_biomes_from_client(NetClient& client);

    BiomeColorInfo lookup_biome_color(uint16_t bid) const {
        if (bid < biome_colors_.size()) return biome_colors_[bid];
        return BiomeColorInfo{};
    }

    void tick_animations(double dt, bool enabled = true);

    static void eval_lightmap_rgb(float sky_01, float blk_01, const DayNightParams& dn,
                                  float& out_r, float& out_g, float& out_b);

    // XRay module state
    struct XRayConfig {
        bool enabled = false;
        bool ores = true;
        bool storage = true;
        bool fluids = false;
    };
    bool xray_enabled = false;
    bool xray_ores = true;
    bool xray_storage = true;
    bool xray_fluids = false;

    XRayConfig get_xray_config() const {
        return XRayConfig{xray_enabled, xray_ores, xray_storage, xray_fluids};
    }

    static bool is_xray_target(const BlockData& bd, uint16_t st, const XRayConfig& xr);

    bool is_xray_target(const BlockData& bd, uint16_t st) const {
        return is_xray_target(bd, st, get_xray_config());
    }

    static DayNightParams compute_day_night_params(int64_t day_time, bool bright_lighting, int dim_kind = 0);

    void init(const BlockData& bd, PreloadedData* preloaded = nullptr);

    void render_sky(float yaw_rad, float pitch_rad, float fov_deg, float aspect, bool underwater,
                    int64_t day_time, bool show_sun_moon, bool bright_lighting, int dim_kind = 0);

    void render_clouds(const Mat4& proj, const Mat4& view, float ex, float ey, float ez,
                       int64_t day_time, bool bright_lighting, int dim_kind = 0);

    // Direction vectors: 0 down, 1 up, 2 north, 3 south, 4 west, 5 east
    static void get_dir_delta(int d, int& dx, int& dy, int& dz) {
        dx = (d == 5) ? 1 : ((d == 4) ? -1 : 0);
        dy = (d == 1) ? 1 : ((d == 0) ? -1 : 0);
        dz = (d == 3) ? 1 : ((d == 2) ? -1 : 0);
    }

    static int get_block_emission(const BlockData& bd, uint16_t st);

    // Corner-aware Ambient Occlusion weight (0.0 .. 1.0) of block `st` relative to point `(px, py, pz)` in that block's [0..1]^3 space
    static float get_ao_occlusion(const BlockData& bd, uint16_t st, float px, float py, float pz);

    void mesh_section(World& world, const BlockData& bd, Chunk& chunk, int sy,
                      std::vector<BlockVertex>& opaque,
                      std::vector<BlockVertex>& cutout,
                      std::vector<BlockVertex>& trans,
                      const XRayConfig* xray_override = nullptr);

    void ensure_quad_ebo(size_t needed_quads);

    void upload_layer(uint32_t& vbo, uint32_t& vao_id, int& cnt, uint32_t& mask, int sy,
                      const std::vector<BlockVertex>& verts);

    void upload_buffers(Chunk& chunk, int sy,
                        const std::vector<BlockVertex>& opaque,
                        const std::vector<BlockVertex>& cutout,
                        const std::vector<BlockVertex>& trans);

    void setup_render_solid(const Mat4& proj, const Mat4& view, float fog_dist, bool underwater,
                            int64_t day_time, bool shadows, bool bright_lighting, int dim_kind = 0);

    void setup_render(const Mat4& proj, const Mat4& view, float fog_dist, bool underwater,
                      int64_t day_time, bool shadows, bool bright_lighting, int dim_kind = 0);

    void set_alpha_cutoff(float cutoff) {
        glUniform1f(u_alphaCutoff, cutoff);
    }

    static inline void render_vao(GLuint section_vao, int index_count) {
        if (index_count <= 0 || section_vao == 0) return;
        glBindVertexArray(section_vao);
        glDrawElements(GL_TRIANGLES, index_count, GL_UNSIGNED_INT, (void*)0);
    }

    void finish_render() {
        glBindVertexArray(0);
    }
};

// Multi-threaded asynchronous chunk meshing worker pool (GL uploads stay on main thread)
class AsyncMesherPool {
public:
    struct SecKey {
        int cx = 0, cz = 0, sy = 0;
        bool operator==(const SecKey& o) const { return cx == o.cx && cz == o.cz && sy == o.sy; }
    };
    struct SecKeyHash {
        size_t operator()(const SecKey& k) const noexcept {
            size_t h = std::hash<int>{}(k.cx);
            h ^= std::hash<int>{}(k.cz) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            h ^= std::hash<int>{}(k.sy) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            return h;
        }
    };
    struct MeshJob {
        std::shared_ptr<Chunk> chunk;
        int cx = 0, cz = 0, sy = 0;
        int dist2 = 0;
        uint64_t world_epoch = 0;
        uint64_t pool_epoch = 0;
        ChunkMesher::XRayConfig xray{};
    };
    struct MeshResult {
        std::shared_ptr<Chunk> chunk;
        int cx = 0, cz = 0, sy = 0;
        uint64_t world_epoch = 0;
        uint64_t pool_epoch = 0;
        bool skipped = false;
        std::vector<BlockVertex> opaque;
        std::vector<BlockVertex> cutout;
        std::vector<BlockVertex> trans;
    };

    std::atomic<uint64_t> total_uploaded{0};

    ~AsyncMesherPool() { stop(); }

    void start(World* world, const BlockData* bd, ChunkMesher* mesher);

    void stop();

    bool is_started() const { return started_; }
    size_t worker_count() const { return workers_.size(); }
    size_t in_flight_count() const { return in_flight_.size(); }
    uint64_t epoch() const { return pool_epoch_.load(std::memory_order_relaxed); }
    void bump_epoch() { pool_epoch_.fetch_add(1, std::memory_order_relaxed); }

    bool submit(const std::shared_ptr<Chunk>& chunk, int cx, int cz, int sy, int dist2,
                uint64_t world_epoch, uint64_t pool_epoch, const ChunkMesher::XRayConfig& xr);

    bool pop_done(MeshResult& out);

    bool mark_finished_and_recycle(int cx, int cz, int sy,
                                   std::vector<BlockVertex>&& op,
                                   std::vector<BlockVertex>&& cu,
                                   std::vector<BlockVertex>&& tr);

private:
    std::vector<BlockVertex> acquire_buf();

    void worker_loop();

    World* world_ = nullptr;
    const BlockData* bd_ = nullptr;
    ChunkMesher* mesher_ = nullptr;
    bool started_ = false;
    bool stop_ = false;
    std::atomic<uint64_t> pool_epoch_{1};
    std::mutex job_mtx_;
    std::condition_variable job_cv_;
    std::vector<MeshJob> jobs_;
    std::mutex done_mtx_;
    std::deque<MeshResult> done_;
    std::vector<std::vector<BlockVertex>> free_bufs_;
    std::vector<std::thread> workers_;
    std::unordered_set<SecKey, SecKeyHash> in_flight_;
    std::unordered_set<SecKey, SecKeyHash> pending_redirty_;
};
