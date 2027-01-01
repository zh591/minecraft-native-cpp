#pragma once
// Faithful C++ port of Baritone's core pathfinding primitives:
//   - ActionCosts.java & GoalXZ / GoalYLevel / GoalBlock heuristics
//   - PrecomputedData.java O(1) block-state bitmask table
//   - PathNode.java compact arena node (zero per-edge heap allocations)
//   - Long2ObjectOpenHashMap -> FlatNodeMap (open-addressing SplitMix64 table)
//   - BinaryHeapOpenSet.java (1-indexed min-heap with O(log N) in-place update)
#include "blockdata.hpp"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace BaritoneActionCosts {
    static constexpr double WALK_ONE_BLOCK_COST          = 4.63284688441047;
    static constexpr double WALK_ONE_IN_WATER_COST       = 9.09090909090909;
    static constexpr double WALK_ONE_OVER_SOUL_SAND_COST = 9.26569376882094;
    static constexpr double LADDER_UP_ONE_COST           = 8.51063829787234;
    static constexpr double LADDER_DOWN_ONE_COST         = 6.666666666666667;
    static constexpr double SNEAK_ONE_BLOCK_COST         = 15.384615384615383;
    static constexpr double SPRINT_ONE_BLOCK_COST        = 3.563791874554526;
    static constexpr double SPRINT_MULTIPLIER            = 0.7692444761225944;
    static constexpr double WALK_OFF_BLOCK_COST          = 3.7062775075283763;
    static constexpr double CENTER_AFTER_FALL_COST       = 0.9265693768820937;
    static constexpr double COST_INF                     = 1000000.0;
    static constexpr double COST_HEURISTIC               = 3.563;
    static constexpr double SQRT_2                       = 1.4142135623730951;

    static constexpr double COEFFICIENTS[7]              = { 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 10.0 };
    static constexpr int    NUM_COEFFICIENTS             = 7;
    static constexpr double MIN_DIST_PATH_SQ             = 25.0; // 5.0 * 5.0
    static constexpr double MIN_IMPROVEMENT              = 0.01;
    static constexpr int    MAX_CHUNK_BORDER_FETCH       = 50;

    static inline double fall_velocity(int ticks) {
        return (std::pow(0.98, (double)ticks) - 1.0) * -3.92;
    }

    static inline double distance_to_ticks(double dist) {
        if (dist <= 0.0) return 0.0;
        double remaining = dist;
        int tick = 0;
        while (true) {
            double vel = fall_velocity(tick);
            if (remaining <= vel) {
                return (double)tick + remaining / vel;
            }
            remaining -= vel;
            tick++;
            if (tick > 2048) return (double)tick;
        }
    }

    struct FallTable {
        double table[257];
        double fall_1_25;
        double fall_0_25;
        double jump_one_block;

        FallTable() {
            for (int i = 0; i <= 256; i++) {
                table[i] = distance_to_ticks((double)i);
            }
            fall_1_25 = distance_to_ticks(1.25);
            fall_0_25 = distance_to_ticks(0.25);
            jump_one_block = fall_1_25 - fall_0_25;
        }
    };

    inline const FallTable& fall_table() {
        static const FallTable s_ft;
        return s_ft;
    }

    inline double fall_n_blocks_cost(int n) {
        if (n <= 0) return 0.0;
        if (n > 256) return distance_to_ticks((double)n);
        return fall_table().table[n];
    }

    inline double fall_1_25_cost() { return fall_table().fall_1_25; }
    inline double fall_0_25_cost() { return fall_table().fall_0_25; }
    inline double jump_one_block_cost() { return fall_table().jump_one_block; }

    inline double goal_xz_heuristic(int dx, int dz) {
        double x = (double)std::abs(dx);
        double z = (double)std::abs(dz);
        double straight = (x < z) ? (z - x) : (x - z);
        double diag = (x < z) ? x : z;
        return (diag * SQRT_2 + straight) * COST_HEURISTIC;
    }

    inline double goal_y_heuristic(int goal_y, int cur_y) {
        if (cur_y > goal_y) {
            return (fall_n_blocks_cost(2) * 0.5) * (double)(cur_y - goal_y);
        }
        if (cur_y < goal_y) {
            return (double)(goal_y - cur_y) * jump_one_block_cost();
        }
        return 0.0;
    }

    inline double goal_block_heuristic(int x, int y, int z, int gx, int gy, int gz) {
        return goal_xz_heuristic(x - gx, z - gz) + goal_y_heuristic(gy, y);
    }
} // namespace BaritoneActionCosts

