import io
import json
import struct
import zipfile
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
DATA_DIR = ROOT / "mc_native" / "data"
ARMOR_DIR = ROOT / "mc_native" / "assets" / "entity" / "armor"
JAR = Path(r"D:\a\.minecraft\versions\26.2\26.2.jar")


def save_raw(im: Image.Image, out_path: Path) -> None:
    rgba = im.convert("RGBA")
    w, h = rgba.size
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(struct.pack("<II", w, h) + rgba.tobytes())


def read_blocks_hdr():
    b = (DATA_DIR / "blocks.bin").read_bytes()
    nStates, nModels, nNames, cols, aw, ah, waterTile, lavaTile = struct.unpack_from("<8I", b, 4)
    return cols, aw, ah, waterTile, lavaTile


def read_atlas():
    raw = (DATA_DIR / "atlas.rgba").read_bytes()
    # Try headered or headerless atlas.rgba
    cols, aw, ah, waterTile, lavaTile = read_blocks_hdr()
    expected = aw * ah * 4
    if len(raw) == expected:
        return raw, cols, aw, ah, waterTile, lavaTile
    elif len(raw) == expected + 8:
        w, h = struct.unpack_from("<II", raw, 0)
        return raw[8:], cols, w, h, waterTile, lavaTile
    raise RuntimeError(f"Unexpected atlas.rgba size={len(raw)} expected={expected}")


