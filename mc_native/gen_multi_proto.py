"""
Generate exact multi-version protocol tables & PMAP v2 registry remappers
for 15 mainstream Minecraft Java Edition versions:
  26.4 (778) .. 1.20.1 (763)

Base internal registry version: 26.2 (776) (matches mc_native/data/blocks.bin, atlas.rgba, item_names.txt, etc.)

Packet ID sources:
  - 1.21.1 (767) .. 26.4 (778): official Mojang reports/packets.json
  - 1.20.6 (766): ViaVersion 1.20.5 enums (cross-checked 0 diffs vs 1.21.1 packets.json for all 122 CB & 58 SB)
  - 1.20.4 (765): ViaVersion 1.20.3 play + 1.20.3/1.20.2 config + base login enums
  - 1.20.1 (763): ViaVersion 1.19.4 play + base login enums (no config phase)

Outputs:
  - mc_native/src/protocol_tables.hpp
  - mc_native/data/proto_map_<pv>.bin (PMAP v2, 14 files for all pv != 776)
"""
import json
import pathlib
import struct

ROOT = pathlib.Path(__file__).resolve().parent.parent
DATA_DIR = ROOT / "mc_native" / "data"
SRC_DIR = ROOT / "mc_native" / "src"
REPORTS_DIR = pathlib.Path(
    r"C:\Users\Administrator\.gemini\antigravity\brain\ee2cbb86-b131-4e5c-a5af-dc087d479552\scratch\mc_reports"
)

BASE_PV = 776
BASE_VER = "26.2"

# Sorted descending (newest first) for UI cycling and ALL_PROFILES[]
VERSIONS = [
    (778, "26.4"),
    (777, "26.3"),
    (776, "26.2"),
    (775, "26.1"),
    (774, "1.21.11"),
    (773, "1.21.10"),
    (772, "1.21.8"),
    (771, "1.21.6"),
    (770, "1.21.5"),
    (769, "1.21.4"),
    (768, "1.21.3"),
    (767, "1.21.1"),
    (766, "1.20.6"),
    (765, "1.20.4"),
    (763, "1.20.1"),
]

# Legacy 0-byte unit data components (pre-1.21.5 / pre-1.21.2) mapped to 0xFFFE in c_s2c
LEGACY_UNIT_COMPONENTS = {
    "hide_additional_tooltip",
    "hide_tooltip",
    "fire_resistant",
}

# Verified EntityDataSerializers IDs (from ViaVersion EntityDataTypes* + javap on 26.1-26.4)
EDS_TABLE = {
    763: (True, 23, 26),   # 1.20.1
    765: (True, 23, 26),   # 1.20.4
    766: (True, 25, 29),   # 1.20.6
    767: (True, 25, 29),   # 1.21.1
    768: (True, 25, 29),   # 1.21.3
    769: (True, 25, 29),   # 1.21.4
    770: (True, 29, 33),   # 1.21.5
    771: (True, 29, 33),   # 1.21.6
    772: (True, 29, 33),   # 1.21.8
    773: (False, 28, 34),  # 1.21.10
    774: (False, 29, 35),  # 1.21.11
    775: (False, 33, 39),  # 26.1
    776: (False, 33, 39),  # 26.2
    777: (False, 33, 39),  # 26.3
    778: (False, 33, 39),  # 26.4
}

# Slot wire format enum:
#   0 = NbtNamed (1.20.1)
#   1 = NbtNameless (1.20.4)
#   2 = Comp1206 (1.20.6)
#   3 = Comp1211 (1.21.1)
#   4 = Comp1212_1213 (1.21.3)
#   5 = Comp1214 (1.21.4)
#   6 = Comp1215 (1.21.5)
#   7 = Comp1216_1218 (1.21.6..1.21.8)
#   8 = Comp1219+ (1.21.10..26.4)
SLOT_FORMAT = {
    763: 0,
    765: 1,
    766: 2,
    767: 3,
    768: 4,
    769: 5,
    770: 6,
    771: 7,
    772: 7,
    773: 8,
    774: 8,
    775: 8,
    776: 8,
    777: 8,
    778: 8,
}


def _enum_to_map(names: list[str]) -> dict[str, int]:
    return {n.lower(): i for i, n in enumerate(names)}


# --- Embedded verified ViaVersion packet ID tables for versions predating reports/packets.json ---

# 1.20.1 (763) — ClientboundPackets1_19_4 / ServerboundPackets1_19_4 + Base Login (no config phase)
VIA_763 = {
    "login": {
        "clientbound": _enum_to_map([
            "login_disconnect", "hello", "game_profile", "login_compression", "custom_query",
        ]),
        "serverbound": _enum_to_map([
            "hello", "key", "custom_query_answer",
        ]),
    },
    "configuration": {"clientbound": {}, "serverbound": {}},
    "play": {
        "clientbound": _enum_to_map([
            "bundle_delimiter", "add_entity", "add_experience_orb", "add_player", "animate",
            "award_stats", "block_changed_ack", "block_destruction", "block_entity_data",
            "block_event", "block_update", "boss_event", "change_difficulty", "chunks_biomes",
            "clear_titles", "command_suggestions", "commands", "container_close",
            "container_set_content", "container_set_data", "container_set_slot", "cooldown",
            "custom_chat_completions", "custom_payload", "damage_event", "delete_chat",
            "disconnect", "disguised_chat", "entity_event", "explode", "forget_level_chunk",
            "game_event", "horse_screen_open", "hurt_animation", "initialize_border", "keep_alive",
            "level_chunk_with_light", "level_event", "level_particles", "light_update", "login",
            "map_item_data", "merchant_offers", "move_entity_pos", "move_entity_pos_rot",
            "move_entity_rot", "move_vehicle", "open_book", "open_screen", "open_sign_editor",
            "ping", "place_ghost_recipe", "player_abilities", "player_chat", "player_combat_end",
            "player_combat_enter", "player_combat_kill", "player_info_remove", "player_info_update",
            "player_look_at", "player_position", "recipe", "remove_entities", "remove_mob_effect",
            "resource_pack", "respawn", "rotate_head", "section_blocks_update",
            "select_advancements_tab", "server_data", "set_action_bar_text", "set_border_center",
            "set_border_lerp_size", "set_border_size", "set_border_warning_delay",
            "set_border_warning_distance", "set_camera", "set_carried_item",
            "set_chunk_cache_center", "set_chunk_cache_radius", "set_default_spawn_position",
            "set_display_objective", "set_entity_data", "set_entity_link", "set_entity_motion",
            "set_equipment", "set_experience", "set_health", "set_objective", "set_passengers",
            "set_player_team", "set_score", "set_simulation_distance", "set_subtitle_text",
            "set_time", "set_title_text", "set_titles_animation", "sound_entity", "sound",
            "stop_sound", "system_chat", "tab_list", "tag_query", "take_item_entity",
            "teleport_entity", "update_advancements", "update_attributes",
            "update_enabled_features", "update_mob_effect", "update_recipes", "update_tags",
        ]),
        "serverbound": _enum_to_map([
            "accept_teleportation", "block_entity_tag_query", "change_difficulty", "chat_ack",
            "chat_command", "chat", "chat_session_update", "client_command", "client_information",
            "command_suggestion", "container_button_click", "container_click", "container_close",
            "custom_payload", "edit_book", "entity_tag_query", "interact", "jigsaw_generate",
            "keep_alive", "lock_difficulty", "move_player_pos", "move_player_pos_rot",
            "move_player_rot", "move_player_status_only", "move_vehicle", "paddle_boat",
            "pick_item", "place_recipe", "player_abilities", "player_action", "player_command",
            "player_input", "pong", "recipe_book_change_settings", "recipe_book_seen_recipe",
            "rename_item", "resource_pack", "seen_advancements", "select_trade", "set_beacon",
            "set_carried_item", "set_command_block", "set_command_minecart",
            "set_creative_mode_slot", "set_jigsaw_block", "set_structure_block", "sign_update",
            "swing", "teleport_to_entity", "use_item_on", "use_item",
        ]),
    },
}

