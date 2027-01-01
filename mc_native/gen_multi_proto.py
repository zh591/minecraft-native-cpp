"""
Generate exact multi-version protocol tables & registry remappers for Minecraft 26.2 (776), 26.3 (777), 26.4 (778).

Outputs:
  - mc_native/src/protocol_tables.hpp
  - mc_native/data/proto_map_777.bin
  - mc_native/data/proto_map_778.bin
"""
import json
import pathlib
import re
import struct
import subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
DATA_DIR = ROOT / "mc_native" / "data"
SRC_DIR = ROOT / "mc_native" / "src"
REPORTS_DIR = pathlib.Path(r"C:\Users\Administrator\.gemini\antigravity\brain\ee2cbb86-b131-4e5c-a5af-dc087d479552\scratch\mc_reports")
JAVAP = r"C:\Program Files\Android\openjdk\jdk-21.0.8\bin\javap.exe"

VERSIONS = [
    (776, "26.2", r"D:\a\.minecraft\versions\26.2\26.2.jar"),
    (777, "26.3", r"D:\a\.minecraft\versions\26.3\26.3.jar"),
    (778, "26.4", r"D:\a\.minecraft\versions\26.4\26.4.jar"),
]


def extract_protocol_lists(jar: str, cls: str) -> list[list[str]]:
    out = subprocess.check_output([JAVAP, "-cp", jar, "-c", "-p", cls], text=True, errors="replace")
    methods: dict[str, list[str]] = {}
    cur = None
    for line in out.splitlines():
        if "(" in line and (line.startswith("  private static") or line.startswith("  public static")) and "lambda$" in line:
            cur = line.strip()
            methods[cur] = []
        elif cur is not None:
            m = re.search(r"Field net/minecraft/network/protocol/\w+/\w+PacketTypes\.(\w+):", line)
            if m:
                methods[cur].append(m.group(1))
    # Sort into (clientbound, serverbound) reliably by checking prefix
    lists = [v for v in methods.values() if v]
    cb = next((l for l in lists if any(x.startswith("CLIENTBOUND_") for x in l)), [])
    sb = next((l for l in lists if any(x.startswith("SERVERBOUND_") for x in l)), [])
    return [cb, sb]


def pkt_id(lst: list[str], *names: str, default: int = -1) -> int:
    for n in names:
        if n in lst:
            return lst.index(n)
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


def load_registry_map(ver: str, reg_key: str):
    regs = json.loads((REPORTS_DIR / ver / "reports" / "registries.json").read_text(encoding="utf-8"))
    entries = regs[reg_key]["entries"]
    by_name: dict[str, int] = {}
    by_id: dict[int, str] = {}
    max_id = 0
    for name, info in entries.items():
        pid = int(info["protocol_id"])
        short = name.removeprefix("minecraft:")
        by_name[short] = pid
        by_id[pid] = short
        if pid > max_id:
            max_id = pid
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
):
    b_cnt, b_exact, b_def, _ = base_blocks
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
    item_s2c = [0] * vi_cnt
    for vid in range(vi_cnt):
        nm = vi_by_id.get(vid)
        item_s2c[vid] = bi_by_name.get(nm, 0) if nm else 0
    item_c2s = [0] * bi_cnt
    for bid in range(bi_cnt):
        nm = bi_by_id.get(bid)
        item_c2s[bid] = vi_by_name.get(nm, 0) if nm else 0

    be_cnt, be_by_name, _ = base_ents
    ve_cnt, _, ve_by_id = ver_ents
    ent_s2c = [0] * ve_cnt
    for vid in range(ve_cnt):
        nm = ve_by_id.get(vid)
        ent_s2c[vid] = be_by_name.get(nm, 0) if nm else 0

    bc_cnt, bc_by_name, _ = base_comps
    vc_cnt, _, vc_by_id = ver_comps
    comp_s2c = [0xFFFF] * vc_cnt
    for vid in range(vc_cnt):
        nm = vc_by_id.get(vid)
        comp_s2c[vid] = bc_by_name.get(nm, 0xFFFF) if nm else 0xFFFF

    bm_cnt, bm_by_name, _ = base_menus
    vm_cnt, _, vm_by_id = ver_menus
    menu_s2c = [0xFFFF] * vm_cnt
    for vid in range(vm_cnt):
        nm = vm_by_id.get(vid)
        menu_s2c[vid] = bm_by_name.get(nm, 0xFFFF) if nm else 0xFFFF

    # Binary format: MAGIC 'PMAP', u32 version=1, u32 pv, 6*u32 lengths, then arrays of u16
    buf = bytearray()
    buf += struct.pack(
        "<4sIIIIIIII",
        b"PMAP",
        1,
        pv,
        len(block_s2c),
        len(item_s2c),
        len(item_c2s),
        len(ent_s2c),
        len(comp_s2c),
        len(menu_s2c),
    )
    for arr in (block_s2c, item_s2c, item_c2s, ent_s2c, comp_s2c, menu_s2c):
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

    print(
        f"[proto_map_{pv}.bin] {len(buf)//1024} KB | "
        f"blocks exact={b_exact_hit} def={b_def_hit} stone_fb={b_fallback} | "
        f"items={vi_cnt}->{bi_cnt} | ents={ve_cnt}->{be_cnt} | comps={vc_cnt}->{bc_cnt} | menus={vm_cnt}->{bm_cnt}"
    )