def main() -> None:
    ARMOR_DIR.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(JAR) as z:
        names_set = set(z.namelist())

        # 1. Biome Colormaps
        cm_map = {
            "assets/minecraft/textures/colormap/grass.png": "colormap_grass.raw",
            "assets/minecraft/textures/colormap/foliage.png": "colormap_foliage.raw",
            "assets/minecraft/textures/colormap/dry_foliage.png": "colormap_dry_foliage.raw",
        }
        for src, dst in cm_map.items():
            im = Image.open(io.BytesIO(z.read(src)))
            save_raw(im, DATA_DIR / dst)
            print(f"[CM] {dst}: {im.size[0]}x{im.size[1]}")

        # 2. HUD Sprites
        hud_map = {
            "assets/minecraft/textures/gui/sprites/hud/armor_empty.png": "hud_armor_empty.raw",
            "assets/minecraft/textures/gui/sprites/hud/armor_half.png": "hud_armor_half.raw",
            "assets/minecraft/textures/gui/sprites/hud/armor_full.png": "hud_armor_full.raw",
            "assets/minecraft/textures/gui/sprites/hud/air.png": "hud_air.raw",
            "assets/minecraft/textures/gui/sprites/hud/air_bursting.png": "hud_air_bursting.raw",
            "assets/minecraft/textures/gui/sprites/hud/air_empty.png": "hud_air_empty.raw",
            "assets/minecraft/textures/gui/sprites/hud/hotbar_offhand_left.png": "hud_offhand_left.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/button.png": "ui_recipe_book.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/button_highlighted.png": "ui_recipe_book_hl.raw",
            "assets/minecraft/textures/particle/flame.png": "particle_flame.raw",
            "assets/minecraft/textures/particle/generic_4.png": "particle_smoke.raw",
            "assets/minecraft/textures/item/compass_16.png": "item_compass.raw",
        }
        for src, dst in hud_map.items():
            if src in names_set:
                im = Image.open(io.BytesIO(z.read(src)))
                save_raw(im, DATA_DIR / dst)
                print(f"[HUD] {dst}: {im.size[0]}x{im.size[1]}")
            else:
                print(f"[HUD] MISSING {src}")

        # 2b. Shield 3D texture + crisp 16x16 GUI item icon
        shield_src = "assets/minecraft/textures/entity/shield/shield_base_nopattern.png"
        if shield_src in names_set:
            sim = Image.open(io.BytesIO(z.read(shield_src))).convert("RGBA")
            save_raw(sim, ROOT / "mc_native" / "assets" / "entity" / "shield_base.raw")
            print(f"[SHIELD] shield_base.raw: {sim.size[0]}x{sim.size[1]}")
            # Crop the 12x22 front plate (1,1,13,23) and fit cleanly centered onto a 16x16 canvas
            plate = sim.crop((1, 1, 13, 23))
            # Scale down preserving crisp oak + iron-rim silhouette (10x16 centered inside 16x16)
            scaled = plate.resize((10, 16), Image.NEAREST)
            # Crisp dark border + iron stud detail kept from front plate
            icon = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
            icon.paste(scaled, (3, 0))
            save_raw(icon, DATA_DIR / "item_shield.raw")
            print("[SHIELD] item_shield.raw: 16x16")
        else:
            print(f"[SHIELD] MISSING {shield_src}")

        # 2c. Recipe Book Background (147x166 cropped from (1,1,148,167)) + Sprites
        rb_bg_src = "assets/minecraft/textures/gui/recipe_book.png"
        if rb_bg_src in names_set:
            rb_im = Image.open(io.BytesIO(z.read(rb_bg_src))).convert("RGBA").crop((1, 1, 148, 167))
            save_raw(rb_im, DATA_DIR / "recipe_book_bg.raw")
            print(f"[RB] recipe_book_bg.raw: {rb_im.size[0]}x{rb_im.size[1]}")
        else:
            print(f"[RB] MISSING {rb_bg_src}")

        rb_sprites = {
            "assets/minecraft/textures/gui/sprites/recipe_book/tab.png": "rb_tab.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/tab_selected.png": "rb_tab_sel.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/filter_disabled.png": "rb_filter_off.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/filter_disabled_highlighted.png": "rb_filter_off_hl.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/filter_enabled.png": "rb_filter_on.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/filter_enabled_highlighted.png": "rb_filter_on_hl.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/furnace_filter_disabled.png": "rb_furn_filter_off.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/furnace_filter_disabled_highlighted.png": "rb_furn_filter_off_hl.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/furnace_filter_enabled.png": "rb_furn_filter_on.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/furnace_filter_enabled_highlighted.png": "rb_furn_filter_on_hl.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/slot_craftable.png": "rb_slot_ok.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/slot_uncraftable.png": "rb_slot_no.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/slot_many_craftable.png": "rb_slot_many_ok.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/slot_many_uncraftable.png": "rb_slot_many_no.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/overlay_recipe.png": "rb_overlay_bg.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/page_backward.png": "rb_page_prev.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/page_backward_highlighted.png": "rb_page_prev_hl.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/page_forward.png": "rb_page_next.raw",
            "assets/minecraft/textures/gui/sprites/recipe_book/page_forward_highlighted.png": "rb_page_next_hl.raw",
        }
        for src, dst in rb_sprites.items():
            if src in names_set:
                im = Image.open(io.BytesIO(z.read(src)))
                save_raw(im, DATA_DIR / dst)
                print(f"[RB] {dst}: {im.size[0]}x{im.size[1]}")
            else:
                print(f"[RB] MISSING {src}")

        # 2d. Creative Inventory (195x136 cropped) + Scroller + Tabs + GameMode Switcher
        cr_crops = {
            "assets/minecraft/textures/gui/container/creative_inventory/tab_items.png": ("cr_tab_items.raw", (0, 0, 195, 136)),
            "assets/minecraft/textures/gui/container/creative_inventory/tab_item_search.png": ("cr_tab_search.raw", (0, 0, 195, 136)),
            "assets/minecraft/textures/gui/container/creative_inventory/tab_inventory.png": ("cr_tab_inv.raw", (0, 0, 195, 136)),
            "assets/minecraft/textures/gui/container/gamemode_switcher.png": ("gm_switcher_bg.raw", (0, 0, 125, 75)),
        }
        for src, (dst, box) in cr_crops.items():
            if src in names_set:
                im = Image.open(io.BytesIO(z.read(src))).convert("RGBA").crop(box)
                save_raw(im, DATA_DIR / dst)
                print(f"[CR] {dst}: {im.size[0]}x{im.size[1]}")
            else:
                print(f"[CR] MISSING {src}")

        cr_sprites = {
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/scroller.png": "cr_scroller.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/scroller_disabled.png": "cr_scroller_dis.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_top_selected_1.png": "cr_tab_ts_1.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_top_selected_2.png": "cr_tab_ts_2.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_top_selected_7.png": "cr_tab_ts_7.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_top_unselected_1.png": "cr_tab_tu_1.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_top_unselected_2.png": "cr_tab_tu_2.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_top_unselected_7.png": "cr_tab_tu_7.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_bottom_selected_1.png": "cr_tab_bs_1.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_bottom_selected_2.png": "cr_tab_bs_2.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_bottom_selected_7.png": "cr_tab_bs_7.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_bottom_unselected_1.png": "cr_tab_bu_1.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_bottom_unselected_2.png": "cr_tab_bu_2.raw",
            "assets/minecraft/textures/gui/sprites/container/creative_inventory/tab_bottom_unselected_7.png": "cr_tab_bu_7.raw",
            "assets/minecraft/textures/gui/sprites/gamemode_switcher/slot.png": "gm_slot.raw",
            "assets/minecraft/textures/gui/sprites/gamemode_switcher/selection.png": "gm_sel.raw",
        }
        for src, dst in cr_sprites.items():
            if src in names_set:
                im = Image.open(io.BytesIO(z.read(src)))
                save_raw(im, DATA_DIR / dst)
                print(f"[CR] {dst}: {im.size[0]}x{im.size[1]}")
            else:
                print(f"[CR] MISSING {src}")

        # 3. 3D Humanoid Armor Textures
        outer_mats = ["leather", "leather_overlay", "chainmail", "iron", "gold", "diamond", "netherite", "turtle_scute", "copper"]
        for m in outer_mats:
            src = f"assets/minecraft/textures/entity/equipment/humanoid/{m}.png"
            if src in names_set:
                im = Image.open(io.BytesIO(z.read(src)))
                save_raw(im, ARMOR_DIR / f"{m}.raw")
                print(f"[ARMOR] {m}.raw: {im.size[0]}x{im.size[1]}")
        leg_mats = ["leather", "leather_overlay", "chainmail", "iron", "gold", "diamond", "netherite", "copper"]
        for m in leg_mats:
            src = f"assets/minecraft/textures/entity/equipment/humanoid_leggings/{m}.png"
            if src in names_set:
                im = Image.open(io.BytesIO(z.read(src)))
                save_raw(im, ARMOR_DIR / f"{m}_leggings.raw")
                print(f"[ARMOR] {m}_leggings.raw: {im.size[0]}x{im.size[1]}")

        # 4. Animated Block & Fluid Tiles (anim_tiles.bin)
        atlas_bytes, cols, aw, ah, waterTile, lavaTile = read_atlas()
        rows = ah // 16
        total_tiles = cols * rows
        tile_hash: dict[bytes, list[int]] = {}
        for ti in range(total_tiles):
            tx = (ti % cols) * 16
            ty = (ti // cols) * 16
            buf = bytearray(16 * 16 * 4)
            for y in range(16):
                src_off = ((ty + y) * aw + tx) * 4
                buf[y * 64:(y + 1) * 64] = atlas_bytes[src_off:src_off + 64]
            key = bytes(buf)
            tile_hash.setdefault(key, []).append(ti)

        def parse_anim_strip(tex_path: str, explicit_tile: int | None = None):
            meta_path = tex_path + ".mcmeta"
            if tex_path not in names_set or meta_path not in names_set:
                return None
            im = Image.open(io.BytesIO(z.read(tex_path))).convert("RGBA")
            w, h = im.size
            if w != 16 or h < 32 or (h % 16) != 0:
                return None
            nframes = h // 16
            meta = json.loads(z.read(meta_path).decode("utf-8"))
            anim = meta.get("animation")
            if not anim:
                return None
            frametime = max(1, int(anim.get("frametime", 1)))
            interpolate = 1 if anim.get("interpolate", False) else 0
            frames_raw = anim.get("frames")
            seq = []
            if frames_raw:
                for fe in frames_raw:
                    if isinstance(fe, int):
                        if 0 <= fe < nframes:
                            seq.append((fe, frametime))
                    elif isinstance(fe, dict):
                        idx = int(fe.get("index", 0))
                        ft = max(1, int(fe.get("time", frametime)))
                        if 0 <= idx < nframes:
                            seq.append((idx, ft))
            if not seq:
                seq = [(i, frametime) for i in range(nframes)]

            matched_tiles = []
            if explicit_tile is not None:
                matched_tiles = [explicit_tile]
            else:
                f0 = im.crop((0, 0, 16, 16)).tobytes()
                if f0 in tile_hash:
                    matched_tiles = list(tile_hash[f0])
                else:
                    # Try matching any frame or fuzzy first-pixel match only for key animated blocks
                    return None

            strip_bytes = im.tobytes()
            return [(ti, nframes, frametime, interpolate, seq, strip_bytes) for ti in matched_tiles]

        entries = []
        seen_tiles = set()
        # Explicit water_still & lava_still first
        for fp, ti in [
            ("assets/minecraft/textures/block/water_still.png", waterTile),
            ("assets/minecraft/textures/block/lava_still.png", lavaTile),
        ]:
            res = parse_anim_strip(fp, explicit_tile=ti)
            if res:
                for e in res:
                    if e[0] not in seen_tiles:
                        seen_tiles.add(e[0])
                        entries.append(e)
                        print(f"[ANIM] explicit {Path(fp).name} -> tile {e[0]} ({e[1]}f, ft={e[2]}, interp={e[3]})")

        # Match remaining animated block textures against atlas.rgba
        mcmeta_list = sorted(
            n[:-7] for n in names_set
            if n.startswith("assets/minecraft/textures/block/") and n.endswith(".png.mcmeta")
        )
        for fp in mcmeta_list:
            if fp.endswith("water_still.png") or fp.endswith("lava_still.png"):
                continue
            res = parse_anim_strip(fp)
            if res:
                for e in res:
                    if e[0] not in seen_tiles:
                        seen_tiles.add(e[0])
                        entries.append(e)

        out = bytearray()
        out.extend(b"ANM1")
        out.extend(struct.pack("<I", len(entries)))
        for ti, nframes, frametime, interpolate, seq, strip_bytes in entries:
            nseq = min(255, len(seq))
            out.extend(struct.pack("<IHHBBH", ti, nframes, frametime, interpolate, nseq, 0))
            for idx, _ in seq[:nseq]:
                out.extend(struct.pack("<H", idx))
            for _, ft in seq[:nseq]:
                out.extend(struct.pack("<H", ft))
            out.extend(strip_bytes)
        (DATA_DIR / "anim_tiles.bin").write_bytes(bytes(out))
        print(f"[ANIM] Wrote anim_tiles.bin: {len(entries)} animated tiles, {len(out):,} bytes")

        # 5. Recipes Database (recipes.bin) resolved from data/minecraft/recipe/*.json + tags/item/*.json
        item_names_list = (DATA_DIR / "item_names.txt").read_text(encoding="utf-8").splitlines()
        name_to_id: dict[str, int] = {}
        for idx, nm in enumerate(item_names_list):
            nm = nm.strip()
            if nm:
                name_to_id[nm] = idx
                name_to_id["minecraft:" + nm] = idx

        raw_tags: dict[str, list] = {}
        for tn in names_set:
            if tn.startswith("data/minecraft/tags/item/") and tn.endswith(".json"):
                tkey = tn[len("data/minecraft/tags/item/"):-len(".json")]
                try:
                    td = json.loads(z.read(tn).decode("utf-8"))
                    raw_tags["minecraft:" + tkey] = td.get("values", [])
                except Exception:
                    pass

        resolved_tag_cache: dict[str, list[int]] = {}
        def resolve_tag(tname: str, visiting: set[str] | None = None) -> list[int]:
            if not tname.startswith("minecraft:"):
                tname = "minecraft:" + tname
            if tname in resolved_tag_cache:
                return resolved_tag_cache[tname]
            if visiting is None:
                visiting = set()
            if tname in visiting:
                return []
            visiting.add(tname)
            ids: list[int] = []
            seen: set[int] = set()
            for entry in raw_tags.get(tname, []):
                val = entry.get("id", "") if isinstance(entry, dict) else (entry if isinstance(entry, str) else "")
                if not val:
                    continue
                if val.startswith("#"):
                    for iid in resolve_tag(val[1:], visiting):
                        if iid not in seen:
                            seen.add(iid)
                            ids.append(iid)
                else:
                    iid = name_to_id.get(val)
                    if iid is not None and iid > 0 and iid not in seen:
                        seen.add(iid)
                        ids.append(iid)
            visiting.discard(tname)
            resolved_tag_cache[tname] = ids
            return ids

        def resolve_ingredient(ing) -> list[int]:
            ids: list[int] = []
            seen: set[int] = set()
            def add_id(iid: int | None):
                if iid is not None and iid > 0 and iid not in seen:
                    seen.add(iid)
                    ids.append(iid)
            def handle(x):
                if isinstance(x, str):
                    if x.startswith("#"):
                        for iid in resolve_tag(x[1:]):
                            add_id(iid)
                    else:
                        add_id(name_to_id.get(x))
                elif isinstance(x, list):
                    for sub in x:
                        handle(sub)
                elif isinstance(x, dict):
                    if "item" in x and isinstance(x["item"], str):
                        add_id(name_to_id.get(x["item"]))
                    elif "tag" in x and isinstance(x["tag"], str):
                        for iid in resolve_tag(x["tag"]):
                            add_id(iid)
            handle(ing)
            return ids

        craft_cat_map = {"equipment": 0, "building": 1, "misc": 2, "redstone": 3}
        smelt_cat_map = {"food": 0, "blocks": 1, "misc": 2}
        parsed_recipes = []
        for rn in sorted(n for n in names_set if n.startswith("data/minecraft/recipe/") and n.endswith(".json")):
            try:
                rd = json.loads(z.read(rn).decode("utf-8"))
            except Exception:
                continue
            rtype = rd.get("type", "")
            res = rd.get("result")
            if isinstance(res, str):
                res_name = res
                res_count = 1
            elif isinstance(res, dict):
                res_name = res.get("id", "")
                res_count = int(res.get("count", 1))
            else:
                continue
            res_id = name_to_id.get(res_name)
            if res_id is None or res_id <= 0 or res_count <= 0:
                continue
            res_count = min(64, res_count)
            short_res = res_name.split(":", 1)[-1]
            cat_str = rd.get("category", "misc")

            slots: list[list[int]] = [[] for _ in range(9)]
            kind = -1
            shapeless = 0
            rw, rh = 1, 1

            if rtype == "minecraft:crafting_shaped":
                pat = rd.get("pattern", [])
                key = rd.get("key", {})
                if not pat or not isinstance(pat, list):
                    continue
                rh = len(pat)
                rw = max(len(row) for row in pat)
                if rw < 1 or rw > 3 or rh < 1 or rh > 3:
                    continue
                ok = True
                for r_i, row in enumerate(pat):
                    for c_i, ch in enumerate(row):
                        if ch == " ":
                            continue
                        if ch not in key:
                            ok = False
                            break
                        ids = resolve_ingredient(key[ch])
                        if not ids:
                            ok = False
                            break
                        slots[r_i * 3 + c_i] = ids
                    if not ok:
                        break
                if not ok or all(len(s) == 0 for s in slots):
                    continue
                kind = 0 if (rw <= 2 and rh <= 2) else 1
                cat = craft_cat_map.get(cat_str, 2)
                shapeless = 0
            elif rtype == "minecraft:crafting_shapeless":
                ings = rd.get("ingredients", [])
                if not ings or len(ings) > 9:
                    continue
                ok = True
                for i_i, ing in enumerate(ings):
                    ids = resolve_ingredient(ing)
                    if not ids:
                        ok = False
                        break
                    slots[i_i] = ids
                if not ok:
                    continue
                kind = 0 if len(ings) <= 4 else 1
                cat = craft_cat_map.get(cat_str, 2)
                shapeless = 1
                rw = min(3, len(ings))
                rh = (len(ings) + 2) // 3
            elif rtype in ("minecraft:smelting", "minecraft:blasting", "minecraft:smoking"):
                ing = rd.get("ingredient")
                ids = resolve_ingredient(ing)
                if not ids:
                    continue
                slots[0] = ids
                kind = 2 if rtype == "minecraft:smelting" else (3 if rtype == "minecraft:blasting" else 4)
                cat = smelt_cat_map.get(cat_str, 2)
                shapeless = 0
                rw, rh = 1, 1
            else:
                continue

            # Assign normalized group key so same-kind variants stack cleanly into one Vanilla slot
            grp_raw = rd.get("group", "")
            norm_grp_map = {
                "bed_dye": "bed", "carpet_dye": "carpet", "wool_dye": "wool",
                "stained_glass_pane_dye": "stained_glass_pane", "stained_glass_dye": "stained_glass",
                "shulker_box_dye": "shulker_box", "candle_dye": "candle", "dyed_candle": "candle",
                "banner_dye": "banner", "terracotta_dye": "stained_terracotta",
                "bundle_dye": "bundle", "harness_dye": "harness",
            }
            if grp_raw:
                grp_key = norm_grp_map.get(grp_raw, grp_raw)
            else:
                grp_key = ""
                for sfx in ("_chest_boat", "_hanging_sign", "_pressure_plate", "_fence_gate",
                            "_stained_glass_pane", "_stained_glass", "_concrete_powder",
                            "_planks", "_slab", "_stairs", "_trapdoor", "_button", "_fence",
                            "_door", "_sign", "_boat", "_bed", "_carpet", "_wool", "_terracotta",
                            "_candle", "_banner", "_wall"):
                    if short_res.endswith(sfx):
                        grp_key = sfx[1:]
                        break
                if not grp_key:
                    grp_key = f"__res_{res_id}"
            parsed_recipes.append((kind, cat, shapeless, rw, rh, res_count, res_id, short_res, slots, grp_key))

        priority_exact = {
            "crafting_table": 0, "oak_planks": 1, "spruce_planks": 2, "birch_planks": 3,
            "stick": 4, "torch": 5, "furnace": 6, "chest": 7, "wooden_pickaxe": 8,
            "stone_pickaxe": 9, "iron_pickaxe": 10, "diamond_pickaxe": 11,
            "wooden_sword": 12, "stone_sword": 13, "iron_sword": 14, "diamond_sword": 15,
            "wooden_axe": 16, "stone_axe": 17, "iron_axe": 18, "diamond_axe": 19,
            "shield": 20, "bucket": 21, "bread": 22, "cooked_beef": 23, "cooked_porkchop": 24,
            "cooked_chicken": 25, "cooked_mutton": 26, "iron_ingot": 27, "gold_ingot": 28,
            "charcoal": 29, "glass": 30, "white_bed": 31, "ladder": 32, "oak_door": 33,
            "iron_helmet": 34, "iron_chestplate": 35, "iron_leggings": 36, "iron_boots": 37,
            "diamond_helmet": 38, "diamond_chestplate": 39, "diamond_leggings": 40, "diamond_boots": 41,
        }
        def recipe_sort_key(rec):
            _, cat, _, _, _, _, res_id, short_res, _, _ = rec
            if short_res in priority_exact:
                return (0, priority_exact[short_res], short_res, res_id)
            if short_res.endswith("_planks"):
                return (1, 0, short_res, res_id)
            if any(k in short_res for k in ("_pickaxe", "_sword", "_axe", "_shovel", "_hoe")):
                return (1, 1, short_res, res_id)
            if any(k in short_res for k in ("_helmet", "_chestplate", "_leggings", "_boots")):
                return (1, 2, short_res, res_id)
            if short_res.endswith("_bed") or short_res.endswith("_boat"):
                return (1, 3, short_res, res_id)
            return (2, cat, short_res, res_id)

        parsed_recipes.sort(key=recipe_sort_key)

        grp_name_to_id: dict[str, int] = {}
        rbuf = bytearray()
        rbuf.extend(b"MCR2")
        rbuf.extend(struct.pack("<I", len(parsed_recipes)))
        for kind, cat, shapeless, rw, rh, res_count, res_id, _short, slots, grp_key in parsed_recipes:
            gid = grp_name_to_id.get(grp_key)
            if gid is None:
                gid = len(grp_name_to_id) + 1
                grp_name_to_id[grp_key] = gid
            rbuf.extend(struct.pack("<BBBBBBHH", kind, cat, shapeless, rw, rh, res_count, res_id, gid & 0xFFFF))
            for s in slots:
                n_ids = min(65535, len(s))
                rbuf.extend(struct.pack("<H", n_ids))
                for iid in s[:n_ids]:
                    rbuf.extend(struct.pack("<H", iid))
        (DATA_DIR / "recipes.bin").write_bytes(bytes(rbuf))
        kcounts = {}
        for rec in parsed_recipes:
            kcounts[rec[0]] = kcounts.get(rec[0], 0) + 1
        print(f"[RECIPES] Wrote MCR2 recipes.bin: {len(parsed_recipes)} recipes, {len(grp_name_to_id)} groups {kcounts}, {len(rbuf):,} bytes")


if __name__ == "__main__":
    main()