# 1.20.4 (765) — ClientboundPackets1_20_3 / ServerboundPackets1_20_3 + Config 1.20.3/1.20.2 + Base Login
VIA_765 = {
    "login": {
        "clientbound": _enum_to_map([
            "login_disconnect", "hello", "game_profile", "login_compression", "custom_query",
        ]),
        "serverbound": _enum_to_map([
            "hello", "key", "custom_query_answer", "login_acknowledged",
        ]),
    },
    "configuration": {
        "clientbound": _enum_to_map([
            "custom_payload", "disconnect", "finish_configuration", "keep_alive", "ping",
            "registry_data", "resource_pack_pop", "resource_pack_push",
            "update_enabled_features", "update_tags",
        ]),
        "serverbound": _enum_to_map([
            "client_information", "custom_payload", "finish_configuration", "keep_alive",
            "pong", "resource_pack",
        ]),
    },
    "play": {
        "clientbound": _enum_to_map([
            "bundle_delimiter", "add_entity", "add_experience_orb", "animate", "award_stats",
            "block_changed_ack", "block_destruction", "block_entity_data", "block_event",
            "block_update", "boss_event", "change_difficulty", "chunk_batch_finished",
            "chunk_batch_start", "chunks_biomes", "clear_titles", "command_suggestions",
            "commands", "container_close", "container_set_content", "container_set_data",
            "container_set_slot", "cooldown", "custom_chat_completions", "custom_payload",
            "damage_event", "delete_chat", "disconnect", "disguised_chat", "entity_event",
            "explode", "forget_level_chunk", "game_event", "horse_screen_open", "hurt_animation",
            "initialize_border", "keep_alive", "level_chunk_with_light", "level_event",
            "level_particles", "light_update", "login", "map_item_data", "merchant_offers",
            "move_entity_pos", "move_entity_pos_rot", "move_entity_rot", "move_vehicle",
            "open_book", "open_screen", "open_sign_editor", "ping", "pong_response",
            "place_ghost_recipe", "player_abilities", "player_chat", "player_combat_end",
            "player_combat_enter", "player_combat_kill", "player_info_remove", "player_info_update",
            "player_look_at", "player_position", "recipe", "remove_entities", "remove_mob_effect",
            "reset_score", "resource_pack_pop", "resource_pack_push", "respawn", "rotate_head",
            "section_blocks_update", "select_advancements_tab", "server_data",
            "set_action_bar_text", "set_border_center", "set_border_lerp_size", "set_border_size",
            "set_border_warning_delay", "set_border_warning_distance", "set_camera",
            "set_carried_item", "set_chunk_cache_center", "set_chunk_cache_radius",
            "set_default_spawn_position", "set_display_objective", "set_entity_data",
            "set_entity_link", "set_entity_motion", "set_equipment", "set_experience",
            "set_health", "set_objective", "set_passengers", "set_player_team", "set_score",
            "set_simulation_distance", "set_subtitle_text", "set_time", "set_title_text",
            "set_titles_animation", "sound_entity", "sound", "start_configuration", "stop_sound",
            "system_chat", "tab_list", "tag_query", "take_item_entity", "teleport_entity",
            "ticking_state", "ticking_step", "update_advancements", "update_attributes",
            "update_mob_effect", "update_recipes", "update_tags",
        ]),
        "serverbound": _enum_to_map([
            "accept_teleportation", "block_entity_tag_query", "change_difficulty", "chat_ack",
            "chat_command", "chat", "chat_session_update", "chunk_batch_received",
            "client_command", "client_information", "command_suggestion",
            "configuration_acknowledged", "container_button_click", "container_click",
            "container_close", "container_slot_state_changed", "custom_payload", "edit_book",
            "entity_tag_query", "interact", "jigsaw_generate", "keep_alive", "lock_difficulty",
            "move_player_pos", "move_player_pos_rot", "move_player_rot", "move_player_status_only",
            "move_vehicle", "paddle_boat", "pick_item", "ping_request", "place_recipe",
            "player_abilities", "player_action", "player_command", "player_input", "pong",
            "recipe_book_change_settings", "recipe_book_seen_recipe", "rename_item",
            "resource_pack", "seen_advancements", "select_trade", "set_beacon", "set_carried_item",
            "set_command_block", "set_command_minecart", "set_creative_mode_slot",
            "set_jigsaw_block", "set_structure_block", "sign_update", "swing",
            "teleport_to_entity", "use_item_on", "use_item",
        ]),
    },
}

