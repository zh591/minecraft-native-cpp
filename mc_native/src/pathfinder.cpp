#include "pathfinder.hpp"

bool BaritonePathfinder::compute_path_on_cache(const WorldCache& wc, const BlockData& bd, int sx, int sy, int sz,
                           GoalMode gmode, int gx, int gy, int gz,
                           const PathCfg& cfg, bool has_placeable_block,
                           const std::function<float(const std::string&)>& break_ticks_fn,
                           const std::vector<PathThreat>& threats,
                           const std::unordered_set<int64_t>* bad,
                           uint64_t req_seq,
                           std::vector<PathStep>& out_path, bool& out_reached,
                           bool& out_goal_loaded, std::string& out_error,
                           int* out_nodes, double* out_ms,
                           const std::unordered_set<int64_t>* recent_xz_set) const {
    using namespace BaritoneActionCosts;
    const auto t_start = std::chrono::steady_clock::now();
    if (out_nodes) *out_nodes = 0;
    if (out_ms) *out_ms = 0.0;

    const PrecomputedBlockTable& pbt = PrecomputedBlockTable::get(bd);

    // 4-slot chunk pointer cache (eliminates hash map lookups across adjacent chunk borders)
    int64_t fc_keys[4] = { INT64_MIN, INT64_MIN, INT64_MIN, INT64_MIN };
    const ChunkBlocksSnap* fc_ptrs[4] = { nullptr, nullptr, nullptr, nullptr };
    int fc_next = 0;
    auto wc_chunk = [&](int cx, int cz) -> const ChunkBlocksSnap* {
        int64_t k = World::key(cx, cz);
        for (int i = 0; i < 4; i++) {
            if (fc_keys[i] == k) return fc_ptrs[i];
        }
        auto itc = wc.chunks.find(k);
        const ChunkBlocksSnap* ptr = (itc != wc.chunks.end() && itc->second.blocks) ? &itc->second : nullptr;
        fc_keys[fc_next] = k;
        fc_ptrs[fc_next] = ptr;
        fc_next = (fc_next + 1) & 3;
        return ptr;
    };
    auto wc_loaded = [&](int bx, int bz) -> bool {
        return wc_chunk(bx >> 4, bz >> 4) != nullptr;
    };
    auto wc_get = [&](int bx, int by, int bz) -> uint16_t {
        const ChunkBlocksSnap* ptr = wc_chunk(bx >> 4, bz >> 4);
        if (!ptr) return 0;
        int ry = by - ptr->minY;
        if (ry < 0 || ry >= ptr->nsec * 16) return 0;
        return (*ptr->blocks)[((size_t)ry * 16 + (bz & 15)) * 16 + (bx & 15)];
    };

    out_goal_loaded = wc_loaded(gx, gz);
    if (!wc_loaded(sx, sz)) {
        out_error = u8"起点区块尚未加载";
        return false;
    }

    const bool avoid_haz = cfg.baritone_avoid_hazards;
    const bool start_in_water = pbt.water(wc_get(sx, sy, sz)) || pbt.water(wc_get(sx, sy + 1, sz));

    // Snap slightly mid-air / overhanging start to valid standing cell
    if (!pbt.solid_ground(wc_get(sx, sy - 1, sz), avoid_haz) &&
        !pbt.water(wc_get(sx, sy, sz)) &&
        !pbt.climbable(wc_get(sx, sy, sz))) {
        if (pbt.water(wc_get(sx, sy - 1, sz))) {
            sy -= 1;
        } else if (pbt.passable(wc_get(sx, sy - 1, sz), avoid_haz) &&
                   pbt.solid_ground(wc_get(sx, sy - 2, sz), avoid_haz)) {
            sy -= 1;
        } else {
            static const int adj[8][2] = {{1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1}};
            for (int i = 0; i < 8; i++) {
                int nx = sx + adj[i][0], nz = sz + adj[i][1];
                if (pbt.solid_ground(wc_get(nx, sy - 1, nz), avoid_haz) &&
                    pbt.passable(wc_get(nx, sy, nz), avoid_haz) &&
                    pbt.passable(wc_get(nx, sy + 1, nz), avoid_haz)) {
                    sx = nx; sz = nz;
                    break;
                }
            }
        }
    }

    // Retarget solid floor goal block to passable cell directly above
    if (gmode == GOAL_BLOCK) {
        uint16_t gst = wc_get(gx, gy, gz);
        if (!pbt.passable(gst, avoid_haz) &&
            pbt.passable(wc_get(gx, gy + 1, gz), avoid_haz) &&
            pbt.passable(wc_get(gx, gy + 2, gz), avoid_haz) &&
            (pbt.solid_ground(gst, avoid_haz) || pbt.water(gst))) {
            gy += 1;
        }
    }

    // Lazy per-name break cost cache (avoids repeated std::function / string lookups inside A*)
    std::vector<float> break_cost_cache((size_t)bd.nNames, -1.0f);
    auto is_safe_break_fast = [&](int bx, int by, int bz, uint16_t st, float& out_cost) -> bool {
        uint16_t f = pbt.flags_of(st);
        if (f & (BF_AIR | BF_NON_COLLIDE)) { out_cost = 0.0f; return true; }
        if (f & (BF_WATER | BF_LAVA | BF_UNBREAKABLE)) return false;
        if (avoid_haz) {
            if ((pbt.flags_of(wc_get(bx + 1, by, bz)) & BF_LAVA) ||
                (pbt.flags_of(wc_get(bx - 1, by, bz)) & BF_LAVA) ||
                (pbt.flags_of(wc_get(bx, by, bz + 1)) & BF_LAVA) ||
                (pbt.flags_of(wc_get(bx, by, bz - 1)) & BF_LAVA) ||
                (pbt.flags_of(wc_get(bx, by + 1, bz)) & BF_LAVA) ||
                (pbt.flags_of(wc_get(bx, by - 1, bz)) & BF_LAVA)) {
                return false;
            }
            if (pbt.falling(wc_get(bx, by + 1, bz))) return false;
        }
        float cached = -1.0f;
        if (st < bd.nStates) {
            uint16_t nid = bd.states[st].name;
            if (nid < bd.nNames) {
                cached = break_cost_cache[nid];
                if (cached < 0.0f) {
                    float ticks = break_ticks_fn ? break_ticks_fn(bd.names[nid]) : 40.0f;
                    cached = (ticks <= 0.0f || ticks > 600.0f) ? -2.0f : (4.0f + ticks * 0.45f);
                    break_cost_cache[nid] = cached;
                }
            }
        }
        if (cached < 0.0f) return false;
        float water_pen = 0.0f;
        if (avoid_haz && !start_in_water) {
            if (pbt.flags_of(wc_get(bx, by + 1, bz)) & BF_WATER) water_pen += 75.0f;
            if ((pbt.flags_of(wc_get(bx + 1, by, bz)) & BF_WATER) ||
                (pbt.flags_of(wc_get(bx - 1, by, bz)) & BF_WATER) ||
                (pbt.flags_of(wc_get(bx, by, bz + 1)) & BF_WATER) ||
                (pbt.flags_of(wc_get(bx, by, bz - 1)) & BF_WATER)) {
                water_pen += 45.0f;
            }
        }
        out_cost = cached + water_pen;
        return true;
    };

    struct CompactBreak {
        int bx[3], by[3], bz[3];
        uint8_t n = 0;
    };
    auto try_clear = [&](int bx, int by, int bz, CompactBreak& brk, float& extra_cost) -> bool {
        uint16_t st = wc_get(bx, by, bz);
        if (pbt.passable(st, avoid_haz)) return true;
        if (!cfg.baritone_break || brk.n >= 3) return false;
        float bc = 0.0f;
        if (!is_safe_break_fast(bx, by, bz, st, bc)) return false;
        brk.bx[brk.n] = bx; brk.by[brk.n] = by; brk.bz[brk.n] = bz;
        brk.n++;
        extra_cost += bc;
        return true;
    };

    auto calc_heur = [&](int x, int y, int z) -> double {
        if (gmode == GOAL_BLOCK) return goal_block_heuristic(x, y, z, gx, gy, gz);
        return goal_xz_heuristic(x - gx, z - gz);
    };

    auto is_at_goal = [&](int x, int y, int z) -> bool {
        if (gmode == GOAL_BLOCK) return (x == gx && y == gy && z == gz);
        if (gmode == GOAL_XZ && x == gx && z == gz) {
            return pbt.solid_ground(wc_get(x, y - 1, z), avoid_haz) ||
                   pbt.water(wc_get(x, y, z)) ||
                   pbt.climbable(wc_get(x, y, z));
        }
        return false;
    };

    auto is_water_surf_fast = [&](int x, int y, int z) -> bool {
        return pbt.water(wc_get(x, y, z)) && !pbt.water(wc_get(x, y + 1, z));
    };

    // Exact Baritone AStarPathFinder structures: FlatNodeMap + BinaryHeapOpenSet + 7 COEFFICIENTS
    FlatNodeMap node_map(16384);
    BinaryHeapOpenSet open_set(1024);

    const int64_t start_k = pack_key(sx, sy, sz);
    const double start_h = calc_heur(sx, sy, sz);
    const int32_t start_idx = node_map.get_or_create(sx, sy, sz, start_k, start_h);
    {
        CompactPathNode& sn = node_map.arena[start_idx];
        sn.cost = 0.0;
        sn.combined_cost = start_h;
        sn.move_type = (uint8_t)MOVE_START;
    }
    open_set.insert(node_map.arena, start_idx);

    double best_heur_so_far[NUM_COEFFICIENTS];
    int32_t best_so_far[NUM_COEFFICIENTS];
    for (int i = 0; i < NUM_COEFFICIENTS; i++) {
        best_heur_so_far[i] = start_h;
        best_so_far[i] = start_idx;
    }

    const int MAX_NODES = 350000;
    const int64_t primary_timeout_ms = 500;
    const int64_t failure_timeout_ms = 2000;
    bool failing = true;
    int num_nodes = 0;
    int num_empty_chunk = 0;
    int32_t goal_idx = -1;
    bool reached = false;
    const bool has_bad = (bad && !bad->empty());
    const bool has_recent = (recent_xz_set && !recent_xz_set->empty());
    const bool has_threats = (cfg.baritone_avoid_mobs && !threats.empty());
    const bool survival_nav = (cfg.baritone_break || cfg.baritone_place);

    const int goal_cheb = std::max(std::abs(sx - gx), std::abs(sz - gz));
    const bool allow_vert_partial = (gmode == GOAL_BLOCK && std::abs(sy - gy) >= 6 &&
                                     (cfg.baritone_break || cfg.baritone_place));
    const int min_y = wc.minY;
    const int max_y = wc.minY + wc.height - 3;

    // Pre-calibrated Baritone walk/sprint/fall/water costs
    const double walk_flat_cost = cfg.baritone_sprint ? SPRINT_ONE_BLOCK_COST : WALK_ONE_BLOCK_COST;
    const double diag_flat_cost = walk_flat_cost * SQRT_2;
    const double jump_1_cost = jump_one_block_cost();
    const double climb_up_cost = LADDER_UP_ONE_COST;
    const double climb_dn_cost = LADDER_DOWN_ONE_COST;

    // Relax edge in Baritone's exact style (zero heap allocation, MIN_IMPROVEMENT check, 7-coeff bestSoFar)
    auto relax_edge = [&](int32_t cur_idx, int cx, int cy, int cz,
                          int nx, int ny, int nz, MoveType mt, double step_cost,
                          const CompactBreak& brk, bool has_pl = false,
                          int px = 0, int py = 0, int pz = 0, int pk_gap = 0) {
        if (ny < min_y + 1 || ny > max_y) return;
        if (step_cost >= COST_INF) return;
        if (has_bad && bad->count(edge_key(cx, cy, cz, nx, ny, nz))) return;
        if (has_recent && !(nx == sx && nz == sz) && !(nx == gx && nz == gz)) {
            if (recent_xz_set->count(pack_xz(nx, nz))) step_cost += 2.5;
        }
        if (has_threats) {
            for (const auto& t : threats) {
                if (std::fabs((double)ny - t.y) < 3.5) {
                    double td = std::hypot((double)nx + 0.5 - t.x, (double)nz + 0.5 - t.z);
                    if (td < t.radius) {
                        step_cost += t.weight * (1.0 - td / std::max(0.5, t.radius));
                    }
                }
            }
        }
        int64_t nk = pack_key(nx, ny, nz);
        int32_t nidx = node_map.get_or_create(nx, ny, nz, nk, calc_heur(nx, ny, nz));
        CompactPathNode& neighbor = node_map.arena[nidx];
        double tentative_cost = node_map.arena[cur_idx].cost + step_cost;
        if (neighbor.cost - tentative_cost > MIN_IMPROVEMENT) {
            neighbor.parent_idx = cur_idx;
            neighbor.cost = tentative_cost;
            neighbor.combined_cost = tentative_cost + neighbor.estimated_cost_to_goal;
            neighbor.move_type = (uint8_t)mt;
            neighbor.parkour_gap = (int8_t)pk_gap;
            neighbor.break_count = brk.n;
            for (uint8_t bi = 0; bi < brk.n; bi++) {
                neighbor.brk_dx[bi] = (int8_t)(brk.bx[bi] - nx);
                neighbor.brk_dy[bi] = (int8_t)(brk.by[bi] - ny);
                neighbor.brk_dz[bi] = (int8_t)(brk.bz[bi] - nz);
            }
            neighbor.set_has_place(has_pl);
            if (has_pl) {
                neighbor.pl_dx = (int8_t)(px - nx);
                neighbor.pl_dy = (int8_t)(py - ny);
                neighbor.pl_dz = (int8_t)(pz - nz);
            }
            if (neighbor.is_open()) {
                open_set.update(node_map.arena, nidx);
            } else {
                open_set.insert(node_map.arena, nidx);
            }
            for (int i = 0; i < NUM_COEFFICIENTS; i++) {
                double heur = neighbor.estimated_cost_to_goal + tentative_cost / COEFFICIENTS[i];
                if (best_heur_so_far[i] - heur > MIN_IMPROVEMENT) {
                    best_heur_so_far[i] = heur;
                    best_so_far[i] = nidx;
                    if (failing) {
                        double dx_s = (double)(nx - sx);
                        double dy_s = (double)(ny - sy);
                        double dz_s = (double)(nz - sz);
                        if (dx_s * dx_s + dy_s * dy_s + dz_s * dz_s > MIN_DIST_PATH_SQ) {
                            failing = false;
                        }
                    }
                }
            }
        }
    };

    const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    const int diags[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    const CompactBreak empty_brk{};

    while (!open_set.is_empty() && num_nodes < MAX_NODES) {
        if ((num_nodes & 63) == 0) {
            if (active_seq.load() != req_seq) {
                out_error = u8"寻路已取消";
                return false;
            }
            if (!failing && num_empty_chunk >= MAX_CHUNK_BORDER_FETCH) {
                break;
            }
            if (num_nodes > 0) {
                int64_t el_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - t_start).count();
                if (el_ms >= failure_timeout_ms || (!failing && el_ms >= primary_timeout_ms)) {
                    break;
                }
            }
        }
        if ((num_nodes & 511) == 0 && num_nodes > 0) {
            int32_t pk_live = start_idx;
            for (int i = 0; i < NUM_COEFFICIENTS; i++) {
                if (best_so_far[i] != start_idx) { pk_live = best_so_far[i]; break; }
            }
            std::vector<std::tuple<int, int, int>> lp;
            int32_t li = pk_live;
            while (li >= 0 && lp.size() < 512) {
                const CompactPathNode& ln = node_map.arena[li];
                lp.emplace_back(ln.x, ln.y, ln.z);
                li = ln.parent_idx;
            }
            std::reverse(lp.begin(), lp.end());
            {
                std::lock_guard<std::mutex> lkl(live_mtx);
                live_search_path = std::move(lp);
            }
            live_search_nodes.store(num_nodes);
        }

        int32_t cur_idx = open_set.remove_lowest(node_map.arena);
        int cx = node_map.arena[cur_idx].x;
        int cy = node_map.arena[cur_idx].y;
        int cz = node_map.arena[cur_idx].z;
        num_nodes++;

        if (is_at_goal(cx, cy, cz)) {
            goal_idx = cur_idx;
            reached = true;
            break;
        }

        uint16_t cur_feet = wc_get(cx, cy, cz);
        uint16_t cur_below = wc_get(cx, cy - 1, cz);
        bool in_water = pbt.water(cur_feet);
        bool in_climb = pbt.climbable(cur_feet);
        bool on_solid = pbt.solid_ground(cur_below, avoid_haz);
        bool head_above_clear = pbt.passable(wc_get(cx, cy + 2, cz), avoid_haz);
        int cur_cx = cx >> 4, cur_cz = cz >> 4;
        int cardinal_drop_cnt = 0;

        // 1. Cardinal Traverse, Ascend (+1), Descend/Fall, Swim Up, Cardinal Parkour
        for (int d = 0; d < 4; d++) {
            int dx = dirs[d][0], dz = dirs[d][1];
            int nx = cx + dx, nz = cz + dz;
            if ((nx >> 4) != cur_cx || (nz >> 4) != cur_cz) {
                if (!wc_loaded(nx, nz)) {
                    num_empty_chunk++;
                    continue;
                }
            }
            if (!pbt.solid_ground(wc_get(nx, cy - 1, nz), avoid_haz)) {
                cardinal_drop_cnt++;
            }

            // 1a. Traverse / Surface Swim / Bridge
            {
                CompactBreak brk{};
                float bc = 0.0f;
                if (try_clear(nx, cy, nz, brk, bc) && try_clear(nx, cy + 1, nz, brk, bc)) {
                    uint16_t nf = wc_get(nx, cy, nz);
                    uint16_t nh = wc_get(nx, cy + 1, nz);
                    uint16_t nb = wc_get(nx, cy - 1, nz);
                    if (pbt.water(nf)) {
                        if (!pbt.water(nh)) {
                            relax_edge(cur_idx, cx, cy, cz, nx, cy, nz, MOVE_SWIM, WALK_ONE_IN_WATER_COST + bc, brk);
                        } else {
                            relax_edge(cur_idx, cx, cy, cz, nx, cy, nz, MOVE_SWIM, 44.0 + bc, brk);
                        }
                    } else if (pbt.solid_ground(nb, avoid_haz)) {
                        double c = pbt.soul_sand(nb) ? WALK_ONE_OVER_SOUL_SAND_COST
                                 : ((pbt.soul_sand(cur_below) ? WALK_ONE_OVER_SOUL_SAND_COST : walk_flat_cost));
                        if (brk.n > 0) c = WALK_ONE_BLOCK_COST;
                        relax_edge(cur_idx, cx, cy, cz, nx, cy, nz, MOVE_TRAVERSE, c + bc, brk);
                    } else if (pbt.climbable(nf)) {
                        relax_edge(cur_idx, cx, cy, cz, nx, cy, nz, MOVE_TRAVERSE, LADDER_DOWN_ONE_COST + bc, brk);
                    } else if (cfg.baritone_place && has_placeable_block && on_solid &&
                               pbt.passable(nb, avoid_haz) && !pbt.hazard(nb)) {
                        relax_edge(cur_idx, cx, cy, cz, nx, cy, nz, MOVE_TRAVERSE, SNEAK_ONE_BLOCK_COST + bc, brk, true, nx, cy - 1, nz);
                    }
                }
            }

            // 1a2. Swim Up (+1 toward surface)
            if (in_water && pbt.water(wc_get(cx, cy + 1, cz))) {
                CompactBreak brk{};
                float bc = 0.0f;
                if (try_clear(nx, cy + 1, nz, brk, bc) && try_clear(nx, cy + 2, nz, brk, bc)) {
                    relax_edge(cur_idx, cx, cy, cz, nx, cy + 1, nz, MOVE_SWIM, 7.5 + bc, brk);
                }
            }

            // 1b. Ascend (+1)
            {
                CompactBreak brk{};
                float bc = 0.0f;
                if (try_clear(cx, cy + 2, cz, brk, bc) &&
                    try_clear(nx, cy + 1, nz, brk, bc) &&
                    try_clear(nx, cy + 2, nz, brk, bc)) {
                    uint16_t step_blk = wc_get(nx, cy, nz);
                    if (pbt.solid_ground(step_blk, avoid_haz)) {
                        double c = WALK_ONE_BLOCK_COST + jump_1_cost;
                        relax_edge(cur_idx, cx, cy, cz, nx, cy + 1, nz, MOVE_ASCEND, c + bc, brk);
                    } else if (cfg.baritone_place && has_placeable_block && on_solid &&
                               pbt.passable(step_blk, avoid_haz) && !pbt.hazard(step_blk)) {
                        double c = SNEAK_ONE_BLOCK_COST + jump_1_cost + 4.0;
                        relax_edge(cur_idx, cx, cy, cz, nx, cy + 1, nz, MOVE_ASCEND, c + bc, brk, true, nx, cy, nz);
                    }
                }
            }

            // 1c. Descend / Fall (-1..-3 safe, -4..-5 emergency if break enabled, or water)
            {
                CompactBreak brk{};
                float bc = 0.0f;
                if (try_clear(nx, cy, nz, brk, bc) && try_clear(nx, cy + 1, nz, brk, bc)) {
                    for (int k = 1; k <= 6; k++) {
                        int ty = cy - k;
                        if (ty <= min_y + 1) break;
                        uint16_t tf = wc_get(nx, ty, nz);
                        if (!pbt.passable(tf, avoid_haz)) break;
                        if (pbt.water(tf)) {
                            bool entry_surf = !in_water && !pbt.water(wc_get(nx, ty + 1, nz));
                            double wcst = entry_surf
                                ? (WALK_OFF_BLOCK_COST + fall_n_blocks_cost(k) + CENTER_AFTER_FALL_COST + bc)
                                : (44.0 + k * 2.0 + bc);
                            relax_edge(cur_idx, cx, cy, cz, nx, ty, nz, MOVE_DESCEND, wcst, brk);
                            break;
                        }
                        if (pbt.climbable(tf)) {
                            if (k <= 3) {
                                double lc = WALK_OFF_BLOCK_COST + fall_n_blocks_cost(k - 1) + LADDER_DOWN_ONE_COST * 0.5 + bc;
                                relax_edge(cur_idx, cx, cy, cz, nx, ty, nz, MOVE_DESCEND, lc, brk);
                            }
                            break;
                        }
                        if (pbt.solid_ground(wc_get(nx, ty - 1, nz), avoid_haz)) {
                            if (k <= 3) {
                                double fc = WALK_OFF_BLOCK_COST + fall_n_blocks_cost(k) + CENTER_AFTER_FALL_COST + bc;
                                relax_edge(cur_idx, cx, cy, cz, nx, ty, nz, MOVE_DESCEND, fc, brk);
                            } else if (cfg.baritone_break && k <= 5) {
                                double fc = WALK_OFF_BLOCK_COST + fall_n_blocks_cost(k) + 45.0 + (k - 3) * 45.0 + bc;
                                relax_edge(cur_idx, cx, cy, cz, nx, ty, nz, MOVE_DESCEND, fc, brk);
                            }
                            break;
                        }
                    }
                }
            }

            // 1d. Cardinal Parkour jump across gap (1..4 blocks; capped to 1..2 without 1bm during survival nav)
            if (cfg.baritone_parkour && on_solid && !in_water && head_above_clear) {
                const int max_gap = survival_nav ? 2 : 4;
                for (int gap = 1; gap <= max_gap; gap++) {
                    int dist = gap + 1;
                    int tx = cx + dx * dist, tz = cz + dz * dist;
                    if (!wc_loaded(tx, tz)) break;
                    // Fast reject if immediate next cell isn't a real drop (no gap)
                    if (gap == 1 && pbt.solid_ground(wc_get(nx, cy - 1, nz), avoid_haz)) break;

                    auto try_card = [&](int ty, int dy, double base_cost, bool land_climb) {
                        if (has_bad && bad->count(edge_key(cx, cy, cz, tx, ty, tz))) return;
                        ParkourGeom g = compute_parkour_geom(dx * dist, dz * dist, land_climb);
                        ParkourEval ev = parkour_eval(wc, bd, cx, cy, cz, g, dy, cfg.baritone_sprint,
                                                      cfg.jump_mul, cfg.speed_mul, avoid_haz);
                        if (ev.mode == PKM_NONE) return;
                        if (survival_nav && ev.mode == PKM_1BM) return;
                        if (!check_parkour_corridor(wc, bd, cx, cy, cz, tx, ty, tz, dy, g, avoid_haz)) return;
                        // Strongly penalize parkour so short walk-arounds / 1-block bridges always win
                        double pk_pen = (gap >= 3 || ev.mode == PKM_1BM) ? 52.0
                                      : ((gap == 2 || dy > 0) ? 28.0 : 14.0);
                        relax_edge(cur_idx, cx, cy, cz, tx, ty, tz, MOVE_PARKOUR, base_cost + ev.extra_cost + pk_pen, empty_brk, false, 0, 0, 0, gap);
                    };

                    if (!pbt.water(wc_get(tx, cy, tz)) &&
                        pbt.solid_ground(wc_get(tx, cy - 1, tz), avoid_haz) &&
                        pbt.passable(wc_get(tx, cy, tz), avoid_haz) &&
                        pbt.passable(wc_get(tx, cy + 1, tz), avoid_haz)) {
                        try_card(cy, 0, SPRINT_ONE_BLOCK_COST * (double)dist + 2.5, false);
                    }
                    if (gap <= 3 &&
                        !pbt.water(wc_get(tx, cy + 1, tz)) &&
                        pbt.solid_ground(wc_get(tx, cy, tz), avoid_haz) &&
                        pbt.passable(wc_get(tx, cy + 1, tz), avoid_haz) &&
                        pbt.passable(wc_get(tx, cy + 2, tz), avoid_haz) &&
                        pbt.passable(wc_get(tx - dx, cy + 2, tz - dz), avoid_haz)) {
                        try_card(cy + 1, 1, SPRINT_ONE_BLOCK_COST * (double)dist + jump_1_cost + 3.5, false);
                    }
                    for (int drop = 1; drop <= 2; drop++) {
                        int ty = cy - drop;
                        if (!pbt.water(wc_get(tx, ty, tz)) &&
                            pbt.solid_ground(wc_get(tx, ty - 1, tz), avoid_haz) &&
                            pbt.passable(wc_get(tx, ty, tz), avoid_haz) &&
                            pbt.passable(wc_get(tx, ty + 1, tz), avoid_haz) &&
                            pbt.passable(wc_get(tx, ty + 2, tz), avoid_haz)) {
                            try_card(ty, -drop, SPRINT_ONE_BLOCK_COST * (double)dist + fall_n_blocks_cost(drop) + 2.0, false);
                        }
                    }
                    for (int dy : { 1, 0, -1, -2 }) {
                        int ty = cy + dy;
                        if (ty <= min_y + 1) continue;
                        if (!pbt.climbable(wc_get(tx, ty, tz)) ||
                            !pbt.passable(wc_get(tx, ty + 1, tz), avoid_haz)) continue;
                        if (dy <= 0 && !pbt.passable(wc_get(tx, ty + 2, tz), avoid_haz)) continue;
                        if (dy > 0 && !pbt.passable(wc_get(tx - dx, cy + 2, tz - dz), avoid_haz)) continue;
                        try_card(ty, dy, SPRINT_ONE_BLOCK_COST * (double)dist + (dy > 0 ? jump_1_cost + 3.5 : 2.5), true);
                    }
                }
            }
        }

        // 1e. Smart-gated 360-degree Diagonal / Knight / 1bm Parkour scan
        if (cfg.baritone_parkour && on_solid && !in_water && head_above_clear) {
            bool has_edge_gap = (cardinal_drop_cnt > 0);
            if (!has_edge_gap) {
                for (int d = 0; d < 4; d++) {
                    if (!pbt.solid_ground(wc_get(cx + diags[d][0], cy - 1, cz + diags[d][1]), avoid_haz)) {
                        has_edge_gap = true;
                        break;
                    }
                }
            }
            if (has_edge_gap && (!survival_nav || cardinal_drop_cnt >= 4) &&
                (cardinal_drop_cnt >= 2 || (gmode == GOAL_BLOCK && !cfg.baritone_place && goal_cheb <= 48))) {
                const double max_d = cfg.baritone_sprint ? 6.50 : 3.60;
                const double max_d2 = max_d * max_d;
                for (int ox = -5; ox <= 5; ox++) {
                    if (ox == 0) continue;
                    for (int oz = -5; oz <= 5; oz++) {
                        if (oz == 0) continue;
                        double d2 = (double)(ox * ox + oz * oz);
                        if (d2 > max_d2) continue;
                        int sx_d = (ox > 0) ? 1 : -1;
                        int sz_d = (oz > 0) ? 1 : -1;
                        if (pbt.solid_ground(wc_get(cx + sx_d, cy - 1, cz + sz_d), avoid_haz) &&
                            pbt.solid_ground(wc_get(cx + ox / 2, cy - 1, cz + oz / 2), avoid_haz)) {
                            continue;
                        }
                        int tx = cx + ox, tz = cz + oz;
                        if (!wc_loaded(tx, tz)) continue;
                        static const int dys[4] = { 1, 0, -1, -2 };
                        double d = -1.0;
                        for (int dy : dys) {
                            int ty = cy + dy;
                            if (ty <= min_y + 1) continue;
                            uint16_t tf = wc_get(tx, ty, tz);
                            if (!pbt.passable(tf, avoid_haz) || !pbt.passable(wc_get(tx, ty + 1, tz), avoid_haz)) continue;
                            bool land_solid = !pbt.water(tf) && pbt.solid_ground(wc_get(tx, ty - 1, tz), avoid_haz);
                            bool land_climb = pbt.climbable(tf);
                            if (!land_solid && !land_climb) continue;
                            if (dy <= 0 && !pbt.passable(wc_get(tx, ty + 2, tz), avoid_haz)) continue;
                            if (has_bad && bad->count(edge_key(cx, cy, cz, tx, ty, tz))) continue;
                            bool use_climb = (land_climb && !land_solid);
                            ParkourGeom g = compute_parkour_geom(ox, oz, use_climb);
                            ParkourEval ev = parkour_eval(wc, bd, cx, cy, cz, g, dy, cfg.baritone_sprint,
                                                          cfg.jump_mul, cfg.speed_mul, avoid_haz);
                            if (ev.mode == PKM_NONE) continue;
                            if (!check_parkour_corridor(wc, bd, cx, cy, cz, tx, ty, tz, dy, g, avoid_haz)) continue;
                            if (d < 0.0) d = std::sqrt(d2);
                            int pg = std::max(1, (int)std::round(d - 1.0));
                            double diag_pen = (ev.mode == PKM_1BM) ? 55.0 : 38.0;
                            double cost = SPRINT_ONE_BLOCK_COST * d + diag_pen +
                                          (dy > 0 ? jump_1_cost + 2.0 : (dy < 0 ? fall_n_blocks_cost(-dy) * 0.6 : 0.0)) +
                                          ev.extra_cost;
                            relax_edge(cur_idx, cx, cy, cz, tx, ty, tz, MOVE_PARKOUR, cost, empty_brk, false, 0, 0, 0, pg);
                        }
                    }
                }
            }
        }

        // 1f. Launch Parkour Off Climbable (Vine / Cave Vine / Ladder)
        if (cfg.baritone_parkour && in_climb && !in_water && head_above_clear) {
            for (int ox = -4; ox <= 4; ox++) {
                for (int oz = -4; oz <= 4; oz++) {
                    if (ox == 0 && oz == 0) continue;
                    double d2 = (double)(ox * ox + oz * oz);
                    if (d2 > 4.30 * 4.30) continue;
                    int tx = cx + ox, tz = cz + oz;
                    if (!wc_loaded(tx, tz)) continue;
                    double d = std::sqrt(d2);
                    double max_u = std::max(std::fabs((double)ox), std::fabs((double)oz)) / d;
                    for (int dy : { 0, -1, -2, -3, -4, -5 }) {
                        int ty = cy + dy;
                        if (ty <= min_y + 1) continue;
                        uint16_t tf = wc_get(tx, ty, tz);
                        if (!pbt.passable(tf, avoid_haz) ||
                            !pbt.passable(wc_get(tx, ty + 1, tz), avoid_haz) ||
                            !pbt.passable(wc_get(tx, ty + 2, tz), avoid_haz)) {
                            continue;
                        }
                        bool land_solid = !pbt.water(tf) && pbt.solid_ground(wc_get(tx, ty - 1, tz), avoid_haz);
                        bool land_climb = pbt.climbable(tf);
                        if (!land_solid && !land_climb) continue;
                        if (!land_climb && dy < -3) continue;
                        double req = std::max(0.0, d - (land_climb ? 0.42 : 0.70) / max_u);
                        if (req > climb_launch_max_dist(dy, cfg.speed_mul)) continue;
                        int samples = std::max(4, (int)std::ceil(d * 3.0));
                        bool corr_ok = true;
                        for (int s = 1; s < samples; s++) {
                            double t = (double)s / (double)samples;
                            int mx = (int)std::floor((double)cx + 0.5 + (double)ox * t);
                            int mz = (int)std::floor((double)cz + 0.5 + (double)oz * t);
                            if ((mx == cx && mz == cz) || (mx == tx && mz == tz)) continue;
                            uint16_t m0 = wc_get(mx, cy, mz);
                            uint16_t m1 = wc_get(mx, cy + 1, mz);
                            uint16_t m2 = wc_get(mx, cy + 2, mz);
                            if (!wc_loaded(mx, mz) ||
                                !pbt.passable(m0, avoid_haz) || !pbt.passable(m1, avoid_haz) || !pbt.passable(m2, avoid_haz) ||
                                pbt.climbable(m0) || pbt.climbable(m1) || pbt.climbable(m2)) {
                                corr_ok = false;
                                break;
                            }
                        }
                        if (!corr_ok) continue;
                        if (has_bad && bad->count(edge_key(cx, cy, cz, tx, ty, tz))) continue;
                        int pg = std::max(1, (int)std::round(d - 1.0));
                        double cost = SPRINT_ONE_BLOCK_COST * d + 25.0 + (-dy) * 1.4;
                        relax_edge(cur_idx, cx, cy, cz, tx, ty, tz, MOVE_PARKOUR, cost, empty_brk, false, 0, 0, 0, pg);
                    }
                }
            }
        }

        // 2. Diagonals (flat, ascend +1, descend -1..-3, surface swim)
        for (int d = 0; d < 4; d++) {
            int dx = diags[d][0], dz = diags[d][1];
            int nx = cx + dx, nz = cz + dz;
            if ((nx >> 4) != cur_cx || (nz >> 4) != cur_cz) {
                if (!wc_loaded(nx, nz)) {
                    num_empty_chunk++;
                    continue;
                }
            }
            uint16_t c1_f = wc_get(cx + dx, cy, cz), c1_h = wc_get(cx + dx, cy + 1, cz);
            uint16_t c2_f = wc_get(cx, cy, cz + dz), c2_h = wc_get(cx, cy + 1, cz + dz);
            bool c1_pass = pbt.passable(c1_f, avoid_haz) && pbt.passable(c1_h, avoid_haz);
            bool c2_pass = pbt.passable(c2_f, avoid_haz) && pbt.passable(c2_h, avoid_haz);
            if (c1_pass && c2_pass &&
                pbt.passable(wc_get(nx, cy, nz), avoid_haz) &&
                pbt.passable(wc_get(nx, cy + 1, nz), avoid_haz)) {
                bool nf_wat = pbt.water(wc_get(nx, cy, nz));
                bool corner_wat = pbt.water(c1_f) || pbt.water(c2_f);
                if (in_water || nf_wat || corner_wat) {
                    if (nf_wat && is_water_surf_fast(nx, cy, nz)) {
                        relax_edge(cur_idx, cx, cy, cz, nx, cy, nz, MOVE_SWIM, WALK_ONE_IN_WATER_COST * SQRT_2, empty_brk);
                    }
                } else if (pbt.solid_ground(wc_get(nx, cy - 1, nz), avoid_haz)) {
                    relax_edge(cur_idx, cx, cy, cz, nx, cy, nz, MOVE_DIAGONAL, diag_flat_cost, empty_brk);
                }
            }
            if (on_solid && !in_water) {
                // 2b. Diagonal Ascend (+1)
                if (head_above_clear &&
                    pbt.passable(wc_get(cx + dx, cy + 1, cz), avoid_haz) &&
                    pbt.passable(wc_get(cx + dx, cy + 2, cz), avoid_haz) &&
                    pbt.passable(wc_get(cx, cy + 1, cz + dz), avoid_haz) &&
                    pbt.passable(wc_get(cx, cy + 2, cz + dz), avoid_haz) &&
                    pbt.passable(wc_get(nx, cy + 1, nz), avoid_haz) &&
                    pbt.passable(wc_get(nx, cy + 2, nz), avoid_haz) &&
                    pbt.solid_ground(wc_get(nx, cy, nz), avoid_haz)) {
                    double dc = WALK_ONE_BLOCK_COST * SQRT_2 + jump_1_cost;
                    relax_edge(cur_idx, cx, cy, cz, nx, cy + 1, nz, MOVE_ASCEND, dc, empty_brk);
                }
                // 2c. Diagonal Descend (-1..-3)
                if (c1_pass && c2_pass &&
                    pbt.passable(wc_get(nx, cy, nz), avoid_haz) &&
                    pbt.passable(wc_get(nx, cy + 1, nz), avoid_haz)) {
                    for (int k = 1; k <= 3; k++) {
                        int ty = cy - k;
                        if (ty <= min_y + 1) break;
                        if (!pbt.passable(wc_get(nx, ty, nz), avoid_haz)) break;
                        if (pbt.solid_ground(wc_get(nx, ty - 1, nz), avoid_haz)) {
                            double dc = WALK_OFF_BLOCK_COST * SQRT_2 + fall_n_blocks_cost(k) + CENTER_AFTER_FALL_COST;
                            relax_edge(cur_idx, cx, cy, cz, nx, ty, nz, MOVE_DESCEND, dc, empty_brk);
                            break;
                        }
                    }
                }
            }
        }

        // 3. Vertical Pillar Up (+1)
        if (cfg.baritone_place && has_placeable_block && on_solid) {
            CompactBreak brk{};
            float bc = 0.0f;
            if (try_clear(cx, cy + 2, cz, brk, bc)) {
                double pc = SNEAK_ONE_BLOCK_COST + jump_1_cost + 2.5;
                relax_edge(cur_idx, cx, cy, cz, cx, cy + 1, cz, MOVE_PILLAR, pc + bc, brk, true, cx, cy, cz);
            }
        }

        // 3b. Vertical Swim Up (+1 toward surface)
        if (in_water && pbt.water(wc_get(cx, cy + 1, cz))) {
            CompactBreak brk{};
            float bc = 0.0f;
            if (try_clear(cx, cy + 2, cz, brk, bc)) {
                relax_edge(cur_idx, cx, cy, cz, cx, cy + 1, cz, MOVE_SWIM, 5.5 + bc, brk);
            }
        }
        // 3b2. Vertical Swim Down (-1 to dive under cave overhangs)
        if (in_water && cy > min_y + 2 && pbt.water(cur_below) && pbt.passable(cur_below, avoid_haz)) {
            relax_edge(cur_idx, cx, cy, cz, cx, cy - 1, cz, MOVE_SWIM, 7.0, empty_brk);
        }

        // 3c. Vertical Ladder/Vine Climb Up (+1)
        if (in_climb && pbt.climbable(wc_get(cx, cy + 1, cz))) {
            CompactBreak brk{};
            float bc = 0.0f;
            if (try_clear(cx, cy + 2, cz, brk, bc)) {
                relax_edge(cur_idx, cx, cy, cz, cx, cy + 1, cz, MOVE_ASCEND, climb_up_cost + bc, brk);
            }
        }
        // 3d. Vertical Ladder/Vine Climb Down (-1)
        if (cy > min_y + 2 && pbt.climbable(cur_below)) {
            relax_edge(cur_idx, cx, cy, cz, cx, cy - 1, cz, MOVE_DESCEND, climb_dn_cost, empty_brk);
        }

        // 4. Safe Dig Down (-1..-3)
        if (cfg.baritone_break && on_solid && cy > min_y + 3) {
            CompactBreak brk{};
            float bc = 0.0f;
            if (try_clear(cx, cy - 1, cz, brk, bc) && brk.n > 0) {
                for (int k = 1; k <= 3; k++) {
                    int ty = cy - k;
                    if (ty <= min_y + 1) break;
                    uint16_t tf = wc_get(cx, ty, cz);
                    if (k > 1 && !pbt.passable(tf, avoid_haz)) break;
                    if (pbt.water(tf) || pbt.solid_ground(wc_get(cx, ty - 1, cz), avoid_haz)) {
                        double dc = fall_n_blocks_cost(k) + bc + 2.0;
                        relax_edge(cur_idx, cx, cy, cz, cx, ty, cz, MOVE_DOWNWARD, dc, brk);
                        break;
                    }
                }
            }
        }
    }

    const double elapsed_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t_start).count();
    if (out_nodes) *out_nodes = num_nodes;
    if (out_ms) *out_ms = elapsed_ms;

    // Exact Baritone bestPathSoFar selection across the 7 coefficients
    int32_t end_idx = start_idx;
    if (reached) {
        end_idx = goal_idx;
    } else if (!(open_set.is_empty() && out_goal_loaded && goal_cheb <= 24 && !allow_vert_partial)) {
        for (int i = 0; i < NUM_COEFFICIENTS; i++) {
            int32_t cand = best_so_far[i];
            if (cand == start_idx) continue;
            const CompactPathNode& cn = node_map.arena[cand];
            double dx_s = (double)(cn.x - sx);
            double dy_s = (double)(cn.y - sy);
            double dz_s = (double)(cn.z - sz);
            if (dx_s * dx_s + dy_s * dy_s + dz_s * dz_s > MIN_DIST_PATH_SQ) {
                end_idx = cand;
                break;
            }
        }
        if (end_idx == start_idx && (!out_goal_loaded || allow_vert_partial)) {
            int32_t cand = best_so_far[NUM_COEFFICIENTS - 1];
            if (cand != start_idx && node_map.arena[cand].estimated_cost_to_goal < start_h - 1.5) {
                end_idx = cand;
            }
        }
    }

    if (end_idx == start_idx) {
        if (reached) {
            PathStep ps;
            ps.x = sx; ps.y = sy; ps.z = sz;
            ps.move = MOVE_START;
            out_path.assign(2, ps);
            out_reached = true;
            return true;
        }
        const uint16_t under = wc_get(sx, sy - 1, sz);
        const bool grounded = pbt.solid_ground(under, avoid_haz);
        const bool in_water_here = pbt.water(wc_get(sx, sy, sz)) || pbt.climbable(wc_get(sx, sy, sz));
        std::string msg;
        if (!grounded && !in_water_here) {
            msg = std::string(u8"起点不在可站立方块上：脚下(") +
                  std::to_string(sx) + "," + std::to_string(sy - 1) + "," + std::to_string(sz) + ")=" +
                  block_label(wc, bd, sx, sy - 1, sz) +
                  u8"，角色可能悬空/在载具内/正在被传送";
        } else {
            const std::string where = std::string(u8"起点(") + std::to_string(sx) + "," + std::to_string(sy) +
                                      "," + std::to_string(sz) + u8")";
            if (num_nodes <= 1) {
                msg = where + u8"四周没有可行走或可跳跃的落点（可能被方块围住/站在窄柱顶）";
            } else {
                msg = where + u8"出发探索了 " + std::to_string(num_nodes) +
                      u8" 个节点，仍未找到能到达目标的路径";
            }
            msg += std::string(u8"；目标(") + std::to_string(gx) + "," + std::to_string(gy) + "," + std::to_string(gz) + u8")";
            uint16_t gst = wc_get(gx, gy, gz);
            if (!pbt.passable(gst, avoid_haz)) {
                msg += u8"=" + block_label(wc, bd, gx, gy, gz) + u8"（不可站立）";
            }
            uint16_t gbelow = wc_get(gx, gy - 1, gz);
            if (gbelow != 0 && pbt.hazard(gbelow)) {
                msg += u8"；目标下方是危险方块(" + block_label(wc, bd, gx, gy - 1, gz) +
                       u8")，可关闭彗星端 Baritone 的“避开危险”再试";
            }
            if (!cfg.baritone_place && !cfg.baritone_break) {
                msg += u8"；若目标隔着大坑/高台，请开启搭路(place)或挖掘(break)";
            }
        }
        out_error = msg;
        return false;
    }

    // Reconstruct winning path (allocating PathStep::to_break only for final steps)
    std::vector<PathStep> rev;
    int32_t cur = end_idx;
    while (cur >= 0) {
        const CompactPathNode& nr = node_map.arena[cur];
        PathStep ps;
        ps.x = nr.x; ps.y = nr.y; ps.z = nr.z;
        ps.move = (MoveType)nr.move_type;
        ps.parkour_gap = (int)nr.parkour_gap;
        if (nr.break_count > 0) {
            ps.to_break.reserve(nr.break_count);
            for (uint8_t bi = 0; bi < nr.break_count; bi++) {
                ps.to_break.emplace_back(nr.x + (int)nr.brk_dx[bi],
                                         nr.y + (int)nr.brk_dy[bi],
                                         nr.z + (int)nr.brk_dz[bi]);
            }
        }
        if (nr.has_place()) {
            ps.has_place = true;
            ps.px = nr.x + (int)nr.pl_dx;
            ps.py = nr.y + (int)nr.pl_dy;
            ps.pz = nr.z + (int)nr.pl_dz;
        }
        rev.push_back(std::move(ps));
        cur = nr.parent_idx;
    }
    std::reverse(rev.begin(), rev.end());
    out_path = std::move(rev);
    out_reached = reached;
    return out_path.size() >= 2;
}

