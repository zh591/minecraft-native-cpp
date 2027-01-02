#include "app_state.hpp"
#include "items_and_combat.hpp"
#include "ime_and_mining.hpp"
#include "automation_bridge.hpp"
#include "menu_ui.hpp"
#include "input_wndproc.hpp"
#include "game_tick.hpp"
#include "world_render.hpp"
#include "hud_and_inventory.hpp"

void render_world_3d(GameLoopState& gs, const Mat4& proj, const Mat4& view,
                            float ex, float ey, float ez, float cam_yaw, float cam_pitch,
                            float eff_fov, float aspect, bool underwater, int64_t cur_day_time,
                            bool eff_bright, const DayNightParams& dn, bool render_world,
                            double dt, RaycastResult& hit) {
        if (render_world) {
            g_mesher.sync_biomes_from_client(g_client);
            g_mesher.tick_animations(dt, g_settings.anim_textures);

        // Frustum culling extraction (Sodium-style AABB culling)
        Frustum frustum;
        frustum.extract(proj * view);

        auto render_start = std::chrono::high_resolution_clock::now();
        int frame_dc = 0;
        int frame_tris = 0;

        // 1a. Render solid opaque chunk terrain FIRST with ZERO-discard shader (restores Adreno Early-Z / LRZ!)
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDisable(GL_BLEND);
        int max_dist = g_settings.render_distance;
        int max_dist_sq = max_dist * max_dist;
        int dim_kind = g_client.dimension_kind.load();
        g_mesher.setup_render_solid(proj, view, max_dist * 16.0f, underwater,
                                    cur_day_time, g_settings.shadows, eff_bright, dim_kind);

        static std::vector<std::shared_ptr<Chunk>> render_chunks;
        render_chunks.clear();
        int player_cx = (int)std::floor(ex / 16.0);
        int player_cz = (int)std::floor(ez / 16.0);
        {
            std::shared_lock<std::shared_mutex> l(g_world.mtx);
            for (auto& kv : g_world.chunks) {
                int dcx = kv.second->cx - player_cx;
                int dcz = kv.second->cz - player_cz;
                if (dcx * dcx + dcz * dcz <= max_dist_sq) {
                    render_chunks.push_back(kv.second);
                }
            }
        }

        // Sort once nearest-to-farthest for opaque Early-Z rejection; iterate in reverse for translucent back-to-front blending
        std::sort(render_chunks.begin(), render_chunks.end(), [&](const std::shared_ptr<Chunk>& a, const std::shared_ptr<Chunk>& b) {
            float dax = (a->cx * 16.0f + 8.0f) - ex;
            float daz = (a->cz * 16.0f + 8.0f) - ez;
            float dbx = (b->cx * 16.0f + 8.0f) - ex;
            float dbz = (b->cz * 16.0f + 8.0f) - ez;
            return (dax * dax + daz * daz) < (dbx * dbx + dbz * dbz);
        });

        // Solid pass (no discard, per-section VAOs, bitmask skip)
        for (auto& c : render_chunks) {
            if (c->maskOpaque == 0) continue;
            float minX = (float)(c->cx * 16);
            float maxX = minX + 16.0f;
            float minZ = (float)(c->cz * 16);
            float maxZ = minZ + 16.0f;
            float chunkMinY = (float)c->minY;
            float chunkMaxY = (float)(c->minY + c->nsec * 16);
            if (!frustum.is_box_visible(minX, chunkMinY, minZ, maxX, chunkMaxY, maxZ)) continue;

            uint32_t m = c->maskOpaque;
            for (int s = 0; s < c->nsec && m; s++, m >>= 1) {
                if (!(m & 1u)) continue;
                int cnt = c->cntOpaque[s];
                if (cnt > 0) {
                    float sMinY = (float)(c->minY + s * 16);
                    if (frustum.is_box_visible(minX, sMinY, minZ, maxX, sMinY + 16.0f, maxZ)) {
                        ChunkMesher::render_vao(c->vaoOpaque[s], cnt);
                        frame_dc++;
                        frame_tris += cnt / 3;
                    }
                }
            }
        }

        // 1b. Cutout pass (alpha-tested leaves / grass / flowers / fences)
        g_mesher.setup_render(proj, view, max_dist * 16.0f, underwater,
                              cur_day_time, g_settings.shadows, eff_bright, dim_kind);
        for (auto& c : render_chunks) {
            if (c->maskCutout == 0) continue;
            float minX = (float)(c->cx * 16);
            float maxX = minX + 16.0f;
            float minZ = (float)(c->cz * 16);
            float maxZ = minZ + 16.0f;
            float chunkMinY = (float)c->minY;
            float chunkMaxY = (float)(c->minY + c->nsec * 16);
            if (!frustum.is_box_visible(minX, chunkMinY, minZ, maxX, chunkMaxY, maxZ)) continue;

            uint32_t m = c->maskCutout;
            for (int s = 0; s < c->nsec && m; s++, m >>= 1) {
                if (!(m & 1u)) continue;
                int cnt = c->cntCutout[s];
                if (cnt > 0) {
                    float sMinY = (float)(c->minY + s * 16);
                    if (frustum.is_box_visible(minX, sMinY, minZ, maxX, sMinY + 16.0f, maxZ)) {
                        ChunkMesher::render_vao(c->vaoCutout[s], cnt);
                        frame_dc++;
                        frame_tris += cnt / 3;
                    }
                }
            }
        }
        g_mesher.finish_render();

        auto ter_end = std::chrono::high_resolution_clock::now();
        float cur_ter_ms = std::chrono::duration<float, std::milli>(ter_end - render_start).count();
        gs.ms_terrain = gs.ms_terrain * 0.90f + cur_ter_ms * 0.10f;

        // 2. Render Sky dome AFTER opaque terrain (Early-Z skips occluded sky pixels!), then 3D Vanilla clouds
        g_mesher.render_sky(cam_yaw, cam_pitch, eff_fov, aspect, underwater,
                            cur_day_time, g_settings.show_sun_moon, eff_bright, dim_kind);
        g_mesher.render_clouds(proj, view, ex, ey, ez, cur_day_time, eff_bright, dim_kind);
        auto sky_end = std::chrono::high_resolution_clock::now();
        float cur_sky_ms = std::chrono::duration<float, std::milli>(sky_end - ter_end).count();
        gs.ms_sky_cloud = gs.ms_sky_cloud * 0.90f + cur_sky_ms * 0.10f;

        // 2a. Render opaque 3D Entities (mobs, players, dropped items) BEFORE translucent water/ice/glass
        //     so underwater mobs/items are properly tinted and depth-occluded by the water surface!
        g_skin_mgr.poll_uploads();
        Entity self_ent;
        const Entity* self_ent_ptr = nullptr;
        if ((g_freecam.active || g_camera_mode != 0) && render_world) {
            self_ent.id = -999;
            self_ent.type = 156;
            self_ent.is_player = true;
            self_ent.name = g_target_user;
            self_ent.render_x = g_player.x;
            self_ent.render_y = g_player.y;
            self_ent.render_z = g_player.z;
            self_ent.render_inited = true;
            float vyaw = 180.0f - g_player.yaw * (180.0f / PI_F);
            float vpitch = -g_player.pitch * (180.0f / PI_F);
            self_ent.render_yaw = vyaw;
            self_ent.render_head_yaw = vyaw;
            self_ent.body_yaw = vyaw;
            self_ent.render_pitch = vpitch;
            self_ent.render_limb_swing = g_walk_dist;
            self_ent.render_limb_swing_amount = g_walk_bob;
            {
                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                int hslot = 36 + g_player.selected_slot;
                if (hslot >= 0 && hslot < (int)g_client.player_slots.size()) {
                    self_ent.main_hand = g_client.player_slots[hslot];
                }
                self_ent.off_hand = g_client.player_slots[45];
                self_ent.armor[0] = g_client.player_slots[8];
                self_ent.armor[1] = g_client.player_slots[7];
                self_ent.armor[2] = g_client.player_slots[6];
                self_ent.armor[3] = g_client.player_slots[5];
            }
            g_client.get_player_skin_by_name(g_target_user, self_ent.skin_url, self_ent.is_slim);
            self_ent_ptr = &self_ent;
        }
        {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            for (auto& kv : g_client.entities) {
                Entity& e = kv.second;
                if (e.death_time > 0.85f && !e.death_fx_spawned) {
                    e.death_fx_spawned = true;
                    float dx = (float)(e.render_inited ? e.render_x : e.x);
                    float dy = (float)(e.render_inited ? e.render_y : e.y);
                    float dz = (float)(e.render_inited ? e.render_z : e.z);
                    g_particles.spawn_death_smoke(dx, dy, dz, e.width, e.height);
                }
            }
        }
        auto ent_t0 = std::chrono::high_resolution_clock::now();
        g_entity_renderer.render_entities(proj, view, g_client, g_client.entityId.load(), g_ui, g_win_w, g_win_h,
                                          ex, ey, ez, g_mesher.terrain_tex, g_item_uv, g_blockdata,
                                          g_item_to_state, g_item_names, &g_skin_mgr, self_ent_ptr,
                                          &g_world, &dn, g_settings.shadows, &frustum);
        float cur_ent_ms = std::chrono::duration<float, std::milli>(std::chrono::high_resolution_clock::now() - ent_t0).count();
        gs.ms_ent = gs.ms_ent * 0.90f + cur_ent_ms * 0.10f;

        // 2b. Translucent terrain pass (water / ice / stained glass) drawn AFTER entities so water tints underwater entities
        g_mesher.setup_render(proj, view, max_dist * 16.0f, underwater,
                              cur_day_time, g_settings.shadows, eff_bright, dim_kind);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        g_mesher.set_alpha_cutoff(0.05f);
        for (auto it = render_chunks.rbegin(); it != render_chunks.rend(); ++it) {
            auto& c = *it;
            if (c->maskTrans == 0) continue;
            float minX = (float)(c->cx * 16);
            float maxX = minX + 16.0f;
            float minZ = (float)(c->cz * 16);
            float maxZ = minZ + 16.0f;
            float chunkMinY = (float)c->minY;
            float chunkMaxY = (float)(c->minY + c->nsec * 16);

            if (!frustum.is_box_visible(minX, chunkMinY, minZ, maxX, chunkMaxY, maxZ)) continue;

            uint32_t m = c->maskTrans;
            for (int s = 0; s < c->nsec && m; s++, m >>= 1) {
                if (!(m & 1u)) continue;
                int cnt = c->cntTrans[s];
                if (cnt > 0) {
                    float sMinY = (float)(c->minY + s * 16);
                    if (frustum.is_box_visible(minX, sMinY, minZ, maxX, sMinY + 16.0f, maxZ)) {
                        ChunkMesher::render_vao(c->vaoTrans[s], cnt);
                        frame_dc++;
                        frame_tris += cnt / 3;
                    }
                }
            }
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        g_mesher.finish_render();
        gs.frame_terrain_dc = frame_dc;
        gs.frame_terrain_tris = frame_tris;

        // 2b. Render 3D Sign text overlays (after translucent terrain so waterlogged signs stay crisp)
        g_sign_renderer.render_signs(proj, view, g_world, g_blockdata, g_ui, ex, ey, ez);

        auto render_end = std::chrono::high_resolution_clock::now();
        float cur_render_ms = std::chrono::duration<float, std::milli>(render_end - render_start).count();
        gs.avg_render_ms = gs.avg_render_ms * 0.95f + cur_render_ms * 0.05f;

        // 3. Render selection box outline, Baritone 3D path/markers, & block breaking crack overlays
        if (g_freecam.active) {
            if (g_freecam.hover_hit.hit) {
                g_sel_renderer.render_colored_box(proj, view, g_freecam.hover_hit.bx, g_freecam.hover_hit.by, g_freecam.hover_hit.bz,
                                                  0.20f, 0.92f, 1.0f, 0.95f, 0.012f, 3.5f);
            }
        } else {
            hit = g_player.raycast(g_world, g_blockdata, current_block_reach());
            if (hit.hit) {
                g_sel_renderer.render(proj, view, hit.bx, hit.by, hit.bz, g_blockdata.model_of(hit.state));
            }
        }

        if (g_settings.baritone_render_path && g_baritone.has_path()) {
            static std::vector<float> path_verts;
            static std::vector<float> pk_verts;
            path_verts.clear();
            pk_verts.clear();
            path_verts.reserve(g_baritone.path.size() * 3 + 3);
            path_verts.push_back((float)g_player.x);
            path_verts.push_back((float)g_player.y + 0.15f);
            path_verts.push_back((float)g_player.z);
            for (size_t i = g_baritone.cur_idx; i < g_baritone.path.size(); i++) {
                const auto& st = g_baritone.path[i];
                path_verts.push_back((float)st.x + 0.5f);
                path_verts.push_back((float)st.y + 0.15f);
                path_verts.push_back((float)st.z + 0.5f);
                if (st.move == BaritonePathfinder::MOVE_PARKOUR && i > 0) {
                    const auto& pr = g_baritone.path[i - 1];
                    float x0 = (float)pr.x + 0.5f, y0 = (float)pr.y + 0.25f, z0 = (float)pr.z + 0.5f;
                    float x1 = (float)st.x + 0.5f, y1 = (float)st.y + 0.25f, z1 = (float)st.z + 0.5f;
                    float mx0 = x0 + (x1 - x0) * 0.5f, my0 = std::max(y0, y1) + 1.05f, mz0 = z0 + (z1 - z0) * 0.5f;
                    pk_verts.push_back(x0); pk_verts.push_back(y0); pk_verts.push_back(z0);
                    pk_verts.push_back(mx0); pk_verts.push_back(my0); pk_verts.push_back(mz0);
                    pk_verts.push_back(mx0); pk_verts.push_back(my0); pk_verts.push_back(mz0);
                    pk_verts.push_back(x1); pk_verts.push_back(y1); pk_verts.push_back(z1);
                }
                if (i < g_baritone.cur_idx + 8) {
                    for (const auto& tb : st.to_break) {
                        g_sel_renderer.render_colored_box(proj, view, std::get<0>(tb), std::get<1>(tb), std::get<2>(tb),
                                                          1.0f, 0.25f, 0.22f, 0.90f, 0.01f, 3.0f);
                    }
                }
            }
            if (path_verts.size() >= 6) {
                g_sel_renderer.render_path_lines(proj, view, path_verts, 0.15f, 0.95f, 1.0f, 0.95f, 3.5f);
            }
            if (pk_verts.size() >= 6) {
                g_sel_renderer.render_line_segments(proj, view, pk_verts, 1.0f, 0.82f, 0.15f, 0.98f, 4.5f);
            }
            const auto& last_st = g_baritone.path.back();
            int gbx = (g_baritone.goal_mode == BaritonePathfinder::GOAL_BLOCK) ? g_baritone.goal_x : last_st.x;
            int gby = (g_baritone.goal_mode == BaritonePathfinder::GOAL_BLOCK) ? (g_baritone.goal_y - 1) : (last_st.y - 1);
            int gbz = (g_baritone.goal_mode == BaritonePathfinder::GOAL_BLOCK) ? g_baritone.goal_z : last_st.z;
            g_sel_renderer.render_colored_box(proj, view, gbx, gby, gbz, 0.18f, 1.0f, 0.35f, 0.95f, 0.015f, 3.5f);
        }
        if (g_settings.baritone_render_path && g_baritone.is_running() && g_baritone.is_searching()) {
            std::vector<std::tuple<int, int, int>> live_pts;
            g_baritone.copy_live_search_path(live_pts);
            if (live_pts.size() >= 2) {
                std::vector<float> live_verts;
                live_verts.reserve(live_pts.size() * 3);
                for (const auto& pt : live_pts) {
                    live_verts.push_back((float)std::get<0>(pt) + 0.5f);
                    live_verts.push_back((float)std::get<1>(pt) + 0.22f);
                    live_verts.push_back((float)std::get<2>(pt) + 0.5f);
                }
                g_sel_renderer.render_path_lines(proj, view, live_verts, 1.0f, 0.35f, 0.92f, 0.92f, 3.2f);
                const auto& tip = live_pts.back();
                g_sel_renderer.render_colored_box(proj, view, std::get<0>(tip), std::get<1>(tip) - 1, std::get<2>(tip),
                                                  1.0f, 0.35f, 0.92f, 0.85f, 0.015f, 2.5f);
            }
        }
        if (g_mining.active && g_mining.progress > 0.0f) {
            int stage = std::clamp((int)(g_mining.progress * 10.0f), 0, 9);
            uint16_t st = g_world.get(g_mining.bx, g_mining.by, g_mining.bz);
            g_break_renderer.render_stage(proj, view, g_mining.bx, g_mining.by, g_mining.bz, g_blockdata.model_of(st), stage);
        }
        {
            static std::vector<BlockBreakStage> server_breaks;
            server_breaks.clear();
            {
                std::shared_lock<std::shared_mutex> l(g_world.mtx);
                server_breaks.reserve(g_world.block_breaks.size());
                for (const auto& kv : g_world.block_breaks) {
                    if (kv.first == g_client.entityId.load()) continue;
                    server_breaks.push_back(kv.second);
                }
            }
            for (const auto& brk : server_breaks) {
                uint16_t st = g_world.get(brk.x, brk.y, brk.z);
                if (st != 0) {
                    g_break_renderer.render_stage(proj, view, brk.x, brk.y, brk.z, g_blockdata.model_of(st), brk.stage);
                }
            }
        }

        // 3b. Particles: block-break crumbs, bone meal sparkles, eating crumbs, ambient flames & falling leaves
        {
            std::vector<NetClient::BreakFx> fx;
            std::vector<NetClient::LevelFx> lfx;
            {
                std::lock_guard<std::mutex> l(g_client.fxMtx);
                fx.swap(g_client.breakFx);
                lfx.swap(g_client.levelFx);
            }
            for (const auto& f : fx) {
                double dx = f.x + 0.5 - ex, dy = f.y + 0.5 - ey, dz = f.z + 0.5 - ez;
                if (dx * dx + dy * dy + dz * dz > 40.0 * 40.0) continue;
                g_particles.spawn_block_break(f.x, f.y, f.z, f.st, g_blockdata);
            }
            for (const auto& lf : lfx) {
                double dx = lf.x + 0.5 - ex, dy = lf.y + 0.5 - ey, dz = lf.z + 0.5 - ez;
                if (dx * dx + dy * dy + dz * dz > 48.0 * 48.0) continue;
                if (lf.event_id == 1505 || lf.event_id == 2005) {
                    g_particles.spawn_bonemeal_sparkles(lf.x, lf.y, lf.z, (lf.data > 0) ? lf.data : 14);
                }
            }
            g_particles.update_eating(g_is_eating && !g_freecam.active, g_eat_timer, g_eat_item_id,
                                      ex, ey, ez, view, g_item_uv);
            static float s_mine_fx_acc = 0.0f;
            if (g_mining.active) {
                s_mine_fx_acc += (float)dt;
                if (s_mine_fx_acc >= 0.08f) {
                    s_mine_fx_acc = 0.0f;
                    uint16_t mst = g_world.get(g_mining.bx, g_mining.by, g_mining.bz);
                    g_particles.spawn_hit_crumb(g_mining.bx, g_mining.by, g_mining.bz, g_mining.face, mst, g_blockdata);
                }
            } else s_mine_fx_acc = 0.0f;
            static float s_amb_fx_acc = 0.0f;
            s_amb_fx_acc += (float)dt;
#ifdef __ANDROID__
            const float kAmbInterval = 0.15f;
#else
            const float kAmbInterval = 0.05f;
#endif
            if (s_amb_fx_acc >= kAmbInterval) {
                s_amb_fx_acc = 0.0f;
                int px0 = (int)std::floor(ex), py0 = (int)std::floor(ey), pz0 = (int)std::floor(ez);
                World::ChunkCache cc(g_world);
                auto process_amb_pos = [&](int bx, int by, int bz) {
                    uint16_t ast = cc.get(bx, by, bz);
                    if (ast == 0 || ast >= g_blockdata.nStates) return;
                    const std::string* bn = g_blockdata.name_of(ast);
                    if (!bn) return;
                    if (*bn == "torch" || *bn == "soul_torch" || *bn == "redstone_torch" || *bn == "copper_torch") {
                        g_particles.spawn_flame_smoke(bx + 0.5f, by + 0.72f, bz + 0.5f, true, g_blockdata);
                        if ((g_particles.rng & 3) == 0) {
                            g_particles.spawn_flame_smoke(bx + 0.5f, by + 0.76f, bz + 0.5f, false, g_blockdata);
                        }
                    } else if (*bn == "wall_torch" || *bn == "soul_wall_torch" || *bn == "redstone_wall_torch" || *bn == "copper_wall_torch") {
                        const Model* tm = g_blockdata.model_of(ast);
                        float ox = 0.0f, oz = 0.0f;
                        if (tm) {
                            float cx = (tm->bb[0] + tm->bb[3]) * 0.5f;
                            float cz = (tm->bb[2] + tm->bb[5]) * 0.5f;
                            ox = (cx > 0.65f) ? 0.27f : ((cx < 0.35f) ? -0.27f : 0.0f);
                            oz = (cz > 0.65f) ? 0.27f : ((cz < 0.35f) ? -0.27f : 0.0f);
                        }
                        g_particles.spawn_flame_smoke(bx + 0.5f + ox, by + 0.90f, bz + 0.5f + oz, true, g_blockdata);
                        if ((g_particles.rng & 3) == 0) {
                            g_particles.spawn_flame_smoke(bx + 0.5f + ox, by + 0.94f, bz + 0.5f + oz, false, g_blockdata);
                        }
                    } else if (*bn == "campfire" || *bn == "soul_campfire") {
                        const Model* cm = g_blockdata.model_of(ast);
                        bool is_lit = (cm && cm->bb[4] > 0.6f && g_blockdata.states[ast].fluid == 0);
                        if (is_lit) {
                            uint16_t bel = cc.get(bx, by - 1, bz);
                            const std::string* below_n = g_blockdata.name_of(bel);
                            bool is_signal = (below_n && *below_n == "hay_block");
                            g_particles.spawn_campfire_smoke(bx + 0.5f, (float)by, bz + 0.5f, is_signal);
                        }
                    } else if ((*bn == "furnace" || *bn == "blast_furnace" || *bn == "smoker") &&
                               g_mesher.is_lit_furnace_state(ast)) {
                        int ox = 0, oz = 0;
                        if (cc.get(bx, by, bz + 1) == 0) oz = 1;
                        else if (cc.get(bx, by, bz - 1) == 0) oz = -1;
                        else if (cc.get(bx + 1, by, bz) == 0) ox = 1;
                        else if (cc.get(bx - 1, by, bz) == 0) ox = -1;
                        if (ox != 0 || oz != 0) {
                            float fx = bx + 0.5f + ox * 0.56f;
                            float fy = by + 0.25f;
                            float fz = bz + 0.5f + oz * 0.56f;
                            g_particles.spawn_flame_smoke(fx, fy, fz, true, g_blockdata);
                            if ((g_particles.rng & 1) == 0) {
                                g_particles.spawn_flame_smoke(fx, fy + 0.08f, fz, false, g_blockdata);
                            }
                        }
                    } else if (bn->size() > 7 && bn->compare(bn->size() - 7, 7, "_leaves") == 0) {
                        uint16_t bel = cc.get(bx, by - 1, bz);
                        if (bel == 0 || g_blockdata.is_air(bel)) {
                            int kind = 0;
                            float lr = 0.36f, lg = 0.62f, lb = 0.22f;
                            if (*bn == "cherry_leaves") {
                                kind = 1; lr = 1.0f; lg = 1.0f; lb = 1.0f;
                            } else if (*bn == "pale_oak_leaves") {
                                kind = 2; lr = 0.78f; lg = 0.80f; lb = 0.79f;
                            } else if (*bn == "spruce_leaves") {
                                lr = 0.38f; lg = 0.60f; lb = 0.38f;
                            } else if (*bn == "birch_leaves") {
                                lr = 0.50f; lg = 0.65f; lb = 0.33f;
                            } else if (*bn == "azalea_leaves" || *bn == "flowering_azalea_leaves") {
                                lr = 0.44f; lg = 0.64f; lb = 0.26f;
                            }
                            if ((g_particles.rng & 3) == 0) {
                                g_particles.spawn_falling_leaf(bx + g_particles.rnd(), by - 0.08f, bz + g_particles.rnd(), kind, lr, lg, lb);
                            }
                        }
                    }
                };
                // 64 near samples (+-8 XZ, -4..+10 Y) + 256 wide samples (+-16 XZ, -8..+14 Y) via lock-cached reader
#ifdef __ANDROID__
                for (int si = 0; si < 32; si++) {
                    int dx = (int)(g_particles.rnd() * 17.0f) - 8;
                    int dy = (int)(g_particles.rnd() * 15.0f) - 4;
                    int dz = (int)(g_particles.rnd() * 17.0f) - 8;
                    process_amb_pos(px0 + dx, py0 + dy, pz0 + dz);
                }
                for (int si = 0; si < 128; si++) {
                    int dx = (int)(g_particles.rnd() * 33.0f) - 16;
                    int dy = (int)(g_particles.rnd() * 23.0f) - 8;
                    int dz = (int)(g_particles.rnd() * 33.0f) - 16;
                    process_amb_pos(px0 + dx, py0 + dy, pz0 + dz);
                }
#else
                for (int si = 0; si < 64; si++) {
                    int dx = (int)(g_particles.rnd() * 17.0f) - 8;
                    int dy = (int)(g_particles.rnd() * 15.0f) - 4;
                    int dz = (int)(g_particles.rnd() * 17.0f) - 8;
                    process_amb_pos(px0 + dx, py0 + dy, pz0 + dz);
                }
                for (int si = 0; si < 256; si++) {
                    int dx = (int)(g_particles.rnd() * 33.0f) - 16;
                    int dy = (int)(g_particles.rnd() * 23.0f) - 8;
                    int dz = (int)(g_particles.rnd() * 33.0f) - 16;
                    process_amb_pos(px0 + dx, py0 + dy, pz0 + dz);
                }
#endif
            }
            if (dim_kind == 1) {
                g_particles.spawn_nether_ambient(ex, ey, ez, dt);
            }
            g_particles.update((float)dt, [](int bx, int by, int bz) {
                return g_player.is_block_solid(g_world, g_blockdata, bx, by, bz);
            });
        }

        // 4. Render translucent billboard particles AFTER translucent terrain & entities
        g_particles.render(proj, view, g_mesher.terrain_tex, ex, ey, ez, &g_world, &dn);

        // 4a. Meteor 3D Render Modules: ESP, Tracers, StorageESP
        struct RenderEntSnap { int id; EntKind kind; double rx, ry, rz; float w, h; std::string name; };
        std::vector<RenderEntSnap> esp_snaps;
        bool want_esp = g_meteor.is_on("esp");
        bool want_tracers = g_meteor.is_on("tracers");
        bool want_names = g_meteor.is_on("nametags");
        if (want_esp || want_tracers || want_names) {
            std::lock_guard<std::mutex> l(g_client.entitiesMtx);
            int self_id = g_client.entityId.load();
            for (const auto& kv : g_client.entities) {
                const Entity& e = kv.second;
                if (e.id == self_id) continue;
                RenderEntSnap rs;
                rs.id = e.id;
                rs.kind = classify_entity(e);
                rs.rx = e.render_inited ? e.render_x : e.x;
                rs.ry = e.render_inited ? e.render_y : e.y;
                rs.rz = e.render_inited ? e.render_z : e.z;
                rs.w = std::max(0.25f, e.width);
                rs.h = std::max(0.25f, e.height);
                if (!e.name.empty()) rs.name = e.name;
                else if (e.type >= 0 && e.type < (int)g_entity_renderer.entity_type_names.size()) rs.name = g_entity_renderer.entity_type_names[e.type];
                else rs.name = "Entity";
                esp_snaps.push_back(rs);
            }
        }
        if (want_esp) {
            const auto* espm = g_meteor.find("esp");
            bool ep = espm->get_bool("players", true);
            bool eh = espm->get_bool("hostile", true);
            bool epa = espm->get_bool("passive", true);
            bool ei = espm->get_bool("items", false);
            bool thru = espm->get_bool("through_walls", true);
            for (const auto& rs : esp_snaps) {
                float r = 0.8f, g = 0.8f, b = 0.8f;
                if (rs.kind == EntKind::PLAYER) { if (!ep) continue; r = 0.65f; g = 0.30f; b = 1.0f; }
                else if (rs.kind == EntKind::HOSTILE) { if (!eh) continue; r = 1.0f; g = 0.24f; b = 0.24f; }
                else if (rs.kind == EntKind::PASSIVE) { if (!epa) continue; r = 0.28f; g = 0.94f; b = 0.38f; }
                else if (rs.kind == EntKind::ITEM) { if (!ei) continue; r = 1.0f; g = 0.86f; b = 0.22f; }
                else continue;
                float hw = rs.w * 0.5f;
                g_sel_renderer.render_box_aabb(proj, view, (float)rs.rx - hw, (float)rs.ry, (float)rs.rz - hw,
                                               (float)rs.rx + hw, (float)rs.ry + rs.h, (float)rs.rz + hw,
                                               r, g, b, 0.95f, !thru, 2.0f);
            }
        }
        if (want_tracers) {
            const auto* trm = g_meteor.find("tracers");
            bool tp = trm->get_bool("players", true);
            bool th = trm->get_bool("hostile", true);
            float max_d2 = trm->get_float("max_dist", 96.0f); max_d2 *= max_d2;
            float fcp = std::cos(cam_pitch), fsp = std::sin(cam_pitch);
            float fcy = std::cos(cam_yaw), fsy = std::sin(cam_yaw);
            float ox = ex - fsy * fcp * 0.4f;
            float oy = ey + fsp * 0.4f;
            float oz = ez - fcy * fcp * 0.4f;
            std::vector<float> p_lines, h_lines;
            for (const auto& rs : esp_snaps) {
                double dx = rs.rx - ex, dy = (rs.ry + rs.h * 0.5) - ey, dz = rs.rz - ez;
                if (dx * dx + dy * dy + dz * dz > max_d2) continue;
                if (rs.kind == EntKind::PLAYER && tp) {
                    p_lines.push_back(ox); p_lines.push_back(oy); p_lines.push_back(oz);
                    p_lines.push_back((float)rs.rx); p_lines.push_back((float)(rs.ry + rs.h * 0.5f)); p_lines.push_back((float)rs.rz);
                } else if (rs.kind == EntKind::HOSTILE && th) {
                    h_lines.push_back(ox); h_lines.push_back(oy); h_lines.push_back(oz);
                    h_lines.push_back((float)rs.rx); h_lines.push_back((float)(rs.ry + rs.h * 0.5f)); h_lines.push_back((float)rs.rz);
                }
            }
            if (!p_lines.empty()) g_sel_renderer.render_line_segments(proj, view, p_lines, 0.65f, 0.30f, 1.0f, 0.85f, 1.8f, false);
            if (!h_lines.empty()) g_sel_renderer.render_line_segments(proj, view, h_lines, 1.0f, 0.25f, 0.25f, 0.80f, 1.6f, false);
        }
        if (const auto* sem = g_meteor.find("storageesp")) {
            if (sem->enabled && !g_storage_esp_cache.empty()) {
                bool thru = sem->get_bool("through_walls", true);
                for (const auto& st : g_storage_esp_cache) {
                    g_sel_renderer.render_box_aabb(proj, view, (float)st.bx + 0.04f, (float)st.by + 0.02f, (float)st.bz + 0.04f,
                                                   (float)st.bx + 0.96f, (float)st.by + 0.96f, (float)st.bz + 0.96f,
                                                   st.r, st.g, st.b, 0.92f, !thru, 2.2f);
                }
            }
        }
        if (const auto* mpm = g_meteor.find("mobpredict")) {
            if (mpm->enabled && mpm->get_bool("render_paths", true) && render_world) {
                std::vector<MobPrediction> mps;
                g_mob_predictor.copy_predictions(mps);
                std::vector<float> lverts;
                std::vector<float> aim_lines;
                for (const auto& mp : mps) {
                    if (mp.path.size() >= 2) {
                        lverts.clear();
                        lverts.reserve(mp.path.size() * 3);
                        for (const auto& pt : mp.path) {
                            lverts.push_back(pt.x);
                            lverts.push_back(pt.y + 0.25f);
                            lverts.push_back(pt.z);
                        }
                        if (mp.kind == MobPredKind::CREEPER) {
                            if (mp.creeper_swelling)
                                g_sel_renderer.render_path_lines(proj, view, lverts, 1.0f, 0.15f, 0.15f, 0.98f, 3.6f);
                            else
                                g_sel_renderer.render_path_lines(proj, view, lverts, 0.25f, 1.0f, 0.30f, 0.92f, 2.6f);
                        } else if (mp.kind == MobPredKind::SKELETON_RANGED) {
                            g_sel_renderer.render_path_lines(proj, view, lverts, 0.25f, 0.88f, 1.0f, 0.85f, 2.4f);
                        } else if (mp.is_baby) {
                            g_sel_renderer.render_path_lines(proj, view, lverts, 1.0f, 0.25f, 0.55f, 0.95f, 3.0f);
                        } else {
                            g_sel_renderer.render_path_lines(proj, view, lverts, 1.0f, 0.62f, 0.12f, 0.92f, 2.8f);
                        }
                    }
                    if (mp.kind == MobPredKind::SKELETON_RANGED && mp.bow_drawing) {
                        aim_lines.push_back((float)mp.cur_x);
                        aim_lines.push_back((float)mp.cur_y + 1.55f);
                        aim_lines.push_back((float)mp.cur_z);
                        aim_lines.push_back((float)mp.aim_x);
                        aim_lines.push_back((float)mp.aim_y);
                        aim_lines.push_back((float)mp.aim_z);
                    }
                    if (mp.has_intercept) {
                        g_sel_renderer.render_box_aabb(proj, view,
                                                       mp.intercept_x - 0.35f, mp.intercept_y, mp.intercept_z - 0.35f,
                                                       mp.intercept_x + 0.35f, mp.intercept_y + 1.8f, mp.intercept_z + 0.35f,
                                                       1.0f, 0.12f, 0.12f, 0.95f, false, 2.8f);
                    }
                }
                if (!aim_lines.empty()) {
                    g_sel_renderer.render_line_segments(proj, view, aim_lines, 1.0f, 0.15f, 0.15f, 0.92f, 2.2f, false);
                }
            }
        }

        // 4a-2. Vanilla F3+G Chunk Borders & F3+B Entity Hitboxes
        if (g_show_chunk_borders && render_world) {
            int pcx = (int)std::floor(g_player.x / 16.0);
            int pcz = (int)std::floor(g_player.z / 16.0);
            float x0 = (float)(pcx * 16), z0 = (float)(pcz * 16);
            float x1 = x0 + 16.0f, z1 = z0 + 16.0f;
            float y_min = std::max(-64.0f, (float)std::floor(g_player.y) - 32.0f);
            float y_max = std::min(320.0f, (float)std::floor(g_player.y) + 48.0f);
            std::vector<float> red_lines, yellow_lines, blue_lines;
            auto add_ln = [](std::vector<float>& v, float ax, float ay, float az, float bx, float by, float bz) {
                v.push_back(ax); v.push_back(ay); v.push_back(az);
                v.push_back(bx); v.push_back(by); v.push_back(bz);
            };
            // Adjacent 3x3 chunk corners (red vertical lines)
            for (int dx = -16; dx <= 32; dx += 16) {
                for (int dz = -16; dz <= 32; dz += 16) {
                    add_ln(red_lines, x0 + (float)dx, y_min, z0 + (float)dz, x0 + (float)dx, y_max, z0 + (float)dz);
                }
            }
            // Current chunk perimeter (yellow vertical lines every 2 blocks + horizontal every 2 blocks)
            for (int i = 0; i <= 16; i += 2) {
                float fi = (float)i;
                if (i > 0 && i < 16) {
                    add_ln(yellow_lines, x0 + fi, y_min, z0, x0 + fi, y_max, z0);
                    add_ln(yellow_lines, x0 + fi, y_min, z1, x0 + fi, y_max, z1);
                    add_ln(yellow_lines, x0, y_min, z0 + fi, x0, y_max, z0 + fi);
                    add_ln(yellow_lines, x1, y_min, z0 + fi, x1, y_max, z0 + fi);
                }
            }
            for (float yy = y_min; yy <= y_max; yy += 2.0f) {
                bool is_sub = (std::fmod(std::abs(yy), 16.0f) < 0.01f);
                auto& dst = is_sub ? blue_lines : yellow_lines;
                add_ln(dst, x0, yy, z0, x1, yy, z0);
                add_ln(dst, x1, yy, z0, x1, yy, z1);
                add_ln(dst, x1, yy, z1, x0, yy, z1);
                add_ln(dst, x0, yy, z1, x0, yy, z0);
            }
            if (!red_lines.empty()) g_sel_renderer.render_line_segments(proj, view, red_lines, 1.0f, 0.15f, 0.15f, 0.90f, 2.0f, true);
            if (!yellow_lines.empty()) g_sel_renderer.render_line_segments(proj, view, yellow_lines, 1.0f, 1.0f, 0.20f, 0.72f, 1.4f, true);
            if (!blue_lines.empty()) g_sel_renderer.render_line_segments(proj, view, blue_lines, 0.20f, 0.65f, 1.0f, 0.90f, 2.2f, true);
        }
        if (g_show_hitboxes && render_world) {
            std::vector<float> eye_lines, look_lines;
            auto draw_ent_hb = [&](float px, float py, float pz, float w, float h, float eye_h, float yaw_deg, float pitch_deg) {
                float hw = w * 0.5f;
                g_sel_renderer.render_box_aabb(proj, view, px - hw, py, pz - hw, px + hw, py + h, pz + hw,
                                               1.0f, 1.0f, 1.0f, 0.95f, true, 1.6f);
                if (eye_h > 0.05f) {
                    float ey0 = py + eye_h - 0.01f, ey1 = py + eye_h + 0.01f;
                    g_sel_renderer.render_box_aabb(proj, view, px - hw, ey0, pz - hw, px + hw, ey1, pz + hw,
                                                   1.0f, 0.15f, 0.15f, 0.95f, true, 1.6f);
                    float yr = yaw_deg * (PI_F / 180.0f);
                    float pr = pitch_deg * (PI_F / 180.0f);
                    float cp = std::cos(pr);
                    float lx = -std::sin(yr) * cp, ly = -std::sin(pr), lz = std::cos(yr) * cp;
                    look_lines.push_back(px); look_lines.push_back(py + eye_h); look_lines.push_back(pz);
                    look_lines.push_back(px + lx * 2.0f); look_lines.push_back(py + eye_h + ly * 2.0f); look_lines.push_back(pz + lz * 2.0f);
                }
            };
            if (g_camera_mode != 0 || g_freecam.active) {
                draw_ent_hb((float)g_player.x, (float)g_player.y, (float)g_player.z,
                            g_player.width, g_player.height, g_player.eye_height,
                            180.0f - g_player.yaw * (180.0f / PI_F), -g_player.pitch * (180.0f / PI_F));
            }
            {
                std::lock_guard<std::mutex> l(g_client.entitiesMtx);
                int self_id = g_client.entityId.load();
                for (const auto& kv : g_client.entities) {
                    const Entity& e = kv.second;
                    if (e.id == self_id) continue;
                    float px = (float)(e.render_inited ? e.render_x : e.x);
                    float py = (float)(e.render_inited ? e.render_y : e.y);
                    float pz = (float)(e.render_inited ? e.render_z : e.z);
                    if ((px - ex) * (px - ex) + (pz - ez) * (pz - ez) > 96.0f * 96.0f) continue;
                    float eh = e.is_item ? 0.0f : (e.is_projectile ? 0.0f : std::max(0.15f, e.height * 0.85f));
                    draw_ent_hb(px, py, pz, e.width, e.height, eh, e.render_head_yaw, e.render_pitch);
                }
            }
            if (!look_lines.empty()) g_sel_renderer.render_line_segments(proj, view, look_lines, 0.15f, 0.35f, 1.0f, 0.95f, 2.0f, true);
        }

        // 4b. Render First-Person Right Hand / Held Block / Held Item + Offhand
        if (!g_menu_open && !g_freecam.active && g_camera_mode == 0 && !g_hide_hud && !gs.is_dead && render_world) {
            SlotItem held_item, off_item;
            {
                std::lock_guard<std::mutex> l(g_client.slotsMtx);
                int hslot = 36 + g_player.selected_slot;
                if (hslot >= 0 && hslot < (int)g_client.player_slots.size()) {
                    held_item = g_client.player_slots[hslot];
                }
                off_item = g_client.player_slots[45];
            }
            if (g_player.selected_slot != g_last_held_slot || held_item.id != g_last_held_id) {
                g_last_held_slot = g_player.selected_slot;
                g_last_held_id = held_item.id;
                g_equip_dip = 1.0f;
                g_main_hand_height = 0.0f;
                if (held_item.id > 0 && held_item.id < (int)g_item_names.size()) {
                    std::string rn = g_item_names[held_item.id];
                    std::string zh = translate_key("item.minecraft." + rn, {}, "");
                    if (zh.empty() || zh == "item.minecraft." + rn) zh = translate_key("block.minecraft." + rn, {}, rn);
                    g_held_name_text = zh;
                    g_held_name_timer = 2.0f;
                } else {
                    g_held_name_timer = 0.0f;
                }
            } else if (g_equip_dip > 0.0f) {
                g_equip_dip = std::max(0.0f, g_equip_dip - (float)dt * 5.0f);
            }
            std::string held_name = (held_item.id > 0 && held_item.id < (int)g_item_names.size()) ? g_item_names[held_item.id] : "";
            std::string off_name = (off_item.id > 0 && off_item.id < (int)g_item_names.size()) ? g_item_names[off_item.id] : "";
            uint16_t off_state = (off_item.id > 0 && off_item.id < (int)g_item_to_state.size()) ? g_item_to_state[off_item.id] : 0;
            uint16_t held_state = 0;
            if (held_item.id > 0 && held_item.count > 0) {
                if (held_item.id < (int)g_item_to_state.size()) held_state = g_item_to_state[held_item.id];
                if (held_state == 0 && held_item.id < (int)g_item_names.size()) {
                    static std::unordered_map<std::string, uint16_t> s_fp_name_to_state;
                    if (s_fp_name_to_state.empty()) {
                        for (uint32_t i = 1; i < g_blockdata.nStates; i++) {
                            uint32_t nid = g_blockdata.states[i].name;
                            if (nid < g_blockdata.nNames) {
                                const std::string& bn = g_blockdata.names[nid];
                                if (s_fp_name_to_state.find(bn) == s_fp_name_to_state.end()) s_fp_name_to_state[bn] = (uint16_t)i;
                            }
                        }
                    }
                    auto it = s_fp_name_to_state.find(g_item_names[held_item.id]);
                    if (it != s_fp_name_to_state.end()) held_state = it->second;
                }
            }
            float hand_lr = 1.0f, hand_lg = 1.0f, hand_lb = 1.0f;
            {
                int bx = (int)std::floor(ex), by = (int)std::floor(ey), bz = (int)std::floor(ez);
                int h_sky = 0, h_blk = 0;
                {
                    std::shared_lock<std::shared_mutex> l(g_world.mtx);
                    uint8_t hl0 = g_world.get_light_locked(bx, by, bz);
                    h_sky = (hl0 >> 4) & 15;
                    h_blk = hl0 & 15;
                    auto up_it = g_world.chunks.find(World::key(bx >> 4, bz >> 4));
                    uint16_t up_st = (up_it != g_world.chunks.end() && up_it->second)
                        ? up_it->second->get(bx & 15, by + 1, bz & 15) : 0;
                    const Model* up_m = g_blockdata.model_of(up_st);
                    if (!(up_m && up_m->occl == 0x3F)) {
                        uint8_t hl1 = g_world.get_light_locked(bx, by + 1, bz);
                        h_sky = std::max(h_sky, (hl1 >> 4) & 15);
                        h_blk = std::max(h_blk, hl1 & 15);
                    }
                    if (h_sky == 0 && h_blk == 0) {
                        static const int kH[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
                        for (int hi = 0; hi < 4; hi++) {
                            uint8_t hn = g_world.get_light_locked(bx + kH[hi][0], by, bz + kH[hi][1]);
                            h_sky = std::max(h_sky, ((hn >> 4) & 15) - 1);
                            h_blk = std::max(h_blk, (hn & 15) - 1);
                        }
                    }
                }
                ChunkMesher::eval_lightmap_rgb(h_sky / 15.0f, h_blk / 15.0f, dn, hand_lr, hand_lg, hand_lb);
                hand_lr = std::max(0.14f, hand_lr);
                hand_lg = std::max(0.14f, hand_lg);
                hand_lb = std::max(0.14f, hand_lb);
            }
            float atk_cd_sec = std::max(0.05f, get_attack_cooldown_sec(held_item.id));
            float cd_prog = std::clamp(g_attack_cd_elapsed / atk_cd_sec, 0.0f, 1.0f);
            float target_h = std::clamp(cd_prog * cd_prog * cd_prog, 0.0f, 1.0f);
            float max_step = 8.0f * (float)dt; // Matches Vanilla ItemInHandRenderer 0.4 per tick
            g_main_hand_height += std::clamp(target_h - g_main_hand_height, -max_step, max_step);
            float eff_dip = std::clamp(1.0f - g_main_hand_height, 0.0f, 1.0f);
            g_entity_renderer.render_first_person_hand(aspect, held_item, held_state, g_blockdata,
                                                       g_mesher.terrain_tex, g_item_uv, g_hand_swing,
                                                       g_walk_dist, g_walk_bob, eff_dip,
                                                       g_is_eating, g_eat_timer,
                                                       hand_lr, hand_lg, hand_lb,
                                                       held_name, off_item, off_state, off_name);
        }

        } // end if (render_world)
}
