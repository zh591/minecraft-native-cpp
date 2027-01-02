#pragma once
// Player physics, first-person camera, and block raycast selection
#include "client.hpp"
#include "blockdata.hpp"
#include "gl.hpp"
#include <cmath>
#include <algorithm>

struct RaycastResult {
    bool hit = false;
    int bx = 0, by = 0, bz = 0;
    int face = 1; // 0 down, 1 up, 2 north, 3 south, 4 west, 5 east
    uint16_t state = 0;
    float hit_x = 0, hit_y = 0, hit_z = 0;
};

class Player {
public:
    double x = 0.0, y = 70.0, z = 0.0;
    double vx = 0.0, vy = 0.0, vz = 0.0;
    float yaw = 0.0f;     // Radians
    float pitch = -0.22f; // Radians (looking forward-down at terrain)

    bool flying = false;
    bool on_ground = false;
    float eye_height = 1.62f;
    float width = 0.6f;
    float height = 1.8f;
    float max_up_step = 0.6f;   // Entity.maxUpStep for players
    float move_speed = 0.1f;    // Attributes.MOVEMENT_SPEED from the server (0.1 base + effects/sprint)
    bool safe_walk = false;     // SafeWalk module hook (edge protection)
    bool jesus_solid = false;   // Jesus module hook (walk on water)
    double speed_mul = 1.0;     // Speed module multiplier (1.0 = Vanilla)
    double fly_speed_mul = 1.0; // Flight speed multiplier (1.0 = Vanilla)
    double jump_mul = 1.0;      // HighJump module multiplier (1.0 = Vanilla)

    int selected_slot = 0; // 0..8
    uint16_t hotbar_blocks[9] = {
        1,   // grass_block
        2,   // dirt
        3,   // stone
        4,   // cobblestone
        7,   // oak_planks
        5,   // oak_log
        8,   // glass
        13,  // bricks
        16   // diamond_block
    };

    // Forward vector
    void get_forward(float& fx, float& fy, float& fz) const {
        float cos_p = std::cos(pitch);
        float sin_p = std::sin(pitch);
        float cos_y = std::cos(yaw);
        float sin_y = std::sin(yaw);
        fx = -sin_y * cos_p;
        fy = sin_p;
        fz = -cos_y * cos_p;
    }

    void get_eye_pos(float& ex, float& ey, float& ez) const {
        ex = (float)x;
        ey = (float)(y + eye_height);
        ez = (float)z;
    }

    static void block_xz_offset(uint8_t flags, int bx, int bz, double& ox, double& oz) {
        ox = 0.0; oz = 0.0;
        double max_h = (flags & 4) ? 0.25 : ((flags & 8) ? 0.125 : 0.0);
        if (max_h == 0.0) return;
        uint64_t u = (uint64_t)(int64_t)(int32_t)((uint32_t)bx * 3129871u) ^ ((uint64_t)(int64_t)bz * 116129781ULL);
        u = u * u * 42317861ULL + u * 11ULL;
        int64_t s = (int64_t)u >> 16;
        double dx = ((double)((float)(s & 15LL) / 15.0f) - 0.5) * 0.5;
        double dz = ((double)((float)((s >> 8) & 15LL) / 15.0f) - 0.5) * 0.5;
        ox = std::clamp(dx, -max_h, max_h);
        oz = std::clamp(dz, -max_h, max_h);
    }

    // Raycast block picker (shape-accurate ray-AABB intersection across non-full blocks)
    static RaycastResult raycast_from(World& world, const BlockData& bd,
                                      float ex, float ey, float ez,
                                      float dx, float dy, float dz,
                                      float max_dist = 5.5f) {
        RaycastResult res;
        float dir_len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dir_len < 1e-6f) return res;
        dx /= dir_len; dy /= dir_len; dz /= dir_len;

        auto ray_aabb = [&](float ox, float oy, float oz,
                            float x1, float y1, float z1,
                            float x2, float y2, float z2,
                            float& out_t, int& out_face) -> bool {
            float tmin = 0.0f, tmax = max_dist;
            int hit_face = 1;
            auto slab = [&](float orig, float dir, float bmin, float bmax, int neg_face, int pos_face) -> bool {
                if (std::fabs(dir) < 1e-8f) {
                    return orig >= bmin && orig <= bmax;
                }
                float inv = 1.0f / dir;
                float t0 = (bmin - orig) * inv;
                float t1 = (bmax - orig) * inv;
                int f = neg_face;
                if (t0 > t1) { std::swap(t0, t1); f = pos_face; }
                if (t0 > tmin) { tmin = t0; hit_face = f; }
                if (t1 < tmax) tmax = t1;
                return tmin <= tmax;
            };
            if (!slab(ox, dx, x1, x2, 4, 5)) return false;
            if (!slab(oy, dy, y1, y2, 0, 1)) return false;
            if (!slab(oz, dz, z1, z2, 2, 3)) return false;
            if (tmax < 0.0f || tmin > max_dist) return false;
            out_t = std::max(0.0f, tmin);
            out_face = hit_face;
            return true;
        };

        World::ChunkCache cc(world);
        auto test_voxel = [&](int bx, int by, int bz) -> bool {
            uint16_t st = cc.get(bx, by, bz);
            if (st == 0 || bd.is_air(st)) return false;
            if (st < bd.nStates && bd.states[st].fluid != 0) {
                const std::string* bn = bd.name_of(st);
                if (bn && (*bn == "water" || *bn == "lava" || *bn == "bubble_column")) return false;
            }
            const Model* m = bd.model_of(st);
            if (!m) return false;

            float best_t = max_dist + 1.0f;
            int best_face = 1;
            double ox = 0.0, oz = 0.0;
            block_xz_offset(m->flags, bx, bz, ox, oz);
            if (!m->boxes.empty()) {
                for (const auto& cb : m->boxes) {
                    float cy2 = (m->flags & 2) ? std::min(cb.y2, 1.0f) : cb.y2;
                    float t_hit = 0.0f; int f_hit = 1;
                    if (ray_aabb(ex - bx, ey - by, ez - bz,
                                 cb.x1 + (float)ox, cb.y1, cb.z1 + (float)oz,
                                 cb.x2 + (float)ox, cy2, cb.z2 + (float)oz,
                                 t_hit, f_hit) && t_hit < best_t) {
                        best_t = t_hit; best_face = f_hit;
                    }
                }
            } else {
                float bx1 = m->bb[0], by1 = m->bb[1], bz1 = m->bb[2];
                float bx2 = m->bb[3], by2 = m->bb[4], bz2 = m->bb[5];
                if (bx2 <= bx1 + 1e-4f || by2 <= by1 + 1e-4f || bz2 <= bz1 + 1e-4f) {
                    bx1 = 0.1f; by1 = 0.0f; bz1 = 0.1f;
                    bx2 = 0.9f; by2 = 0.8f; bz2 = 0.9f;
                }
                float t_hit = 0.0f; int f_hit = 1;
                if (ray_aabb(ex - bx, ey - by, ez - bz,
                             bx1 + (float)ox, by1, bz1 + (float)oz,
                             bx2 + (float)ox, by2, bz2 + (float)oz,
                             t_hit, f_hit) && t_hit < best_t) {
                    best_t = t_hit; best_face = f_hit;
                }
            }
            if (best_t <= max_dist) {
                res.hit = true;
                res.bx = bx; res.by = by; res.bz = bz;
                res.face = best_face;
                res.state = st;
                res.hit_x = ex + dx * best_t;
                res.hit_y = ey + dy * best_t;
                res.hit_z = ez + dz * best_t;
                return true;
            }
            return false;
        };