bool BaritonePathfinder::should_replan(World& world, const BlockData& bd, const Settings& cfg) const {
    if (!running || path.empty()) return true;
    if (pk_phase != PK_NONE) return false;   // never replan in the middle of a jump
    if (is_partial && cur_idx + 4 >= path.size() && ticks_since_replan >= 25) return true;
    if (!goal_chunk_loaded && ticks_since_replan >= 30 && cur_idx + 2 >= path.size()) return true;
    if (stuck_ticks >= 55 || same_step_ticks >= mine_step_budget) return true;
    // Check next few steps for unexpected solid obstruction when not scheduled to break
    size_t lim = std::min(path.size(), cur_idx + 4);
    for (size_t i = cur_idx; i < lim; i++) {
        const PathStep& st = path[i];
        if (st.move == MOVE_PARKOUR) continue;
        auto is_planned_break = [&](int bx, int by, int bz) {
            for (size_t j = cur_idx; j <= i; j++) {
                for (const auto& t : path[j].to_break) {
                    if (std::get<0>(t) == bx && std::get<1>(t) == by && std::get<2>(t) == bz) return true;
                }
            }
            return false;
        };
        if (!is_passable_state(bd, world.get(st.x, st.y, st.z), cfg.baritone_avoid_hazards) &&
            !is_planned_break(st.x, st.y, st.z)) return true;
        if (!is_passable_state(bd, world.get(st.x, st.y + 1, st.z), cfg.baritone_avoid_hazards) &&
            !is_planned_break(st.x, st.y + 1, st.z)) return true;
    }
    return false;
}

