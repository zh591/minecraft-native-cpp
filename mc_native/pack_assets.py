import os
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA_DIR = ROOT / "mc_native" / "data"
ENTITY_DIR = ROOT / "mc_native" / "assets" / "entity"
OUT_BIN = ROOT / "mc_native" / "assets_pack.bin"
OUT_RC = ROOT / "mc_native" / "assets_pack.rc"

REQUIRED_DATA_FILES = [
    "blocks.bin",
    "atlas.rgba",
    "destroy_stages.rgba",
    "item_names.txt",
    "item_to_state.bin",
    "item_uv.bin",
    "entity_names.txt",
    "inventory.raw",
    "crafting_table.raw",
    "furnace.raw",
    "blast_furnace.raw",
    "smoker.raw",
    "generic_54.raw",
    "furnace_lit.raw",
    "furnace_burn.raw",
    "slot_helmet.raw",
    "slot_chestplate.raw",
    "slot_leggings.raw",
    "slot_boots.raw",
    "slot_shield.raw",
    "hotbar.raw",
    "hotbar_selection.raw",
    "crosshair.raw",
    "heart_container.raw",
    "full.raw",
    "heart_half.raw",
    "food_empty.raw",
    "food_full.raw",
    "food_half.raw",
    "ui_button.raw",
    "ui_button_highlighted.raw",
    "ui_button_disabled.raw",
    "ui_slider.raw",
    "ui_slider_highlighted.raw",
    "ui_slider_handle.raw",
    "ui_slider_handle_highlighted.raw",
    "ui_header_sep.raw",
    "ui_footer_sep.raw",
    "ui_unknown_server.raw",
    "ui_srv_join.raw",
    "ui_srv_join_hl.raw",
    "ui_ping_1.raw",
    "ui_ping_2.raw",
    "ui_ping_3.raw",
    "ui_ping_4.raw",
    "ui_ping_5.raw",
    "ui_ping_unreachable.raw",
    "ui_pinging_1.raw",
    "ui_pinging_2.raw",
    "ui_pinging_3.raw",
    "ui_pinging_4.raw",
    "ui_pinging_5.raw",
    "menu_panorama.raw",
    "title_minecraft.raw",
    "title_edition.raw",
    "panorama_0.raw",
    "panorama_1.raw",
    "panorama_2.raw",
    "panorama_3.raw",
    "panorama_4.raw",
    "panorama_5.raw",
    "splashes.txt",
    "vanilla_font.bin",
    "clouds.raw",
    "xp_bg.raw",
    "xp_fill.raw",
    "colormap_grass.raw",
    "colormap_foliage.raw",
    "colormap_dry_foliage.raw",
    "hud_armor_empty.raw",
    "hud_armor_half.raw",
    "hud_armor_full.raw",
    "hud_air.raw",
    "hud_air_bursting.raw",
    "hud_air_empty.raw",
    "hud_offhand_left.raw",
    "item_shield.raw",
    "item_compass.raw",
    "item_crossbow.raw",
    "item_clock.raw",
    "item_recovery_compass.raw",
    "item_banner_cloth.raw",
    "ui_recipe_book.raw",
    "ui_recipe_book_hl.raw",
    "recipe_book_bg.raw",
    "rb_tab.raw",
    "rb_tab_sel.raw",
    "rb_filter_off.raw",
    "rb_filter_off_hl.raw",
    "rb_filter_on.raw",
    "rb_filter_on_hl.raw",
    "rb_furn_filter_off.raw",
    "rb_furn_filter_off_hl.raw",
    "rb_furn_filter_on.raw",
    "rb_furn_filter_on_hl.raw",
    "rb_slot_ok.raw",
    "rb_slot_no.raw",
    "rb_slot_many_ok.raw",
    "rb_slot_many_no.raw",
    "rb_overlay_bg.raw",
    "rb_page_prev.raw",
    "rb_page_prev_hl.raw",
    "rb_page_next.raw",
    "rb_page_next_hl.raw",
    "cr_tab_items.raw",
    "cr_tab_search.raw",
    "cr_tab_inv.raw",
    "cr_scroller.raw",
    "cr_scroller_dis.raw",
    "cr_tab_ts_1.raw",
    "cr_tab_ts_2.raw",
    "cr_tab_ts_7.raw",
    "cr_tab_tu_1.raw",
    "cr_tab_tu_2.raw",
    "cr_tab_tu_7.raw",
    "cr_tab_bs_1.raw",
    "cr_tab_bs_2.raw",
    "cr_tab_bs_7.raw",
    "cr_tab_bu_1.raw",
    "cr_tab_bu_2.raw",
    "cr_tab_bu_7.raw",
    "gm_switcher_bg.raw",
    "gm_slot.raw",
    "gm_sel.raw",
    "recipes.bin",
    "particle_flame.raw",
    "particle_smoke.raw",
    "particle_crit.raw",
    "particle_damage.raw",
    "particle_sweep.raw",
    "particle_poof.raw",
    "particle_big_smoke.raw",
    "particle_glint.raw",
    "particle_leaves.raw",
    "particle_cherry_leaves.raw",
    "particle_pale_leaves.raw",
    "mob_phantom.raw",
    "ent_phantom_eyes.raw",
    "mob_ender_dragon.raw",
    "mob_ender_dragon_eyes.raw",
    "ent_end_crystal.raw",
    "mob_enderman_eyes.raw",
    "env_end_sky.raw",
    "ent_xp_orb.raw",
    "ent_wind_charge.raw",
    "fx_fire_0.raw",
    "frame_wood.raw",
    "frame_bg.raw",
    "glow_frame_bg.raw",
    "anim_tiles.bin",
    "zh_cn.tsv",
]