        if (max_dist <= 10.0f) {
            int last_bx = 0x7fffffff, last_by = 0x7fffffff, last_bz = 0x7fffffff;
            for (float step_t = 0.0f; step_t <= max_dist; step_t += 0.04f) {
                int bx = (int)std::floor(ex + dx * step_t);
                int by = (int)std::floor(ey + dy * step_t);
                int bz = (int)std::floor(ez + dz * step_t);
                if (bx == last_bx && by == last_by && bz == last_bz) continue;
                last_bx = bx; last_by = by; last_bz = bz;
                if (test_voxel(bx, by, bz)) return res;
            }
            return res;
        }

        // Fast 3D Amanatides & Woo voxel traversal for long-range Freecam block picking
        int bx = (int)std::floor(ex);
        int by = (int)std::floor(ey);
        int bz = (int)std::floor(ez);
        int sx = (dx > 0.0f) ? 1 : (dx < 0.0f ? -1 : 0);
        int sy = (dy > 0.0f) ? 1 : (dy < 0.0f ? -1 : 0);
        int sz = (dz > 0.0f) ? 1 : (dz < 0.0f ? -1 : 0);
        float tdx = (sx != 0) ? (1.0f / std::fabs(dx)) : 1e30f;
        float tdy = (sy != 0) ? (1.0f / std::fabs(dy)) : 1e30f;
        float tdz = (sz != 0) ? (1.0f / std::fabs(dz)) : 1e30f;
        float tmx = (sx > 0) ? (((float)(bx + 1) - ex) * tdx) : ((sx < 0) ? ((ex - (float)bx) * tdx) : 1e30f);
        float tmy = (sy > 0) ? (((float)(by + 1) - ey) * tdy) : ((sy < 0) ? ((ey - (float)by) * tdy) : 1e30f);
        float tmz = (sz > 0) ? (((float)(bz + 1) - ez) * tdz) : ((sz < 0) ? ((ez - (float)bz) * tdz) : 1e30f);