BotInput BaritonePathfinder::tick_execute(const Player& player, World& world, const BlockData& bd, const Settings& cfg,
                      bool has_placeable_block, int placeable_slot,
                      const std::function<int(const std::string&)>& best_tool_slot_fn,
                      const std::function<float(const std::string&)>& break_ticks_fn,
                      bool& out_arrived,
                      const std::vector<PathThreat>& threats) {
    BotInput bi;
    out_arrived = false;
    if (!running || paused) return bi;
    if (place_cooldown > 0) place_cooldown--;
    if (replan_cooldown > 0) replan_cooldown--;
    ticks_since_replan++;

    int px_b = (int)std::floor(player.x);
    int py_b = (int)std::floor(player.y + 0.15);
    if (player.in_water && is_water_state(bd, world.get(px_b, (int)std::floor(player.y), (int)std::floor(player.z)))) {
        py_b = (int)std::floor(player.y);
    }
    int pz_b = (int)std::floor(player.z);
    if (px_b != last_vis_x || pz_b != last_vis_z) {
        last_vis_x = px_b;
        last_vis_z = pz_b;
        recent_xz.push_back(pack_xz(px_b, pz_b));
        if (recent_xz.size() > 24) recent_xz.erase(recent_xz.begin());
    }
    bool on_climb = is_climbable_state(bd, world.get((int)std::floor(player.x),
                                                     (int)std::floor(player.y),
                                                     (int)std::floor(player.z)));

    // Check goal arrival (must actually be standing still on the target, not flying past it)
    bool goal_hit = false;
    if (goal_mode == GOAL_BLOCK) {
        if (std::hypot(player.x - (goal_x + 0.5), player.z - (goal_z + 0.5)) < 0.45 &&
            std::fabs(player.y - (double)goal_y) < 0.35 &&
            (player.on_ground || player.in_water || on_climb)) {
            goal_hit = true;
        }
    } else if (goal_mode == GOAL_XZ) {
        if (std::hypot(player.x - (goal_x + 0.5), player.z - (goal_z + 0.5)) < 0.50 &&
            (player.on_ground || player.in_water || on_climb)) {
            goal_hit = true;
        }
    }
    if (goal_hit) {
        out_arrived = true;
        clear_goal();
        return bi;
    }

    // Update smoothed ETA to destination
    {
        double rem_blocks = 0.0;
        if (!path.empty() && cur_idx < path.size()) {
            const PathStep& cs = path[cur_idx];
            rem_blocks += std::hypot((cs.x + 0.5) - player.x, (cs.z + 0.5) - player.z) +
                          std::fabs((double)cs.y - player.y) * 0.5;
            for (size_t i = cur_idx + 1; i < path.size(); i++) {
                double dx_p = (double)(path[i].x - path[i - 1].x);
                double dy_p = (double)(path[i].y - path[i - 1].y);
                double dz_p = (double)(path[i].z - path[i - 1].z);
                rem_blocks += std::hypot(dx_p, dz_p) + std::fabs(dy_p) * 0.5;
            }
            if (is_partial) {
                const PathStep& back = path.back();
                rem_blocks += std::hypot((double)goal_x + 0.5 - (back.x + 0.5),
                                         (double)goal_z + 0.5 - (back.z + 0.5));
                if (goal_mode == GOAL_BLOCK) {
                    rem_blocks += std::fabs((double)goal_y - (double)back.y) * 0.5;
                }
            }
        } else {
            rem_blocks = std::hypot((double)goal_x + 0.5 - player.x, (double)goal_z + 0.5 - player.z);
        }
        if (eta_prev_rem < 0.0) {
            eta_avg_speed = cfg.baritone_sprint ? (cfg.baritone_sprint_jump ? 5.6 : 5.0) : 4.1;
        } else {
            double inst = (eta_prev_rem - rem_blocks) / 0.05;
            double cl = std::clamp(inst, 0.8, 9.5);
            eta_avg_speed = eta_avg_speed * 0.97 + cl * 0.03;
        }
        eta_prev_rem = rem_blocks;
        eta_seconds = rem_blocks / std::max(0.8, eta_avg_speed);
    }
    const std::string eta_sfx = (eta_seconds >= 0.0) ? (std::string(" | ") + format_eta()) : std::string();

    // Proactive non-blocking Baritone background path splicing (keeps walking while extending segment!)
    if (!path.empty() && (is_partial || !goal_chunk_loaded) && cur_idx + 20 >= path.size() &&
        pk_phase == PK_NONE && !async_searching.load() && replan_cooldown == 0 && ticks_since_replan >= 20) {
        size_t anchor_idx = std::min(path.size() - 1, cur_idx + 12);
        while (anchor_idx > cur_idx &&
               (path[anchor_idx].move == MOVE_PARKOUR || !path[anchor_idx].to_break.empty() || path[anchor_idx].has_place)) {
            anchor_idx--;
        }
        ticks_since_replan = 0;
        start_async_plan(world, bd, path[anchor_idx].x, path[anchor_idx].y, path[anchor_idx].z,
                         cfg, has_placeable_block, break_ticks_fn, threats, false, true);
    }

    // Replan asynchronously on background thread so render FPS never drops
    bool urgent_replan = path.empty() || stuck_ticks >= 55 || same_step_ticks >= mine_step_budget;
    if ((stuck_ticks >= 55 || same_step_ticks >= mine_step_budget) && cur_idx > 0 && cur_idx < path.size()) {
        bad_landing.insert(edge_key(path[cur_idx - 1].x, path[cur_idx - 1].y, path[cur_idx - 1].z,
                                    path[cur_idx].x, path[cur_idx].y, path[cur_idx].z));
    }
    if (should_replan(world, bd, cfg)) {
        bool mid_air_hold = path.empty() && !player.on_ground && !player.in_water && !on_climb &&
                            std::fabs(player.vy) > 0.08 &&
                            !is_solid_ground_state(bd, world.get(px_b, py_b - 1, pz_b), cfg.baritone_avoid_hazards) &&
                            ticks_since_replan < 12;
        if (!async_searching.load() && replan_cooldown == 0 && !mid_air_hold) {
            ticks_since_replan = 0;
            start_async_plan(world, bd, px_b, py_b, pz_b, cfg, has_placeable_block, break_ticks_fn, threats, path.empty());
        }
        if (urgent_replan) {
            pk_phase = PK_NONE;
            pk_step_idx = -1;
            int ln = live_search_nodes.load();
            status_text = (ln > 0 ? (std::string(u8"正在搜索路线 (已探索 ") + std::to_string(ln) + u8" 节点)...")
                                  : std::string(u8"后台线程重新规划中...")) + eta_sfx;
            return bi;
        }
    }
    if (async_searching.load() && urgent_replan) {
        int ln = live_search_nodes.load();
        status_text = (ln > 0 ? (std::string(u8"正在搜索路线 (已探索 ") + std::to_string(ln) + u8" 节点)...")
                              : std::string(u8"后台线程重新规划中...")) + eta_sfx;
        return bi;
    }

    if (cur_idx >= path.size()) {
        if (is_partial) {
            ticks_since_replan = 999;
            return bi;
        }
        out_arrived = true;
        clear_goal();
        return bi;
    }

    // Multi-step lookahead fast-forward: prevents sprint-jump overshoot from backtracking
    if (!in_parkour() && cur_idx + 1 < path.size()) {
        const PathStep& cur0 = path[cur_idx];
        bool cur_blocked = !cur0.to_break.empty() || cur0.has_place ||
                           cur0.move == MOVE_PARKOUR || cur0.move == MOVE_PILLAR;
        if (!cur_blocked) {
            auto line_clear_to = [&](double tx, double tz, int ly) -> bool {
                double dx_l = tx - player.x, dz_l = tz - player.z;
                double dist_l = std::hypot(dx_l, dz_l);
                int steps_l = std::max(2, (int)std::ceil(dist_l / 0.35));
                for (int s = 0; s <= steps_l; s++) {
                    double t = (double)s / (double)steps_l;
                    double wx = player.x + dx_l * t;
                    double wz = player.z + dz_l * t;
                    int ix = (int)std::floor(wx), iz = (int)std::floor(wz);
                    if (!is_solid_ground_state(bd, world.get(ix, ly - 1, iz), cfg.baritone_avoid_hazards))
                        return false;
                    for (double hx : { -0.28, 0.28 }) {
                        for (double hz : { -0.28, 0.28 }) {
                            int px_i = (int)std::floor(wx + hx), pz_i = (int)std::floor(wz + hz);
                            if (!is_passable_state(bd, world.get(px_i, ly, pz_i), cfg.baritone_avoid_hazards) ||
                                !is_passable_state(bd, world.get(px_i, ly + 1, pz_i), cfg.baritone_avoid_hazards)) {
                                return false;
                            }
                        }
                    }
                }
                return true;
            };
            size_t best_k = cur_idx;
            size_t max_k = std::min(path.size() - 1, cur_idx + 5);
            for (size_t k = cur_idx + 1; k <= max_k; k++) {
                const PathStep& pk = path[k];
                if (!pk.to_break.empty() || pk.has_place || pk.move == MOVE_PARKOUR || pk.move == MOVE_PILLAR) break;
                if (player.y < (double)pk.y - 0.50 || player.y > (double)pk.y + 1.45) continue;
                double tx_k = pk.x + 0.5, tz_k = pk.z + 0.5;
                double d_pk = std::hypot(player.x - tx_k, player.z - tz_k);
                if (d_pk < 0.72 && line_clear_to(tx_k, tz_k, pk.y)) {
                    best_k = k;
                    continue;
                }
                if (pk.y == cur0.y) {
                    double sx = tx_k - (cur0.x + 0.5);
                    double sz = tz_k - (cur0.z + 0.5);
                    double slen = std::hypot(sx, sz);
                    if (slen > 0.2) {
                        double ux_s = sx / slen, uz_s = sz / slen;
                        double along = (player.x - (cur0.x + 0.5)) * ux_s + (player.z - (cur0.z + 0.5)) * uz_s;
                        double perp = std::fabs((player.x - (cur0.x + 0.5)) * (-uz_s) + (player.z - (cur0.z + 0.5)) * ux_s);
                        if (along > 0.25 && perp < 0.85 && along < slen + 0.85 &&
                            line_clear_to(tx_k, tz_k, pk.y)) {
                            best_k = k;
                        }
                    }
                }
            }
            if (best_k > cur_idx) {
                cur_idx = best_k;
            }
        }
    }

    // Advance step when close enough (except during active parkour/pillar/mining/placing)
    while (cur_idx < path.size()) {
        const PathStep& cur = path[cur_idx];
        bool has_unbroken = false;
        for (const auto& t : cur.to_break) {
            if (!is_passable_state(bd, world.get(std::get<0>(t), std::get<1>(t), std::get<2>(t)), cfg.baritone_avoid_hazards)) {
                has_unbroken = true; break;
            }
        }
        bool need_place = cur.has_place && !is_solid_ground_state(bd, world.get(cur.px, cur.py, cur.pz), cfg.baritone_avoid_hazards);
        if (has_unbroken || need_place) break;

        double dist_xz = std::hypot(player.x - (cur.x + 0.5), player.z - (cur.z + 0.5));
        double dy = std::fabs(player.y - (double)cur.y);
        bool is_final = (cur_idx + 1 == path.size());
        bool before_pk = (cur_idx + 1 < path.size() && path[cur_idx + 1].move == MOVE_PARKOUR);
        bool swim_step = (cur.move == MOVE_SWIM) ||
                         (player.in_water && is_water_state(bd, world.get(cur.x, cur.y, cur.z)));
        bool climb_step = is_climbable_state(bd, world.get(cur.x, cur.y, cur.z));
        bool flat_step = (cur.move == MOVE_TRAVERSE || cur.move == MOVE_DIAGONAL || swim_step);
        double tol = is_final ? (swim_step ? 0.40 : 0.35)
                              : ((cur.move == MOVE_PARKOUR || before_pk) ? 0.32 : (climb_step ? 0.48 : (swim_step ? 0.68 : (flat_step ? 0.62 : 0.48))));
        bool dy_ok = swim_step
                         ? (player.y >= (double)cur.y - 0.85 && player.y <= (double)cur.y + 1.15)
                         : (climb_step ? (std::fabs(player.y - (double)cur.y) <= 0.45) : (dy <= 0.65));
        if (!dy_ok && !is_final && flat_step && !player.on_ground &&
            player.y >= (double)cur.y - 0.35 && player.y <= (double)cur.y + 1.45) {
            dy_ok = true; // jumping over flat waypoint reaches +1.25 Y
        }
        bool bypassed_flat = false;
        if (!is_final && !before_pk && flat_step && cur_idx + 1 < path.size()) {
            double bypass_r = swim_step ? 1.15 : 1.85;
            double min_y_ok = swim_step ? ((double)cur.y - 0.85) : ((double)cur.y - 0.45);
            if (dist_xz <= bypass_r && player.y >= min_y_ok && player.y <= (double)cur.y + 1.45) {
                const PathStep& nxt = path[cur_idx + 1];
                bool can_bypass = (nxt.move == MOVE_TRAVERSE || nxt.move == MOVE_DIAGONAL ||
                                   nxt.move == MOVE_SWIM || nxt.move == MOVE_DESCEND || swim_step);
                if (nxt.move == MOVE_ASCEND && !swim_step) {
                    can_bypass = true;
                    if (px_b != nxt.x && pz_b != nxt.z) {
                        can_bypass = is_passable_state(bd, world.get(px_b, nxt.y, nxt.z), cfg.baritone_avoid_hazards) &&
                                     is_passable_state(bd, world.get(px_b, nxt.y + 1, nxt.z), cfg.baritone_avoid_hazards) &&
                                     is_passable_state(bd, world.get(nxt.x, nxt.y, pz_b), cfg.baritone_avoid_hazards) &&
                                     is_passable_state(bd, world.get(nxt.x, nxt.y + 1, pz_b), cfg.baritone_avoid_hazards);
                    }
                }
                if (can_bypass) {
                    double d_nxt = std::hypot(player.x - (nxt.x + 0.5), player.z - (nxt.z + 0.5));
                    double adv_margin = swim_step ? 0.08 : 0.05;
                    if (d_nxt + adv_margin < dist_xz) bypassed_flat = true;
                }
            }
        }
        if (cur.move == MOVE_PARKOUR && pk_phase == PK_AIR && !player.on_ground && !player.in_water) break;
        if ((dist_xz <= tol && dy_ok) || bypassed_flat) {
            if (cur.move == MOVE_PARKOUR) {
                if (!player.on_ground && !player.in_water) break;
                bool is_ledge = !is_solid_ground_state(bd, world.get(cur.x + 1, cur.y - 1, cur.z), cfg.baritone_avoid_hazards) ||
                                !is_solid_ground_state(bd, world.get(cur.x - 1, cur.y - 1, cur.z), cfg.baritone_avoid_hazards) ||
                                !is_solid_ground_state(bd, world.get(cur.x, cur.y - 1, cur.z + 1), cfg.baritone_avoid_hazards) ||
                                !is_solid_ground_state(bd, world.get(cur.x, cur.y - 1, cur.z - 1), cfg.baritone_avoid_hazards);
                if (is_ledge && std::hypot(player.vx, player.vz) > 0.035) {
                    bi.sneak = true;
                    status_text = u8"着陆稳住脚步...";
                    return bi;
                }
                if (pk_step_idx == (int)cur_idx) { pk_phase = PK_NONE; pk_step_idx = -1; }
            }
            cur_idx++;
        } else {
            break;
        }
    }

    if (cur_idx >= path.size()) {
        if (is_partial) { ticks_since_replan = 999; return bi; }
        out_arrived = true;
        clear_goal();
        return bi;
    }

    const PathStep& step = path[cur_idx];
    const PathStep& prev = (cur_idx > 0) ? path[cur_idx - 1] : step;

    // Track stuck progress & max time on one step
    double moved_h = std::hypot(player.x - last_prog_x, player.z - last_prog_z);
    bool vert_prog = (step.y != py_b) &&
                     (std::fabs(player.y - (double)step.y) < std::fabs(last_prog_y - (double)step.y) - 0.20);
    if (cur_idx != last_prog_idx) {
        stuck_ticks = 0;
        same_step_ticks = 0;
        mine_step_budget = 95;
        last_prog_idx = cur_idx;
        last_prog_x = player.x; last_prog_y = player.y; last_prog_z = player.z;
    } else {
        same_step_ticks++;
        if (moved_h > 0.25 || vert_prog) {
            stuck_ticks = 0;
            last_prog_x = player.x; last_prog_y = player.y; last_prog_z = player.z;
        } else {
            stuck_ticks++;
        }
    }

    auto steer_towards = [&](float des_yaw, float des_pitch, float max_step = 0.28f) {
        float dyaw = wrap_rad(des_yaw - player.yaw);
        // Human-like smooth angular easing: gentle turn on normal walk, snappier when close to target/mining
        float eased_y = (max_step > 1.0f) ? dyaw : (dyaw * 0.24f);
        if (std::fabs(eased_y) < 0.02f && std::fabs(dyaw) < 0.05f) eased_y = dyaw;
        eased_y = std::clamp(eased_y, -max_step, max_step);
        bi.target_yaw = player.yaw + eased_y;
        float dp = des_pitch - player.pitch;
        float eased_p = (max_step > 1.0f) ? dp : (dp * 0.22f);
        eased_p = std::clamp(eased_p, -0.35f, 0.35f);
        bi.target_pitch = std::clamp(player.pitch + eased_p, -1.55f, 1.55f);
        bi.set_look = true;
        return std::fabs(wrap_rad(des_yaw - bi.target_yaw));
    };

    auto aim_at_point = [&](double tx, double ty, double tz, float max_step = 0.28f) {
        float ex, ey, ez;
        player.get_eye_pos(ex, ey, ez);
        double dx = tx - ex, dy = ty - ey, dz = tz - ez;
        double h = std::hypot(dx, dz);
        float dyaw = (h > 1e-4) ? (float)std::atan2(-dx, -dz) : player.yaw;
        float dpitch = (float)std::atan2(dy, std::max(h, 1e-4));
        return steer_towards(dyaw, dpitch, max_step);
    };

    // Helper: yaw-independent velocity-damped 4-way centering onto (tx, tz) without spinning yaw
    auto center_4way_on = [&](double tx, double tz, bool allow_sneak) {
        double cdx = tx - player.x, cdz = tz - player.z;
        double wish_x = cdx * 0.90 - player.vx * 2.5;
        double wish_z = cdz * 0.90 - player.vz * 2.5;
        double sy_p = std::sin(player.yaw), cy_p = std::cos(player.yaw);
        double f_comp = wish_x * (-sy_p) + wish_z * (-cy_p);
        double r_comp = wish_x * cy_p + wish_z * (-sy_p);
        if (f_comp > 0.025) bi.fw = true; else if (f_comp < -0.025) bi.bk = true;
        if (r_comp > 0.025) bi.rt = true; else if (r_comp < -0.025) bi.lf = true;
        bi.sneak = allow_sneak;
        bi.sprint = false;
    };

    // 1. Mining blocks on current step before moving
    for (const auto& t : step.to_break) {
        int bx = std::get<0>(t), by = std::get<1>(t), bz = std::get<2>(t);
        uint16_t st = world.get(bx, by, bz);
        if (!is_passable_state(bd, st, cfg.baritone_avoid_hazards)) {
            std::string bn;
            if (const std::string* pbn = bd.name_of(st)) bn = *pbn;
            if (best_tool_slot_fn) {
                int ts = best_tool_slot_fn(bn);
                if (ts >= 0) bi.want_slot = ts;
            }
            bool digging_under = (step.move == MOVE_DOWNWARD && bx == step.x && bz == step.z && by < py_b) ||
                                 (bx == px_b && bz == pz_b && by == py_b - 1);
            if (digging_under) {
                double cdx = (bx + 0.5) - player.x, cdz = (bz + 0.5) - player.z;
                if (std::fabs(cdx) > 0.16 || std::fabs(cdz) > 0.16) {
                    // Hold yaw steady while centering over shaft so we never spin or catch an edge
                    steer_towards(player.yaw, -1.50f, 1.5f);
                    center_4way_on(bx + 0.5, bz + 0.5, true);
                    stuck_ticks = std::min(stuck_ticks, 15);
                    status_text = std::string(u8"对准脚下中心准备下挖 | 剩余 ") + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
                    return bi;
                }
                // Strictly centered: hold yaw steady, snap pitch straight down, mine continuously!
                steer_towards(player.yaw, -1.52f, 1.5f);
                bi.want_mine = true;
                bi.mine_bx = bx; bi.mine_by = by; bi.mine_bz = bz;
            } else {
                // Horizontal/angled block: only nudge closer if genuinely out of reach
                double bdist = std::hypot(bx + 0.5 - player.x, bz + 0.5 - player.z);
                if (bdist > 3.9 && same_step_ticks > 12) {
                    float yaw_n = (float)std::atan2(-((bx + 0.5) - player.x), -((bz + 0.5) - player.z));
                    steer_towards(yaw_n, player.pitch, 1.5f);
                    bi.fw = true;
                    bi.sneak = true;
                    stuck_ticks = std::min(stuck_ticks, 15);
                    status_text = std::string(u8"靠近目标方块挖掘 | 剩余 ") + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
                    return bi;
                }
                // Fast snap aim so err < 0.35f immediately on tick 1 without flickering or spinning
                float err = aim_at_point(bx + 0.5, by + 0.5, bz + 0.5, 1.5f);
                if (err < 0.35f) {
                    bi.want_mine = true;
                    bi.mine_bx = bx; bi.mine_by = by; bi.mine_bz = bz;
                }
            }
            stuck_ticks = std::min(stuck_ticks, 15); // mining takes time
            float exp_ticks = break_ticks_fn ? break_ticks_fn(bn) : 40.0f;
            if (player.in_water) exp_ticks *= 5.0f;
            mine_step_budget = std::max(95, (int)std::min(exp_ticks + 60.0f, 1200.0f));
            status_text = std::string(u8"正在挖掘方块 | 剩余 ") + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
            return bi;
        }
    }

    // 2. Block placing / bridging / pillaring if scheduled
    if (step.has_place && !is_solid_ground_state(bd, world.get(step.px, step.py, step.pz), cfg.baritone_avoid_hazards)) {
        if (!has_placeable_block || placeable_slot < 0) {
            ticks_since_replan = 999; // trigger replan without place
            return bi;
        }
        bi.want_slot = placeable_slot;
        if (step.move == MOVE_PILLAR) {
            double cx = step.x + 0.5, cz = step.z + 0.5;
            double d = std::hypot(cx - player.x, cz - player.z);
            float yaw_c = (d > 0.08) ? (float)std::atan2(-(cx - player.x), -(cz - player.z)) : player.yaw;
            steer_towards(yaw_c, -1.48f);
            if (d > 0.14) {
                bi.fw = true; bi.sneak = true;
            } else {
                bi.jump = true;
                if (player.y >= (double)step.py + 1.02 && place_cooldown == 0) {
                    bi.want_place = true;
                    bi.place_bx = step.px; bi.place_by = step.py; bi.place_bz = step.pz;
                    place_cooldown = 4;
                }
            }
            status_text = std::string(u8"正在垫方块向上 | 剩余 ") + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
            return bi;
        } else {
            // Bridge placement ahead: sneak up to edge of prev block and place at (px, py, pz)
            double dir_x = (double)(step.px - prev.x);
            double dir_z = (double)(step.pz - prev.z);
            double edge_x = prev.x + 0.5 + dir_x * 0.42;
            double edge_z = prev.z + 0.5 + dir_z * 0.42;
            float err = aim_at_point(step.px + 0.5 - dir_x * 0.45, step.py + 0.5, step.pz + 0.5 - dir_z * 0.45);
            bi.sneak = true;
            double dist_edge = std::hypot(edge_x - player.x, edge_z - player.z);
            if (dist_edge > 0.14) bi.fw = true;
            if (dist_edge < 0.55 && err < 0.55f && place_cooldown == 0) {
                bi.want_place = true;
                bi.place_bx = step.px; bi.place_by = step.py; bi.place_bz = step.pz;
                place_cooldown = 4;
            }
            status_text = std::string(u8"正在搭路前进 | 剩余 ") + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
            return bi;
        }
    }

    // 3. Parkour jump - unified corner-to-corner physics geometry + optional 1bm pre-hop
    bool fallthrough_walk = false;
    if (step.move == MOVE_PARKOUR) {
        bool new_pk_step = (pk_step_idx != (int)cur_idx);
        if (new_pk_step) {
            pk_step_idx = (int)cur_idx;
            pk_phase = PK_ALIGN;
            pk_run_ticks = 0;
            pk_align_ticks = 0;
            pk_pre_ticks = 0;
            pk_use_45 = false;
            pk_bk_stall = 0;
            pk_air_ticks = 0;
            pk_retries = 0;
            pk_hcoll_ticks = 0;
        }
        int pk_ox = step.x - prev.x;
        int pk_oz = step.z - prev.z;
        int jump_dy = step.y - prev.y;
        bool land_is_climb = is_climbable_state(bd, world.get(step.x, step.y, step.z));
        bool start_is_climb = is_climbable_state(bd, world.get(prev.x, prev.y, prev.z));

        ParkourGeom geom = compute_parkour_geom(pk_ox, pk_oz, land_is_climb && !is_solid_ground_state(bd, world.get(step.x, step.y - 1, step.z), cfg.baritone_avoid_hazards));
        double cx0 = start_is_climb ? (prev.x + 0.5) : (prev.x + geom.px);
        double cz0 = start_is_climb ? (prev.z + 0.5) : (prev.z + geom.pz);
        double ux = geom.ux, uz = geom.uz;
        double vlen = start_is_climb ? std::max(0.5, std::hypot((double)step.x + 0.5 - cx0, (double)step.z + 0.5 - cz0)) : geom.air_req;
        if (start_is_climb) {
            double dx_c = (double)step.x + 0.5 - cx0, dz_c = (double)step.z + 0.5 - cz0;
            double d_c = std::max(1e-6, std::hypot(dx_c, dz_c));
            ux = dx_c / d_c; uz = dz_c / d_c;
            vlen = d_c;
        }
        double tx_c = prev.x + geom.target_x;
        double tz_c = prev.z + geom.target_z;
        double prog = (player.x - cx0) * ux + (player.z - cz0) * uz;
        double lat_err = std::fabs((player.x - cx0) * (-uz) + (player.z - cz0) * ux);
        double hspd = player.vx * ux + player.vz * uz;

        const double sc = std::clamp(1.0 + 0.55 * ((double)cfg.baritone_speed_mul - 1.0), 1.0, 1.35);
        const bool b1 = cfg.baritone_jump_mul >= 1.15f;
        const bool b2 = cfg.baritone_jump_mul >= 1.45f;
        double plain_lim = (jump_dy >= 1) ? (b1 ? 1.15 : 0.55)
                         : (jump_dy == 0) ? (b1 ? 1.70 : 1.15)
                         : (jump_dy == -1) ? (b1 ? 2.10 : 1.50) : (b1 ? 2.40 : 1.80);
        plain_lim *= sc;
        double sp_lim = (jump_dy >= 1) ? (b2 ? 3.85 : (b1 ? 3.15 : 2.28))
                      : (jump_dy == 0) ? (b2 ? 4.15 : (b1 ? 3.65 : 3.24))
                      : (jump_dy == -1) ? (b2 ? 4.75 : (b1 ? 4.25 : 3.82)) : (b2 ? 5.15 : (b1 ? 4.65 : 4.10));
        sp_lim *= sc;

        bool need_sprint = cfg.baritone_sprint && (geom.air_req > plain_lim);
        bool need_1bm = need_sprint && !start_is_climb && (geom.air_req > sp_lim);
        double safe_back = start_is_climb ? 0.0 : geom.run_1x1;
        if (!start_is_climb) {
            for (double d = geom.run_1x1 + 0.30; d <= 2.50; d += 0.30) {
                double rx = cx0 - ux * d;
                double rz = cz0 - uz * d;
                int bx = (int)std::floor(rx);
                int bz = (int)std::floor(rz);
                if (!is_solid_ground_state(bd, world.get(bx, prev.y - 1, bz), cfg.baritone_avoid_hazards)) break;
                bool body_ok = true;
                for (double hx : { -0.26, 0.26 }) {
                    for (double hz : { -0.26, 0.26 }) {
                        int px_i = (int)std::floor(rx + hx);
                        int pz_i = (int)std::floor(rz + hz);
                        if (!is_passable_state(bd, world.get(px_i, prev.y, pz_i), cfg.baritone_avoid_hazards) ||
                            !is_passable_state(bd, world.get(px_i, prev.y + 1, pz_i), cfg.baritone_avoid_hazards)) {
                            body_ok = false;
                            break;
                        }
                    }
                    if (!body_ok) break;
                }
                if (!body_ok) break;
                safe_back = d;
            }
        }
        if (!need_sprint) safe_back = std::min(safe_back, 0.45);
        const bool tight_sprint = !need_1bm && need_sprint && !start_is_climb &&
                                  ((jump_dy >= 1 && geom.air_req > 2.20 * sc) ||
                                   (jump_dy == 0 && geom.air_req > 3.10 * sc) ||
                                   (jump_dy == -1 && geom.air_req > 3.70 * sc));
        double align_prog = -safe_back;
        if (need_1bm) {
            align_prog = -std::min(safe_back, 1.435);
        } else if (tight_sprint) {
            align_prog = (safe_back >= 1.36) ? -1.3552 : -std::min(safe_back, 1.0820);
        } else if (need_sprint) {
            align_prog = -std::min(safe_back, 1.35);
        }
        float dir_yaw = (float)std::atan2(-ux, -uz);

        // Fast-path direct run-and-jump for simple flat/down 1-2 block gaps (skip slow sneak PK_ALIGN!)
        if (new_pk_step && !start_is_climb && !need_1bm && !tight_sprint &&
            step.parkour_gap <= 2 && jump_dy <= 0 &&
            prog <= -0.08 && prog >= -1.75 && lat_err < 0.24) {
            pk_phase = PK_RUN_JUMP;
            pk_run_ticks = 0;
            pk_bk_stall = 0;
            pk_hcoll_ticks = 0;
        }

        // Already crossed past landing block onto target surface
        if (pk_phase == PK_ALIGN && prog > 0.35 && player.on_ground &&
            std::fabs(player.y - (double)step.y) < 0.65 &&
            std::hypot(tx_c - player.x, tz_c - player.z) < 2.0) {
            pk_phase = PK_NONE;
            pk_step_idx = (int)cur_idx;
            fallthrough_walk = true;
        }

        if (!fallthrough_walk) {
            if ((pk_phase == PK_ALIGN || pk_phase == PK_RUN_JUMP || pk_phase == PK_PREHOP) &&
                (player.in_water || player.y < (double)prev.y - 0.65 ||
                 std::fabs(player.y - (double)prev.y) > 1.35 ||
                 (pk_phase == PK_ALIGN && std::hypot(player.x - cx0, player.z - cz0) > 3.8))) {
                bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                pk_phase = PK_NONE; pk_step_idx = -1; pk_use_45 = false;
                ticks_since_replan = 999; stuck_ticks = 999;
                bi.sneak = false; bi.jump = player.in_water;
                return bi;
            }
            if (start_is_climb && pk_phase == PK_ALIGN) {
                pk_align_ticks++;
                bi.sneak = true;
                if (pk_align_ticks > 110 || (!on_climb && !player.on_ground && player.y < (double)prev.y - 1.0)) {
                    bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                    pk_phase = PK_NONE; pk_step_idx = -1;
                    ticks_since_replan = 999; stuck_ticks = 999;
                    return bi;
                }
                if (!on_climb) {
                    steer_towards((float)std::atan2(-(cx0 - player.x), -(cz0 - player.z)), -0.05f);
                    bi.fw = true;
                } else {
                    double d_center = std::hypot(cx0 - player.x, cz0 - player.z);
                    double hspd_tot = std::hypot(player.vx, player.vz);
                    if (player.y < (double)prev.y + 0.10) bi.jump = true;
                    float yaw_err = steer_towards(dir_yaw, -0.05f, 0.7f);
                    if (d_center > 0.12 || hspd_tot >= 0.015) {
                        double wish_x = (cx0 - player.x) * 0.85 - player.vx * 3.0;
                        double wish_z = (cz0 - player.z) * 0.85 - player.vz * 3.0;
                        double sy_p = std::sin(player.yaw), cy_p = std::cos(player.yaw);
                        double f_comp = wish_x * (-sy_p) + wish_z * (-cy_p);
                        double r_comp = wish_x * cy_p + wish_z * (-sy_p);
                        if (f_comp > 0.025) bi.fw = true; else if (f_comp < -0.025) bi.bk = true;
                        if (r_comp > 0.025) bi.rt = true; else if (r_comp < -0.025) bi.lf = true;
                    } else if (yaw_err < 0.08f && player.y >= (double)prev.y - 0.02) {
                        pk_phase = PK_RUN_JUMP;
                        pk_run_ticks = 0; pk_bk_stall = 0; bi.sneak = false;
                    }
                }
                status_text = std::string(u8"攀爬起跳准备...") + eta_sfx;
                return bi;
            }
            if (start_is_climb && pk_phase == PK_RUN_JUMP) {
                pk_run_ticks++;
                steer_towards(dir_yaw, -0.05f);
                if (!on_climb) {
                    pk_phase = PK_AIR; pk_air_ticks = 0;
                    bi.fw = true; bi.sprint = cfg.baritone_sprint;
                    status_text = std::string(u8"从藤蔓/梯子跃出...") + eta_sfx;
                    return bi;
                }
                bi.fw = true; bi.sprint = cfg.baritone_sprint; bi.jump = true;
                if (pk_run_ticks > 25) {
                    pk_retries++;
                    if (pk_retries >= 3) {
                        bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                        pk_phase = PK_NONE; pk_step_idx = -1;
                        ticks_since_replan = 999; stuck_ticks = 999;
                    } else {
                        pk_phase = PK_ALIGN; pk_align_ticks = 0; pk_bk_stall = 0; pk_run_ticks = 0;
                    }
                    return bi;
                }
                status_text = std::string(u8"从藤蔓/梯子跃出...") + eta_sfx;
                return bi;
            }
            if (pk_phase == PK_ALIGN) {
                pk_align_ticks++;
                bool precise = tight_sprint || need_1bm;
                // Avoid slow creeping far from the ledge on ordinary jumps
                bi.sneak = precise || (prog > -0.30) || (lat_err > 0.22);
                int max_align = need_1bm ? 36 : 26;
                if ((prog > 0.45 && !player.on_ground) || pk_align_ticks > max_align) {
                    bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                    pk_phase = PK_NONE; pk_step_idx = -1; pk_hcoll_ticks = 0;
                    ticks_since_replan = 999; stuck_ticks = 999;
                    return bi;
                }
                float yaw_err = steer_towards(dir_yaw, -0.05f, 1.5f);
                double lat_signed = (player.x - cx0) * (-uz) + (player.z - cz0) * ux;
                double lat_spd = player.vx * (-uz) + player.vz * ux;
                float req_yaw_err = precise ? 0.045f : 0.11f;
                if (yaw_err < req_yaw_err) {
                    // Fast launch shortcut for non-precise jumps once roughly positioned
                    if (!precise && prog <= align_prog + 0.22 && prog >= align_prog - 0.35 && lat_err < 0.15) {
                        pk_phase = PK_RUN_JUMP;
                        pk_run_ticks = 0; pk_use_45 = false; pk_bk_stall = 0; pk_hcoll_ticks = 0;
                        bi.sneak = false;
                        status_text = std::string(u8"跑酷起跳 (跨 ") + std::to_string(step.parkour_gap) +
                                      u8" 格) | 剩余 " + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
                        return bi;
                    }
                    double tol_lo = need_1bm ? 0.032 : (tight_sprint ? 0.026 : 0.22);
                    double tol_hi = need_1bm ? 0.032 : (tight_sprint ? 0.026 : 0.18);
                    double check_prog = prog + hspd * (precise ? 1.85 : 1.45);
                    bool in_win = (prog >= align_prog - tol_lo && prog <= align_prog + tol_hi);
                    bool coast_in_win = (check_prog >= align_prog - tol_lo && check_prog <= align_prog + tol_hi);
                    bool lat_blocked = (pk_align_ticks >= 12 && std::hypot(player.vx, player.vz) < 0.004);
                    double lat_tol = need_1bm ? 0.018 : (tight_sprint ? 0.035 : 0.13);
                    double check_lat = lat_signed + lat_spd * 1.25;
                    bool lat_in = (lat_err < lat_tol);
                    bool lat_coast = (std::fabs(check_lat) < lat_tol);
                    if (!lat_in && !lat_coast && !lat_blocked) {
                        if (check_lat > 0.0) bi.lf = true; else bi.rt = true;
                        bi.sneak = precise || (prog > -0.30); pk_bk_stall = 0;
                    } else if (!lat_in && lat_coast) {
                        bi.sneak = precise || (prog > -0.30); pk_bk_stall = 0;
                    } else if (lat_err >= (precise ? 0.12 : 0.18) && lat_blocked) {
                        bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                        pk_phase = PK_NONE; pk_step_idx = -1; pk_bk_stall = 0; pk_hcoll_ticks = 0;
                        ticks_since_replan = 999; stuck_ticks = 999;
                        return bi;
                    } else if (in_win || coast_in_win) {
                        bool settled = precise
                            ? (std::hypot(player.vx, player.vz) < 0.004 && (!need_1bm || (player.sneaking && player.jump_cooldown() == 0)))
                            : true;
                        if (!settled) {
                            bi.sneak = true;
                        } else if (need_1bm) {
                            pk_phase = PK_PREHOP;
                            pk_pre_ticks = 0;
                            pk_use_45 = false;
                            pk_bk_stall = 0;
                            bi.sneak = true; // preserve was_sneaking for pk_pre_ticks==1
                        } else {
                            pk_phase = PK_RUN_JUMP;
                            pk_run_ticks = 0; pk_use_45 = false; pk_bk_stall = 0; pk_hcoll_ticks = 0;
                            bi.sneak = false;
                        }
                    } else if (check_prog < align_prog - tol_lo) {
                        bi.fw = true; bi.sneak = precise || (prog > -0.30); pk_bk_stall = 0;
                    } else if (check_prog > align_prog + tol_hi) {
                        if (std::fabs(hspd) < 0.004 || player.h_collision) pk_bk_stall++; else pk_bk_stall = 0;
                        if (pk_bk_stall >= 5) {
                            if (!need_1bm && lat_err < 0.18) {
                                pk_phase = PK_RUN_JUMP;
                                pk_run_ticks = 0; pk_use_45 = false; pk_bk_stall = 0; pk_hcoll_ticks = 0;
                                bi.sneak = false;
                            } else {
                                bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                                pk_phase = PK_NONE; pk_step_idx = -1; pk_bk_stall = 0; pk_hcoll_ticks = 0;
                                ticks_since_replan = 999; stuck_ticks = 999;
                                return bi;
                            }
                        } else {
                            bi.bk = true; bi.sneak = precise || (prog > -0.30);
                        }
                    }
                }
                status_text = std::string(need_1bm ? u8"1bm 助跑蓄力对位 (跨 " : u8"跑酷助跑准备 (跨 ") +
                              std::to_string(step.parkour_gap) + u8" 格, " +
                              (need_sprint ? std::string(u8"疾跑") : std::string(u8"走路")) + u8"起跳) | 剩余 " +
                              std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
                return bi;
            }

            if (pk_phase == PK_PREHOP) {
                pk_pre_ticks++;
                if (pk_pre_ticks == 1) {
                    // Tick 0: walk-sneak hop (was_sneaking==true, sprint==false -> ~1.44 block pre-hop!)
                    steer_towards(dir_yaw, -0.05f, 1.5f);
                    bi.fw = true;
                    bi.jump = true;
                    bi.sneak = false;
                    bi.sprint = false;
                } else if (player.on_ground && pk_pre_ticks >= 6) {
                    // Hand off to PK_RUN_JUMP with pk_use_45 enabled so 2nd jump triggers cleanly at edge P
                    pk_use_45 = true;
                    pk_phase = PK_RUN_JUMP;
                    pk_run_ticks = 0;
                    steer_towards(dir_yaw, -0.05f, 1.5f);
                    bi.fw = true;
                    bi.sprint = true;
                    const double box_r = 0.295;
                    auto has_ground_near = [&](double px_t, double pz_t) -> bool {
                        int x0 = (int)std::floor(px_t - box_r), x1 = (int)std::floor(px_t + box_r);
                        int z0 = (int)std::floor(pz_t - box_r), z1 = (int)std::floor(pz_t + box_r);
                        for (int gx_i = x0; gx_i <= x1; gx_i++) {
                            for (int gz_i = z0; gz_i <= z1; gz_i++) {
                                if (is_solid_ground_state(bd, world.get(gx_i, prev.y - 1, gz_i), cfg.baritone_avoid_hazards))
                                    return true;
                            }
                        }
                        return false;
                    };
                    double accel_step = (double)player.move_speed * 1.3 * cfg.baritone_speed_mul * 0.98;
                    bool next_off_block = !has_ground_near(player.x + player.vx * 0.546 + ux * accel_step,
                                                           player.z + player.vz * 0.546 + uz * accel_step);
                    if ((prog >= -0.06 || next_off_block) && player.jump_cooldown() == 0) {
                        bi.jump = true;
                        pk_phase = PK_AIR;
                        pk_air_ticks = 0;
                    }
                } else if (pk_pre_ticks > 20) {
                    pk_retries++;
                    if (pk_retries >= 3) {
                        bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                        pk_phase = PK_NONE; pk_step_idx = -1;
                        ticks_since_replan = 999; stuck_ticks = 999;
                    } else {
                        pk_phase = PK_ALIGN; pk_align_ticks = 0; pk_pre_ticks = 0; pk_bk_stall = 0;
                        bi.sneak = true;
                    }
                } else {
                    // In air during pre-hop: 45-deg air strafe along dir_yaw
                    steer_towards(dir_yaw + 0.78539816f, -0.05f, 1.5f);
                    bi.fw = true;
                    bi.rt = true;
                    bi.sprint = true;
                }
                status_text = std::string(u8"1bm 蓄力连跳 (跨 ") + std::to_string(step.parkour_gap) +
                              u8" 格) | 剩余 " + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
                return bi;
            }

            if (pk_phase == PK_RUN_JUMP) {
                pk_run_ticks++;
                if (player.h_collision) pk_hcoll_ticks++; else pk_hcoll_ticks = 0;
                if (pk_hcoll_ticks >= 4) {
                    bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                    pk_phase = PK_NONE; pk_step_idx = -1; pk_hcoll_ticks = 0;
                    ticks_since_replan = 999; stuck_ticks = 999;
                    bi.fw = false; bi.sprint = false; bi.sneak = false;
                    return bi;
                }
                double lat_signed = (player.x - cx0) * (-uz) + (player.z - cz0) * ux;
                double lat_spd = player.vx * (-uz) + player.vz * ux;
                float run_corr = (float)std::clamp((lat_signed + lat_spd * 2.0) * 0.45, -0.14, 0.14);
                float run_yaw = (!need_1bm && !tight_sprint) ? (dir_yaw + run_corr) : dir_yaw;
                float yaw_err = steer_towards(run_yaw, -0.05f, 1.5f);
                double box_r = tight_sprint ? 0.295 : 0.280;
                auto has_ground_near = [&](double px_t, double pz_t) -> bool {
                    int x0 = (int)std::floor(px_t - box_r), x1 = (int)std::floor(px_t + box_r);
                    int z0 = (int)std::floor(pz_t - box_r), z1 = (int)std::floor(pz_t + box_r);
                    for (int gx_i = x0; gx_i <= x1; gx_i++) {
                        for (int gz_i = z0; gz_i <= z1; gz_i++) {
                            if (is_solid_ground_state(bd, world.get(gx_i, prev.y - 1, gz_i), cfg.baritone_avoid_hazards))
                                return true;
                        }
                    }
                    return false;
                };
                double accel_step = (double)player.move_speed * (need_sprint ? 1.3 : 1.0) * cfg.baritone_speed_mul * 0.98;
                bool next_off_block = player.on_ground &&
                    !has_ground_near(player.x + player.vx * 0.546 + ux * accel_step,
                                     player.z + player.vz * 0.546 + uz * accel_step);
                bool speed_ready = !need_sprint || (hspd >= (tight_sprint ? 0.135 : 0.095) && player.sprinting);
                // Because prog=0 IS the exact edge P, jump at prog >= -0.06 or right before leaving block
                bool at_edge = player.on_ground && (prog >= -0.06 || next_off_block);
                bool cd_ok = player.jump_cooldown() == 0;
                bool force_jump = (pk_retries >= 2) || (player.on_ground && prog >= 0.0);
                bool can_jump = cd_ok && yaw_err < 0.08f &&
                                (speed_ready || force_jump ||
                                 (next_off_block && (!need_sprint || (player.sprinting && hspd >= 0.085))));

                if (yaw_err < 0.12f) { bi.fw = true; bi.sprint = need_sprint; }
                if (at_edge && can_jump) {
                    bi.jump = true;
                    pk_phase = PK_AIR;
                    pk_air_ticks = 0;
                    pk_use_45 = need_1bm;
                } else if (!player.on_ground && prog > 0.05) {
                    pk_phase = PK_AIR;
                    pk_air_ticks = 0;
                } else if (at_edge) {
                    bi.fw = false; bi.sprint = false; bi.sneak = true;
                    if (cd_ok && pk_retries < 2) {
                        pk_retries++;
                        pk_phase = PK_ALIGN; pk_align_ticks = 0; pk_bk_stall = 0; pk_run_ticks = 0;
                        bi.bk = true;
                        return bi;
                    }
                } else if (pk_run_ticks > 28) {
                    pk_retries++;
                    if (pk_retries > 1) {
                        bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                        pk_phase = PK_NONE; pk_step_idx = -1; pk_hcoll_ticks = 0;
                        ticks_since_replan = 999; stuck_ticks = 999;
                    } else {
                        pk_phase = PK_ALIGN; pk_align_ticks = 0; pk_bk_stall = 0; pk_run_ticks = 0; pk_hcoll_ticks = 0;
                    }
                    bi.fw = false; bi.sprint = false; bi.bk = true; bi.sneak = true;
                    return bi;
                }
                status_text = std::string(u8"跑酷起跳 (跨 ") + std::to_string(step.parkour_gap) +
                              u8" 格) | 剩余 " + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
                if (at_edge && !cd_ok) status_text += u8" [等待跳跃冷却]";
                return bi;
            }

            // PK_AIR
            pk_air_ticks++;
            if (land_is_climb && on_climb &&
                (int)std::floor(player.x) == step.x &&
                (int)std::floor(player.z) == step.z &&
                player.y >= (double)step.y - 0.15 && player.y <= (double)step.y + 1.15) {
                pk_phase = PK_NONE;
                pk_step_idx = -1;
                pk_use_45 = false;
                bool next_up = (cur_idx + 1 < path.size() && path[cur_idx + 1].y > step.y);
                cur_idx++;
                bi.jump = next_up;
                bi.sneak = !next_up;
                status_text = u8"抓住梯子攀爬中...";
                return bi;
            }
            double dist_t = std::hypot(tx_c - player.x, tz_c - player.z);
            // 1x1 pillar landing: predict ballistic landing progress so we brake or coast onto center cleanly.
            bool far_solid = !land_is_climb &&
                             is_solid_ground_state(bd,
                                                   world.get(step.x + (int)std::llround(ux),
                                                             step.y - 1,
                                                             step.z + (int)std::llround(uz)),
                                                   cfg.baritone_avoid_hazards);
            double target_prog = (tx_c - cx0) * ux + (tz_c - cz0) * uz;
            if (land_is_climb) {
                steer_towards((float)std::atan2(-(tx_c - player.x), -(tz_c - player.z)), -0.10f);
                if (prog < vlen - 0.05) {
                    bi.fw = true;
                    bi.sprint = need_sprint && (prog < vlen - 0.55);
                } else if (prog > vlen + 0.15) {
                    bi.bk = true;
                }
                if (!player.on_ground && prog >= vlen - 0.90 && player.y <= (double)step.y + 1.15) {
                    bi.jump = true;
                }
            } else if (pk_use_45 && prog < vlen + 0.06) {
                // Maintain 45-deg air strafe aimed cleanly slightly inside landing edge Q (zeroes residual lateral error)
                double qx_w = prev.x + geom.qx, qz_w = prev.z + geom.qz;
                double aim_x = qx_w + (tx_c - qx_w) * 0.08;
                double aim_z = qz_w + (tz_c - qz_w) * 0.08;
                float air_yaw = (prog < vlen - 0.20)
                    ? (float)std::atan2(-(aim_x - player.x), -(aim_z - player.z))
                    : dir_yaw;
                steer_towards(air_yaw + 0.78539816f, -0.10f, 1.5f);
                bi.fw = true;
                bi.rt = true;
                bi.sprint = true;
            } else {
                auto sim_land_prog = [&](double key_dir, int& out_rem_ticks) -> double {
                    double sx = prog, sy = player.y, svh = hspd, svy = player.vy;
                    out_rem_ticks = 0;
                    for (int t = 0; t < 26; t++) {
                        if (svy <= 0.0 && sy < (double)step.y - 1e-6) break;
                        double acc = (key_dir > 0.0 ? (need_sprint ? 0.0255 : 0.0196)
                                     : (key_dir < 0.0 ? -0.0196 : 0.0)) * cfg.baritone_speed_mul;
                        svh += acc;
                        double ny = sy + svy;
                        double nx = sx + svh;
                        out_rem_ticks++;
                        if (svy < 0.0 && ny < (double)step.y) {
                            double frac = std::clamp((sy - (double)step.y) / (sy - ny), 0.0, 1.0);
                            sx += svh * frac;
                            break;
                        }
                        sx = nx; sy = ny;
                        svh *= 0.91; svy = (svy - 0.08) * 0.98;
                    }
                    out_rem_ticks = std::clamp(out_rem_ticks, 1, 20);
                    return sx;
                };
                int rem_t = 1;
                double coast_p = sim_land_prog(0.0, rem_t);
                double lat_signed = (player.x - cx0) * (-uz) + (player.z - cz0) * ux;
                double lat_spd = player.vx * (-uz) + player.vz * ux;
                double target_lat = (tx_c - cx0) * (-uz) + (tz_c - cz0) * ux;
                double lat_decay = (rem_t > 0) ? ((1.0 - std::pow(0.91, (double)rem_t)) / 0.09) : 0.0;
                double pred_lat_err = (lat_signed + lat_spd * lat_decay) - target_lat;

                if (far_solid) {
                    float air_yaw = dir_yaw + (float)std::clamp(pred_lat_err * 0.85, -0.40, 0.40);
                    steer_towards(air_yaw, -0.10f, 1.5f);
                    if (prog < target_prog) {
                        bi.fw = true;
                        bi.sprint = need_sprint && (prog < vlen - 0.45);
                    }
                } else {
                    double safe_coast_max = std::min(target_prog + 0.12, vlen + 0.50);
                    double safe_sprint_to = std::min(target_prog - 0.02, vlen + 0.30);
                    if (prog > target_prog + 0.18 || coast_p > target_prog + 0.25) {
                        bi.bk = true;
                    } else if (coast_p < safe_coast_max) {
                        bi.fw = true;
                        bi.sprint = need_sprint && (coast_p < safe_sprint_to);
                    }
                    if (bi.fw) {
                        float air_yaw = dir_yaw + (float)std::clamp(pred_lat_err * 0.90, -0.40, 0.40);
                        steer_towards(air_yaw, -0.10f, 1.5f);
                    } else {
                        steer_towards(dir_yaw, -0.10f, 1.5f);
                        if (std::fabs(pred_lat_err) > 0.055) {
                            if (pred_lat_err > 0.0) bi.lf = true;
                            else bi.rt = true;
                        }
                    }
                }
            }
            if (player.in_water) bi.jump = true;
            if (player.y < (double)step.y - 3.0) {
                bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                pk_phase = PK_NONE; pk_step_idx = -1; pk_use_45 = false;
                ticks_since_replan = 999; stuck_ticks = 999;
                return bi;
            }
            if (player.on_ground) {
                if (pk_air_ticks <= 2 && prog < vlen - 0.45) {
                    pk_phase = PK_ALIGN; pk_retries++; pk_align_ticks = 0; pk_bk_stall = 0; pk_use_45 = false;
                    bi.fw = false; bi.rt = false; bi.bk = true; bi.sneak = true;
                    return bi;
                }
                bool on_target_box = (std::fabs(player.x - ((double)step.x + 0.5)) <= 0.80 &&
                                      std::fabs(player.z - ((double)step.z + 0.5)) <= 0.80);
                bool same_level = std::fabs(player.y - (double)step.y) < 0.65 ||
                                  (land_is_climb && std::fabs(player.y - ((double)step.y + 1.0)) < 0.35);
                if (same_level && (prog > vlen - 0.12 || on_target_box)) {
                    bi.fw = false; bi.sprint = false; bi.bk = false; bi.rt = false; bi.lf = false;
                    if (!far_solid) {
                        bi.sneak = true;
                        if (std::hypot(player.vx, player.vz) > 0.035) {
                            status_text = u8"着陆稳住脚步...";
                            return bi;
                        }
                    }
                    if (dist_t < 0.55 || cur_idx + 1 < path.size()) {
                        pk_phase = PK_NONE; pk_step_idx = -1; pk_use_45 = false;
                        cur_idx++;
                    } else {
                        pk_phase = PK_NONE; pk_step_idx = (int)cur_idx; pk_use_45 = false;
                        fallthrough_walk = true;
                    }
                } else if (pk_air_ticks >= 2) {
                    bad_landing.insert(edge_key(prev.x, prev.y, prev.z, step.x, step.y, step.z));
                    pk_phase = PK_NONE; pk_step_idx = -1; pk_use_45 = false;
                    ticks_since_replan = 999; stuck_ticks = 999;
                }
            }
            if (!fallthrough_walk) {
                status_text = std::string(u8"跑酷飞跃中 (跨 ") + std::to_string(step.parkour_gap) +
                              u8" 格) | 剩余 " + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
                return bi;
            }
        }
    }

    // 4. Vertical shaft drop-in (never sneak on shaft edge, center cleanly without spinning yaw!)
    if (step.move == MOVE_DOWNWARD && player.y > (double)step.y + 0.18) {
        double cdx = (step.x + 0.5) - player.x, cdz = (step.z + 0.5) - player.z;
        bi.sneak = false;
        bi.sprint = false;
        steer_towards(player.yaw, -1.45f, 1.5f);
        if (std::fabs(cdx) > 0.14 || std::fabs(cdz) > 0.14) {
            center_4way_on(step.x + 0.5, step.z + 0.5, false);
        }
        status_text = std::string(u8"垂直下落至矿井 | 剩余 ") + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
        return bi;
    }

    // 4b. Normal Walk / Diagonal / Ascend / Descend / Surface Swim / Sprint-Jump (with Baritone lookahead smoothing)
    double target_x = step.x + 0.5;
    double target_z = step.z + 0.5;
    bool next_is_sprintable_ascend = false;
    bool next_is_sprintable_descend = false;
    bool next_parkour_gl = (cur_idx + 1 < path.size() && path[cur_idx + 1].move == MOVE_PARKOUR);
    if (!on_climb && !player.in_water && !fallthrough_walk && step.to_break.empty() && !step.has_place &&
        cur_idx + 1 < path.size() && !next_parkour_gl) {
        const PathStep& nxt = path[cur_idx + 1];
        if (nxt.to_break.empty() && !nxt.has_place) {
            // Baritone PathExecutor::sprintableAscend + skipNow
            if (step.move == MOVE_TRAVERSE && nxt.move == MOVE_ASCEND &&
                step.y + 1 == nxt.y &&
                (step.x - prev.x) == (nxt.x - step.x) &&
                (step.z - prev.z) == (nxt.z - step.z) &&
                is_passable_state(bd, world.get(px_b, py_b + 2, pz_b), cfg.baritone_avoid_hazards)) {
                next_is_sprintable_ascend = true;
                double d_step = std::hypot(target_x - player.x, target_z - player.z);
                double dir_ax = (double)(nxt.x - step.x), dir_az = (double)(nxt.z - step.z);
                double perp_e = std::fabs((player.x - target_x) * (-dir_az) + (player.z - target_z) * dir_ax);
                if (d_step < 0.55 && perp_e < 0.25 && player.on_ground && cfg.baritone_sprint) {
                    cur_idx++;
                    float j_yaw = (float)std::atan2(-((nxt.x + 0.5) - player.x), -((nxt.z + 0.5) - player.z));
                    steer_towards(j_yaw, 0.08f);
                    bi.fw = true;
                    bi.sprint = true;
                    bi.jump = true;
                    status_text = std::string(u8"疾跑连跳上阶 | 剩余 ") + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
                    return bi;
                }
            }
            // Baritone PathExecutor::canSprintFromDescendInto
            if (step.move == MOVE_DESCEND && (prev.y - step.y) == 1 &&
                (nxt.move == MOVE_TRAVERSE || nxt.move == MOVE_DIAGONAL) && nxt.y == step.y) {
                double d1x = (double)(step.x - prev.x), d1z = (double)(step.z - prev.z);
                double d2x = (double)(nxt.x - step.x), d2z = (double)(nxt.z - step.z);
                double l1 = std::hypot(d1x, d1z), l2 = std::hypot(d2x, d2z);
                if (l1 > 0.1 && l2 > 0.1 && ((d1x * d2x + d1z * d2z) / (l1 * l2)) > 0.5) {
                    next_is_sprintable_descend = true;
                }
            }
            // Multi-step smooth lookahead steering (up to 3 clear flat steps ahead -> natural human curves)
            if ((step.move == MOVE_TRAVERSE || step.move == MOVE_DIAGONAL) &&
                (nxt.move == MOVE_TRAVERSE || nxt.move == MOVE_DIAGONAL) &&
                nxt.y == step.y) {
                size_t look_end = std::min(path.size(), cur_idx + 4);
                double sum_x = target_x, sum_z = target_z;
                double w_sum = 1.0;
                for (size_t li = cur_idx + 1; li < look_end; li++) {
                    const PathStep& ls = path[li];
                    if ((ls.move != MOVE_TRAVERSE && ls.move != MOVE_DIAGONAL) ||
                        ls.y != step.y || !ls.to_break.empty() || ls.has_place) break;
                    double lx = ls.x + 0.5, lz = ls.z + 0.5;
                    // Quick line check at midpoint so we never clip a corner pillar
                    double mx = (player.x + lx) * 0.5, mz = (player.z + lz) * 0.5;
                    int imx = (int)std::floor(mx), imz = (int)std::floor(mz);
                    if (!is_solid_ground_state(bd, world.get(imx, step.y - 1, imz), cfg.baritone_avoid_hazards) ||
                        !is_passable_state(bd, world.get(imx, step.y, imz), cfg.baritone_avoid_hazards) ||
                        !is_passable_state(bd, world.get(imx, step.y + 1, imz), cfg.baritone_avoid_hazards)) break;
                    double wt = 0.55 / (double)(li - cur_idx);
                    sum_x += lx * wt;
                    sum_z += lz * wt;
                    w_sum += wt;
                }
                target_x = sum_x / w_sum;
                target_z = sum_z / w_sum;
            }
        }
    }
    float des_yaw = (float)std::atan2(-(target_x - player.x), -(target_z - player.z));
    float des_pitch = (step.y > py_b) ? 0.08f : ((step.y < py_b) ? -0.18f : -0.04f);
    float yaw_rem = steer_towards(des_yaw, des_pitch);

    if (on_climb) {
        bi.sprint = false;
        if (step.y > py_b) {
            if (step.x == px_b && step.z == pz_b) {
                double to_cx = target_x - player.x, to_cz = target_z - player.z;
                double dist_xz = std::hypot(to_cx, to_cz);
                if (dist_xz > 0.08 || std::hypot(player.vx, player.vz) > 0.025) {
                    double wish_x = to_cx * 0.85 - player.vx * 3.0;
                    double wish_z = to_cz * 0.85 - player.vz * 3.0;
                    double sy_p = std::sin(player.yaw), cy_p = std::cos(player.yaw);
                    double f_comp = wish_x * (-sy_p) + wish_z * (-cy_p);
                    double r_comp = wish_x * cy_p + wish_z * (-sy_p);
                    if (f_comp > 0.025) bi.fw = true; else if (f_comp < -0.025) bi.bk = true;
                    if (r_comp > 0.025) bi.rt = true; else if (r_comp < -0.025) bi.lf = true;
                }
                bi.jump = true;
            } else {
                if (yaw_rem < 0.85f) bi.fw = true;
                if (player.y < (double)step.y - 0.25 || std::hypot(target_x - player.x, target_z - player.z) < 1.15) {
                    bi.jump = true;
                } else {
                    bi.sneak = true;
                }
            }
        } else if (step.y < py_b) {
            double dist_xz = std::hypot(target_x - player.x, target_z - player.z);
            if (yaw_rem < 0.85f && dist_xz > 0.18) bi.fw = true;
        } else {
            if (yaw_rem < 0.85f) bi.fw = true;
        }
    } else {
        if (yaw_rem < 0.85f) {
            bi.fw = true;
            bool next_parkour = (cur_idx + 1 < path.size() && path[cur_idx + 1].move == MOVE_PARKOUR);
            bi.sprint = !fallthrough_walk && cfg.baritone_sprint && !next_parkour && yaw_rem < 0.35f && !player.in_water &&
                        (step.move == MOVE_TRAVERSE || step.move == MOVE_DIAGONAL ||
                         next_is_sprintable_ascend || next_is_sprintable_descend);
        }
        if (fallthrough_walk) {
            bi.sneak = true;
            bi.sprint = false;
        }
        if (step.move == MOVE_ASCEND && (player.on_ground || player.in_water)) {
            double dist_step = std::hypot(target_x - player.x, target_z - player.z);
            if (player.in_water || dist_step < 1.35 || player.h_collision) {
                bi.jump = true;
            }
        } else if (step.move == MOVE_SWIM || player.in_water) {
            bool head_in_water = is_water_state(bd, world.get(px_b, (int)std::floor(player.y + player.eye_height), pz_b));
            bool ceil_solid = !is_passable_state(bd, world.get(px_b, (int)std::floor(player.y + player.height + 0.2), pz_b), cfg.baritone_avoid_hazards);
            if (step.y < py_b) {
                bi.jump = false;
            } else if (step.y > py_b) {
                bi.jump = true;
            } else {
                bi.jump = (!ceil_solid && head_in_water) || (player.y < (double)step.y + 0.10);
            }
        } else if (cfg.baritone_sprint && cfg.baritone_sprint_jump && player.on_ground && !player.in_lava &&
                   player.sprinting && yaw_rem < 0.20f && cur_idx + 4 < path.size()) {
            const PathStep& n1 = path[cur_idx + 1];
            const PathStep& n2 = path[cur_idx + 2];
            const PathStep& n3 = path[cur_idx + 3];
            double d1x = (step.x + 0.5) - player.x, d1z = (step.z + 0.5) - player.z;
            double d2x = (double)(n3.x - step.x), d2z = (double)(n3.z - step.z);
            double l1 = std::hypot(d1x, d1z), l2 = std::hypot(d2x, d2z);
            bool straight_ahead = (l1 > 0.1 && l2 > 0.5 && ((d1x * d2x + d1z * d2z) / (l1 * l2)) >= 0.92);
            auto is_flat_walk_step = [&](const PathStep& ps) {
                return (ps.move == MOVE_TRAVERSE || ps.move == MOVE_DIAGONAL) &&
                       ps.y == step.y && ps.to_break.empty() && !ps.has_place &&
                       is_solid_ground_state(bd, world.get(ps.x, ps.y - 1, ps.z), cfg.baritone_avoid_hazards) &&
                       is_passable_state(bd, world.get(ps.x, ps.y + 2, ps.z), cfg.baritone_avoid_hazards);
            };
            if (straight_ahead && step.y == py_b &&
                is_flat_walk_step(step) && is_flat_walk_step(n1) &&
                is_flat_walk_step(n2) && is_flat_walk_step(n3) &&
                is_passable_state(bd, world.get(px_b, py_b + 2, pz_b), cfg.baritone_avoid_hazards) &&
                is_passable_state(bd, world.get(step.x, step.y + 2, step.z), cfg.baritone_avoid_hazards) &&
                is_passable_state(bd, world.get(px_b, py_b + 3, pz_b), cfg.baritone_avoid_hazards)) {
                bi.jump = true;
            }
        }
    }

    if (is_partial) {
        int rem_d = (int)std::round(std::hypot((double)goal_x + 0.5 - player.x, (double)goal_z + 0.5 - player.z));
        status_text = (goal_chunk_loaded ? std::string(u8"长距离分段寻路 | 距目标 ")
                                         : std::string(u8"超视距赶路 | 距目标 ")) +
                      std::to_string(rem_d) + u8" 格" + eta_sfx;
    } else {
        const char* act = on_climb ? u8"攀爬梯子"
                        : ((step.move == MOVE_ASCEND) ? u8"跳跃攀爬"
                        : ((step.move == MOVE_DESCEND) ? u8"安全下坡"
                        : ((step.move == MOVE_SWIM) ? u8"水面游泳"
                        : (bi.jump ? u8"疾跑跳赶路" : u8"自动寻路中"))));
        status_text = std::string(act) + u8" | 剩余 " + std::to_string(path.size() - cur_idx) + u8" 步" + eta_sfx;
    }
    return bi;
}