# 1.20.6 (766) — ClientboundPackets1_20_5 / ServerboundPackets1_20_5 + Config 1.20.5 + Login
# (Verified 0 mismatches across all 122 CB and 58 SB packets against 1.21.1 reports/packets.json)
VIA_766 = {
    "login": {
        "clientbound": _enum_to_map([
            "login_disconnect", "hello", "game_profile", "login_compression",
            "custom_query", "cookie_request",
        ]),
        "serverbound": _enum_to_map([
            "hello", "key", "custom_query_answer", "login_acknowledged", "cookie_response",
        ]),
    },
    "configuration": {
        "clientbound": _enum_to_map([
            "cookie_request", "custom_payload", "disconnect", "finish_configuration", "keep_alive",
            "ping", "reset_chat", "registry_data", "resource_pack_pop", "resource_pack_push",
            "store_cookie", "transfer", "update_enabled_features", "update_tags",
            "select_known_packs",
        ]),
        "serverbound": _enum_to_map([
            "client_information", "cookie_response", "custom_payload", "finish_configuration",
            "keep_alive", "pong", "resource_pack", "select_known_packs",
        ]),
    },
    "play": {
        "clientbound": _enum_to_map([
            "bundle_delimiter", "add_entity", "add_experience_orb", "animate", "award_stats",
            "block_changed_ack", "block_destruction", "block_entity_data", "block_event",
            "block_update", "boss_event", "change_difficulty", "chunk_batch_finished",
            "chunk_batch_start", "chunks_biomes", "clear_titles", "command_suggestions",
            "commands", "container_close", "container_set_content", "container_set_data",
            "container_set_slot", "cookie_request", "cooldown", "custom_chat_completions",
            "custom_payload", "damage_event", "debug_sample", "delete_chat", "disconnect",
            "disguised_chat", "entity_event", "explode", "forget_level_chunk", "game_event",
            "horse_screen_open", "hurt_animation", "initialize_border", "keep_alive",
            "level_chunk_with_light", "level_event", "level_particles", "light_update", "login",
            "map_item_data", "merchant_offers", "move_entity_pos", "move_entity_pos_rot",
            "move_entity_rot", "move_vehicle", "open_book", "open_screen", "open_sign_editor",
            "ping", "pong_response", "place_ghost_recipe", "player_abilities", "player_chat",
            "player_combat_end", "player_combat_enter", "player_combat_kill", "player_info_remove",
            "player_info_update", "player_look_at", "player_position", "recipe", "remove_entities",
            "remove_mob_effect", "reset_score", "resource_pack_pop", "resource_pack_push",
            "respawn", "rotate_head", "section_blocks_update", "select_advancements_tab",
            "server_data", "set_action_bar_text", "set_border_center", "set_border_lerp_size",
            "set_border_size", "set_border_warning_delay", "set_border_warning_distance",
            "set_camera", "set_carried_item", "set_chunk_cache_center", "set_chunk_cache_radius",
            "set_default_spawn_position", "set_display_objective", "set_entity_data",
            "set_entity_link", "set_entity_motion", "set_equipment", "set_experience",
            "set_health", "set_objective", "set_passengers", "set_player_team", "set_score",
            "set_simulation_distance", "set_subtitle_text", "set_time", "set_title_text",
            "set_titles_animation", "sound_entity", "sound", "start_configuration", "stop_sound",
            "store_cookie", "system_chat", "tab_list", "tag_query", "take_item_entity",
            "teleport_entity", "ticking_state", "ticking_step", "transfer", "update_advancements",
            "update_attributes", "update_mob_effect", "update_recipes", "update_tags",
            "projectile_power",
        ]),
        "serverbound": _enum_to_map([
            "accept_teleportation", "block_entity_tag_query", "change_difficulty", "chat_ack",
            "chat_command", "chat_command_signed", "chat", "chat_session_update",
            "chunk_batch_received", "client_command", "client_information", "command_suggestion",
            "configuration_acknowledged", "container_button_click", "container_click",
            "container_close", "container_slot_state_changed", "cookie_response", "custom_payload",
            "debug_sample_subscription", "edit_book", "entity_tag_query", "interact",
            "jigsaw_generate", "keep_alive", "lock_difficulty", "move_player_pos",
            "move_player_pos_rot", "move_player_rot", "move_player_status_only", "move_vehicle",
            "paddle_boat", "pick_item", "ping_request", "place_recipe", "player_abilities",
            "player_action", "player_command", "player_input", "pong",
            "recipe_book_change_settings", "recipe_book_seen_recipe", "rename_item",
            "resource_pack", "seen_advancements", "select_trade", "set_beacon", "set_carried_item",
            "set_command_block", "set_command_minecart", "set_creative_mode_slot",
            "set_jigsaw_block", "set_structure_block", "sign_update", "swing",
            "teleport_to_entity", "use_item_on", "use_item",
        ]),
    },
}

EMBEDDED_PACKETS = {
    763: VIA_763,
    765: VIA_765,
    766: VIA_766,
}


def load_packets(pv: int, ver: str) -> tuple[dict[str, dict[str, dict[str, int]]], str]:
    pj = REPORTS_DIR / ver / "reports" / "packets.json"
    if pj.is_file():
        raw = json.loads(pj.read_text(encoding="utf-8"))
        norm: dict[str, dict[str, dict[str, int]]] = {}
        for phase, dirs in raw.items():
            norm[phase] = {}
            for dname, pkts in dirs.items():
                norm[phase][dname] = {k.removeprefix("minecraft:"): int(v["protocol_id"]) for k, v in pkts.items()}
        return norm, "packets.json"
    if pv in EMBEDDED_PACKETS:
        return EMBEDDED_PACKETS[pv], f"ViaVersion ({ver})"
    raise FileNotFoundError(f"No packets.json or embedded ViaVersion table for {ver} ({pv})")


def pid(m: dict[str, int], *names: str, default: int = -1) -> int:
    for n in names:
        if n in m:
            return m[n]
    return default


def load_block_state_maps(ver: str):
    data = json.loads((REPORTS_DIR / ver / "reports" / "blocks.json").read_text(encoding="utf-8"))
    by_exact: dict[tuple[str, tuple[tuple[str, str], ...]], int] = {}
    by_default: dict[str, int] = {}
    by_id: dict[int, tuple[str, tuple[tuple[str, str], ...]]] = {}
    max_id = 0
    for bname, info in data.items():
        short = bname.removeprefix("minecraft:")
        for st in info.get("states", []):
            sid = int(st["id"])
            if sid > max_id:
                max_id = sid
            props = tuple(sorted((st.get("properties") or {}).items()))
            by_exact[(short, props)] = sid
            by_id[sid] = (short, props)
            if st.get("default"):
                by_default[short] = sid
        if short not in by_default and info.get("states"):
            by_default[short] = int(info["states"][0]["id"])
    return max_id + 1, by_exact, by_default, by_id