enum BlockFlag : uint16_t {
    BF_AIR               = 1u << 0,
    BF_WATER             = 1u << 1,
    BF_LAVA              = 1u << 2,
    BF_HAZARD            = 1u << 3,
    BF_CLIMBABLE         = 1u << 4,
    BF_UNBREAKABLE       = 1u << 5,
    BF_FALLING           = 1u << 6,
    BF_SOUL_SAND         = 1u << 7,
    BF_COBWEB            = 1u << 8,
    BF_NON_COLLIDE       = 1u << 9,
    BF_PASSABLE_SAFE     = 1u << 10,
    BF_PASSABLE_ANY      = 1u << 11,
    BF_SOLID_GROUND_SAFE = 1u << 12,
    BF_SOLID_GROUND_ANY  = 1u << 13,
};

// Precomputed O(1) bitmask table indexed by block state ID (port of PrecomputedData.java)
struct PrecomputedBlockTable {
    std::vector<uint16_t> flags;

    static bool name_is_hazard(const std::string& bn) {
        return (bn == "lava" || bn == "fire" || bn == "soul_fire" || bn == "cactus" ||
                bn == "magma_block" || bn == "campfire" || bn == "soul_campfire" ||
                bn == "sweet_berry_bush" || bn == "wither_rose" || bn == "powder_snow");
    }

    static bool name_is_unbreakable(const std::string& bn) {
        return (bn == "bedrock" || bn == "barrier" || bn == "end_portal_frame" ||
                bn == "end_portal" || bn == "end_gateway" || bn == "reinforced_deepslate" ||
                bn == "light" || bn.find("command_block") != std::string::npos);
    }

    static bool name_is_climbable(const std::string& bn) {
        return (bn == "ladder" || bn == "vine" ||
                bn == "weeping_vines" || bn == "weeping_vines_plant" ||
                bn == "twisting_vines" || bn == "twisting_vines_plant" ||
                bn == "cave_vines" || bn == "cave_vines_plant");
    }

    static bool name_is_falling(const std::string& bn) {
        return (bn == "sand" || bn == "red_sand" || bn == "gravel" ||
                bn.find("concrete_powder") != std::string::npos || bn == "anvil");
    }

    void build(const BlockData& bd) {
        flags.assign((size_t)bd.nStates, 0);
        if (bd.nStates > 0) {
            flags[0] = BF_AIR | BF_NON_COLLIDE | BF_PASSABLE_SAFE | BF_PASSABLE_ANY;
        }
        for (uint32_t st = 1; st < bd.nStates; st++) {
            uint16_t f = 0;
            if (bd.is_air((uint16_t)st)) {
                flags[st] = BF_AIR | BF_NON_COLLIDE | BF_PASSABLE_SAFE | BF_PASSABLE_ANY;
                continue;
            }
            uint8_t fluid = bd.states[st].fluid;
            const std::string* bn = bd.name_of((uint16_t)st);
            bool is_water = (fluid == 1) || (bn && (*bn == "water" || *bn == "bubble_column"));
            bool is_lava = (fluid == 2) || (bn && (*bn == "lava"));
            bool is_haz = is_lava || (bn && name_is_hazard(*bn));
            bool is_climb = bn && name_is_climbable(*bn);
            bool is_unbrk = bn && name_is_unbreakable(*bn);
            bool is_fall = bn && name_is_falling(*bn);
            bool is_soul = bn && (*bn == "soul_sand");
            bool is_web = bn && (*bn == "cobweb");

            const Model* m = bd.model_of((uint16_t)st);
            bool non_collide = (!m) || ((m->flags & 1) != 0);

            if (is_water) f |= BF_WATER;
            if (is_lava) f |= BF_LAVA;
            if (is_haz) f |= BF_HAZARD;
            if (is_climb) f |= BF_CLIMBABLE;
            if (is_unbrk) f |= BF_UNBREAKABLE;
            if (is_fall) f |= BF_FALLING;
            if (is_soul) f |= BF_SOUL_SAND;
            if (is_web) f |= BF_COBWEB;
            if (non_collide) f |= BF_NON_COLLIDE;

            bool pass_any = (is_water || is_climb || non_collide) && !is_web;
            bool pass_safe = pass_any && !is_haz;
            if (pass_any) f |= BF_PASSABLE_ANY;
            if (pass_safe) f |= BF_PASSABLE_SAFE;

            bool bad_ground_name = false;
            if (bn) {
                if (*bn == "lily_pad" || *bn == "carpet" || bn->find("_carpet") != std::string::npos ||
                    bn->find("_fence") != std::string::npos || bn->find("_wall") != std::string::npos ||
                    bn->find("door") != std::string::npos) {
                    bad_ground_name = true;
                }
            }
            bool solid_any = (fluid == 0) && !is_climb && !bad_ground_name && m && !non_collide &&
                             (m->bb[4] >= 0.45f && m->bb[4] <= 1.05f);
            bool solid_safe = solid_any && !is_haz;
            if (solid_any) f |= BF_SOLID_GROUND_ANY;
            if (solid_safe) f |= BF_SOLID_GROUND_SAFE;

            flags[st] = f;
        }
    }

