#include "client.hpp"

// ------------------------------------------------------------------ entity dimensions & smoothing
void NetClient::init_entity_dimensions(Entity& e) {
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

void NetClient::skip_particle_options(Reader& r) {
    int raw_pt = r.varint();
    if (!r.ok) return;
    int pt = mc_proto::remap().particle_s2c(raw_pt);
    if (pt < 0) return;
    const int sf = mc_proto::active().slot_format;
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
            if (sf <= 1) { r.f32(); r.f32(); r.f32(); r.f32(); }
            else         { r.i32(); r.f32(); }
            break;
        case 22:  // dust_color_transition
            if (sf <= 1) { r.f32(); r.f32(); r.f32(); r.f32(); r.f32(); r.f32(); r.f32(); }
            else         { r.i32(); r.i32(); r.f32(); }
            break;
        case 28:  // entity_effect
            if (sf >= 2) r.i32();
            break;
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

void NetClient::push_entity_snapshot(Entity& ent, double arr_t, bool teleport_snap) {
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

void NetClient::interpolate_entities(float partial_tick, float dt, double now_t) {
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

std::string NetClient::player_name(const std::string& uuid) {
    std::lock_guard<std::mutex> sl(skinsMtx);
    auto it = names.find(uuid);
    return it == names.end() ? std::string("?") : it->second;
}

// ------------------------------------------------------------------ Play S2C packet dispatch
static void apply_dimension_bounds(World* world, std::atomic<int>& dim_kind, const std::string& dim) {
    if (dim.find("the_nether") != std::string::npos || dim.find("nether") != std::string::npos) {
        dim_kind.store(1); world->minY = 0; world->height = 256;
    } else if (dim.find("the_end") != std::string::npos || dim.find("end") != std::string::npos) {
        dim_kind.store(2); world->minY = 0; world->height = 256;
    } else {
        dim_kind.store(0); world->minY = -64; world->height = 384;
    }
}

static bool uuid_eq_bytes(const uint8_t* a, const uint8_t* b) {
    return std::memcmp(a, b, 16) == 0;
}

void NetClient::on_play(int id, Reader& r, double pkt_t,
                        const std::function<void(const TeleportData&)>& on_teleport,
                        const std::function<void(double, double, double, bool)>& on_velocity) {
    const auto& prof = mc_proto::active();
    if (id < 0) return;

    if (id == prof.s2c_play_login) {
        int eid = r.i32();
        int hc = r.u8();
        int gm = 0;
        std::string dim;
        if (!prof.has_config_phase) {
            // 1.20.1 (pv 763)
            gm = r.u8();
            (void)r.u8(); // prevGameMode
            int nd = r.varint();
            for (int i = 0; i < nd && r.ok; i++) r.str();
            skip_nbt_root(r); // registryCodec (NamedNBT)
            r.str();          // dimType
            dim = r.str();    // dimName
            r.u64();          // hashedSeed
            r.varint();       // maxPlayers
            r.varint();       // viewDistance
            r.varint();       // simDistance
            r.u8(); r.u8(); r.u8(); r.u8(); // reducedDebug, respawnScreen, isDebug, isFlat
        } else {
            int nd = r.varint();
            for (int i = 0; i < nd && r.ok; i++) r.str();
            r.varint(); r.varint(); r.varint(); r.u8(); r.u8(); r.u8();
            if (!prof.login_dim_type_is_varint) r.str(); // 1.20.4 (pv 765)
            else r.varint();                             // >= 1.20.5 (pv >= 766)
            dim = r.str();
            r.u64();
            gm = r.u8();
        }
        if (r.ok) {
            entityId = eid;
            is_hardcore.store(hc != 0);
            dimension = dim;
            gameMode = gm;
            apply_dimension_bounds(world, dimension_kind, dim);
        }
        xp_total.store(0);
        clear_death_cause();
        world->clear(); chunksLoaded = 0;
        clear_entities_state();
        reset_movement_attributes();
        last_sent_sneak_ = false;
        self_hurt_pulse.store(false, std::memory_order_release);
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
        if (!prof.has_config_phase) {
            // Now guaranteed that the 1.20.1 server has switched its inbound decoder to PLAY
            set_status("Joined world");
            send_client_info_packet(prof.c2s_play_client_info, view_distance.load());
            if (prof.c2s_play_custom_payload >= 0) {
                Writer br; br.str("minecraft:brand"); br.str("vanilla");
                send_packet(prof.c2s_play_custom_payload, br.b);
            }
            flush_out();
        }
        if (!loadedSent && prof.c2s_play_player_loaded >= 0) {
            loadedSent = true;
            Writer pl; send_packet(prof.c2s_play_player_loaded, pl.b);
        }
    }
    else if (id == prof.s2c_play_respawn) {
        std::string dim;
        int gm = 0;
        if (!prof.has_config_phase) {
            // 1.20.1 (pv 763)
            r.str();       // dimType
            dim = r.str(); // dimName
            r.u64();       // hashedSeed
            gm = r.u8();   // gameMode
            r.u8();        // prevGameMode
            r.u8();        // isDebug
            r.u8();        // isFlat
            r.u8();        // dataToKeep
        } else {
            if (!prof.login_dim_type_is_varint) r.str();
            else r.varint();
            dim = r.str();
            r.u64();
            gm = r.u8();
            r.u8();
            r.u8();
            r.u8();
            if (r.u8()) { r.str(); r.u64(); } // last death location
            r.varint();                       // portal cooldown
            if (prof.spawn_info_has_sea_level) r.varint(); // sea level (>=768)
            r.u8();                           // dataToKeep
        }
        if (r.ok) {
            dimension = dim;
            gameMode = gm;
            apply_dimension_bounds(world, dimension_kind, dim);
            world->clear(); chunksLoaded = 0;
            clear_entities_state();
            reset_movement_attributes();
            last_sent_sneak_ = false;
            self_hurt_pulse.store(false, std::memory_order_release);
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
    }
    else if (id == prof.s2c_play_player_pos) {
        int tid = 0;
        double x = 0.0, y = 0.0, z = 0.0, vx = 0.0, vy = 0.0, vz = 0.0;
        float yaw = 0.0f, pitch = 0.0f;
        int flags = 0;
        if (prof.teleport_uses_pos_move_rot) {
            tid = r.varint();
            x = r.f64(); y = r.f64(); z = r.f64();
            vx = r.f64(); vy = r.f64(); vz = r.f64();
            yaw = r.f32(); pitch = r.f32();
            flags = r.i32();
        } else {
            x = r.f64(); y = r.f64(); z = r.f64();
            yaw = r.f32(); pitch = r.f32();
            flags = (int)r.u8();
            tid = r.varint();
        }
        if (!r.ok) return;
        if (on_teleport) {
            on_teleport(TeleportData{tid, x, y, z, vx, vy, vz, yaw, pitch, flags});
        } else {
            send_teleport_ack(tid, x, y, z, yaw, pitch);
        }
    }
    else if (id == prof.s2c_play_set_entity_motion) {
        int eid = r.varint();
        double fx = 0.0, fy = 0.0, fz = 0.0;
        if (prof.entity_vel_uses_lp_vec3) {
            r.lp_vec3(fx, fy, fz);
        } else {
            int16_t svx = (int16_t)r.u16();
            int16_t svy = (int16_t)r.u16();
            int16_t svz = (int16_t)r.u16();
            fx = (double)svx / 8000.0;
            fy = (double)svy / 8000.0;
            fz = (double)svz / 8000.0;
        }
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
    }
    else if (id == prof.s2c_play_set_held_slot) {
        int slot = r.varint();
        if (r.ok && slot >= 0 && slot < 9) {
            server_held_slot = slot;
            server_held_slot_ver++;
            log_debug("[RECV_HELD_SLOT] slot=" + std::to_string(slot));
        }
    }
    else if (id == prof.s2c_play_set_equipment) {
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
    }
    else if (prof.s2c_play_damage_event >= 0 && id == prof.s2c_play_damage_event) {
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
    }
    else if (id == prof.s2c_play_entity_event) {
        int eid = r.i32();
        uint8_t ev = r.u8();
        if (r.ok && (ev == 2 || ev == 3)) {
            if (ev == 2 && eid == entityId.load()) {
                self_hurt_pulse.store(true, std::memory_order_release);
            }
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
    }
    else if (id == prof.s2c_play_explode) {
        if (prof.explode_format == 0) {
            // <=767: f64*3, f32 power, varint cnt, i8[3*cnt], f32*3 knockback
            r.f64(); r.f64(); r.f64();
            r.f32();
            int cnt = r.varint();
            if (cnt > 0 && r.ok) r.skip((size_t)cnt * 3);
            double kx = (double)r.f32(), ky = (double)r.f32(), kz = (double)r.f32();
            if (r.ok && on_velocity && (kx != 0.0 || ky != 0.0 || kz != 0.0)) {
                log_debug("[RECV_EXPLODE_KB] vel=(" + std::to_string(kx) + ", " + std::to_string(ky) + ", " + std::to_string(kz) + ")");
                on_velocity(kx, ky, kz, true);
            }
        } else if (prof.explode_format == 1) {
            // 768..772: f64*3, opt f64*3
            r.f64(); r.f64(); r.f64();
            if (r.u8()) {
                double kx = r.f64(), ky = r.f64(), kz = r.f64();
                if (r.ok && on_velocity) {
                    log_debug("[RECV_EXPLODE_KB] vel=(" + std::to_string(kx) + ", " + std::to_string(ky) + ", " + std::to_string(kz) + ")");
                    on_velocity(kx, ky, kz, true);
                }
            }
        } else {
            // >=773
            r.f64(); r.f64(); r.f64();
            r.f32();
            r.i32();
            if (r.u8()) {
                double kx = r.f64(), ky = r.f64(), kz = r.f64();
                if (r.ok && on_velocity) {
                    log_debug("[RECV_EXPLODE_KB] vel=(" + std::to_string(kx) + ", " + std::to_string(ky) + ", " + std::to_string(kz) + ")");
                    on_velocity(kx, ky, kz, true);
                }
            }
        }
    }
    else if (id == prof.s2c_play_chunk) {
        on_chunk(r);
    }
    else if (id == prof.s2c_play_light_update) {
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
    }
    else if (prof.s2c_play_chunk_batch_finished >= 0 && id == prof.s2c_play_chunk_batch_finished) {
        r.varint();
        Writer w; w.f32(20.0f); send_play(prof.c2s_play_chunk_batch_recv, w);
    }
    else if (id == prof.s2c_play_block_destruction) {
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
    }
    else if (id == prof.s2c_play_block_entity_data) {
        int64_t p = (int64_t)r.u64();
        int wx = (int)(p >> 38), wy = (int)(p << 52 >> 52), wz = (int)(p << 26 >> 38);
        int be_type = r.varint();
        int tt = r.u8();
        if ((be_type == 7 || be_type == 8) && tt == 10) {
            SignData sd;
            parse_sign_nbt(r, sd);
            if (r.ok) world->set_sign(wx, wy, wz, sd);
        } else if (tt != 0) {
            if (prof.nbt_root_is_named && tt == 10) {
                uint16_t nl = r.u16();
                r.skip(nl);
            }
            nbt_skip(r, tt);
        }
    }
    else if (id == prof.s2c_play_block_update) {
        int64_t p = (int64_t)r.u64(); int st = mc_proto::remap().block_s2c(r.varint());
        int x = (int)(p >> 38), y = (int)(p << 52 >> 52), z = (int)(p << 26 >> 38);
        uint16_t old_st = world->get(x, y, z);
        world->set(x, y, z, (uint16_t)st);
        if (old_st != 0 && st == 0) push_break_fx(x, y, z, old_st);
    }
    else if (id == prof.s2c_play_section_blocks_update) {
        int64_t p = (int64_t)r.u64();
        int sx = (int)(p >> 42), sy = (int)(p << 44 >> 44), sz = (int)(p << 22 >> 42);
        int n = r.varint();
        for (int i = 0; i < n && r.ok; i++) {
            int64_t v = r.varlong();
            int st = mc_proto::remap().block_s2c((int)(v >> 12)), l = (int)(v & 0xFFF);
            int wx_ = sx * 16 + ((l >> 8) & 15), wy_ = sy * 16 + (l & 15), wz_ = sz * 16 + ((l >> 4) & 15);
            uint16_t old_st = world->get(wx_, wy_, wz_);
            world->set(wx_, wy_, wz_, (uint16_t)st);
            if (old_st != 0 && st == 0 && n <= 64) push_break_fx(wx_, wy_, wz_, old_st);
        }
    }
    else if (id == prof.s2c_play_keep_alive) {
        Writer w; w.u64(r.u64()); send_play(prof.c2s_play_keep_alive, w);
    }
    else if (id == prof.s2c_play_ping) {
        Writer w; w.u32(r.u32()); send_play(prof.c2s_play_pong, w);
    }
    else if (id == prof.s2c_play_disconnect) {
        fail("Kicked: " + read_text_component(r));
    }
    else if (id == prof.s2c_play_set_action_bar) {
        std::string t = read_text_component(r);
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
    }
    else if (id == prof.s2c_play_cmd_suggestions) {
        int rid = r.varint();
        int start = r.varint();
        int len = r.varint();
        int cnt = r.varint();
        if (!r.ok || cnt < 0 || cnt > 1000) return;
        std::vector<CommandSuggestion> list;
        list.reserve((size_t)cnt);
        for (int i = 0; i < cnt && r.ok; i++) {
            std::string text = r.str();
            bool has_tip = (r.u8() != 0);
            std::string tip = has_tip ? read_text_component(r) : std::string();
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
    }
    else if (id == prof.s2c_play_custom_chat_completions) {
        int action = r.varint(); // 0=add, 1=remove, 2=set
        int cnt = r.varint();
        if (!r.ok || cnt < 0 || cnt > 2000) return;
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
    }
    else if (id == prof.s2c_play_system_chat) {
        std::string t = read_text_component(r);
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
    }
    else if (id == prof.s2c_play_set_title) {
        std::string t = read_text_component(r);
        if (r.ok) {
            std::lock_guard<std::mutex> l(overlayMtx);
            title_text = t;
            float dur = (float)(title_fade_in + title_stay + title_fade_out) / 20.0f;
            title_timer = std::max(1.5f, dur);
            log_debug("[RECV_TITLE] text=" + t + " dur=" + std::to_string(title_timer));
        }
    }
    else if (id == prof.s2c_play_set_subtitle) {
        std::string t = read_text_component(r);
        if (r.ok) {
            std::lock_guard<std::mutex> l(overlayMtx);
            subtitle_text = t;
            if (!t.empty()) {
                float dur = (float)(title_fade_in + title_stay + title_fade_out) / 20.0f;
                title_timer = std::max(1.5f, dur);
            }
            log_debug("[RECV_SUBTITLE] text=" + t + " dur=" + std::to_string(title_timer));
        }
    }
    else if (id == prof.s2c_play_set_titles_anim) {
        int fi = r.i32(), st = r.i32(), fo = r.i32();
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
    }
    else if (id == prof.s2c_play_clear_titles) {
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
    }
    else if (id == prof.s2c_play_boss_event) {
        if (r.left() >= 16) {
            std::string uuid((const char*)r.p + r.o, 16); r.skip(16);
            int action = r.varint();
            std::lock_guard<std::mutex> l(overlayMtx);
            if (action == 0) {
                std::string title = read_text_component(r);
                float h = r.f32();
                int color = r.varint();
                int div = r.varint();
                uint8_t flags = r.u8();
                boss_bars[uuid] = {title, h, color, div, flags};
            } else if (action == 1) {
                boss_bars.erase(uuid);
            } else if (action == 2) {
                float h = r.f32();
                auto it = boss_bars.find(uuid);
                if (it != boss_bars.end()) it->second.health = h;
            } else if (action == 3) {
                std::string title = read_text_component(r);
                auto it = boss_bars.find(uuid);
                if (it != boss_bars.end()) it->second.title = title;
            } else if (action == 4) {
                int color = r.varint();
                int div = r.varint();
                auto it = boss_bars.find(uuid);
                if (it != boss_bars.end()) { it->second.color = color; it->second.divisions = div; }
            } else if (action == 5) {
                uint8_t flags = r.u8();
                auto it = boss_bars.find(uuid);
                if (it != boss_bars.end()) it->second.flags = flags;
            }
        }
    }
    else if (id == prof.s2c_play_disguised_chat) {
        std::string t = read_text_component(r);
        if (r.ok && !t.empty()) add_chat(t);
    }
    else if (id == prof.s2c_play_player_chat) {
        if (prof.player_chat_has_global_index) r.varint();
        if (r.left() < 16) { r.ok = false; return; }
        std::string uuid((const char*)r.p + r.o, 16); r.skip(16);
        r.varint();
        if (r.u8()) r.skip(256);
        std::string content = r.str();
        if (r.ok) add_chat("<" + player_name(uuid) + "> " + content, false);
    }
    else if (id == prof.s2c_play_tab_list) {
        std::string hdr = read_text_component(r);
        std::string ftr = read_text_component(r);
        std::lock_guard<std::mutex> l(overlayMtx);
        tab_header = hdr;
        tab_footer = ftr;
    }
    else if (id == prof.s2c_play_player_info_update) {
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
                    if (has_skin) player_skins[uuid] = parsed_skin;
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
            if (actions & 32) { if (r.u8()) read_text_component(r); }
            if (actions & 64) r.varint();
            if (actions & 128) r.u8();
        }
    }
    else if (id == prof.s2c_play_open_screen) {
        int containerId = r.varint();
        int menuType = mc_proto::remap().menu_s2c(r.varint());
        std::string title = read_text_component(r);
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
    }
    else if (id == prof.s2c_play_abilities) {
        int fl = r.u8();
        if (r.ok) {
            mayFly = (fl & 4) != 0;
            if (fl & 8) gameMode = 1;
            else if (gameMode.load() == 1) gameMode = 0;
        }
    }
    else if (id == prof.s2c_play_game_event) {
        int ev = r.u8(); float v = r.f32();
        if (r.ok && ev == 3) gameMode = (int)v;
    }
    else if (id == prof.s2c_play_set_experience) {
        float prog = r.f32(); int lvl = r.varint(); int tot = r.varint();
        if (r.ok) {
            xp_progress.store(std::clamp(prog, 0.0f, 1.0f));
            xp_level.store(std::max(0, lvl));
            xp_total.store(std::max(0, tot));
        }
    }
    else if (id == prof.s2c_play_player_combat_kill) {
        int pid = r.varint();
        std::string msg = read_text_component(r);
        if (r.ok && pid == entityId.load()) {
            {
                std::lock_guard<std::mutex> l(overlayMtx);
                death_cause = msg;
            }
            log_debug("[RECV_COMBAT_KILL] pid=" + std::to_string(pid) + " msg=" + msg);
        }
    }
    else if (id == prof.s2c_play_set_health) {
        float h = r.f32(); int fd = r.varint();
        if (r.ok) { health = h; food = fd; }
        log_debug("[RECV_HEALTH] h=" + std::to_string(h) + " food=" + std::to_string(fd));
    }
    else if (id == prof.s2c_play_set_time) {
        if (prof.set_time_format == 0) {
            (void)r.u64(); // gameTime
            int64_t dt = (int64_t)r.u64();
            if (r.ok) {
                float rate = (dt < 0) ? 0.0f : 1.0f;
                int64_t ticks = (dt < 0) ? -dt : dt;
                dayTimeExact.store((double)ticks);
                dayTimeRate.store(rate);
                int64_t prev = dayTime.exchange(ticks);
                if (!has_time_sync || std::abs(ticks - prev) >= 100) {
                    has_time_sync = true;
                    log_debug("[RECV_TIME] ticks=" + std::to_string(ticks) + " rate=" + std::to_string(rate));
                }
            }
        } else if (prof.set_time_format == 1) {
            (void)r.u64(); // gameTime
            int64_t dt = (int64_t)r.u64();
            bool advance = (r.u8() != 0);
            if (r.ok) {
                float rate = advance ? 1.0f : 0.0f;
                int64_t ticks = (dt < 0) ? -dt : dt;
                dayTimeExact.store((double)ticks);
                dayTimeRate.store(rate);
                int64_t prev = dayTime.exchange(ticks);
                if (!has_time_sync || std::abs(ticks - prev) >= 100) {
                    has_time_sync = true;
                    log_debug("[RECV_TIME] ticks=" + std::to_string(ticks) + " rate=" + std::to_string(rate));
                }
            }
        } else {
            (void)r.u64(); // gameTime
            int n = r.varint();
            if (r.ok && n >= 0 && n <= 64) {
                for (int i = 0; i < n && r.ok; i++) {
                    int clock_id = r.varint();
                    int64_t total_ticks = r.varlong();
                    float partial_tick = r.f32();
                    float rate = r.f32();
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
        }
    }
    else if (id == prof.s2c_play_update_attributes) {
        static const uint8_t kSprintUuid[16]   = {0x66,0x2a,0x6b,0x8d,0xda,0x3e,0x4c,0x1c,0x88,0x13,0x96,0xea,0x60,0x97,0x27,0x8d};
        static const uint8_t kSpeedUuid[16]    = {0x91,0xae,0xaa,0x56,0x37,0x6b,0x44,0x98,0x93,0x5b,0x2f,0x7f,0x68,0x07,0x06,0x35};
        static const uint8_t kSlownessUuid[16] = {0x71,0x07,0xde,0x5e,0x7c,0xe8,0x40,0x30,0x94,0x0e,0x51,0x4c,0x1f,0x16,0x08,0x90};
        int eid = r.varint();
        int n = r.varint();
        for (int i = 0; i < n && r.ok; i++) {
            int attr_id = -1;
            std::string attr_key;
            if (prof.attr_id_is_string) attr_key = r.str();
            else attr_id = r.varint();
            double base_val = r.f64();
            int nm = r.varint();
            struct AttrMod { std::string id; double amount; int op; };
            std::vector<AttrMod> mods;
            mods.reserve(nm > 0 && nm < 64 ? nm : 0);
            for (int k = 0; k < nm && r.ok; k++) {
                std::string mod_id;
                if (prof.attr_mod_is_uuid) {
                    if (r.left() < 16) { r.ok = false; break; }
                    const uint8_t* ub = r.p + r.o;
                    r.skip(16);
                    if (uuid_eq_bytes(ub, kSprintUuid)) mod_id = "minecraft:sprinting";
                    else if (uuid_eq_bytes(ub, kSpeedUuid)) mod_id = "effect.speed";
                    else if (uuid_eq_bytes(ub, kSlownessUuid)) mod_id = "effect.slowness";
                } else {
                    mod_id = r.str();
                }
                double amount = r.f64();
                int op = (int8_t)r.u8();
                mods.push_back({std::move(mod_id), amount, op});
            }
            if (!r.ok) break;
            bool is_move_speed = prof.attr_id_is_string
                ? (attr_key == "minecraft:generic.movement_speed" || attr_key == "minecraft:movement_speed")
                : (attr_id == prof.attr_movement_speed);
            if (eid == entityId.load() && is_move_speed) {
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
    }
    else if (id == prof.s2c_play_update_mob_effect) {
        int eid = r.varint();
        int eff = r.varint();
        if (prof.effects_are_1based) eff -= 1;
        int amp = (prof.slot_format <= 1) ? (int)(int8_t)r.u8() : r.varint();
        r.varint(); // duration ticks
        r.u8();     // flags
        if (prof.slot_format <= 1 && r.ok) {
            if (r.u8()) skip_nbt_root(r); // optional factorData NBT in <=765
        }
        if (!r.ok) return;
        if (eid == entityId.load()) {
            if (eff == mc_proto::effect_id::SPEED) speedAmp = amp;
            else if (eff == mc_proto::effect_id::SLOWNESS) slowAmp = amp;
            else if (eff == mc_proto::effect_id::HASTE) hasteAmp = amp;
            else if (eff == mc_proto::effect_id::MINING_FATIGUE) miningFatigueAmp = amp;
            else if (eff == mc_proto::effect_id::JUMP_BOOST) jumpAmp = amp;
            log_debug("[EFFECT] id=" + std::to_string(eff) + " amp=" + std::to_string(amp) +
                      " speedMul=" + std::to_string(effectSpeedMul()));
        }
    }
    else if (id == prof.s2c_play_remove_mob_effect) {
        int eid = r.varint();
        int eff = r.varint();
        if (prof.effects_are_1based) eff -= 1;
        if (r.ok && eid == entityId.load()) {
            if (eff == mc_proto::effect_id::SPEED) speedAmp = -1;
            else if (eff == mc_proto::effect_id::SLOWNESS) slowAmp = -1;
            else if (eff == mc_proto::effect_id::HASTE) hasteAmp = -1;
            else if (eff == mc_proto::effect_id::MINING_FATIGUE) miningFatigueAmp = -1;
            else if (eff == mc_proto::effect_id::JUMP_BOOST) jumpAmp = -1;
            log_debug("[EFFECT_REMOVE] id=" + std::to_string(eff) +
                      " speedMul=" + std::to_string(effectSpeedMul()));
        }
    }
    else if (prof.s2c_play_start_config >= 0 && id == prof.s2c_play_start_config) {
        Writer w; send_play(prof.c2s_play_cfg_ack, w);
        state = CONFIG;
        overworld_clock_id = 0;
        has_overworld_clock_id = false;
        has_time_sync = false;
        dayTime = 1000;
        dayTimeExact = 1000.0;
        dayTimeRate = 1.0f;
        send_config_client_setup();
    }
    else if (id == prof.s2c_play_container_close) {
        if (prof.container_id_is_varint) r.varint(); else r.u8();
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
    }
    else if (id == prof.s2c_play_container_set_content) {
        int containerId = prof.container_id_is_varint ? r.varint() : (int)r.u8();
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
    }
    else if (id == prof.s2c_play_container_set_data) {
        int containerId = prof.container_id_is_varint ? r.varint() : (int)r.u8();
        int prop = (int16_t)r.u16();
        int val = (int16_t)r.u16();
        if (r.ok && containerId == open_container_id.load()) {
            if (prop == 0) container_prop_lit_time = val;
            else if (prop == 1) container_prop_lit_duration = val;
            else if (prop == 2) container_prop_cook_time = val;
            else if (prop == 3) container_prop_cook_total = (val > 0 ? val : 200);
        }
    }
    else if (id == prof.s2c_play_container_set_slot) {
        int containerId = prof.container_id_is_varint ? r.varint() : (int)(int8_t)r.u8();
        int stateId = r.varint();
        int slot = (int16_t)r.u16();
        SlotItem item = read_item_stack(r);
        log_debug("[RECV_CONTAINER_SLOT] cid=" + std::to_string(containerId) + " state=" + std::to_string(stateId) + " slot=" + std::to_string(slot) +
                  " item=" + std::to_string(item.id) + " cnt=" + std::to_string(item.count) + " ok=" + std::to_string(r.ok));
        if (r.ok) {
            std::lock_guard<std::mutex> l(slotsMtx);
            if (containerId == -1 || slot == -1) {
                carried_item = item;
                carried_version++;
            } else if (containerId == -2) {
                if (slot >= 0 && slot < (int)player_slots.size()) {
                    player_slots[slot] = item;
                }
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
    }
    else if (prof.s2c_play_set_cursor_item >= 0 && id == prof.s2c_play_set_cursor_item) {
        SlotItem item = read_item_stack(r);
        log_debug("[RECV_CURSOR_ITEM] item=" + std::to_string(item.id) + " cnt=" + std::to_string(item.count) + " ok=" + std::to_string(r.ok));
        if (r.ok) {
            std::lock_guard<std::mutex> l(slotsMtx);
            carried_item = item;
            carried_version++;
        }
    }
    else if (prof.s2c_play_set_player_inv >= 0 && id == prof.s2c_play_set_player_inv) {
        int inv_slot = r.varint();
        SlotItem item = read_item_stack(r);
        log_debug("[RECV_PLAYER_INV] inv_slot=" + std::to_string(inv_slot) + " item=" + std::to_string(item.id) + " cnt=" + std::to_string(item.count) + " ok=" + std::to_string(r.ok));
        if (r.ok) {
            int container_slot = -1;
            if (inv_slot >= 0 && inv_slot < 9) container_slot = 36 + inv_slot;
            else if (inv_slot >= 9 && inv_slot < 36) container_slot = inv_slot;
            if (container_slot >= 0 && container_slot < (int)player_slots.size()) {
                std::lock_guard<std::mutex> l(slotsMtx);
                player_slots[container_slot] = item;
            }
        }
    }
    else if (id == prof.s2c_play_add_entity) {
        int eid = r.varint();
        uint8_t uuid[16] = {0};
        if (r.left() >= 16) {
            memcpy(uuid, r.p + r.o, 16);
            r.skip(16);
        }
        int type = mc_proto::remap().entity_s2c(r.varint());
        double x = r.f64(), y = r.f64(), z = r.f64();
        double evx = 0.0, evy = 0.0, evz = 0.0;
        float pitch = 0.0f, yaw = 0.0f, head_yaw = 0.0f;
        int data = 0;
        if (prof.entity_vel_uses_lp_vec3) {
            r.lp_vec3(evx, evy, evz);
            pitch = (float)(int8_t)r.u8() * (360.0f / 256.0f);
            yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
            head_yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
            data = r.varint();
        } else {
            pitch = (float)(int8_t)r.u8() * (360.0f / 256.0f);
            yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
            head_yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
            data = r.varint();
            int16_t svx = (int16_t)r.u16();
            int16_t svy = (int16_t)r.u16();
            int16_t svz = (int16_t)r.u16();
            evx = (double)svx / 8000.0;
            evy = (double)svy / 8000.0;
            evz = (double)svz / 8000.0;
        }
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
                std::lock_guard<std::mutex> sl(skinsMtx);
                auto sit = player_skins.find(ustr);
                if (sit != player_skins.end()) {
                    ent.skin_url = sit->second.url;
                    ent.is_slim = sit->second.is_slim;
                }
            }
            {
                std::lock_guard<std::mutex> l(entitiesMtx);
                auto old_it = entities.find(eid);
                if (old_it != entities.end() && old_it->second.death_time > 0.0f &&
                    memcmp(old_it->second.uuid, uuid, 16) == 0) {
                    // Do not resurrect already-dying entity with matching UUID
                } else {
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
            }
            log_debug("[RECV_ADD_ENTITY] eid=" + std::to_string(eid) + " type=" + std::to_string(type) +
                      " pos=(" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) +
                      ") vel=(" + std::to_string(evx) + ", " + std::to_string(evy) + ", " + std::to_string(evz) +
                      ") proj=" + std::to_string((int)ent.is_projectile) + " name=" + ent.name);
        }
    }
    else if (id == prof.s2c_play_animate) {
        int eid = r.varint();
        int action = r.u8();
        if (r.ok && (action == 0 || action == 2)) {
            std::lock_guard<std::mutex> l(entitiesMtx);
            auto it = entities.find(eid);
            if (it != entities.end()) it->second.swing_progress = 1.0f;
        }
    }
    else if (prof.s2c_play_hurt_anim >= 0 && id == prof.s2c_play_hurt_anim) {
        int eid = r.varint();
        float hyaw = r.f32();
        if (r.ok) {
            if (eid == entityId.load()) {
                self_hurt_pulse.store(true, std::memory_order_release);
            }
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
    }
    else if (id == prof.s2c_play_move_ent_pos) {
        int eid = r.varint();
        int16_t dx = (int16_t)r.u16();
        int16_t dy = (int16_t)r.u16();
        int16_t dz = (int16_t)r.u16();
        (void)r.u8(); // onGround
        if (r.ok) {
            std::lock_guard<std::mutex> l(entitiesMtx);
            auto it = entities.find(eid);
            if (it != entities.end()) {
                Entity& ent = it->second;
                ent.prev_x = ent.x; ent.prev_y = ent.y; ent.prev_z = ent.z;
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
    }
    else if (id == prof.s2c_play_move_ent_pos_rot) {
        int eid = r.varint();
        int16_t dx = (int16_t)r.u16();
        int16_t dy = (int16_t)r.u16();
        int16_t dz = (int16_t)r.u16();
        float yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
        float pitch = (float)(int8_t)r.u8() * (360.0f / 256.0f);
        (void)r.u8(); // onGround
        if (r.ok) {
            std::lock_guard<std::mutex> l(entitiesMtx);
            auto it = entities.find(eid);
            if (it != entities.end()) {
                Entity& ent = it->second;
                ent.prev_x = ent.x; ent.prev_y = ent.y; ent.prev_z = ent.z;
                ent.x = apply_vec_delta(ent.x, dx);
                ent.y = apply_vec_delta(ent.y, dy);
                ent.z = apply_vec_delta(ent.z, dz);
                ent.yaw = yaw; ent.pitch = pitch;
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
    }
    else if (id == prof.s2c_play_move_ent_rot) {
        int eid = r.varint();
        float yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
        float pitch = (float)(int8_t)r.u8() * (360.0f / 256.0f);
        (void)r.u8(); // onGround
        if (r.ok) {
            std::lock_guard<std::mutex> l(entitiesMtx);
            auto it = entities.find(eid);
            if (it != entities.end()) {
                Entity& ent = it->second;
                ent.yaw = yaw; ent.pitch = pitch;
                if (ent.is_projectile && ent.lerp_steps <= 0) ent.lerp_steps = 2;
            }
        }
    }
    else if (id == prof.s2c_play_rotate_head) {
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
    }
    else if (id == prof.s2c_play_remove_entities) {
        int count = r.varint();
        std::lock_guard<std::mutex> l(entitiesMtx);
        for (int i = 0; i < count && r.ok; i++) {
            int eid = r.varint();
            entities.erase(eid);
            pending_entity_items.erase(eid);
            pending_entity_equipment.erase(eid);
            log_debug("[RECV_REMOVE_ENTITY] eid=" + std::to_string(eid));
        }
    }
    else if (id == prof.s2c_play_teleport_entity) {
        int eid = r.varint();
        double x = 0.0, y = 0.0, z = 0.0, vx = 0.0, vy = 0.0, vz = 0.0;
        float yaw = 0.0f, pitch = 0.0f;
        int relatives = 0;
        if (prof.teleport_uses_pos_move_rot) {
            x = r.f64(); y = r.f64(); z = r.f64();
            vx = r.f64(); vy = r.f64(); vz = r.f64();
            yaw = r.f32(); pitch = r.f32();
            relatives = r.i32();
            (void)r.u8(); // onGround
        } else {
            x = r.f64(); y = r.f64(); z = r.f64();
            yaw = (float)(int8_t)r.u8() * (360.0f / 256.0f);
            pitch = (float)(int8_t)r.u8() * (360.0f / 256.0f);
            (void)r.u8(); // onGround
        }
        if (r.ok) {
            std::lock_guard<std::mutex> l(entitiesMtx);
            auto it = entities.find(eid);
            if (it != entities.end()) {
                Entity& ent = it->second;
                ent.prev_x = ent.x; ent.prev_y = ent.y; ent.prev_z = ent.z;
                ent.x = (relatives & 1) ? ent.x + x : x;
                ent.y = (relatives & 2) ? ent.y + y : y;
                ent.z = (relatives & 4) ? ent.z + z : z;
                ent.yaw = (relatives & 8) ? ent.yaw + yaw : yaw;
                ent.pitch = (relatives & 16) ? ent.pitch + pitch : pitch;
                if (prof.teleport_uses_pos_move_rot) {
                    ent.mvx = (relatives & 32) ? ent.mvx + vx : vx;
                    ent.mvy = (relatives & 64) ? ent.mvy + vy : vy;
                    ent.mvz = (relatives & 128) ? ent.mvz + vz : vz;
                }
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
    }
    else if (prof.s2c_play_entity_pos_sync >= 0 && id == prof.s2c_play_entity_pos_sync) {
        int eid = r.varint();
        double x = r.f64(), y = r.f64(), z = r.f64();
        double vx = r.f64(), vy = r.f64(), vz = r.f64();
        float yaw = r.f32(), pitch = r.f32();
        (void)r.u8(); // onGround
        if (r.ok) {
            std::lock_guard<std::mutex> l(entitiesMtx);
            auto it = entities.find(eid);
            if (it != entities.end()) {
                Entity& ent = it->second;
                ent.prev_x = ent.x; ent.prev_y = ent.y; ent.prev_z = ent.z;
                ent.x = x; ent.y = y; ent.z = z;
                ent.yaw = yaw; ent.pitch = pitch;
                ent.mvx = vx; ent.mvy = vy; ent.mvz = vz;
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
    }
    else if (id == prof.s2c_play_level_event) {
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
    }
    else if (id == prof.s2c_play_take_item) {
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
    }
    else if (id == prof.s2c_play_set_entity_data) {
        const int shift = prof.eds_has_nbt_16 ? 1 : 0;
        const int opt_gp = prof.eds_opt_global_pos;
        const int vec3_id = prof.eds_vec3;
        const bool has_particles_list = (prof.slot_format >= 2);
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
                    } else if (index == 16) {
                        std::lock_guard<std::mutex> l(entitiesMtx);
                        auto it = entities.find(eid);
                        if (it != entities.end() && it->second.type == 32) {
                            it->second.creeper_swell = (int8_t)iv;
                        }
                    }
                }
            } else if (type_id == 2) { // LONG
                r.varlong();
            } else if (type_id == 3) { // FLOAT
                float fv = r.f32();
                if (r.ok && index == 9 && eid != entityId.load() && fv <= 0.0f) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end() && !it->second.is_item && !it->second.is_projectile &&
                        it->second.death_time <= 0.0f) {
                        it->second.death_time = 0.001f;
                    }
                }
            } else if (type_id == 4) { // STRING
                r.str();
            } else if (type_id == 5) { // COMPONENT
                read_text_component(r);
            } else if (type_id == 6) { // OPTIONAL_COMPONENT
                if (r.u8()) {
                    std::string cname = read_text_component(r);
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
                } else if (r.ok && index == 16) {
                    std::lock_guard<std::mutex> l(entitiesMtx);
                    auto it = entities.find(eid);
                    if (it != entities.end()) {
                        int et = it->second.type;
                        if (et == 151 || et == 67 || et == 38 || et == 154 || et == 155) {
                            it->second.is_baby = (bv != 0);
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
            } else if (type_id == 13) { // OPTIONAL_LIVING_ENTITY_REFERENCE / OPTIONAL_UUID
                if (r.u8()) r.skip(16);
            } else if (type_id == 14 || type_id == 15) { // BLOCK_STATE / OPTIONAL_BLOCK_STATE
                r.varint();
            } else if (prof.eds_has_nbt_16 && type_id == 16) { // COMPOUND_TAG (<=1.21.8)
                skip_nbt_root(r);
            } else if (type_id == 16 + shift) { // PARTICLE
                skip_particle_options(r);
            } else if (has_particles_list && type_id == 17 + shift) { // PARTICLES (list, >=1.20.5)
                int pcnt = r.varint();
                for (int pi = 0; pi < pcnt && r.ok; pi++) skip_particle_options(r);
            } else if (type_id == (has_particles_list ? 18 + shift : 18)) { // VILLAGER_DATA
                r.varint(); r.varint(); r.varint();
            } else if (type_id == opt_gp) { // OPTIONAL_GLOBAL_POS
                if (r.u8()) { r.str(); r.u64(); }
            } else if (type_id == vec3_id) { // VECTOR3
                r.f32(); r.f32(); r.f32();
            } else if (type_id == vec3_id + 1) { // QUATERNION
                r.f32(); r.f32(); r.f32(); r.f32();
            } else if ((type_id >= (has_particles_list ? 19 + shift : 19) && type_id < opt_gp) ||
                       (type_id > opt_gp && type_id < vec3_id) ||
                       (vec3_id == 39 && type_id == 42)) {
                r.varint();
            } else {
                break;
            }
        }
    }
}