def main():
    base_blocks = load_block_state_maps("26.2")
    base_items = load_registry_map("26.2", "minecraft:item")
    base_ents = load_registry_map("26.2", "minecraft:entity_type")
    base_comps = load_registry_map("26.2", "minecraft:data_component_type")
    base_menus = load_registry_map("26.2", "minecraft:menu")

    # Verify 26.2 matches existing mc_native/data/item_names.txt and entity_names.txt
    existing_items = (DATA_DIR / "item_names.txt").read_text(encoding="utf-8").splitlines()
    mismatches = 0
    for i, nm in enumerate(existing_items[:50]):
        if nm and nm != "air" and base_items[1].get(nm) != i:
            mismatches += 1
    print(f"[26.2 verify] item_names[0..50] mismatches={mismatches} (base items={base_items[0]}, ents={base_ents[0]}, blocks={base_blocks[0]})")

    profiles_cpp = []
    for pv, ver, jar in VERSIONS:
        login_cb, login_sb = extract_protocol_lists(jar, "net.minecraft.network.protocol.login.LoginProtocols")
        cfg_cb, cfg_sb = extract_protocol_lists(jar, "net.minecraft.network.protocol.configuration.ConfigurationProtocols")
        play_cb, play_sb = extract_protocol_lists(jar, "net.minecraft.network.protocol.game.GameProtocols")

        has_apply_opt = "CLIENTBOUND_APPLY_OPTIONS" in login_cb
        punch_zero = "SERVERBOUND_PUNCH" in play_sb

        fields = [
            f'    "{ver}", {pv},',
            f'    {"true" if has_apply_opt else "false"}, // has_login_apply_options',
            f'    {"true" if punch_zero else "false"}, // c2s_punch_is_zero_bytes',
            f'    true, // chunk_section_has_fluid_count',
            f'    true, // use_world_clock_time_sync',
            f'    true, // container_id_is_varint',
            f'    // Login C2S / S2C',
            f'    {pkt_id(login_sb, "SERVERBOUND_HELLO")}, {pkt_id(login_sb, "SERVERBOUND_KEY")}, {pkt_id(login_sb, "SERVERBOUND_LOGIN_ACKNOWLEDGED")}, {pkt_id(login_sb, "SERVERBOUND_OPTIONS_APPLIED")},',
            f'    {pkt_id(login_cb, "CLIENTBOUND_LOGIN_DISCONNECT")}, {pkt_id(login_cb, "CLIENTBOUND_HELLO", "CLIENTBOUND_KEY")}, {pkt_id(login_cb, "CLIENTBOUND_LOGIN_FINISHED")}, {pkt_id(login_cb, "CLIENTBOUND_LOGIN_COMPRESSION", "CLIENTBOUND_SETUP_COMPRESSION")}, {pkt_id(login_cb, "CLIENTBOUND_APPLY_OPTIONS")},',
            f'    // Config C2S / S2C',
            f'    {pkt_id(cfg_sb, "SERVERBOUND_CLIENT_INFORMATION")}, {pkt_id(cfg_sb, "SERVERBOUND_CUSTOM_PAYLOAD")}, {pkt_id(cfg_sb, "SERVERBOUND_FINISH_CONFIGURATION")}, {pkt_id(cfg_sb, "SERVERBOUND_KEEP_ALIVE")}, {pkt_id(cfg_sb, "SERVERBOUND_PONG")}, {pkt_id(cfg_sb, "SERVERBOUND_SELECT_KNOWN_PACKS")}, {pkt_id(cfg_sb, "SERVERBOUND_ACCEPT_CODE_OF_CONDUCT")},',
            f'    {pkt_id(cfg_cb, "CLIENTBOUND_DISCONNECT")}, {pkt_id(cfg_cb, "CLIENTBOUND_FINISH_CONFIGURATION")}, {pkt_id(cfg_cb, "CLIENTBOUND_KEEP_ALIVE")}, {pkt_id(cfg_cb, "CLIENTBOUND_PING")}, {pkt_id(cfg_cb, "CLIENTBOUND_REGISTRY_DATA")}, {pkt_id(cfg_cb, "CLIENTBOUND_SELECT_KNOWN_PACKS")}, {pkt_id(cfg_cb, "CLIENTBOUND_CODE_OF_CONDUCT")},',
            f'    // Play C2S',
            f'    {pkt_id(play_sb, "SERVERBOUND_ACCEPT_TELEPORTATION")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_ATTACK")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CHANGE_GAME_MODE")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CHAT_COMMAND")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CHAT")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CHUNK_BATCH_RECEIVED")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CLIENT_COMMAND")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CLIENT_TICK_END")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CLIENT_INFORMATION")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_COMMAND_SUGGESTION")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CONFIGURATION_ACKNOWLEDGED")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CONTAINER_CLICK")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_CONTAINER_CLOSE")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_INTERACT")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_KEEP_ALIVE")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_MOVE_PLAYER_POS")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_MOVE_PLAYER_POS_ROT")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_MOVE_PLAYER_ROT")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_MOVE_PLAYER_STATUS_ONLY")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_PICK_ITEM_FROM_BLOCK")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_PLAYER_ABILITIES")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_PLAYER_ACTION")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_PLAYER_COMMAND")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_PLAYER_INPUT")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_PLAYER_LOADED")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_PONG")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_SET_CARRIED_ITEM")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_SET_CREATIVE_MODE_SLOT")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_SWING", "SERVERBOUND_PUNCH")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_USE_ITEM_ON")},',
            f'    {pkt_id(play_sb, "SERVERBOUND_USE_ITEM")},',
            f'    // Play S2C',
            f'    {pkt_id(play_cb, "CLIENTBOUND_BUNDLE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_ADD_ENTITY")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_ANIMATE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_BLOCK_DESTRUCTION")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_BLOCK_ENTITY_DATA")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_BLOCK_UPDATE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_BOSS_EVENT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_CHUNK_BATCH_FINISHED")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_CLEAR_TITLES")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_COMMAND_SUGGESTIONS")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_CONTAINER_CLOSE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_CONTAINER_SET_CONTENT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_CONTAINER_SET_DATA")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_CONTAINER_SET_SLOT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_CUSTOM_CHAT_COMPLETIONS")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_DAMAGE_EVENT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_DISCONNECT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_DISGUISED_CHAT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_ENTITY_EVENT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_ENTITY_POSITION_SYNC")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_EXPLODE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_GAME_EVENT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_HURT_ANIMATION")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_KEEP_ALIVE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_LEVEL_CHUNK_WITH_LIGHT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_LEVEL_EVENT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_LIGHT_UPDATE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_LOGIN")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_MOVE_ENTITY_POS")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_MOVE_ENTITY_POS_ROT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_MOVE_ENTITY_ROT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_OPEN_SCREEN")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_PING")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_PLAYER_ABILITIES")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_PLAYER_CHAT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_PLAYER_COMBAT_KILL")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_PLAYER_INFO_UPDATE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_PLAYER_POSITION")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_REMOVE_ENTITIES")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_REMOVE_MOB_EFFECT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_RESPAWN")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_ROTATE_HEAD")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SECTION_BLOCKS_UPDATE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_ACTION_BAR_TEXT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_CURSOR_ITEM")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_ENTITY_DATA")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_ENTITY_MOTION")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_EQUIPMENT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_EXPERIENCE")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_HEALTH")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_HELD_SLOT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_PLAYER_INVENTORY")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_SUBTITLE_TEXT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_TIME")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_TITLE_TEXT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SET_TITLES_ANIMATION")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_START_CONFIGURATION")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_SYSTEM_CHAT")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_TAB_LIST")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_TAKE_ITEM_ENTITY")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_TELEPORT_ENTITY")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_UPDATE_ATTRIBUTES")},',
            f'    {pkt_id(play_cb, "CLIENTBOUND_UPDATE_MOB_EFFECT")},',
        ]
        profiles_cpp.append(f"inline constexpr ProtocolProfile PROFILE_{pv} = {{\n" + "\n".join(fields) + "\n};\n")

        if pv != 776:
            ver_blocks = load_block_state_maps(ver)
            ver_items = load_registry_map(ver, "minecraft:item")
            ver_ents = load_registry_map(ver, "minecraft:entity_type")
            ver_comps = load_registry_map(ver, "minecraft:data_component_type")
            ver_menus = load_registry_map(ver, "minecraft:menu")
            write_proto_map_bin(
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
            )

    hpp = """#pragma once
// AUTO-GENERATED by mc_native/gen_multi_proto.py from official 26.2 / 26.3 / 26.4 jars.
// Do not edit manually.

namespace mc_proto {

struct ProtocolProfile {
    const char* name;
    int protocol_version;
    bool has_login_apply_options;
    bool c2s_punch_is_zero_bytes;
    bool chunk_section_has_fluid_count;
    bool use_world_clock_time_sync;
    bool container_id_is_varint;

    int c2s_login_hello;
    int c2s_login_key;
    int c2s_login_ack;
    int c2s_login_options_applied;
    int s2c_login_disconnect;
    int s2c_login_hello;
    int s2c_login_finished;
    int s2c_login_compression;
    int s2c_login_apply_options;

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
};

""" + "\n".join(profiles_cpp) + """
inline constexpr const ProtocolProfile* ALL_PROFILES[] = {
    &PROFILE_776,
    &PROFILE_777,
    &PROFILE_778,
};

inline const ProtocolProfile* find_profile(int pv) {
    for (const auto* p : ALL_PROFILES) {
        if (p->protocol_version == pv) return p;
    }
    return nullptr;
}

} // namespace mc_proto
"""
    (SRC_DIR / "protocol_tables.hpp").write_text(hpp, encoding="utf-8")
    print(f"[protocol_tables.hpp] wrote {len(hpp)} bytes")


if __name__ == "__main__":
    main()
