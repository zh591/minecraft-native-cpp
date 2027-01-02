#include "client.hpp"

// ------------------------------------------------------------------ skin helpers
std::string NetClient::base64_decode(const std::string& in) {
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

bool NetClient::parse_skin_property(const std::string& b64, PlayerSkinInfo& out) {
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

// ------------------------------------------------------------------ connection lifecycle
void NetClient::send_client_info_packet(int pkt_id, int dist) {
    if (pkt_id < 0) return;
    int clamped = std::clamp(dist, 2, 32);
    Writer ci;
    ci.str("zh_cn");
    ci.u8((uint8_t)clamped);
    ci.varint(0);
    ci.u8(1);
    ci.u8(0x7F);
    ci.varint(1);
    ci.u8(0);
    ci.u8(1);
    if (mc_proto::active().client_info_has_particle_status) {
        ci.varint(0);
    }
    send_packet(pkt_id, ci.b);
}

void NetClient::send_config_client_setup() {
    send_client_info_packet(mc_proto::active().c2s_cfg_client_info, view_distance.load());
    if (mc_proto::active().c2s_cfg_custom_payload >= 0) {
        Writer br; br.str("minecraft:brand"); br.str("vanilla");
        send_packet(mc_proto::active().c2s_cfg_custom_payload, br.b);
    }
    flush_out();
}

void NetClient::connect_to(const std::string& h, uint16_t p, const std::string& name) {
    disconnect();
    reset_movement_attributes();
    last_sent_sneak_ = false;
    self_hurt_pulse.store(false, std::memory_order_release);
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

void NetClient::disconnect() {
    running = false;
    last_sent_sneak_ = false;
    self_hurt_pulse.store(false, std::memory_order_release);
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

void NetClient::drain_play_packets(const std::function<void(const TeleportData&)>& on_teleport,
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

// ------------------------------------------------------------------ serverbound play senders
void NetClient::send_client_information(int dist) {
    int clamped = std::clamp(dist, 2, 32);
    view_distance.store(clamped);
    if (state == PLAY) {
        send_client_info_packet(mc_proto::active().c2s_play_client_info, clamped);
    }
}

void NetClient::send_move(double x, double y, double z, float yaw, float pitch, bool onGround, bool hcol) {
    if (state != PLAY) return;
    {
        std::lock_guard<std::mutex> l(sync.m);
        sync.cur_x = x; sync.cur_y = y; sync.cur_z = z;
        sync.cur_yaw = yaw; sync.cur_pitch = pitch;
    }
    log_debug("[SEND_MOVE] pos=(" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) +
              ") yaw=" + std::to_string(yaw) + " pitch=" + std::to_string(pitch) + " ground=" + std::to_string(onGround));
    const auto& prof = mc_proto::active();
    uint8_t fl = (onGround ? 1 : 0) | ((hcol && prof.move_flags_has_hcol) ? 2 : 0);
    Writer w; w.f64(x); w.f64(y); w.f64(z); w.f32(yaw); w.f32(pitch); w.u8(fl);
    send_play(prof.c2s_play_move_pos_rot, w);
}

void NetClient::send_tick_end() {
    if (state == PLAY && mc_proto::active().c2s_play_client_tick_end >= 0) {
        Writer w;
        send_play(mc_proto::active().c2s_play_client_tick_end, w);
    }
}

void NetClient::send_teleport_ack(int tid, double x, double y, double z, float yaw, float pitch) {
    if (state != PLAY) return;
    { Writer w; w.varint(tid); send_packet(mc_proto::active().c2s_play_accept_tp, w.b); }
    Writer mw;
    mw.f64(x); mw.f64(y); mw.f64(z);
    mw.f32(yaw); mw.f32(pitch);
    mw.u8(0);
    send_play(mc_proto::active().c2s_play_move_pos_rot, mw);
    log_debug("[SEND_ACCEPT] tid=" + std::to_string(tid));
    log_debug("[SEND_TELEPORT_CONFIRM] pos=(" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) + ")");
    flush_out();
}

void NetClient::send_move_ex(double x, double y, double z, float yaw, float pitch, bool onGround, bool hcol, bool hasPos, bool hasRot) {
    if (state != PLAY) return;
    {
        std::lock_guard<std::mutex> l(sync.m);
        if (hasPos) { sync.cur_x = x; sync.cur_y = y; sync.cur_z = z; }
        if (hasRot) { sync.cur_yaw = yaw; sync.cur_pitch = pitch; }
    }
    const auto& prof = mc_proto::active();
    Writer w;
    uint8_t fl = (onGround ? 1 : 0) | ((hcol && prof.move_flags_has_hcol) ? 2 : 0);
    int id;
    if (hasPos && hasRot) { w.f64(x); w.f64(y); w.f64(z); w.f32(yaw); w.f32(pitch); id = prof.c2s_play_move_pos_rot; }
    else if (hasPos)      { w.f64(x); w.f64(y); w.f64(z); id = prof.c2s_play_move_pos; }
    else if (hasRot)      { w.f32(yaw); w.f32(pitch); id = prof.c2s_play_move_rot; }
    else                  { id = prof.c2s_play_move_status; }
    w.u8(fl);
    send_play(id, w);
    log_debug("[SEND_MOVE_EX] id=" + std::to_string(id) + " pos=(" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) +
              ") yaw=" + std::to_string(yaw) + " pitch=" + std::to_string(pitch) + " ground=" + std::to_string(onGround));
}

void NetClient::send_input(uint8_t flags) {
    if (state != PLAY) return;
    const auto& prof = mc_proto::active();
    if (!prof.has_player_input_flags) {
        bool sneak = (flags & 32) != 0;
        if (sneak != last_sent_sneak_) {
            last_sent_sneak_ = sneak;
            send_raw_player_command(sneak ? 0 : 1);
        }
        return;
    }
    Writer w; w.u8(flags);
    send_play(prof.c2s_play_player_input, w);
}

void NetClient::send_raw_player_command(int raw_action) {
    if (state != PLAY || mc_proto::active().c2s_play_player_cmd < 0) return;
    Writer w; w.varint(entityId); w.varint(raw_action); w.varint(0);
    send_play(mc_proto::active().c2s_play_player_cmd, w);
}

void NetClient::send_player_command(int action) {
    if (state != PLAY) return;
    if (mc_proto::active().player_cmd_has_shift_actions && action >= 0 && action <= 6) {
        action += 2;
    }
    send_raw_player_command(action);
}

void NetClient::send_abilities(bool flying) {
    if (state != PLAY) return;
    Writer w; w.u8(flying ? 2 : 0);
    send_play(mc_proto::active().c2s_play_abilities, w);
}

void NetClient::send_chat(const std::string& msg) {
    if (state != PLAY || msg.empty()) return;
    const auto& prof = mc_proto::active();
    Writer w;
    if (msg[0] == '/') {
        w.str(msg.substr(1));
        if (prof.chat_cmd_is_signed_1204) {
            w.u64((uint64_t)time(nullptr) * 1000);
            w.u64(0);          // salt
            w.varint(0);       // argument signatures count
            w.varint(0);       // last seen offset
            w.u8(0); w.u8(0); w.u8(0); // ack bitset (20 bits)
        }
        send_play(prof.c2s_play_chat_cmd, w);
    } else {
        w.str(msg);
        w.u64((uint64_t)time(nullptr) * 1000); w.u64(0);
        w.u8(0);          // no signature
        w.varint(0);      // last seen offset
        w.u8(0); w.u8(0); w.u8(0);   // acknowledged bitset (20 bits)
        if (prof.chat_has_last_seen_checksum) {
            w.u8(0);      // IGNORE_CHECKSUM (>=770)
        }
        send_play(prof.c2s_play_chat_msg, w);
    }
}

int NetClient::send_command_suggestion(const std::string& cmd) {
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

void NetClient::send_swing() {
    if (state != PLAY) return;
    Writer w;
    if (!mc_proto::active().c2s_punch_is_zero_bytes) w.varint(0);
    send_play(mc_proto::active().c2s_play_swing, w);
}

void NetClient::send_block_action(int action, int x, int y, int z, int face) {
    if (state != PLAY) return;
    Writer w; w.varint(action); w.u64(pack_pos(x, y, z)); w.u8((uint8_t)face); w.varint(++sequence);
    send_play(mc_proto::active().c2s_play_action, w);
}

void NetClient::send_place(int x, int y, int z, int face, float cx, float cy, float cz, int hand) {
    if (state != PLAY) return;
    Writer w; w.varint(hand); w.u64(pack_pos(x, y, z)); w.varint(face);
    w.f32(cx); w.f32(cy); w.f32(cz); w.u8(0);
    if (mc_proto::active().block_hit_has_world_border) w.u8(0);
    w.varint(++sequence);
    send_play(mc_proto::active().c2s_play_use_item_on, w);
}

void NetClient::send_use_item(int hand, float y_rot, float x_rot) {
    if (state != PLAY) return;
    Writer w;
    w.varint(hand);          // 0 = MAIN_HAND, 1 = OFF_HAND
    w.varint(++sequence);    // sequence ID
    if (mc_proto::active().use_item_has_rot) {
        w.f32(y_rot);        // yRot (yaw in degrees)
        w.f32(x_rot);        // xRot (pitch in degrees)
    }
    send_play(mc_proto::active().c2s_play_use_item, w);
}

void NetClient::send_held_slot(int slot) {
    if (state != PLAY) return;
    Writer w; w.u16((uint16_t)slot);
    send_play(mc_proto::active().c2s_play_set_carried, w);
}

void NetClient::send_drop_held(bool full_stack) { send_block_action(full_stack ? 3 : 4, 0, 0, 0, 0); }
void NetClient::send_swap_offhand() { send_block_action(6, 0, 0, 0, 0); }

void NetClient::send_change_game_mode(int mode) {
    if (state != PLAY || mc_proto::active().c2s_play_change_gamemode < 0) return;
    Writer w;
    w.varint(std::clamp(mode, 0, 3));
    send_play(mc_proto::active().c2s_play_change_gamemode, w);
    log_debug("[SEND_CHANGE_GAMEMODE] mode=" + std::to_string(mode));
}

void NetClient::send_pick_item_from_block(int x, int y, int z, bool include_data) {
    if (state != PLAY || mc_proto::active().c2s_play_pick_block < 0) return;
    Writer w;
    w.u64(pack_pos(x, y, z));
    w.u8(include_data ? 1 : 0);
    send_play(mc_proto::active().c2s_play_pick_block, w);
}

void NetClient::send_set_creative_slot(int slot, const SlotItem& item) {
    if (state != PLAY) return;
    Writer w;
    w.u16((uint16_t)(int16_t)slot);
    if (mc_proto::active().slot_format <= 1) {
        write_nbt_slot(w, item);
    } else {
        write_component_slot(w, item);
    }
    send_play(mc_proto::active().c2s_play_set_creative_slot, w);
}

void NetClient::send_attack(int target_eid) {
    if (state != PLAY) return;
    const auto& prof = mc_proto::active();
    Writer w;
    if (prof.has_separate_attack_packet) {
        w.varint(target_eid);
        send_play(prof.c2s_play_attack, w);
    } else {
        w.varint(target_eid);
        w.varint(1); // INTERACT action: ATTACK
        w.u8(0);     // sneaking = false
        send_play(prof.c2s_play_interact, w);
    }
    send_swing();
    log_debug("[SEND_ATTACK] eid=" + std::to_string(target_eid));
}

void NetClient::send_interact_entity(int target_eid, int hand, double lx, double ly, double lz, bool sneaking) {
    if (state != PLAY) return;
    const auto& prof = mc_proto::active();
    Writer w;
    if (prof.has_separate_attack_packet) {
        w.varint(target_eid);
        w.varint(hand);
        w.lp_vec3(lx, ly, lz);
        w.u8(sneaking ? 1 : 0);
        send_play(prof.c2s_play_interact, w);
    } else {
        w.varint(target_eid);
        w.varint(2); // INTERACT action: INTERACT_AT
        w.f32((float)lx);
        w.f32((float)ly);
        w.f32((float)lz);
        w.varint(hand);
        w.u8(sneaking ? 1 : 0);
        send_play(prof.c2s_play_interact, w);
    }
    log_debug("[SEND_INTERACT] eid=" + std::to_string(target_eid) + " hand=" + std::to_string(hand) +
              " loc=(" + std::to_string(lx) + "," + std::to_string(ly) + "," + std::to_string(lz) + ")");
}

void NetClient::send_respawn() {
    if (state != PLAY) return;
    Writer w;
    w.varint(0); // PERFORM_RESPAWN action (0)
    send_play(mc_proto::active().c2s_play_client_cmd, w);
    log_debug("[SEND_RESPAWN]");
}

void NetClient::send_container_click(int cid, int stateId, int slot, int button, int mode, const SlotItem& item,
                                     const std::vector<std::pair<short, SlotItem>>& changed) {
    if (state != PLAY) return;
    const auto& prof = mc_proto::active();
    Writer w;
    if (prof.container_id_is_varint) w.varint(cid); else w.u8((uint8_t)cid);
    w.varint(stateId);
    w.u16((uint16_t)slot);
    w.u8((uint8_t)button);
    w.varint(mode);
    w.varint((int32_t)changed.size());
    for (const auto& kv : changed) {
        w.u16((uint16_t)kv.first);
        if (prof.slot_format <= 1) {
            write_nbt_slot(w, kv.second);
        } else if (prof.slot_format <= 5) {
            write_component_slot(w, kv.second);
        } else {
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
    }
    if (prof.slot_format <= 1) {
        write_nbt_slot(w, item);
    } else if (prof.slot_format <= 5) {
        write_component_slot(w, item);
    } else {
        // HashedStack STREAM_CODEC: Optional<ActualItem>
        if (item.id > 0 && item.count > 0) {
            w.u8(1);
            w.varint(mc_proto::remap().item_c2s(item.id));
            w.varint(item.count);
            w.varint(0);
            w.varint(0);
        } else {
            w.u8(0);
        }
    }
    send_play(prof.c2s_play_container_click, w);
    log_debug("[SEND_CONTAINER_CLICK] cid=" + std::to_string(cid) + " state=" + std::to_string(stateId) +
              " slot=" + std::to_string(slot) + " btn=" + std::to_string(button) + " mode=" + std::to_string(mode) +
              " changed=" + std::to_string(changed.size()) + " carried_id=" + std::to_string(item.id) + " carried_cnt=" + std::to_string(item.count));
}

void NetClient::send_close_container(int cid) {
    if (state == PLAY) {
        Writer w;
        if (mc_proto::active().container_id_is_varint) w.varint(cid); else w.u8((uint8_t)cid);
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

std::vector<std::string> NetClient::get_player_names() {
    std::lock_guard<std::mutex> l(skinsMtx);
    std::vector<std::string> out;
    out.reserve(names.size());
    for (const auto& kv : names) out.push_back(kv.second);
    return out;
}

bool NetClient::get_player_skin_by_name(const std::string& target_name, std::string& out_url, bool& out_slim) {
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

// ------------------------------------------------------------------ crypto & framing
void NetClient::free_crypto() {
#ifndef MC_NO_OPENSSL
    if (enc) { EVP_CIPHER_CTX_free(enc); enc = nullptr; }
    if (dec) { EVP_CIPHER_CTX_free(dec); dec = nullptr; }
#endif
}

std::vector<uint8_t> NetClient::build_frame(int id, const std::vector<uint8_t>& payload) {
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

void NetClient::encrypt_and_send_locked(const std::vector<uint8_t>& plain) {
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

void NetClient::send_packet(int id, const std::vector<uint8_t>& payload) {
    if (id < 0) return;
    std::vector<uint8_t> frame = build_frame(id, payload);
    std::lock_guard<std::mutex> l(sendMtx);
    if (sock == mc_plat::INVALID_SOCK) return;
    if (state == PLAY) {
        outBuf.insert(outBuf.end(), frame.begin(), frame.end());
        return;
    }
    encrypt_and_send_locked(frame);
}

void NetClient::send_immediate(int id, const std::vector<uint8_t>& payload) {
    if (id < 0) return;
    std::vector<uint8_t> frame = build_frame(id, payload);
    std::lock_guard<std::mutex> l(sendMtx);
    encrypt_and_send_locked(frame);
}

void NetClient::flush_out() {
    std::lock_guard<std::mutex> l(sendMtx);
    if (sock == mc_plat::INVALID_SOCK || outBuf.empty()) return;
    encrypt_and_send_locked(outBuf);
    outBuf.clear();
}

bool NetClient::recv_exact(uint8_t* buf, size_t n) {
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

bool NetClient::recv_varint(int32_t& out) {
    int32_t r = 0; int s = 0;
    while (true) {
        uint8_t b; if (!recv_exact(&b, 1)) return false;
        r |= (b & 0x7F) << s; if (!(b & 0x80)) break; s += 7; if (s >= 35) return false;
    }
    out = r; return true;
}

bool NetClient::read_packet(int& id, std::vector<uint8_t>& data) {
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

// ------------------------------------------------------------------ main loop, login & config
void NetClient::fail(const std::string& msg) {
    log_debug("[FAIL] " + msg);
    set_status(msg);
    add_chat("[disconnect] " + msg);
    state = DISCONNECTED;
    running = false;
}

int NetClient::probe_server_protocol(const std::string& h, uint16_t p) {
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

void NetClient::run() {
    log_debug("[RUN] Starting client thread to " + host + ":" + std::to_string(port) + " user=" + user);
    mc_plat::net_init();

    int chosen_pv = 776;
    if (protocol_override != 0) {
        chosen_pv = mc_proto::is_supported_protocol(protocol_override) ? protocol_override : 776;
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
    {
        Writer w;
        w.varint(mc_proto::active().protocol_version);
        w.str(host);
        w.u16(port);
        w.varint(2);
        send_packet(0, w.b);
    }
    {
        Writer w;
        w.str(user);
        uint8_t uuid[16];
#ifndef MC_NO_OPENSSL
        RAND_bytes(uuid, 16);
#else
        mc_plat::fill_random_bytes(uuid, 16);
#endif
        uuid[6] = (uuid[6] & 0x0F) | 0x30;
        uuid[8] = (uuid[8] & 0x3F) | 0x80;
        if (!mc_proto::active().has_config_phase) w.u8(1); // 1.20.1 hasUUID = true
        w.bytes(uuid, 16);
        send_packet(mc_proto::active().c2s_login_hello, w.b);
    }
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
        const auto& prof = mc_proto::active();
        if (st == LOGIN) { in_bundle = false; bundle_buf.clear(); on_login(id, r); }
        else if (st == CONFIG) { in_bundle = false; bundle_buf.clear(); on_config(id, r, data); }
        else if (st == PLAY) {
            static int s_logged_packets = 0;
            if (id == prof.s2c_play_set_action_bar || id == prof.s2c_play_system_chat) {
                log_debug("[RECV_ACTION_OR_CHAT] id=" + std::to_string(id) + " len=" + std::to_string(data.size()));
            } else if (id != prof.s2c_play_chunk && id != prof.s2c_play_section_blocks_update &&
                       id != prof.s2c_play_block_update && id != prof.s2c_play_keep_alive && s_logged_packets < 200) {
                s_logged_packets++;
                log_debug("[RECV_PLAY_PACKET] id=" + std::to_string(id) + " len=" + std::to_string(data.size()));
            }
            if (prof.s2c_play_bundle >= 0 && id == prof.s2c_play_bundle) {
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
            } else if (prof.s2c_play_keep_alive >= 0 && id == prof.s2c_play_keep_alive) {
                Writer w; w.u64(r.u64());
                if (r.ok) send_immediate(prof.c2s_play_keep_alive, w.b);
            } else if (prof.s2c_play_disconnect >= 0 && id == prof.s2c_play_disconnect) {
                in_bundle = false; bundle_buf.clear();
                fail("Kicked: " + read_text_component(r));
            } else if (prof.s2c_play_start_config >= 0 && id == prof.s2c_play_start_config) {
                in_bundle = false; bundle_buf.clear();
                reset_for_server_switch();
                Writer w; send_immediate(prof.c2s_play_cfg_ack, w.b);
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

void NetClient::on_login(int id, Reader& r) {
    const auto& prof = mc_proto::active();
    if (prof.s2c_login_disconnect >= 0 && id == prof.s2c_login_disconnect) {
        fail("Login refused: " + unwrap_json_text(r.str()));
    } else if (prof.s2c_login_hello >= 0 && id == prof.s2c_login_hello) {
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
        send_packet(prof.c2s_login_key, w.b);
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
    } else if (prof.has_login_apply_options && prof.s2c_login_apply_options >= 0 && id == prof.s2c_login_apply_options) {
        (void)r.u8();
        Writer w;
        send_packet(prof.c2s_login_options_applied, w.b);
    } else if (prof.s2c_login_compression >= 0 && id == prof.s2c_login_compression) {
        compression.store(r.varint());
    } else if (prof.s2c_login_finished >= 0 && id == prof.s2c_login_finished) {
        overworld_clock_id = 0;
        has_overworld_clock_id = false;
        has_time_sync = false;
        dayTime = 1000;
        dayTimeExact = 1000.0;
        dayTimeRate = 1.0f;
        if (!prof.has_config_phase) {
            // 1.20.1 skips LOGIN_ACK and CONFIGURATION phase.
            // Do NOT send PLAY packets here: the server switches its inbound decoder
            // from LOGIN (3 packets) to PLAY after sending LOGIN_FINISHED, right before
            // sending S2C LOGIN. We send ClientInformation + Brand inside s2c_play_login.
            state = PLAY;
            set_status("Joining world ...");
        } else {
            Writer w; send_packet(prof.c2s_login_ack, w.b);
            state = CONFIG;
            set_status("Configuring ...");
            send_config_client_setup();
        }
    }
}

void NetClient::on_config(int id, Reader& r, const std::vector<uint8_t>& data) {
    const auto& prof = mc_proto::active();
    if (prof.s2c_cfg_disconnect >= 0 && id == prof.s2c_cfg_disconnect) {
        fail("Disconnected: " + read_text_component(r));
    } else if (prof.s2c_cfg_finish >= 0 && id == prof.s2c_cfg_finish) {
        Writer w; send_packet(prof.c2s_cfg_finish, w.b);
        state = PLAY;
        set_status("Joined world");
    } else if (prof.s2c_cfg_keep_alive >= 0 && id == prof.s2c_cfg_keep_alive) {
        Writer w; w.bytes(data.data(), data.size());
        send_packet(prof.c2s_cfg_keep_alive, w.b);
    } else if (prof.s2c_cfg_ping >= 0 && id == prof.s2c_cfg_ping) {
        Writer w; w.bytes(data.data(), data.size());
        send_packet(prof.c2s_cfg_pong, w.b);
    } else if (prof.s2c_cfg_registry_data >= 0 && id == prof.s2c_cfg_registry_data) {
        if (prof.cfg_registry_is_monolithic_nbt) {
            skip_nbt_root(r);
            log_debug("[CONFIG_REG] skipped monolithic NBT registry");
            return;
        }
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
    } else if (prof.s2c_cfg_select_known_packs >= 0 && id == prof.s2c_cfg_select_known_packs) {
        Writer w; w.bytes(data.data(), data.size());
        send_packet(prof.c2s_cfg_select_known_packs, w.b);
    } else if (prof.s2c_cfg_code_of_conduct >= 0 && id == prof.s2c_cfg_code_of_conduct) {
        Writer w; send_packet(prof.c2s_cfg_accept_coc, w.b);
    }
}
