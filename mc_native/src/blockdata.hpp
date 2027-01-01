#pragma once
// Loader for the baked block-state data (mc_native/data/blocks.bin + atlas.rgba)
#include "assets_vfs.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

struct Quad {
    uint8_t cull, cls, shade, pad0;
    uint8_t tint[3], pad1;
    float v[4][5];   // x y z u v   (block space 0..1, atlas uv)
};

struct CollisionBox {
    float x1, y1, z1, x2, y2, z2;
};

struct Model {
    uint8_t flags = 0;   // bit0 nocoll, bit1 fence/wall/gate tall(1.5), bit2 XZ offset 0.25, bit3 XZ offset 0.125, bit4 scaffolding, bit5 scaffolding unstable bottom
    uint8_t occl = 0;    // bit d: opaque full face on side d (0 down,1 up,2 north,3 south,4 west,5 east)
    float bb[6] = {0, 0, 0, 1, 1, 1};
    std::vector<CollisionBox> boxes;
    std::vector<Quad> quads;
};

struct StateInfo {
    uint32_t model;
    uint16_t name;
    uint8_t fluid;   // 0 none, 1 water, 2 lava
    uint8_t level;
};

static_assert(sizeof(CollisionBox) == 24, "CollisionBox layout must match blocks.bin");
static_assert(sizeof(Quad) == 88, "Quad layout must match blocks.bin");
static_assert(sizeof(StateInfo) == 8, "StateInfo layout must match blocks.bin");

struct BlockData {
    uint32_t nStates = 0, nModels = 0, nNames = 0, cols = 0, atlasW = 0, atlasH = 0, waterTile = 0, lavaTile = 0;
    std::vector<std::string> names;
    std::vector<Model> models;
    std::vector<StateInfo> states;
    std::vector<uint8_t> atlas;   // RGBA
    std::vector<uint8_t> airLike; // per name: 1 if air/cave_air/void_air

    bool load(const std::string& dir) {
        std::vector<uint8_t> bbuf;
        if (!read_asset_file(dir + "/blocks.bin", bbuf) || bbuf.size() < 4) return false;
        struct MemRead {
            const uint8_t* p;
            size_t n;
            size_t o = 0;
            bool ok = true;
            bool read(void* dst, size_t sz) {
                if (!ok || sz > n - o) { ok = false; return false; }
                if (sz > 0) std::memcpy(dst, p + o, sz);
                o += sz;
                return true;
            }
            bool u8(uint8_t& v) { return read(&v, 1); }
            bool u16(uint16_t& v) { return read(&v, 2); }
        } mr{bbuf.data(), bbuf.size()};

        char magic[4];
        if (!mr.read(magic, 4) || magic[0] != 'M') return false;
        bool is_v2 = (magic[3] == '2');
        uint32_t hdr[8];
        if (!mr.read(hdr, sizeof(hdr))) return false;
        nStates = hdr[0]; nModels = hdr[1]; nNames = hdr[2]; cols = hdr[3];
        atlasW = hdr[4]; atlasH = hdr[5]; waterTile = hdr[6]; lavaTile = hdr[7];
        names.resize(nNames);
        airLike.assign(nNames, 0);
        for (uint32_t i = 0; i < nNames && mr.ok; i++) {
            uint8_t l = 0; mr.u8(l);
            std::string s(l, 0); mr.read(&s[0], l);
            names[i] = s;
            if (s == "air" || s == "cave_air" || s == "void_air") airLike[i] = 1;
        }
        models.resize(nModels);
        for (uint32_t i = 0; i < nModels && mr.ok; i++) {
            Model& m = models[i];
            uint8_t fl = 0, oc = 0; uint16_t nq = 0;
            mr.u8(fl); mr.u8(oc); mr.u16(nq);
            m.flags = fl; m.occl = oc;
            if (is_v2) {
                uint8_t num_boxes = 0;
                mr.u8(num_boxes);
                m.boxes.resize(num_boxes);
                if (num_boxes > 0) {
                    mr.read(m.boxes.data(), (size_t)num_boxes * sizeof(CollisionBox));
                }
                if (!m.boxes.empty()) {
                    m.bb[0] = m.boxes[0].x1; m.bb[1] = m.boxes[0].y1; m.bb[2] = m.boxes[0].z1;
                    m.bb[3] = m.boxes[0].x2; m.bb[4] = m.boxes[0].y2; m.bb[5] = m.boxes[0].z2;
                }
            } else {
                mr.read(m.bb, sizeof(m.bb));
                if (!(fl & 1)) {
                    m.boxes.push_back({m.bb[0], m.bb[1], m.bb[2], m.bb[3], m.bb[4], m.bb[5]});
                }
            }
            m.quads.resize(nq);
            if (nq > 0) {
                mr.read(m.quads.data(), (size_t)nq * sizeof(Quad));
            }
            if (!m.quads.empty()) {
                float x1 = 1e9f, y1 = 1e9f, z1 = 1e9f, x2 = -1e9f, y2 = -1e9f, z2 = -1e9f;
                for (const Quad& qd : m.quads) {
                    for (int k = 0; k < 4; k++) {
                        if (qd.v[k][0] < x1) x1 = qd.v[k][0];
                        if (qd.v[k][1] < y1) y1 = qd.v[k][1];
                        if (qd.v[k][2] < z1) z1 = qd.v[k][2];
                        if (qd.v[k][0] > x2) x2 = qd.v[k][0];
                        if (qd.v[k][1] > y2) y2 = qd.v[k][1];
                        if (qd.v[k][2] > z2) z2 = qd.v[k][2];
                    }
                }
                auto pad_axis = [](float& a, float& b) {
                    if (b - a < 0.02f) {
                        float mid = 0.5f * (a + b);
                        a = mid - 0.01f;
                        b = mid + 0.01f;
                    }
                    if (a < 0.0f) a = 0.0f;
                    if (b > 1.0f) b = 1.0f;
                    if (b <= a) { a = 0.0f; b = 1.0f; }
                };
                pad_axis(x1, x2); pad_axis(y1, y2); pad_axis(z1, z2);
                m.bb[0] = x1; m.bb[1] = y1; m.bb[2] = z1;
                m.bb[3] = x2; m.bb[4] = y2; m.bb[5] = z2;
            } else {
                m.bb[0] = m.bb[1] = m.bb[2] = 0.0f;
                m.bb[3] = m.bb[4] = m.bb[5] = 1.0f;
            }
        }
        states.resize(nStates);
        if (nStates > 0) {
            mr.read(states.data(), (size_t)nStates * sizeof(StateInfo));
        }
        if (!mr.ok) return false;

        uint32_t aw = 0, ah = 0;
        if (!read_rgba_asset(dir + "/atlas.rgba", aw, ah, atlas, 8192)) return false;
        atlasW = aw;
        atlasH = ah;
        return true;
    }

    const Model* model_of(uint32_t state) const {
        if (state >= nStates) return nullptr;
        uint32_t m = states[state].model;
        return m == 0xFFFFFFFFu ? nullptr : &models[m];
    }
    const std::string* name_of(uint32_t state) const {
        if (state >= nStates) return nullptr;
        uint16_t nid = states[state].name;
        if (nid >= names.size()) return nullptr;
        return &names[nid];
    }
    bool is_air(uint32_t state) const {
        if (state >= nStates) return true;
        return airLike[states[state].name] != 0;
    }
};