def main() -> None:
    files: list[tuple[str, Path]] = []
    for name in REQUIRED_DATA_FILES:
        p = DATA_DIR / name
        if not p.is_file():
            raise FileNotFoundError(f"Missing required asset: {p}")
        rel = p.relative_to(ROOT).as_posix()
        files.append((rel, p))

    for p in sorted(DATA_DIR.glob("proto_map_*.bin"), key=lambda x: x.name):
        if p.is_file():
            rel = p.relative_to(ROOT).as_posix()
            files.append((rel, p))

    if ENTITY_DIR.is_dir():
        for p in sorted(ENTITY_DIR.rglob("*.raw"), key=lambda x: x.as_posix()):
            if p.is_file():
                rel = p.relative_to(ROOT).as_posix()
                files.append((rel, p))

    entries: list[tuple[bytes, bytes, int]] = []
    total_raw = 0
    total_comp = 0
    for rel, p in files:
        raw = p.read_bytes()
        comp = zlib.compress(raw, 9)
        entries.append((rel.encode("utf-8"), comp, len(raw)))
        total_raw += len(raw)
        total_comp += len(comp)

    header_size = 8
    index_size = sum(2 + len(rel_b) + 12 for rel_b, _, _ in entries)
    payload_offset = header_size + index_size

    buf = bytearray()
    buf.extend(b"MCPK")
    buf.extend(struct.pack("<I", len(entries)))

    cur_off = payload_offset
    for rel_b, comp, raw_len in entries:
        buf.extend(struct.pack("<H", len(rel_b)))
        buf.extend(rel_b)
        buf.extend(struct.pack("<III", cur_off, len(comp), raw_len))
        cur_off += len(comp)

    for _, comp, _ in entries:
        buf.extend(comp)

    OUT_BIN.write_bytes(bytes(buf))
    rc_lines = []
    if (OUT_RC.parent / "mc_icon.ico").is_file():
        rc_lines.append('1 ICON "mc_icon.ico"')
    rc_lines.append('101 RCDATA "assets_pack.bin"')
    OUT_RC.write_text("\n".join(rc_lines) + "\n", encoding="utf-8")

    print(f"Packed {len(entries)} files into {OUT_BIN}")
    print(f"Uncompressed total: {total_raw:,} bytes ({total_raw / (1024 * 1024):.2f} MB)")
    print(f"Compressed archive: {len(buf):,} bytes ({len(buf) / (1024 * 1024):.2f} MB)")


if __name__ == "__main__":
    main()