def load_registry_map(ver: str, reg_key: str, required: bool = True):
    regs = json.loads((REPORTS_DIR / ver / "reports" / "registries.json").read_text(encoding="utf-8"))
    if reg_key not in regs:
        if required:
            raise KeyError(f"{ver}: missing registry {reg_key}")
        return 0, {}, {}
    entries = regs[reg_key]["entries"]
    by_name: dict[str, int] = {}
    by_id: dict[int, str] = {}
    max_id = -1
    for name, info in entries.items():
        p = int(info["protocol_id"])
        short = name.removeprefix("minecraft:")
        by_name[short] = p
        by_id[p] = short
        if p > max_id:
            max_id = p
    return max_id + 1, by_name, by_id


def write_proto_map_bin(
    out_path: pathlib.Path,
    pv: int,
    base_blocks,
    ver_blocks,
    base_items,
    ver_items,
    base_ents,
    ver_ents,
    base_comps,
    ver_comps,
    base_menus,
    ver_menus,
    base_parts,
    ver_parts,
) -> int:
    _, b_exact, b_def, _ = base_blocks
    v_cnt, _, _, v_by_id = ver_blocks
    stone_id = b_def.get("stone", 1)

    block_s2c = [0] * v_cnt
    b_exact_hit = 0
    b_def_hit = 0
    b_fallback = 0
    for sid in range(v_cnt):
        info = v_by_id.get(sid)
        if not info:
            block_s2c[sid] = 0
            continue
        name, props = info
        if (name, props) in b_exact:
            block_s2c[sid] = b_exact[(name, props)]
            b_exact_hit += 1
        elif name in b_def:
            block_s2c[sid] = b_def[name]
            b_def_hit += 1
        else:
            block_s2c[sid] = stone_id
            b_fallback += 1

    bi_cnt, bi_by_name, bi_by_id = base_items
    vi_cnt, vi_by_name, vi_by_id = ver_items
    item_s2c = [bi_by_name.get(vi_by_id.get(vid, ""), 0) for vid in range(vi_cnt)]
    item_c2s = [vi_by_name.get(bi_by_id.get(bid, ""), 0) for bid in range(bi_cnt)]

    be_cnt, be_by_name, _ = base_ents
    ve_cnt, _, ve_by_id = ver_ents
    ent_s2c = [be_by_name.get(ve_by_id.get(vid, ""), 0) for vid in range(ve_cnt)]

    bc_cnt, bc_by_name, _ = base_comps
    vc_cnt, _, vc_by_id = ver_comps
    comp_s2c = [0xFFFF] * vc_cnt
    unit_cnt = 0
    for vid in range(vc_cnt):
        nm = vc_by_id.get(vid)
        if not nm:
            continue
        if nm in LEGACY_UNIT_COMPONENTS:
            comp_s2c[vid] = 0xFFFE
            unit_cnt += 1
        else:
            comp_s2c[vid] = bc_by_name.get(nm, 0xFFFF)

    bm_cnt, bm_by_name, _ = base_menus
    vm_cnt, _, vm_by_id = ver_menus
    menu_s2c = [bm_by_name.get(vm_by_id.get(vid, ""), 0xFFFF) for vid in range(vm_cnt)]

    bp_cnt, bp_by_name, _ = base_parts
    vp_cnt, _, vp_by_id = ver_parts
    part_s2c = [bp_by_name.get(vp_by_id.get(vid, ""), 0xFFFF) for vid in range(vp_cnt)]

    # PMAP v2 binary format:
    #   MAGIC 'PMAP' (4B), u32 version=2, u32 pv, 7*u32 lengths (total header = 40B)
    #   7 u16 arrays: b_s2c, i_s2c, i_c2s, e_s2c, c_s2c, m_s2c, p_s2c
    buf = bytearray()
    buf += struct.pack(
        "<4sIIIIIIIII",
        b"PMAP",
        2,
        pv,
        len(block_s2c),
        len(item_s2c),
        len(item_c2s),
        len(ent_s2c),
        len(comp_s2c),
        len(menu_s2c),
        len(part_s2c),
    )
    for arr in (block_s2c, item_s2c, item_c2s, ent_s2c, comp_s2c, menu_s2c, part_s2c):
        if arr:
            buf += struct.pack(f"<{len(arr)}H", *arr)
    out_path.write_bytes(buf)

    # Sanity checks
    for chk_name in ("stone", "grass_block", "oak_log", "water"):
        vs = ver_blocks[2][chk_name]
        bs = base_blocks[2][chk_name]
        assert block_s2c[vs] == bs, f"pv={pv} block {chk_name} mismatch: {block_s2c[vs]} != {bs}"
    for chk_item in ("diamond_pickaxe", "cooked_beef", "oak_log", "snowball"):
        vi = vi_by_name[chk_item]
        bi = bi_by_name[chk_item]
        assert item_s2c[vi] == bi and item_c2s[bi] == vi, f"pv={pv} item {chk_item} mismatch"
    for chk_ent in ("cow", "zombie", "item", "player"):
        ve = ver_ents[1][chk_ent]
        be = be_by_name[chk_ent]
        assert ent_s2c[ve] == be, f"pv={pv} entity {chk_ent} mismatch"
    for chk_part in ("flame", "smoke", "crit"):
        vp = ver_parts[1][chk_part]
        bp = bp_by_name[chk_part]
        assert part_s2c[vp] == bp, f"pv={pv} particle {chk_part} mismatch"
    for u_nm in LEGACY_UNIT_COMPONENTS:
        if u_nm in ver_comps[1]:
            assert comp_s2c[ver_comps[1][u_nm]] == 0xFFFE, f"pv={pv} legacy comp {u_nm} not 0xFFFE"

    print(
        f"[proto_map_{pv}.bin] {len(buf)/1024:6.1f} KB | "
        f"blk exact={b_exact_hit:5d} def={b_def_hit:4d} fb={b_fallback:4d} | "
        f"it={vi_cnt}->{bi_cnt} en={ve_cnt}->{be_cnt} dc={vc_cnt}->{bc_cnt}(u={unit_cnt}) "
        f"mn={vm_cnt}->{bm_cnt} pt={vp_cnt}->{bp_cnt}"
    )
    return len(buf)