        float cur_t = 0.0f;
        int max_steps = (int)(max_dist * 3.5f) + 16;
        for (int i = 0; i < max_steps && cur_t <= max_dist; i++) {
            if (test_voxel(bx, by, bz)) return res;
            if (tmx <= tmy && tmx <= tmz) {
                cur_t = tmx;
                tmx += tdx;
                bx += sx;
            } else if (tmy <= tmz) {
                cur_t = tmy;
                tmy += tdy;
                by += sy;
            } else {
                cur_t = tmz;
                tmz += tdz;
                bz += sz;
            }
        }
        return res;
    }

    RaycastResult raycast(World& world, const BlockData& bd, float max_dist = 4.5f) {
        float ex, ey, ez;
        get_eye_pos(ex, ey, ez);
        float dx, dy, dz;
        get_forward(dx, dy, dz);
        return raycast_from(world, bd, ex, ey, ez, dx, dy, dz, max_dist);
    }

    bool is_eye_in_water(World& world, const BlockData& bd) {
        return fluid_at(world, bd, x, y + (double)eye_height, z) == 1;
    }

    bool is_block_solid(World& world, const BlockData& bd, int bx, int by, int bz) {
        uint16_t st = world.get(bx, by, bz);
        if (st == 0 || bd.is_air(st)) return false;
        if (st < bd.nStates && bd.states[st].fluid != 0) return false;
        const Model* m = bd.model_of(st);
        if (!m) return false;
        return !(m->flags & 1); // Not no-collision
    }

    struct AABB {
        double minX, minY, minZ;
        double maxX, maxY, maxZ;
    };

    // ------------------------------------------------------------------
    // Vanilla 26.2 collision, ported from the deobfuscated 26.2.jar:
    //   Avatar.POSES            : standing 0.6x1.8 (eye 1.62) / crouching 0.6x1.5 (eye 1.27)
    //   Entity.collide(Vec3)    : collideBoundingBox + shape-driven step-up
    //   Entity.collideWithShapes: per-axis order Y -> larger of |x|,|z| -> smaller
    //   Shapes.collide          : |d| < 1.0E-7 snaps the remainder to 0
    //   AABB.clip               : exact comparisons, no epsilon
    //
    // EntityDimensions.makeBoundingBox: x/z centered on the feet, width/2 each side.
    AABB get_player_box_for(double px, double py, double pz, float h) const {
        double hw = (double)width * 0.5;
        return { px - hw, py, pz - hw, px + hw, py + h, pz + hw };
    }
    AABB get_player_box(double px, double py, double pz) const {
        return get_player_box_for(px, py, pz, height);
    }

    struct V3 {
        double x = 0.0, y = 0.0, z = 0.0;
        double lengthSqr() const { return x * x + y * y + z * z; }
        double horizontalDistanceSqr() const { return x * x + z * z; }
        double get(int a) const { return a == 0 ? x : (a == 1 ? y : z); }
        void set(int a, double v) { if (a == 0) x = v; else if (a == 1) y = v; else z = v; }
    };

    // AABB.expandTowards
    static AABB expand_towards(const AABB& b, double x, double y, double z) {
        double d = b.minX, e = b.minY, f = b.minZ, g = b.maxX, h = b.maxY, i = b.maxZ;
        if (x < 0.0) d += x; else if (x > 0.0) g += x;
        if (y < 0.0) e += y; else if (y > 0.0) h += y;
        if (z < 0.0) f += z; else if (z > 0.0) i += z;
        return { d, e, f, g, h, i };
    }
    static AABB shift_box(const AABB& b, double x, double y, double z) {
        return { b.minX + x, b.minY + y, b.minZ + z, b.maxX + x, b.maxY + y, b.maxZ + z };
    }

    // Level.getBlockCollisions / BlockCollisions: pads cursor bounds by 1 block
    // (skipping outer corners) so protruding shapes (fences, piston_head, pitcher_crop, bamboo) hit.
    static void collect_shapes(World& world, const BlockData& bd, const AABB& area, std::vector<AABB>& out,
                               double entity_bottom = -1e9, bool is_sneaking = false) {
        World::ChunkCache cc(world);
        int x1 = (int)std::floor(area.minX - 1.0e-7) - 1, x2 = (int)std::floor(area.maxX + 1.0e-7) + 1;
        int y1 = (int)std::floor(area.minY - 1.0e-7) - 1, y2 = (int)std::floor(area.maxY + 1.0e-7) + 1;
        int z1 = (int)std::floor(area.minZ - 1.0e-7) - 1, z2 = (int)std::floor(area.maxZ + 1.0e-7) + 1;
        for (int y = y1; y <= y2; y++) {
            for (int z = z1; z <= z2; z++) {
                for (int x = x1; x <= x2; x++) {
                    if ((x == x1 || x == x2) && (y == y1 || y == y2) && (z == z1 || z == z2)) continue;
                    uint16_t st = cc.get(x, y, z);
                    if (st == 0 || bd.is_air(st)) continue;
                    const Model* m = bd.model_of(st);
                    if (!m) continue;              // no state -> empty shape (vanilla)
                    if (m->flags & 1) continue;    // no collision
                    if (m->flags & 16) {           // scaffolding dynamic collision
                        if (!is_sneaking && entity_bottom > (double)y + 1.0 - 9.999999747378752e-6) {
                            // Fall through to emit m->boxes (SHAPE_STABLE)
                        } else if ((m->flags & 32) && entity_bottom > (double)y - 9.999999747378752e-6) {
                            AABB s = { (double)x, (double)y, (double)z,
                                       (double)x + 1.0, (double)y + 0.125, (double)z + 1.0 };
                            if (s.minX < area.maxX && s.maxX > area.minX &&
                                s.minY < area.maxY && s.maxY > area.minY &&
                                s.minZ < area.maxZ && s.maxZ > area.minZ) {
                                out.push_back(s);
                            }
                            continue;
                        } else {
                            continue;
                        }
                    }
                    double ox = 0.0, oz = 0.0;
                    block_xz_offset(m->flags, x, z, ox, oz);
                    for (const auto& cb : m->boxes) {
                        AABB s = { (double)x + cb.x1 + ox, (double)y + cb.y1, (double)z + cb.z1 + oz,
                                   (double)x + cb.x2 + ox, (double)y + cb.y2, (double)z + cb.z2 + oz };
                        if (s.minX < area.maxX && s.maxX > area.minX &&
                            s.minY < area.maxY && s.maxY > area.minY &&
                            s.minZ < area.maxZ && s.maxZ > area.minZ) {
                            out.push_back(s);
                        }
                    }
                }
            }
        }
    }

    static bool box_collides(World& world, const BlockData& bd, const AABB& box, bool is_sneaking = false) {
        std::vector<AABB> shapes;
        collect_shapes(world, bd, box, shapes, box.minY, is_sneaking);
        for (const auto& s : shapes) {
            if (s.minX < box.maxX && s.maxX > box.minX &&
                s.minY < box.maxY && s.maxY > box.minY &&
                s.minZ < box.maxZ && s.maxZ > box.minZ) return true;
        }
        return false;
    }

    // ------------------------------------------------------------------
    // Entity.updateFluidHeightAndDoFluidPushing (water/lava subset).
    // The old code sampled a single block at y+0.4; at the surface that toggles
    // between water and air physics every tick (the +-0.02 vertical corrections).
    // Vanilla tracks the fluid surface height over the whole bounding box.
    bool in_water = false, in_lava = false;
    double fluid_height = 0.0;   // fluid surface minus feet
    double fluid_push_x = 0.0, fluid_push_y = 0.0, fluid_push_z = 0.0;
    int no_jump_delay = 0;       // vanilla jump cooldown (10 ticks after a jump)
    int jump_cooldown() const { return no_jump_delay; }

    static double fluid_own_height(World::ChunkCache& cc, const BlockData& bd, int bx, int by, int bz, int f) {
        uint16_t up_st = cc.get(bx, by + 1, bz);
        if (up_st < bd.nStates && bd.states[up_st].fluid == f) return 1.0;
        uint16_t st = cc.get(bx, by, bz);
        if (st >= bd.nStates || bd.states[st].fluid != f) return 0.0;
        int lv = bd.states[st].level;
        return (double)(lv >= 8 ? 8 : (8 - lv)) / 9.0;
    }

    static bool is_solid_for_fluid_flow(World::ChunkCache& cc, const BlockData& bd, int bx, int by, int bz) {
        uint16_t st = cc.get(bx, by, bz);
        if (st == 0 || st >= bd.nStates || bd.states[st].fluid != 0) return false;
        const Model* m = bd.model_of(st);
        return m && !(m->flags & 1);
    }

    void update_fluid_state(World& world, const BlockData& bd) {
        in_water = false; in_lava = false; fluid_height = 0.0;
        fluid_push_x = fluid_push_y = fluid_push_z = 0.0;
        World::ChunkCache cc(world);
        AABB box = get_player_box(x, y, z);
        int x1 = (int)std::floor(box.minX + 1.0e-3), x2 = (int)std::ceil(box.maxX - 1.0e-3);
        int y1 = (int)std::floor(box.minY + 1.0e-3), y2 = (int)std::ceil(box.maxY - 1.0e-3);
        int z1 = (int)std::floor(box.minZ + 1.0e-3), z2 = (int)std::ceil(box.maxZ - 1.0e-3);
        double best_top = -1.0e9;
        int kind = 0;
        double acc_x = 0.0, acc_y = 0.0, acc_z = 0.0;
        int push_cnt = 0;
        static const int kH4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
        for (int by = y1; by < y2; by++) {
            for (int bz = z1; bz < z2; bz++) {
                for (int bx = x1; bx < x2; bx++) {
                    uint16_t st = cc.get(bx, by, bz);
                    if (st == 0 || st >= bd.nStates) continue;
                    int f = bd.states[st].fluid;
                    if (!f) continue;
                    double own_h = fluid_own_height(cc, bd, bx, by, bz, f);
                    double top = (double)by + own_h;
                    if (top < box.minY) continue;
                    if (kind == 0 || top > best_top) {
                        best_top = top;
                        kind = f;
                    }
                    // Vanilla FlowingFluid.getFlow
                    double fx = 0.0, fy = 0.0, fz = 0.0;
                    double own_raw = (bd.states[st].level >= 8) ? (8.0 / 9.0) : ((double)(8 - bd.states[st].level) / 9.0);
                    for (int d = 0; d < 4; d++) {
                        int nx = bx + kH4[d][0], nz = bz + kH4[d][1];
                        uint16_t nst = cc.get(nx, by, nz);
                        int nf = (nst < bd.nStates) ? bd.states[nst].fluid : 0;
                        if (nf == f) {
                            double nh = (bd.states[nst].level >= 8) ? (8.0 / 9.0) : ((double)(8 - bd.states[nst].level) / 9.0);
                            double diff = own_raw - nh;
                            fx += (double)kH4[d][0] * diff;
                            fz += (double)kH4[d][1] * diff;
                        } else if (!is_solid_for_fluid_flow(cc, bd, nx, by, nz)) {
                            uint16_t dst = cc.get(nx, by - 1, nz);
                            if (dst < bd.nStates && bd.states[dst].fluid == f) {
                                double dh = (bd.states[dst].level >= 8) ? (8.0 / 9.0) : ((double)(8 - bd.states[dst].level) / 9.0);
                                double diff = own_raw - (dh - 8.0 / 9.0);
                                fx += (double)kH4[d][0] * diff;
                                fz += (double)kH4[d][1] * diff;
                            }
                        }
                    }
                    if (bd.states[st].level >= 8) {
                        bool solid_adj = false;
                        for (int d = 0; d < 4; d++) {
                            int nx = bx + kH4[d][0], nz = bz + kH4[d][1];
                            if (is_solid_for_fluid_flow(cc, bd, nx, by, nz) ||
                                is_solid_for_fluid_flow(cc, bd, nx, by + 1, nz)) {
                                solid_adj = true;
                                break;
                            }
                        }
                        if (solid_adj) {
                            double fl = std::sqrt(fx * fx + fz * fz);
                            if (fl > 1.0e-7) { fx /= fl; fz /= fl; }
                            fy = -6.0;
                        }
                    }
                    double fl3 = std::sqrt(fx * fx + fy * fy + fz * fz);
                    if (fl3 > 1.0e-7) {
                        fx /= fl3; fy /= fl3; fz /= fl3;
                        double cur_d = best_top - box.minY;
                        if (cur_d < 0.4) { fx *= cur_d; fy *= cur_d; fz *= cur_d; }
                        acc_x += fx; acc_y += fy; acc_z += fz;
                    }
                    push_cnt++;
                }
            }
        }
        if (kind) {
            in_water = (kind == 1);
            in_lava = (kind == 2);
            fluid_height = best_top - y;
            if (push_cnt > 0 && !flying) {
                double inv_n = 1.0 / (double)push_cnt;
                acc_x *= inv_n;
                acc_y *= inv_n;
                acc_z *= inv_n;
                double scale = (kind == 1) ? 0.014 : 0.0023333333333333335;
                double px_v = acc_x * scale;
                double py_v = acc_y * scale;
                double pz_v = acc_z * scale;
                double plen = std::sqrt(px_v * px_v + py_v * py_v + pz_v * pz_v);
                if (std::fabs(vx) < 0.003 && std::fabs(vz) < 0.003 &&
                    plen > 1.0e-9 && plen < 0.0045000000000000005) {
                    double k = 0.0045000000000000005 / plen;
                    px_v *= k;
                    py_v *= k;
                    pz_v *= k;
                }
                fluid_push_x = px_v;
                fluid_push_y = py_v;
                fluid_push_z = pz_v;
            }
        }
    }

    // AABB.clip per axis. Vanilla compares exactly here; the 1.0E-7 tolerance
    // lives in Shapes.collide / VoxelShape.collideX instead.
    static double clip_axis(const AABB& b, const AABB& s, int axis, double d) {
        constexpr double EPS = 1.0e-7;
        switch (axis) {
        case 0: // X
            if (b.minY < s.maxY - EPS && b.maxY > s.minY + EPS && b.minZ < s.maxZ - EPS && b.maxZ > s.minZ + EPS) {
                if (d > 0.0 && b.maxX <= s.minX + EPS) { double e = std::max(0.0, s.minX - b.maxX); if (e < d) d = e; }
                else if (d < 0.0 && b.minX >= s.maxX - EPS) { double e = std::min(0.0, s.maxX - b.minX); if (e > d) d = e; }
            }
            break;
        case 1: // Y
            if (b.minX < s.maxX - EPS && b.maxX > s.minX + EPS && b.minZ < s.maxZ - EPS && b.maxZ > s.minZ + EPS) {
                if (d > 0.0 && b.maxY <= s.minY + EPS) { double e = std::max(0.0, s.minY - b.maxY); if (e < d) d = e; }
                else if (d < 0.0 && b.minY >= s.maxY - EPS) { double e = std::min(0.0, s.maxY - b.minY); if (e > d) d = e; }
            }
            break;
        default: // Z
            if (b.minX < s.maxX - EPS && b.maxX > s.minX + EPS && b.minY < s.maxY - EPS && b.maxY > s.minY + EPS) {
                if (d > 0.0 && b.maxZ <= s.minZ + EPS) { double e = std::max(0.0, s.minZ - b.maxZ); if (e < d) d = e; }
                else if (d < 0.0 && b.minZ >= s.maxZ - EPS) { double e = std::min(0.0, s.maxZ - b.minZ); if (e > d) d = e; }
            }
            break;
        }
        return d;
    }

    // Shapes.collide(axis, box, shapes, distance)
    static double shapes_collide_axis(int axis, const AABB& box, const std::vector<AABB>& shapes, double d) {
        for (const auto& s : shapes) {
            if (std::fabs(d) < 1.0e-7) return 0.0;
            d = clip_axis(box, s, axis, d);
        }
        return d;
    }

    // Entity.collideWithShapes: Y first, then the larger of |x|,|z|, then the smaller.
    static V3 collide_shapes(V3 m, const AABB& box, const std::vector<AABB>& shapes) {
        if (shapes.empty()) return m;
        int order[3] = { 1, 0, 2 };
        if (std::fabs(m.x) < std::fabs(m.z)) { order[1] = 2; order[2] = 0; }
        V3 res;
        for (int k = 0; k < 3; k++) {
            int a = order[k];
            double d = m.get(a);
            if (d == 0.0) continue;
            d = shapes_collide_axis(a, shift_box(box, res.x, res.y, res.z), shapes, d);
            res.set(a, d);
        }
        return res;
    }

    // Entity.collectCandidateStepUpHeights: Y coords of nearby shapes that sit
    // between the feet and maxUpStep (excluding the plain no-step height), sorted.
    static std::vector<float> collect_candidate_step_up_heights(const AABB& box,
                                                                const std::vector<AABB>& shapes,
                                                                float max_up, float delta_y) {
        std::vector<float> out;
        for (const auto& s : shapes) {
            double ys[2] = { s.minY, s.maxY };
            for (double yy : ys) {
                float f = (float)(yy - box.minY);
                if (f < 0.0f || f == delta_y || f > max_up) continue;
                out.push_back(f);
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    // Entity.collide(Vec3)
    V3 collide(World& world, const BlockData& bd, V3 movement) {
        AABB box = get_player_box(x, y, z);
        std::vector<AABB> shapes;
        collect_shapes(world, bd, expand_towards(box, movement.x, movement.y, movement.z), shapes, box.minY, sneaking);
        V3 v = movement.lengthSqr() == 0.0 ? movement : collide_shapes(movement, box, shapes);
        bool bx = movement.x != v.x, by = movement.y != v.y, bz = movement.z != v.z;
        bool falling = by && movement.y < 0.0;
        if (max_up_step > 0.0f && (falling || on_ground) && (bx || bz)) {
            AABB box2 = falling ? shift_box(box, 0.0, v.y, 0.0) : box;
            AABB area = expand_towards(box2, movement.x, (double)max_up_step, movement.z);
            if (!falling) area = expand_towards(area, 0.0, -9.999999747378752e-6, 0.0);
            std::vector<AABB> shapes2;
            collect_shapes(world, bd, area, shapes2, box.minY, sneaking);
            float dy = (float)v.y;
            for (float g : collect_candidate_step_up_heights(box2, shapes2, max_up_step, dy)) {
                V3 v2 = collide_shapes(V3{ movement.x, (double)g, movement.z }, box2, shapes2);
                if (v2.horizontalDistanceSqr() > v.horizontalDistanceSqr()) {
                    double d = box.minY - box2.minY;
                    return V3{ v2.x, v2.y - d, v2.z };
                }
            }
        }
        return v;
    }

    bool has_supporting_block = false;
    int sup_x = 0, sup_y = 0, sup_z = 0;

    // Vanilla Entity.checkSupportingBlock: find closest colliding block under feet.
    bool on_ground_no_blocks = false;

    // Entity.checkSupportingBlock(onGround, movement): if nothing supports the new
    // position, retry from the previous XZ position (walking off an edge keeps the old support).
    void update_supporting_block(World& world, const BlockData& bd, bool has_mv = false,
                                 double mvx = 0.0, double mvz = 0.0) {
        if (!on_ground) {
            on_ground_no_blocks = false;
            has_supporting_block = false;
            return;
        }
        find_support(world, bd, 0.0, 0.0);
        if (has_supporting_block || on_ground_no_blocks) {
            // keep result (may be empty when on_ground_no_blocks)
        } else if (has_mv) {
            find_support(world, bd, -mvx, -mvz);
        }
        on_ground_no_blocks = !has_supporting_block;
    }

    void find_support(World& world, const BlockData& bd, double offx, double offz) {
        double hw = (double)width * 0.5;
        AABB probe = { x - hw + offx, y - 1.0e-6, z - hw + offz, x + hw + offx, y, z + hw + offz };
        int x1 = (int)std::floor(probe.minX - 1.0e-7) - 1, x2 = (int)std::floor(probe.maxX + 1.0e-7) + 1;
        int y1 = (int)std::floor(probe.minY - 1.0e-7) - 1, y2 = (int)std::floor(probe.maxY + 1.0e-7) + 1;
        int z1 = (int)std::floor(probe.minZ - 1.0e-7) - 1, z2 = (int)std::floor(probe.maxZ + 1.0e-7) + 1;
        bool found = false;
        double best_d2 = 1e30;
        int best_x = 0, best_y = 0, best_z = 0;
        double py_ref = y - 1.0e-6;
        auto aabb_hits_probe = [&](double sminX, double sminY, double sminZ,
                                   double smaxX, double smaxY, double smaxZ) {
            return sminX < probe.maxX && smaxX > probe.minX &&
                   sminY < probe.maxY && smaxY > probe.minY &&
                   sminZ < probe.maxZ && smaxZ > probe.minZ;
        };
        World::ChunkCache cc(world);
        for (int by = y1; by <= y2; by++) {
            for (int bz = z1; bz <= z2; bz++) {
                for (int bx = x1; bx <= x2; bx++) {
                    if ((bx == x1 || bx == x2) && (by == y1 || by == y2) && (bz == z1 || bz == z2)) continue;
                    uint16_t st = cc.get(bx, by, bz);
                    if (st == 0 || bd.is_air(st)) continue;
                    const Model* m = bd.model_of(st);
                    if (!m || (m->flags & 1)) continue;
                    bool hits = false;
                    if (m->flags & 16) {
                        if (!sneaking && y > (double)by + 1.0 - 9.999999747378752e-6) {
                            for (const auto& cb : m->boxes) {
                                if (aabb_hits_probe((double)bx + cb.x1, (double)by + cb.y1, (double)bz + cb.z1,
                                                    (double)bx + cb.x2, (double)by + cb.y2, (double)bz + cb.z2)) {
                                    hits = true;
                                    break;
                                }
                            }
                        } else if ((m->flags & 32) && y > (double)by - 9.999999747378752e-6) {
                            hits = aabb_hits_probe((double)bx, (double)by, (double)bz,
                                                   (double)bx + 1.0, (double)by + 0.125, (double)bz + 1.0);
                        }
                    } else {
                        double ox = 0.0, oz = 0.0;
                        block_xz_offset(m->flags, bx, bz, ox, oz);
                        for (const auto& cb : m->boxes) {
                            if (aabb_hits_probe((double)bx + cb.x1 + ox, (double)by + cb.y1, (double)bz + cb.z1 + oz,
                                                (double)bx + cb.x2 + ox, (double)by + cb.y2, (double)bz + cb.z2 + oz)) {
                                hits = true;
                                break;
                            }
                        }
                    }
                    if (!hits) continue;
                    double dx = ((double)bx + 0.5) - x;
                    double dy = ((double)by + 0.5) - py_ref;
                    double dz = ((double)bz + 0.5) - z;
                    double d2 = dx * dx + dy * dy + dz * dz;
                    if (!found || d2 < best_d2) {
                        found = true;
                        best_d2 = d2;
                        best_x = bx; best_y = by; best_z = bz;
                    }
                }
            }
        }
        has_supporting_block = found;
        if (found) { sup_x = best_x; sup_y = best_y; sup_z = best_z; }
    }

    // Vanilla Entity.getOnPos(0.500001f) == getBlockPosBelowThatAffectsMyMovement()
    void get_affecting_block_pos(World& world, const BlockData& bd, int& ox, int& oy, int& oz) const {
        if (has_supporting_block) {
            ox = sup_x;
            oz = sup_z;
            uint16_t st = world.get(sup_x, sup_y, sup_z);
            const Model* m = bd.model_of(st);
            if (m && (m->flags & 2)) {
                oy = sup_y;
            } else {
                oy = (int)std::floor(y - 0.500001);
            }
        } else {
            ox = (int)std::floor(x);
            oy = (int)std::floor(y - 0.500001);
            oz = (int)std::floor(z);
        }
    }

    static double speed_factor_of(const BlockData& bd, uint16_t st) {
        if (st == 0 || st >= bd.nStates || bd.states[st].name >= bd.nNames) return 1.0;
        const std::string& n = bd.names[bd.states[st].name];
        if (n == "soul_sand" || n == "honey_block") return 0.4;
        return 1.0;
    }

    static double jump_factor_of(const BlockData& bd, uint16_t st) {
        if (st == 0 || st >= bd.nStates || bd.states[st].name >= bd.nNames) return 1.0;
        if (bd.names[bd.states[st].name] == "honey_block") return 0.5;
        return 1.0;
    }

    // Vanilla Entity.getBlockJumpFactor()
    double block_jump_factor(World& world, const BlockData& bd) const {
        uint16_t st_at = world.get((int)std::floor(x), (int)std::floor(y), (int)std::floor(z));
        double f = jump_factor_of(bd, st_at);
        if (f != 1.0) return f;
        int ox = 0, oy = 0, oz = 0;
        get_affecting_block_pos(world, bd, ox, oy, oz);
        return jump_factor_of(bd, world.get(ox, oy, oz));
    }

    // Vanilla Entity.getBlockSpeedFactor()
    double block_speed_factor(World& world, const BlockData& bd) const {
        uint16_t st_at = world.get((int)std::floor(x), (int)std::floor(y), (int)std::floor(z));
        if (st_at != 0 && st_at < bd.nStates && bd.states[st_at].name < bd.nNames) {
            const std::string& n = bd.names[bd.states[st_at].name];
            if (n == "water" || n == "bubble_column") return 1.0;
        }
        double f = speed_factor_of(bd, st_at);
        if (f != 1.0) return f;
        int ox = 0, oy = 0, oz = 0;
        get_affecting_block_pos(world, bd, ox, oy, oz);
        return speed_factor_of(bd, world.get(ox, oy, oz));
    }

    void move(World& world, const BlockData& bd, double m_dx, double m_dy, double m_dz) {
        if ((safe_walk || sneaking) && on_ground && !flying && m_dy <= 0.0) {
            AABB pbox = get_player_box(x, y, z);
            auto has_support_at = [&](double dx, double dz) -> bool {
                std::vector<AABB> sh;
                AABB probe = shift_box(pbox, dx, -0.5, dz);
                collect_shapes(world, bd, probe, sh, y - 0.5, sneaking);
                for (const auto& s : sh) {
                    if (s.minX < probe.maxX && s.maxX > probe.minX &&
                        s.minY < probe.maxY && s.maxY > probe.minY &&
                        s.minZ < probe.maxZ && s.maxZ > probe.minZ) return true;
                }
                return false;
            };
            double inc = 0.05;
            while (m_dx != 0.0 && !has_support_at(m_dx, 0.0)) {
                if (std::fabs(m_dx) <= inc) { m_dx = 0.0; break; }
                m_dx += (m_dx > 0.0) ? -inc : inc;
            }
            while (m_dz != 0.0 && !has_support_at(0.0, m_dz)) {
                if (std::fabs(m_dz) <= inc) { m_dz = 0.0; break; }
                m_dz += (m_dz > 0.0) ? -inc : inc;
            }
            while (m_dx != 0.0 && m_dz != 0.0 && !has_support_at(m_dx, m_dz)) {
                if (std::fabs(m_dx) <= inc) m_dx = 0.0; else m_dx += (m_dx > 0.0) ? -inc : inc;
                if (std::fabs(m_dz) <= inc) m_dz = 0.0; else m_dz += (m_dz > 0.0) ? -inc : inc;
            }
        }
        V3 m{ m_dx, m_dy, m_dz };
        V3 v = collide(world, bd, m);
        // Vanilla Entity.move(): horizontalCollision uses !Mth.equal(m.x, v.x) (threshold 1.0E-5F),
        // so sub-1E-7 axis snaps from Shapes.collide do not spuriously set h_collision and cancel sprint.
        // restituteMovementAfterCollisions zeroes velocity along any colliding axis (vx/vz/vy).
        bool hcol_x = (std::fabs(v.x - m.x) >= 9.999999747378752e-6);
        bool hcol_z = (std::fabs(v.z - m.z) >= 9.999999747378752e-6);
        bool hcol = hcol_x || hcol_z;
        bool vcol = (v.y != m.y);
        x += v.x; y += v.y; z += v.z;
        if (hcol_x) vx = 0.0;
        if (hcol_z) vz = 0.0;
        if (vcol) vy = 0.0;
        // Entity.move -> setOnGroundWithMovement(verticalCollisionBelow, horizontalCollision, movement)
        on_ground = vcol && m.y < 0.0;
        h_collision = hcol;
        update_supporting_block(world, bd, true, v.x, v.z);
        double sf = block_speed_factor(world, bd);
        vx *= sf;
        vz *= sf;
    }

    // ---- Vanilla 20 TPS player tick (velocities are blocks/tick) ----
    bool sprinting = false, sneaking = false;
    bool prev_fw = false;
    int sprint_trigger_time = 0;
    double prev_x = 0, prev_y = 70, prev_z = 0;
    bool h_collision = false;

    int fluid_at(World& world, const BlockData& bd, double px, double py, double pz) {
        uint16_t st = world.get((int)std::floor(px), (int)std::floor(py), (int)std::floor(pz));
        if (st == 0 || st >= bd.nStates) return 0;
        return bd.states[st].fluid;
    }

    static bool is_interactable_block(const BlockData& bd, uint16_t st) {
        if (st == 0 || st >= bd.nStates || bd.states[st].name >= bd.nNames) return false;
        const std::string& name = bd.names[bd.states[st].name];
        if (name.find("door") != std::string::npos) return true;
        if (name.find("trapdoor") != std::string::npos) return true;
        if (name.find("fence_gate") != std::string::npos) return true;
        if (name.find("button") != std::string::npos) return true;
        if (name.find("lever") != std::string::npos) return true;
        if (name.find("chest") != std::string::npos) return true;
        if (name.find("furnace") != std::string::npos) return true;
        if (name.find("crafting_table") != std::string::npos) return true;
        if (name.find("anvil") != std::string::npos) return true;
        if (name.find("barrel") != std::string::npos) return true;
        if (name.find("hopper") != std::string::npos) return true;
        if (name.find("shulker_box") != std::string::npos) return true;
        if (name.find("bed") != std::string::npos) return true;
        return false;
    }

    double block_friction(World& world, const BlockData& bd) {
        int ox = 0, oy = 0, oz = 0;
        get_affecting_block_pos(world, bd, ox, oy, oz);
        uint16_t st = world.get(ox, oy, oz);
        if (st == 0 || st >= bd.nStates || bd.states[st].name >= bd.nNames) return 0.6;
        const std::string& n = bd.names[bd.states[st].name];
        if (n == "blue_ice") return 0.989;
        if (n == "ice" || n == "packed_ice" || n == "frosted_ice") return 0.98;
        if (n == "slime_block") return 0.8;
        return 0.6;
    }

    void tick(World& world, const BlockData& bd, bool fw, bool bk, bool lf, bool rt,
              bool jump, bool sneak, bool sprint_key, bool can_fly,
              int food = 20, bool using_item = false) {
        prev_x = x; prev_y = y; prev_z = z;
        double fwd = (fw ? 1.0 : 0.0) - (bk ? 1.0 : 0.0);
        double str = (rt ? 1.0 : 0.0) - (lf ? 1.0 : 0.0);
        if (!can_fly) flying = false;
        // Avatar.POSES: crouching = 0.6 x 1.5 (eye 1.27), standing = 0.6 x 1.8.
        // Vanilla LocalPlayer.aiStep() applies input slowdown (isMovingSlowly -> 0.3x)
        // using the PREVIOUS tick's pose before updatePlayerPose() refreshes crouching.
        bool was_sneaking = sneaking;
        bool want_sneak = sneak && !flying;
        if (!want_sneak && sneaking) {
            if (!box_collides(world, bd, get_player_box_for(x, y, z, 1.8f), sneaking)) sneaking = false;
        } else {
            sneaking = want_sneak;
        }
        height = sneaking ? 1.5f : 1.8f;
        eye_height = sneaking ? 1.27f : 1.62f;

        if (sprint_trigger_time > 0) sprint_trigger_time--;
        bool has_enough_food = can_fly || (food > 6);
        bool can_start_sprint = !sprinting && fw && !bk && !want_sneak && has_enough_food && !using_item;
        if (can_start_sprint) {
            if (!prev_fw) {
                if (sprint_trigger_time > 0) {
                    sprinting = true;
                } else {
                    sprint_trigger_time = 7;
                }
            }
            if (sprint_key) {
                sprinting = true;
            }
        }
        if (sprinting) {
            if (!fw || bk || want_sneak || !has_enough_food || using_item || h_collision) {
                sprinting = false;
            }
        }
        prev_fw = fw;

        if (was_sneaking) { fwd *= 0.3; str *= 0.3; }
        if (using_item) { fwd *= 0.2; str *= 0.2; }
        fwd *= 0.98; str *= 0.98;

        double sy = std::sin((double)yaw), cy = std::cos((double)yaw);
        if (vx * vx + vz * vz < 9.0e-6) { vx = 0.0; vz = 0.0; }
        if (std::fabs(vy) < 0.003) vy = 0.0;

        if (flying) {
            double fly_spd = 0.05 * fly_speed_mul;
            vy += ((jump ? 1.0 : 0.0) - (sneak ? 1.0 : 0.0)) * (fly_spd * 3.0);
            double ix = fwd, iz = str;
            double len2 = ix * ix + iz * iz;
            if (len2 >= 1e-7) {
                double len = std::sqrt(len2);
                if (len > 1.0) { ix /= len; iz /= len; }
                double accel = fly_spd * ((sprint_key || sprinting) ? 2.0 : 1.0);
                vx += (ix * -sy + iz * cy) * accel;
                vz += (ix * -cy + iz * -sy) * accel;
            }
            move(world, bd, vx, vy, vz);
            vx *= 0.91;
            vz *= 0.91;
            vy *= 0.6;
            return;
        }

        update_fluid_state(world, bd);
        bool water = in_water, lava = in_lava;
        if (water || lava) {
            vx += fluid_push_x;
            vy += fluid_push_y;
            vz += fluid_push_z;
        }
        if (jesus_solid && !sneaking) {
            int fy_fl = (int)std::floor(y - 0.08);
            uint16_t st_feet = world.get((int)std::floor(x), fy_fl, (int)std::floor(z));
            if (st_feet < bd.nStates && bd.states[st_feet].fluid == 1) {
                if (water) {
                    vy = 0.11;
                } else if (vy < 0.0) {
                    vy = 0.0;
                    on_ground = true;
                }
            }
        }
        double start_y = y;
        bool is_falling = vy <= 0.0;

        double block_f = block_friction(world, bd); // vanilla block friction (default 0.6F)

        if (no_jump_delay > 0) no_jump_delay--;
        const double fluid_jump_thresh = (eye_height < 0.4f) ? 0.0 : 0.4;
        bool in_water_fluid = water && fluid_height > 0.0;
        if (jump) {
            if (in_water_fluid && (!on_ground || fluid_height > fluid_jump_thresh)) {
                vy += 0.03999999910593033; // Vanilla jumpInLiquid(WATER): +0.04F
            } else if (lava && (!on_ground || fluid_height > fluid_jump_thresh)) {
                vy += 0.03999999910593033; // Vanilla jumpInLiquid(LAVA): +0.04F
            } else if ((on_ground || (in_water_fluid && fluid_height <= fluid_jump_thresh)) && no_jump_delay == 0) {
                vy = 0.42 * block_jump_factor(world, bd) * jump_mul; // exact vanilla jump velocity when jump_mul==1
                no_jump_delay = 10;
                if (sprinting) { vx += -sy * 0.2; vz += -cy * 0.2; }
            }
        }
        if (sneak && (water || lava)) {
            vy -= 0.03999999910593033; // Vanilla LocalPlayer.goDownInWater: -0.04F
        }

        // Vanilla LivingEntity.travel(): the friction multiplier and the acceleration are
        // computed BEFORE the move, from the CURRENT onGround, and only applied AFTER it.
        // Using the post-move onGround made the landing tick use ground friction (0.546)
        // one tick early, i.e. our velocity was exactly 0.546x Grim's prediction.
        const double fric = on_ground ? block_f * 0.91 : 0.91;
        double accel;
        if (water || lava) accel = 0.02 * speed_mul;
        else if (on_ground) {
            // move_speed already includes server modifiers (excluding sprinting) and effect multipliers.
            double speed = (double)move_speed * (sprinting ? 1.3 : 1.0) * speed_mul;
            const double g3 = 0.16277136 / (fric * fric * fric);
            accel = speed * g3;
        }
        else accel = (sprinting ? 0.026 : 0.02) * speed_mul;

        // LivingEntity.moveRelative: normalize horizontal (fwd, str), scale, rotate.
        double ix = fwd, iz = str;
        double len2 = ix * ix + iz * iz;
        if (len2 >= 1e-7) {
            double len = std::sqrt(len2);
            if (len > 1.0) { ix /= len; iz /= len; }
            vx += (ix * -sy + iz * cy) * accel;
            vz += (ix * -cy + iz * -sy) * accel;
        }

        auto check_climbable = [&](bool& is_scaff) -> bool {
            is_scaff = false;
            uint16_t st = world.get((int)std::floor(x), (int)std::floor(y), (int)std::floor(z));
            if (st == 0 || st >= bd.nStates || bd.states[st].name >= bd.nNames) return false;
            const std::string& n = bd.names[bd.states[st].name];
            if (n == "scaffolding") { is_scaff = true; return true; }
            return (n == "ladder" || n == "vine" || n == "weeping_vines" || n == "weeping_vines_plant" ||
                    n == "twisting_vines" || n == "twisting_vines_plant" || n == "cave_vines" || n == "cave_vines_plant");
        };

        if (!water && !lava) {
            bool is_scaff = false;
            if (check_climbable(is_scaff)) {
                const double cmax = (double)0.15f;
                vx = std::clamp(vx, -cmax, cmax);
                vz = std::clamp(vz, -cmax, cmax);
                vy = std::max(vy, -cmax);
                if (vy < 0.0 && !is_scaff && sneaking) vy = 0.0;
            }
        }

        // A/B tested against local Grim: folding gravity into the move() delta scored
        // 104 flags vs 77 for applying it to the post-move delta, so keep vanilla's
        // travelInAir order (move first, then d = delta.y - gravity).
        const double pre_move_vx = vx;
        const double pre_move_vz = vz;
        move(world, bd, vx, vy, vz);   // sets on_ground / h_collision from the clip

        if (!water && !lava) {
            bool is_scaff = false;
            if ((h_collision || jump) && check_climbable(is_scaff)) {
                vy = 0.2;
            }
        }

        if (water) {
            // LivingEntity.travelInWater: drag 0.9 sprinting / 0.8 otherwise,
            // vertical always 0.8, then getFluidFallingAdjustedMovement.
            double drag = sprinting ? 0.9 : 0.8;
            vx *= drag; vz *= drag; vy *= 0.8;
            const double g = 0.08;
            if (!sprinting) {
                if (is_falling && std::fabs(vy - 0.005) >= 0.003 && std::fabs(vy - g / 16.0) < 0.003) {
                    vy = -0.003;                       // surface anti-jitter snap
                } else {
                    vy -= g / 16.0;
                }
            }
            // LivingEntity.jumpOutOfFluid: blocked horizontally and free 0.6 above
            // the start position along the intended (pre-zeroed) horizontal motion -> +0.3 boost.
            if (h_collision) {
                AABB probe = shift_box(get_player_box(x, y, z), pre_move_vx * drag, vy + 0.6 - (y - start_y), pre_move_vz * drag);
                if (!box_collides(world, bd, probe)) vy = 0.3;
            }
        } else if (lava) {
            vx *= 0.5; vz *= 0.5; vy *= 0.5;
            if (!sprinting) vy -= 0.08 / 4.0;
        } else {
            vy = (vy - 0.08) * 0.98;
            vx *= fric;                 // pre-move friction, applied after the move
            vz *= fric;
        }
    }

    void update(World& world, const BlockData& bd, float dt,
                bool key_w, bool key_s, bool key_a, bool key_d, bool key_space, bool key_shift) {
        float speed = flying ? 24.0f : 4.317f;

        float sin_y = std::sin(yaw);
        float cos_y = std::cos(yaw);

        float fwd = 0.0f, strafe = 0.0f;
        if (key_w) fwd += 1.0f;
        if (key_s) fwd -= 1.0f;
        if (key_a) strafe -= 1.0f;
        if (key_d) strafe += 1.0f;

        float len = std::hypot(fwd, strafe);
        if (len > 0.0f) { fwd /= len; strafe /= len; }

        float move_x = (fwd * -sin_y + strafe * cos_y) * speed;
        float move_z = (fwd * -cos_y + strafe * -sin_y) * speed;

        if (flying) {
            x += move_x * dt;
            z += move_z * dt;
            if (key_space) y += speed * dt;
            if (key_shift) y -= speed * dt;
            vy = 0.0;
            on_ground = false;
        } else {
            // Jump (Minecraft standard: exactly 1.25 blocks jump clearance)
            if (key_space && on_ground) {
                vy = 8.37;
                on_ground = false;
            }

            // Always apply gravity every frame so on_ground check is continuously evaluated
            vy -= 28.0 * dt;
            if (vy < -35.0) vy = -35.0;

            double dx = move_x * dt;
            double dy = vy * dt;
            double dz = move_z * dt;

            move(world, bd, dx, dy, dz);

            // Void safety fallback
            if (y < (double)world.minY - 10.0) {
                int feet_bx = (int)std::floor(x);
                int feet_bz = (int)std::floor(z);
                int gy = 70;
                for (int ty = 250; ty >= world.minY; ty--) {
                    if (is_block_solid(world, bd, feet_bx, ty, feet_bz)) {
                        gy = ty + 1;
                        break;
                    }
                }
                y = (double)gy;
                vy = 0.0;
                on_ground = true;
            }
        }
    }
};

// Selection wireframe & path line renderer
class SelectionRenderer {
private:
    GLuint vao = 0, vbo = 0, prog = 0;
    GLuint line_vao = 0;
    DynamicVBO line_dyn_vbo;
    GLint u_proj = -1, u_view = -1, u_color = -1;

public:
    void init() {
        const char* vs = R"(#version 330 core
layout(location = 0) in vec3 in_pos;
uniform mat4 u_proj;
uniform mat4 u_view;
void main() {
    gl_Position = u_proj * u_view * vec4(in_pos, 1.0);
}
)";
        const char* fs = R"(#version 330 core
uniform vec4 u_color;
out vec4 out_col;
void main() {
    out_col = u_color;
}
)";
        prog = create_program(vs, fs);
        u_proj = glGetUniformLocation(prog, "u_proj");
        u_view = glGetUniformLocation(prog, "u_view");
        u_color = glGetUniformLocation(prog, "u_color");

        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);

        // 12 edges of a unit cube (24 vertices)
        float edges[] = {
            0,0,0, 1,0,0,  1,0,0, 1,0,1,  1,0,1, 0,0,1,  0,0,1, 0,0,0, // bottom
            0,1,0, 1,1,0,  1,1,0, 1,1,1,  1,1,1, 0,1,1,  0,1,1, 0,1,0, // top
            0,0,0, 0,1,0,  1,0,0, 1,1,0,  1,0,1, 1,1,1,  0,0,1, 0,1,1  // pillars
        };
        glBufferData(GL_ARRAY_BUFFER, sizeof(edges), edges, GL_STATIC_DRAW);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), 0);

        glGenVertexArrays(1, &line_vao);
        glBindVertexArray(line_vao);
        line_dyn_vbo.ensure_created();
        glBindBuffer(GL_ARRAY_BUFFER, line_dyn_vbo.id);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), 0);
        glBindVertexArray(0);
    }

    void render(const Mat4& proj, const Mat4& view, int bx, int by, int bz, const Model* m = nullptr) {
        glUseProgram(prog);
        glLineWidth(2.0f);
        glBindVertexArray(vao);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniform4f(u_color, 0.0f, 0.0f, 0.0f, 0.55f);

        const float eps = 0.002f;
        auto draw_box = [&](float x1, float y1, float z1, float x2, float y2, float z2) {
            float ox = (float)bx + x1 - eps;
            float oy = (float)by + y1 - eps;
            float oz = (float)bz + z1 - eps;
            float sx = (x2 - x1) + 2.0f * eps;
            float sy = (y2 - y1) + 2.0f * eps;
            float sz = (z2 - z1) + 2.0f * eps;
            Mat4 box_mv = view;
            box_mv.m[0] = view.m[0] * sx; box_mv.m[1] = view.m[1] * sx; box_mv.m[2]  = view.m[2]  * sx;
            box_mv.m[4] = view.m[4] * sy; box_mv.m[5] = view.m[5] * sy; box_mv.m[6]  = view.m[6]  * sy;
            box_mv.m[8] = view.m[8] * sz; box_mv.m[9] = view.m[9] * sz; box_mv.m[10] = view.m[10] * sz;
            box_mv.m[12] = view.m[0] * ox + view.m[4] * oy + view.m[8]  * oz + view.m[12];
            box_mv.m[13] = view.m[1] * ox + view.m[5] * oy + view.m[9]  * oz + view.m[13];
            box_mv.m[14] = view.m[2] * ox + view.m[6] * oy + view.m[10] * oz + view.m[14];
            glUniformMatrix4fv(u_view, 1, GL_FALSE, box_mv.m);
            glDrawArrays(GL_LINES, 0, 24);
        };

        if (m) {
            double ox = 0.0, oz = 0.0;
            Player::block_xz_offset(m->flags, bx, bz, ox, oz);
            if (!m->boxes.empty()) {
                for (const auto& cb : m->boxes) {
                    float cy2 = (m->flags & 2) ? std::min(cb.y2, 1.0f) : cb.y2;
                    draw_box(cb.x1 + (float)ox, cb.y1, cb.z1 + (float)oz,
                             cb.x2 + (float)ox, cy2, cb.z2 + (float)oz);
                }
            } else {
                draw_box(m->bb[0] + (float)ox, m->bb[1], m->bb[2] + (float)oz,
                         m->bb[3] + (float)ox, m->bb[4], m->bb[5] + (float)oz);
            }
        } else {
            draw_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        }
        glBindVertexArray(0);
    }

    void render_colored_box(const Mat4& proj, const Mat4& view, int bx, int by, int bz,
                            float r, float g, float b, float a,
                            float expand = 0.008f, float line_w = 3.0f, bool depth_test = true) {
        render_box_aabb(proj, view,
                        (float)bx - expand, (float)by - expand, (float)bz - expand,
                        (float)bx + 1.0f + expand, (float)by + 1.0f + expand, (float)bz + 1.0f + expand,
                        r, g, b, a, depth_test, line_w);
    }

    void render_box_aabb(const Mat4& proj, const Mat4& view,
                         float x1, float y1, float z1,
                         float x2, float y2, float z2,
                         float r, float g, float b, float a,
                         bool depth_test = true, float line_w = 2.0f) {
        if (!prog) return;
        if (!depth_test) glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(prog);
        glLineWidth(line_w);
        glBindVertexArray(vao);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniform4f(u_color, r, g, b, a);

        float sx = x2 - x1, sy = y2 - y1, sz = z2 - z1;
        Mat4 box_mv = view;
        box_mv.m[0] = view.m[0] * sx; box_mv.m[1] = view.m[1] * sx; box_mv.m[2]  = view.m[2]  * sx;
        box_mv.m[4] = view.m[4] * sy; box_mv.m[5] = view.m[5] * sy; box_mv.m[6]  = view.m[6]  * sy;
        box_mv.m[8] = view.m[8] * sz; box_mv.m[9] = view.m[9] * sz; box_mv.m[10] = view.m[10] * sz;
        box_mv.m[12] = view.m[0] * x1 + view.m[4] * y1 + view.m[8]  * z1 + view.m[12];
        box_mv.m[13] = view.m[1] * x1 + view.m[5] * y1 + view.m[9]  * z1 + view.m[13];
        box_mv.m[14] = view.m[2] * x1 + view.m[6] * y1 + view.m[10] * z1 + view.m[14];
        glUniformMatrix4fv(u_view, 1, GL_FALSE, box_mv.m);
        glDrawArrays(GL_LINES, 0, 24);
        glBindVertexArray(0);
        if (!depth_test) glEnable(GL_DEPTH_TEST);
    }

    void render_path_lines(const Mat4& proj, const Mat4& view, const std::vector<float>& xyz_verts,
                           float r, float g, float b, float a, float line_w = 3.0f) {
        if (!prog || xyz_verts.size() < 6) return;
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(prog);
        glLineWidth(line_w);
        glBindVertexArray(line_vao);
        line_dyn_vbo.upload(xyz_verts.data(), xyz_verts.size() * sizeof(float), GL_STREAM_DRAW);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_view, 1, GL_FALSE, view.m);
        glUniform4f(u_color, r, g, b, a);
        glDrawArrays(GL_LINE_STRIP, 0, (GLsizei)(xyz_verts.size() / 3));
        glBindVertexArray(0);
    }

    void render_line_segments(const Mat4& proj, const Mat4& view, const std::vector<float>& xyz_verts,
                              float r, float g, float b, float a, float line_w = 4.0f, bool depth_test = true) {
        if (!prog || xyz_verts.size() < 6) return;
        if (!depth_test) glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(prog);
        glLineWidth(line_w);
        glBindVertexArray(line_vao);
        line_dyn_vbo.upload(xyz_verts.data(), xyz_verts.size() * sizeof(float), GL_STREAM_DRAW);
        glUniformMatrix4fv(u_proj, 1, GL_FALSE, proj.m);
        glUniformMatrix4fv(u_view, 1, GL_FALSE, view.m);
        glUniform4f(u_color, r, g, b, a);
        glDrawArrays(GL_LINES, 0, (GLsizei)(xyz_verts.size() / 3));
        glBindVertexArray(0);
        if (!depth_test) glEnable(GL_DEPTH_TEST);
    }
};