    static const PrecomputedBlockTable& get(const BlockData& bd) {
        static std::mutex s_mtx;
        static const BlockData* s_last_bd = nullptr;
        static uint32_t s_last_n = 0;
        static PrecomputedBlockTable s_tbl;
        std::lock_guard<std::mutex> lk(s_mtx);
        if (s_last_bd != &bd || s_last_n != bd.nStates || s_tbl.flags.size() != bd.nStates) {
            s_tbl.build(bd);
            s_last_bd = &bd;
            s_last_n = bd.nStates;
        }
        return s_tbl;
    }

    inline uint16_t flags_of(uint16_t st) const {
        return (st < flags.size()) ? flags[st] : (uint16_t)(BF_AIR | BF_NON_COLLIDE | BF_PASSABLE_SAFE | BF_PASSABLE_ANY);
    }
    inline bool is_air(uint16_t st) const { return (flags_of(st) & BF_AIR) != 0; }
    inline bool water(uint16_t st) const { return (flags_of(st) & BF_WATER) != 0; }
    inline bool lava(uint16_t st) const { return (flags_of(st) & BF_LAVA) != 0; }
    inline bool hazard(uint16_t st) const { return (flags_of(st) & BF_HAZARD) != 0; }
    inline bool climbable(uint16_t st) const { return (flags_of(st) & BF_CLIMBABLE) != 0; }
    inline bool unbreakable(uint16_t st) const { return (flags_of(st) & BF_UNBREAKABLE) != 0; }
    inline bool falling(uint16_t st) const { return (flags_of(st) & BF_FALLING) != 0; }
    inline bool soul_sand(uint16_t st) const { return (flags_of(st) & BF_SOUL_SAND) != 0; }
    inline bool non_collide(uint16_t st) const { return (flags_of(st) & BF_NON_COLLIDE) != 0; }
    inline bool passable(uint16_t st, bool avoid_haz) const {
        return (flags_of(st) & (avoid_haz ? BF_PASSABLE_SAFE : BF_PASSABLE_ANY)) != 0;
    }
    inline bool solid_ground(uint16_t st, bool avoid_haz) const {
        return (flags_of(st) & (avoid_haz ? BF_SOLID_GROUND_SAFE : BF_SOLID_GROUND_ANY)) != 0;
    }
};

// Compact arena node (port of PathNode.java) - zero heap allocations per edge
struct CompactPathNode {
    int32_t x = 0, y = 0, z = 0;
    int32_t parent_idx = -1;
    int32_t heap_pos = -1; // -1 = not in open set
    double cost = BaritoneActionCosts::COST_INF;
    double estimated_cost_to_goal = 0.0;
    double combined_cost = BaritoneActionCosts::COST_INF;
    uint8_t move_type = 0;
    int8_t parkour_gap = 0;
    uint8_t break_count = 0;
    uint8_t flags = 0; // bit 0 = has_place
    int8_t brk_dx[3] = {0, 0, 0};
    int8_t brk_dy[3] = {0, 0, 0};
    int8_t brk_dz[3] = {0, 0, 0};
    int8_t pl_dx = 0, pl_dy = 0, pl_dz = 0;

    inline bool is_open() const { return heap_pos != -1; }
    inline bool has_place() const { return (flags & 1u) != 0; }
    inline void set_has_place(bool v) { if (v) flags |= 1u; else flags &= ~1u; }
};

// Open-addressing power-of-2 node map backed by contiguous arena (port of Long2ObjectOpenHashMap)
struct FlatNodeMap {
    static constexpr int64_t EMPTY_KEY = INT64_MIN;
    std::vector<CompactPathNode> arena;
    std::vector<int64_t> keys;
    std::vector<int32_t> indices;
    size_t mask = 0;

    explicit FlatNodeMap(size_t initial_cap = 16384) {
        size_t pow2 = 1024;
        while (pow2 < initial_cap * 2) pow2 <<= 1;
        keys.assign(pow2, EMPTY_KEY);
        indices.assign(pow2, -1);
        mask = pow2 - 1;
        arena.reserve(initial_cap);
    }

    static inline size_t mix_hash(int64_t k) {
        uint64_t x = (uint64_t)k;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
        return (size_t)(x ^ (x >> 31));
    }