def sanity_check_packets(pv: int, ver: str, pkts: dict):
    lcb = pkts["login"]["clientbound"]
    lsb = pkts["login"]["serverbound"]
    ccb = pkts["configuration"]["clientbound"]
    csb = pkts["configuration"]["serverbound"]
    pcb = pkts["play"]["clientbound"]
    psb = pkts["play"]["serverbound"]

    # Check required core packet IDs exist
    assert "login_disconnect" in lcb, f"{ver}: missing login CB login_disconnect"
    assert "hello" in lcb or "key" in lcb, f"{ver}: missing login CB hello/key"
    assert "login_compression" in lcb or "setup_compression" in lcb, f"{ver}: missing login CB compression"
    assert "login_finished" in lcb or "game_profile" in lcb, f"{ver}: missing login finished"
    assert "hello" in lsb, f"{ver}: missing login SB hello"
    assert "key" in lsb or "encryption_key" in lsb, f"{ver}: missing login SB key"
    if pv >= 765:
        assert "login_acknowledged" in lsb, f"{ver}: missing login_acknowledged"
        for nm in ("disconnect", "finish_configuration", "keep_alive", "ping", "registry_data"):
            assert nm in ccb, f"{ver}: missing cfg CB {nm}"
        for nm in ("client_information", "custom_payload", "finish_configuration", "keep_alive", "pong"):
            assert nm in csb, f"{ver}: missing cfg SB {nm}"
    for nm in ("bundle_delimiter", "add_entity", "block_update", "container_set_content",
               "container_set_slot", "disconnect", "entity_event", "keep_alive",
               "level_chunk_with_light", "login", "player_position", "remove_entities",
               "respawn", "set_entity_data", "set_health", "set_time", "system_chat"):
        assert nm in pcb, f"{ver}: missing play CB {nm}"
    assert "set_held_slot" in pcb or "set_carried_item" in pcb, f"{ver}: missing set_held_slot"
    for nm in ("accept_teleportation", "chat", "chat_command", "client_command", "client_information",
               "container_click", "container_close", "custom_payload", "interact", "keep_alive",
               "move_player_pos", "move_player_pos_rot", "move_player_rot", "move_player_status_only",
               "player_abilities", "player_action", "player_command", "set_carried_item",
               "set_creative_mode_slot", "use_item_on", "use_item"):
        assert nm in psb, f"{ver}: missing play SB {nm}"
    assert "swing" in psb or "punch" in psb, f"{ver}: missing swing/punch"

    # Check uniqueness within each phase/direction
    for phase_name, dirs in pkts.items():
        for dir_name, dmap in dirs.items():
            vals = list(dmap.values())
            assert len(vals) == len(set(vals)), f"{ver}: duplicate IDs in {phase_name}/{dir_name}"


def bstr(v: bool) -> str:
    return "true" if v else "false"