    void rehash(size_t new_cap) {
        std::vector<int64_t> nkeys(new_cap, EMPTY_KEY);
        std::vector<int32_t> nidxs(new_cap, -1);
        size_t nmask = new_cap - 1;
        for (size_t i = 0; i < keys.size(); i++) {
            int64_t k = keys[i];
            if (k == EMPTY_KEY) continue;
            size_t slot = mix_hash(k) & nmask;
            while (nkeys[slot] != EMPTY_KEY) slot = (slot + 1) & nmask;
            nkeys[slot] = k;
            nidxs[slot] = indices[i];
        }
        keys.swap(nkeys);
        indices.swap(nidxs);
        mask = nmask;
    }

    inline int32_t find_idx(int64_t key) const {
        size_t slot = mix_hash(key) & mask;
        while (true) {
            int64_t k = keys[slot];
            if (k == key) return indices[slot];
            if (k == EMPTY_KEY) return -1;
            slot = (slot + 1) & mask;
        }
    }

    inline int32_t get_or_create(int x, int y, int z, int64_t key, double h) {
        if ((arena.size() + 1) * 4 >= keys.size() * 3) {
            rehash(keys.size() << 1);
        }
        size_t slot = mix_hash(key) & mask;
        while (true) {
            int64_t k = keys[slot];
            if (k == key) return indices[slot];
            if (k == EMPTY_KEY) {
                int32_t idx = (int32_t)arena.size();
                CompactPathNode node;
                node.x = x; node.y = y; node.z = z;
                node.parent_idx = -1;
                node.heap_pos = -1;
                node.cost = BaritoneActionCosts::COST_INF;
                node.estimated_cost_to_goal = h;
                node.combined_cost = BaritoneActionCosts::COST_INF;
                arena.push_back(node);
                keys[slot] = key;
                indices[slot] = idx;
                return idx;
            }
            slot = (slot + 1) & mask;
        }
    }

    inline size_t size() const { return arena.size(); }
};

// 1-indexed binary min-heap with O(log N) in-place update (port of BinaryHeapOpenSet.java)
struct BinaryHeapOpenSet {
    std::vector<int32_t> heap; // heap[0] unused
    int heap_size = 0;

    explicit BinaryHeapOpenSet(size_t initial_cap = 1024) {
        heap.reserve(initial_cap + 1);
        heap.push_back(-1);
    }

    inline bool is_empty() const { return heap_size == 0; }
    inline int size() const { return heap_size; }

    inline void insert(std::vector<CompactPathNode>& arena, int32_t idx) {
        heap_size++;
        if ((size_t)heap_size >= heap.size()) {
            heap.push_back(idx);
        } else {
            heap[heap_size] = idx;
        }
        arena[idx].heap_pos = heap_size;
        update(arena, idx);
    }

    inline void update(std::vector<CompactPathNode>& arena, int32_t idx) {
        int pos = arena[idx].heap_pos;
        int parent_pos = pos >> 1;
        double val_cost = arena[idx].combined_cost;
        while (pos > 1) {
            int32_t parent_idx = heap[parent_pos];
            if (arena[parent_idx].combined_cost <= val_cost) break;
            heap[pos] = parent_idx;
            heap[parent_pos] = idx;
            arena[idx].heap_pos = parent_pos;
            arena[parent_idx].heap_pos = pos;
            pos = parent_pos;
            parent_pos = pos >> 1;
        }
    }

    inline int32_t remove_lowest(std::vector<CompactPathNode>& arena) {
        int32_t result = heap[1];
        int32_t last = heap[heap_size];
        heap[1] = last;
        arena[last].heap_pos = 1;
        heap[heap_size] = -1;
        heap_size--;
        arena[result].heap_pos = -1;
        if (heap_size < 2) return result;

        int pos = 1;
        int smaller_child = 2;
        double cost = arena[last].combined_cost;
        while (smaller_child <= heap_size) {
            int32_t child_idx = heap[smaller_child];
            double child_cost = arena[child_idx].combined_cost;
            if (smaller_child < heap_size) {
                int32_t right_idx = heap[smaller_child + 1];
                double right_cost = arena[right_idx].combined_cost;
                if (child_cost > right_cost) {
                    smaller_child++;
                    child_idx = right_idx;
                    child_cost = right_cost;
                }
            }
            if (cost <= child_cost) break;
            heap[pos] = child_idx;
            heap[smaller_child] = last;
            arena[last].heap_pos = smaller_child;
            arena[child_idx].heap_pos = pos;
            pos = smaller_child;
            smaller_child = pos << 1;
        }
        return result;
    }
};