def main():
    base_blocks = load_block_state_maps(BASE_VER)
    base_items = load_registry_map(BASE_VER, "minecraft:item")
    base_ents = load_registry_map(BASE_VER, "minecraft:entity_type")
    base_comps = load_registry_map(BASE_VER, "minecraft:data_component_type")
    base_menus = load_registry_map(BASE_VER, "minecraft:menu")
    base_parts = load_registry_map(BASE_VER, "minecraft:particle_type")

    # Verify base matches existing item_names.txt
    existing_items = (DATA_DIR / "item_names.txt").read_text(encoding="utf-8").splitlines()
    mismatches = sum(
        1 for i, nm in enumerate(existing_items[:50])
        if nm and nm != "air" and base_items[1].get(nm) != i
    )
    print(f"[base {BASE_VER} ({BASE_PV})] item_names[0..50] mismatches={mismatches} | "
          f"blocks={base_blocks[0]} items={base_items[0]} ents={base_ents[0]} "
          f"comps={base_comps[0]} menus={base_menus[0]} parts={base_parts[0]}")
    assert mismatches == 0, f"Base item_names mismatch: {mismatches}"

    profiles_cpp = []
    summary_rows = []
    for pv, ver in VERSIONS:
        pkts, pkt_src = load_packets(pv, ver)
        sanity_check_packets(pv, ver, pkts)

        login_cb = pkts["login"]["clientbound"]
        login_sb = pkts["login"]["serverbound"]
        cfg_cb = pkts["configuration"]["clientbound"]
        cfg_sb = pkts["configuration"]["serverbound"]
        play_cb = pkts["play"]["clientbound"]
        play_sb = pkts["play"]["serverbound"]

        # Registry-derived scalars
        _, ver_attrs, _ = load_registry_map(ver, "minecraft:attribute")
        attr_ms = ver_attrs.get("movement_speed")
        if attr_ms is None:
            attr_ms = ver_attrs.get("generic.movement_speed")
        assert attr_ms is not None, f"{ver}: movement_speed attribute missing"

        _, ver_effs, _ = load_registry_map(ver, "minecraft:mob_effect")
        eff_speed = ver_effs["speed"]
        # 1.20.1 uses 1-based MobEffect protocol IDs (speed=1); 1.20.4+ uses 0-based (speed=0)
        effects_1based = (eff_speed == 1)

        # EDS verified table
        eds_has_nbt_16, eds_opt_global_pos, eds_vec3 = EDS_TABLE[pv]

        # Feature / era flags
        has_apply_opt = "apply_options" in login_cb
        punch_zero = "punch" in play_sb
        chunk_fluid_cnt = pv >= 775
        world_clock_sync = pv >= 775
        container_id_varint = pv >= 768
        has_config_phase = pv >= 765
        text_comp_nbt = pv >= 765
        nbt_root_named = pv == 763
        login_dim_varint = pv >= 766
        cfg_reg_monolithic = pv == 765
        cinfo_particle = pv >= 768
        spawn_sea_level = pv >= 768
        chunk_hm_nbt = pv <= 769
        pal_data_len = pv <= 769
        set_time_fmt = 0 if pv <= 767 else (1 if pv <= 774 else 2)
        tp_pos_move_rot = pv >= 768
        vel_lp_vec3 = pv >= 773
        sep_attack = "attack" in play_sb
        click_hashed = pv >= 770
        slot_fmt = SLOT_FORMAT[pv]
        move_hcol = pv >= 768
        has_pinput_flags = pv >= 768
        pcmd_shift = pv <= 770
        bhit_world_border = pv >= 768
        use_item_rot = pv >= 767
        chat_last_seen_ck = pv >= 770
        chat_cmd_signed_1204 = pv <= 765
        pchat_global_idx = pv >= 770
        explode_fmt = 0 if pv <= 767 else (1 if pv <= 772 else 2)
        attr_id_str = pv <= 765
        attr_mod_uuid = pv <= 766

        fields = [
            f'    "{ver}", {pv},',
            f'    // Existing feature flags',
            f'    {bstr(has_apply_opt)}, // has_login_apply_options',
            f'    {bstr(punch_zero)}, // c2s_punch_is_zero_bytes',
            f'    {bstr(chunk_fluid_cnt)}, // chunk_section_has_fluid_count',
            f'    {bstr(world_clock_sync)}, // use_world_clock_time_sync',
            f'    {bstr(container_id_varint)}, // container_id_is_varint',
            f'    // Era & wire-format flags',
            f'    {bstr(has_config_phase)}, // has_config_phase',
            f'    {bstr(text_comp_nbt)}, // text_component_is_nbt',
            f'    {bstr(nbt_root_named)}, // nbt_root_is_named',
            f'    {bstr(login_dim_varint)}, // login_dim_type_is_varint',
            f'    {bstr(cfg_reg_monolithic)}, // cfg_registry_is_monolithic_nbt',
            f'    {bstr(cinfo_particle)}, // client_info_has_particle_status',
            f'    {bstr(spawn_sea_level)}, // spawn_info_has_sea_level',
            f'    {bstr(chunk_hm_nbt)}, // chunk_heightmaps_is_nbt',
            f'    {bstr(pal_data_len)}, // paletted_container_has_data_len',
            f'    {set_time_fmt}, // set_time_format (0=<=767, 1=768..774, 2=>=775)',
            f'    {bstr(tp_pos_move_rot)}, // teleport_uses_pos_move_rot',
            f'    {bstr(vel_lp_vec3)}, // entity_vel_uses_lp_vec3',
            f'    {bstr(sep_attack)}, // has_separate_attack_packet',
            f'    {bstr(click_hashed)}, // container_click_uses_hashed_stack',
            f'    {slot_fmt}, // slot_format',
            f'    {bstr(move_hcol)}, // move_flags_has_hcol',
            f'    {bstr(has_pinput_flags)}, // has_player_input_flags',
            f'    {bstr(pcmd_shift)}, // player_cmd_has_shift_actions',
            f'    {bstr(bhit_world_border)}, // block_hit_has_world_border',
            f'    {bstr(use_item_rot)}, // use_item_has_rot',
            f'    {bstr(chat_last_seen_ck)}, // chat_has_last_seen_checksum',
            f'    {bstr(chat_cmd_signed_1204)}, // chat_cmd_is_signed_1204',
            f'    {bstr(pchat_global_idx)}, // player_chat_has_global_index',
            f'    {explode_fmt}, // explode_format (0=<=767, 1=768..772, 2=>=773)',
            f'    {bstr(attr_id_str)}, // attr_id_is_string',
            f'    {bstr(attr_mod_uuid)}, // attr_mod_is_uuid',
            f'    {attr_ms}, // attr_movement_speed',
            f'    {bstr(effects_1based)}, // effects_are_1based',
            f'    {bstr(eds_has_nbt_16)}, // eds_has_nbt_16',
            f'    {eds_opt_global_pos}, // eds_opt_global_pos',
            f'    {eds_vec3}, // eds_vec3',
            f'    // Login C2S / S2C',
            f'    {pid(login_sb, "hello")}, {pid(login_sb, "key", "encryption_key")}, '
            f'{pid(login_sb, "login_acknowledged")}, {pid(login_sb, "options_applied")},',
            f'    {pid(login_cb, "login_disconnect")}, {pid(login_cb, "hello", "key")}, '
            f'{pid(login_cb, "login_finished", "game_profile")}, '
            f'{pid(login_cb, "login_compression", "setup_compression")}, '
            f'{pid(login_cb, "apply_options")},',
            f'    // Config C2S / S2C',
            f'    {pid(cfg_sb, "client_information")}, {pid(cfg_sb, "custom_payload")}, '
            f'{pid(cfg_sb, "finish_configuration")}, {pid(cfg_sb, "keep_alive")}, '
            f'{pid(cfg_sb, "pong")}, {pid(cfg_sb, "select_known_packs")}, '
            f'{pid(cfg_sb, "accept_code_of_conduct")},',
            f'    {pid(cfg_cb, "disconnect")}, {pid(cfg_cb, "finish_configuration")}, '
            f'{pid(cfg_cb, "keep_alive")}, {pid(cfg_cb, "ping")}, '
            f'{pid(cfg_cb, "registry_data")}, {pid(cfg_cb, "select_known_packs")}, '
            f'{pid(cfg_cb, "code_of_conduct")},',
            f'    // Play C2S',
            f'    {pid(play_sb, "accept_teleportation")},',
            f'    {pid(play_sb, "attack")},',
            f'    {pid(play_sb, "change_game_mode")},',
            f'    {pid(play_sb, "chat_command")},',
            f'    {pid(play_sb, "chat")},',
            f'    {pid(play_sb, "chunk_batch_received")},',
            f'    {pid(play_sb, "client_command")},',
            f'    {pid(play_sb, "client_tick_end")},',
            f'    {pid(play_sb, "client_information")},',
            f'    {pid(play_sb, "command_suggestion")},',
            f'    {pid(play_sb, "configuration_acknowledged")},',
            f'    {pid(play_sb, "container_click")},',
            f'    {pid(play_sb, "container_close")},',
            f'    {pid(play_sb, "custom_payload")}, // c2s_play_custom_payload',
            f'    {pid(play_sb, "interact")},',
            f'    {pid(play_sb, "keep_alive")},',
            f'    {pid(play_sb, "move_player_pos")},',
            f'    {pid(play_sb, "move_player_pos_rot")},',
            f'    {pid(play_sb, "move_player_rot")},',
            f'    {pid(play_sb, "move_player_status_only")},',
            f'    {pid(play_sb, "pick_item_from_block", "pick_item")},',
            f'    {pid(play_sb, "player_abilities")},',
            f'    {pid(play_sb, "player_action")},',
            f'    {pid(play_sb, "player_command")},',
            f'    {pid(play_sb, "player_input")},',
            f'    {pid(play_sb, "player_loaded")},',
            f'    {pid(play_sb, "pong")},',
            f'    {pid(play_sb, "set_carried_item")},',
            f'    {pid(play_sb, "set_creative_mode_slot")},',
            f'    {pid(play_sb, "swing", "punch")},',
            f'    {pid(play_sb, "use_item_on")},',
            f'    {pid(play_sb, "use_item")},',
            f'    // Play S2C',
            f'    {pid(play_cb, "bundle_delimiter")},',
            f'    {pid(play_cb, "add_entity")},',
            f'    {pid(play_cb, "animate")},',
            f'    {pid(play_cb, "block_destruction")},',
            f'    {pid(play_cb, "block_entity_data")},',
            f'    {pid(play_cb, "block_update")},',
            f'    {pid(play_cb, "boss_event")},',
            f'    {pid(play_cb, "chunk_batch_finished")},',
            f'    {pid(play_cb, "clear_titles")},',
            f'    {pid(play_cb, "command_suggestions")},',
            f'    {pid(play_cb, "container_close")},',
            f'    {pid(play_cb, "container_set_content")},',
            f'    {pid(play_cb, "container_set_data")},',
            f'    {pid(play_cb, "container_set_slot")},',
            f'    {pid(play_cb, "custom_chat_completions")},',
            f'    {pid(play_cb, "damage_event")},',
            f'    {pid(play_cb, "disconnect")},',
            f'    {pid(play_cb, "disguised_chat")},',
            f'    {pid(play_cb, "entity_event")},',
            f'    {pid(play_cb, "entity_position_sync")},',
            f'    {pid(play_cb, "explode")},',
            f'    {pid(play_cb, "game_event")},',
            f'    {pid(play_cb, "hurt_animation")},',
            f'    {pid(play_cb, "keep_alive")},',
            f'    {pid(play_cb, "level_chunk_with_light")},',
            f'    {pid(play_cb, "level_event")},',
            f'    {pid(play_cb, "light_update")},',
            f'    {pid(play_cb, "login")},',
            f'    {pid(play_cb, "move_entity_pos")},',
            f'    {pid(play_cb, "move_entity_pos_rot")},',
            f'    {pid(play_cb, "move_entity_rot")},',
            f'    {pid(play_cb, "open_screen")},',
            f'    {pid(play_cb, "ping")},',
            f'    {pid(play_cb, "player_abilities")},',
            f'    {pid(play_cb, "player_chat")},',
            f'    {pid(play_cb, "player_combat_kill")},',
            f'    {pid(play_cb, "player_info_update")},',
            f'    {pid(play_cb, "player_position")},',
            f'    {pid(play_cb, "remove_entities")},',
            f'    {pid(play_cb, "remove_mob_effect")},',
            f'    {pid(play_cb, "respawn")},',
            f'    {pid(play_cb, "rotate_head")},',
            f'    {pid(play_cb, "section_blocks_update")},',
            f'    {pid(play_cb, "set_action_bar_text")},',
            f'    {pid(play_cb, "set_cursor_item")},',
            f'    {pid(play_cb, "set_entity_data")},',
            f'    {pid(play_cb, "set_entity_motion")},',
            f'    {pid(play_cb, "set_equipment")},',
            f'    {pid(play_cb, "set_experience")},',
            f'    {pid(play_cb, "set_health")},',
            f'    {pid(play_cb, "set_held_slot", "set_carried_item")},',
            f'    {pid(play_cb, "set_player_inventory")},',
            f'    {pid(play_cb, "set_subtitle_text")},',
            f'    {pid(play_cb, "set_time")},',
            f'    {pid(play_cb, "set_title_text")},',
            f'    {pid(play_cb, "set_titles_animation")},',
            f'    {pid(play_cb, "start_configuration")},',
            f'    {pid(play_cb, "system_chat")},',
            f'    {pid(play_cb, "tab_list")},',
            f'    {pid(play_cb, "take_item_entity")},',
            f'    {pid(play_cb, "teleport_entity")},',
            f'    {pid(play_cb, "update_attributes")},',
            f'    {pid(play_cb, "update_mob_effect")},',
        ]
        profiles_cpp.append(f"inline constexpr ProtocolProfile PROFILE_{pv} = {{\n" + "\n".join(fields) + "\n};\n")

        pmap_bytes = 0
        if pv != BASE_PV:
            ver_blocks = load_block_state_maps(ver)
            ver_items = load_registry_map(ver, "minecraft:item")
            ver_ents = load_registry_map(ver, "minecraft:entity_type")
            ver_comps = load_registry_map(ver, "minecraft:data_component_type", required=False)
            ver_menus = load_registry_map(ver, "minecraft:menu")
            ver_parts = load_registry_map(ver, "minecraft:particle_type")
            pmap_bytes = write_proto_map_bin(
                DATA_DIR / f"proto_map_{pv}.bin",
                pv,
                base_blocks,
                ver_blocks,
                base_items,
                ver_items,
                base_ents,
                ver_ents,
                base_comps,
                ver_comps,
                base_menus,
                ver_menus,
                base_parts,
                ver_parts,
            )
        summary_rows.append((ver, pv, pmap_bytes, pkt_src))

    all_ptrs = "\n".join(f"    &PROFILE_{pv}," for pv, _ in VERSIONS)

    hpp = f"""#pragma once
// AUTO-GENERATED by mc_native/gen_multi_proto.py from official Mojang reports & ViaVersion enums.
// Covers 15 mainstream versions: 26.4 (778) .. 1.20.1 (763), sorted descending (newest first).
// Do not edit manually.

#include <cstddef>

namespace mc_proto {{

struct ProtocolProfile {{
    const char* name;
    int protocol_version;

    // Existing feature flags
    bool has_login_apply_options;
    bool c2s_punch_is_zero_bytes;
    bool chunk_section_has_fluid_count;
    bool use_world_clock_time_sync;
    bool container_id_is_varint;

    // Era & wire-format flags
    bool has_config_phase;
    bool text_component_is_nbt;
    bool nbt_root_is_named;
    bool login_dim_type_is_varint;
    bool cfg_registry_is_monolithic_nbt;
    bool client_info_has_particle_status;
    bool spawn_info_has_sea_level;
    bool chunk_heightmaps_is_nbt;
    bool paletted_container_has_data_len;
    int set_time_format; // 0: <=767, 1: 768..774, 2: >=775
    bool teleport_uses_pos_move_rot;
    bool entity_vel_uses_lp_vec3;
    bool has_separate_attack_packet;
    bool container_click_uses_hashed_stack;
    int slot_format; // 0:1.20.1 1:1.20.4 2:1.20.6 3:1.21.1 4:1.21.3 5:1.21.4 6:1.21.5 7:1.21.6-1.21.8 8:1.21.10+
    bool move_flags_has_hcol;
    bool has_player_input_flags;
    bool player_cmd_has_shift_actions;
    bool block_hit_has_world_border;
    bool use_item_has_rot;
    bool chat_has_last_seen_checksum;
    bool chat_cmd_is_signed_1204;
    bool player_chat_has_global_index;
    int explode_format; // 0: <=767, 1: 768..772, 2: >=773
    bool attr_id_is_string;
    bool attr_mod_is_uuid;
    int attr_movement_speed;
    bool effects_are_1based;
    bool eds_has_nbt_16;
    int eds_opt_global_pos;
    int eds_vec3;

    // Login C2S / S2C
    int c2s_login_hello;
    int c2s_login_key;
    int c2s_login_ack;
    int c2s_login_options_applied;
    int s2c_login_disconnect;
    int s2c_login_hello;
    int s2c_login_finished;
    int s2c_login_compression;
    int s2c_login_apply_options;

    // Config C2S / S2C
    int c2s_cfg_client_info;
    int c2s_cfg_custom_payload;
    int c2s_cfg_finish;
    int c2s_cfg_keep_alive;
    int c2s_cfg_pong;
    int c2s_cfg_select_known_packs;
    int c2s_cfg_accept_coc;
    int s2c_cfg_disconnect;
    int s2c_cfg_finish;
    int s2c_cfg_keep_alive;
    int s2c_cfg_ping;
    int s2c_cfg_registry_data;
    int s2c_cfg_select_known_packs;
    int s2c_cfg_code_of_conduct;

    // Play C2S
    int c2s_play_accept_tp;
    int c2s_play_attack;
    int c2s_play_change_gamemode;
    int c2s_play_chat_cmd;
    int c2s_play_chat_msg;
    int c2s_play_chunk_batch_recv;
    int c2s_play_client_cmd;
    int c2s_play_client_tick_end;
    int c2s_play_client_info;
    int c2s_play_cmd_suggest;
    int c2s_play_cfg_ack;
    int c2s_play_container_click;
    int c2s_play_container_close;
    int c2s_play_custom_payload;
    int c2s_play_interact;
    int c2s_play_keep_alive;
    int c2s_play_move_pos;
    int c2s_play_move_pos_rot;
    int c2s_play_move_rot;
    int c2s_play_move_status;
    int c2s_play_pick_block;
    int c2s_play_abilities;
    int c2s_play_action;
    int c2s_play_player_cmd;
    int c2s_play_player_input;
    int c2s_play_player_loaded;
    int c2s_play_pong;
    int c2s_play_set_carried;
    int c2s_play_set_creative_slot;
    int c2s_play_swing;
    int c2s_play_use_item_on;
    int c2s_play_use_item;

    // Play S2C
    int s2c_play_bundle;
    int s2c_play_add_entity;
    int s2c_play_animate;
    int s2c_play_block_destruction;
    int s2c_play_block_entity_data;
    int s2c_play_block_update;
    int s2c_play_boss_event;
    int s2c_play_chunk_batch_finished;
    int s2c_play_clear_titles;
    int s2c_play_cmd_suggestions;
    int s2c_play_container_close;
    int s2c_play_container_set_content;
    int s2c_play_container_set_data;
    int s2c_play_container_set_slot;
    int s2c_play_custom_chat_completions;
    int s2c_play_damage_event;
    int s2c_play_disconnect;
    int s2c_play_disguised_chat;
    int s2c_play_entity_event;
    int s2c_play_entity_pos_sync;
    int s2c_play_explode;
    int s2c_play_game_event;
    int s2c_play_hurt_anim;
    int s2c_play_keep_alive;
    int s2c_play_chunk;
    int s2c_play_level_event;
    int s2c_play_light_update;
    int s2c_play_login;
    int s2c_play_move_ent_pos;
    int s2c_play_move_ent_pos_rot;
    int s2c_play_move_ent_rot;
    int s2c_play_open_screen;
    int s2c_play_ping;
    int s2c_play_abilities;
    int s2c_play_player_chat;
    int s2c_play_player_combat_kill;
    int s2c_play_player_info_update;
    int s2c_play_player_pos;
    int s2c_play_remove_entities;
    int s2c_play_remove_mob_effect;
    int s2c_play_respawn;
    int s2c_play_rotate_head;
    int s2c_play_section_blocks_update;
    int s2c_play_set_action_bar;
    int s2c_play_set_cursor_item;
    int s2c_play_set_entity_data;
    int s2c_play_set_entity_motion;
    int s2c_play_set_equipment;
    int s2c_play_set_experience;
    int s2c_play_set_health;
    int s2c_play_set_held_slot;
    int s2c_play_set_player_inv;
    int s2c_play_set_subtitle;
    int s2c_play_set_time;
    int s2c_play_set_title;
    int s2c_play_set_titles_anim;
    int s2c_play_start_config;
    int s2c_play_system_chat;
    int s2c_play_tab_list;
    int s2c_play_take_item;
    int s2c_play_teleport_entity;
    int s2c_play_update_attributes;
    int s2c_play_update_mob_effect;
}};

""" + "\n".join(profiles_cpp) + f"""
inline constexpr const ProtocolProfile* ALL_PROFILES[] = {{
{all_ptrs}
}};

inline constexpr size_t ALL_PROFILES_COUNT = sizeof(ALL_PROFILES) / sizeof(ALL_PROFILES[0]);

inline const ProtocolProfile* find_profile(int pv) {{
    for (const auto* p : ALL_PROFILES) {{
        if (p->protocol_version == pv) return p;
    }}
    return nullptr;
}}

}} // namespace mc_proto
"""
    (SRC_DIR / "protocol_tables.hpp").write_text(hpp, encoding="utf-8")
    print(f"\n[protocol_tables.hpp] wrote {len(hpp)} bytes ({len(VERSIONS)} profiles)")
    print("\nSummary:")
    for ver, pv, sz, src in summary_rows:
        sz_s = "identity (base)" if pv == BASE_PV else f"{sz} bytes ({sz/1024:.1f} KB)"
        print(f"  {ver:7s} (pv={pv}) | {sz_s:22s} | {src}")


if __name__ == "__main__":
    main()
