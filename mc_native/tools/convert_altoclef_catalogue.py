import re
import sys
from pathlib import Path

SRC_JAVA = Path(r"D:\mc启动器\单人\altoclef-original\src\main\java\adris\altoclef\TaskCatalogue.java")
OUT_HPP = Path(r"c:\Users\Administrator\Desktop\我的世界\mc_native\src\altoclef_catalogue_gen.hpp")

WOOD_TYPES = [
    {"prefix": "oak", "log": "oak_log", "stripped": "stripped_oak_log", "planks": "oak_planks", "leaves": "oak_leaves", "boat": "oak_boat", "nether": False},
    {"prefix": "spruce", "log": "spruce_log", "stripped": "stripped_spruce_log", "planks": "spruce_planks", "leaves": "spruce_leaves", "boat": "spruce_boat", "nether": False},
    {"prefix": "birch", "log": "birch_log", "stripped": "stripped_birch_log", "planks": "birch_planks", "leaves": "birch_leaves", "boat": "birch_boat", "nether": False},
    {"prefix": "jungle", "log": "jungle_log", "stripped": "stripped_jungle_log", "planks": "jungle_planks", "leaves": "jungle_leaves", "boat": "jungle_boat", "nether": False},
    {"prefix": "acacia", "log": "acacia_log", "stripped": "stripped_acacia_log", "planks": "acacia_planks", "leaves": "acacia_leaves", "boat": "acacia_boat", "nether": False},
    {"prefix": "dark_oak", "log": "dark_oak_log", "stripped": "stripped_dark_oak_log", "planks": "dark_oak_planks", "leaves": "dark_oak_leaves", "boat": "dark_oak_boat", "nether": False},
    {"prefix": "mangrove", "log": "mangrove_log", "stripped": "stripped_mangrove_log", "planks": "mangrove_planks", "leaves": "mangrove_leaves", "boat": "mangrove_boat", "nether": False},
    {"prefix": "cherry", "log": "cherry_log", "stripped": "stripped_cherry_log", "planks": "cherry_planks", "leaves": "cherry_leaves", "boat": "cherry_boat", "nether": False},
    {"prefix": "crimson", "log": "crimson_stem", "stripped": "stripped_crimson_stem", "planks": "crimson_planks", "leaves": "nether_wart_block", "boat": None, "nether": True},
    {"prefix": "warped", "log": "warped_stem", "stripped": "stripped_warped_stem", "planks": "warped_planks", "leaves": "warped_wart_block", "boat": None, "nether": True},
    {"prefix": "bamboo", "log": None, "stripped": "stripped_bamboo_block", "planks": "bamboo_planks", "leaves": None, "boat": None, "nether": False},
]

DYE_COLORS = [
    "white", "orange", "magenta", "light_blue", "yellow", "lime", "pink", "gray",
    "light_gray", "cyan", "purple", "blue", "brown", "green", "red", "black",
]

MOB_MAP = {
    "CowEntity.class": "cow",
    "PigEntity.class": "pig",
    "SheepEntity.class": "sheep",
    "ChickenEntity.class": "chicken",
    "RabbitEntity.class": "rabbit",
    "SkeletonEntity.class": "skeleton",
    "CreeperEntity.class": "creeper",
    "SpiderEntity.class": "spider",
    "ZombieEntity.class": "zombie",
    "SlimeEntity.class": "slime",
    "EndermanEntity.class": "enderman",
    "SquidEntity.class": "squid",
    "Entities.GLOW_SQUID": "glow_squid",
    "SalmonEntity.class": "salmon",
    "CodEntity.class": "cod",
    "WitherSkeletonEntity.class": "wither_skeleton",
}

HELPER_LISTS = {
    "ItemHelper.LOG": [
        "oak_log", "spruce_log", "birch_log", "jungle_log", "acacia_log", "dark_oak_log",
        "mangrove_log", "cherry_log", "pale_oak_log", "crimson_stem", "warped_stem",
        "oak_wood", "spruce_wood", "birch_wood", "jungle_wood", "acacia_wood", "dark_oak_wood",
        "mangrove_wood", "cherry_wood", "crimson_hyphae", "warped_hyphae",
    ],
    "ItemHelper.PLANKS": [
        "oak_planks", "spruce_planks", "birch_planks", "jungle_planks", "acacia_planks",
        "dark_oak_planks", "mangrove_planks", "cherry_planks", "pale_oak_planks",
        "crimson_planks", "warped_planks", "bamboo_planks",
    ],
    "ItemHelper.STRIPPED_LOGS": [
        "stripped_oak_log", "stripped_spruce_log", "stripped_birch_log", "stripped_jungle_log",
        "stripped_acacia_log", "stripped_dark_oak_log", "stripped_mangrove_log", "stripped_cherry_log",
        "stripped_crimson_stem", "stripped_warped_stem", "stripped_bamboo_block",
    ],
    "ItemHelper.LEAVES": [
        "oak_leaves", "spruce_leaves", "birch_leaves", "jungle_leaves",
        "acacia_leaves", "dark_oak_leaves", "mangrove_leaves", "cherry_leaves",
    ],
    "ItemHelper.SAPLINGS": [
        "oak_sapling", "spruce_sapling", "birch_sapling", "jungle_sapling",
        "acacia_sapling", "dark_oak_sapling", "mangrove_propagule", "cherry_sapling",
    ],
    "ItemHelper.WOOL": [f"{c}_wool" for c in DYE_COLORS],
    "ItemHelper.BED": [f"{c}_bed" for c in DYE_COLORS],
    "ItemHelper.FLOWER": [
        "dandelion", "poppy", "blue_orchid", "allium", "azure_bluet", "red_tulip",
        "orange_tulip", "white_tulip", "pink_tulip", "oxeye_daisy", "cornflower", "lily_of_the_valley",
    ],
    "ItemHelper.WOOD_BOAT": [f"{w['prefix']}_boat" for w in WOOD_TYPES if w["boat"]],
    "ItemHelper.WOOD_PRESSURE_PLATE": [f"{w['prefix']}_pressure_plate" for w in WOOD_TYPES],
    "ItemHelper.WOOD_BUTTON": [f"{w['prefix']}_button" for w in WOOD_TYPES],
    "ItemHelper.WOOD_SIGN": [f"{w['prefix']}_sign" for w in WOOD_TYPES],
    "ItemHelper.WOOD_HANGING_SIGN": [f"{w['prefix']}_hanging_sign" for w in WOOD_TYPES],
    "ItemHelper.WOOD_STAIRS": [f"{w['prefix']}_stairs" for w in WOOD_TYPES],
    "ItemHelper.WOOD_SLAB": [f"{w['prefix']}_slab" for w in WOOD_TYPES],
    "ItemHelper.WOOD_DOOR": [f"{w['prefix']}_door" for w in WOOD_TYPES],
    "ItemHelper.WOOD_TRAPDOOR": [f"{w['prefix']}_trapdoor" for w in WOOD_TYPES],
    "ItemHelper.WOOD_FENCE": [f"{w['prefix']}_fence" for w in WOOD_TYPES],
    "ItemHelper.WOOD_FENCE_GATE": [f"{w['prefix']}_fence_gate" for w in WOOD_TYPES],
}

# Items whose block form does not drop themselves by mining or shouldn't auto mine_if_present
NON_BLOCK_OR_NO_MINE_ITEMS = {
    "stick", "coal", "raw_iron", "raw_gold", "raw_copper", "diamond", "emerald", "redstone",
    "lapis_lazuli", "amethyst_shard", "clay_ball", "flint", "leather", "feather", "bone",
    "gunpowder", "ender_pearl", "spider_eye", "rotten_flesh", "rabbit_foot", "rabbit_hide",
    "slime_ball", "ink_sac", "glow_ink_sac", "string", "melon_slice", "blaze_rod", "quartz",
    "cocoa_beans", "wheat", "wheat_seeds", "carrot", "potato", "poisonous_potato", "beetroot",
    "beetroot_seeds", "egg", "sugar", "bone_meal", "melon_seeds", "iron_ingot", "copper_ingot",
    "charcoal", "brick", "nether_brick", "green_dye", "gold_ingot", "netherite_scrap",
    "netherite_ingot", "gold_nugget", "iron_nugget", "glistering_melon_slice", "paper", "book",
    "writable_book", "bowl", "blaze_powder", "ender_eye", "fermented_spider_eye", "fire_charge",
    "flower_banner_pattern", "magma_cream", "brush", "bow", "arrow", "bucket", "flint_and_steel",
    "shears", "compass", "shield", "clock", "water_bucket", "lava_bucket", "map", "fishing_rod",
    "carrot_on_a_stick", "warped_fungus_on_a_stick", "spyglass", "glass_bottle", "leather_horse_armor",
    "lead", "honeycomb", "minecart", "chest_minecart", "furnace_minecart", "hopper_minecart",
    "tnt_minecart", "painting", "item_frame", "glow_item_frame", "armor_stand", "milk", "apple",
    "baked_potato", "mushroom_stew", "suspicious_stew", "bread", "cookie", "pumpkin_pie",
    "golden_carrot", "golden_apple", "rabbit_stew", "beetroot_soup", "crossbow", "saddle",
    "netherite_upgrade_smithing_template",
}
for mat in ["wooden", "stone", "iron", "golden", "diamond", "netherite"]:
    for tool in ["pickaxe", "shovel", "sword", "axe", "hoe"]:
        NON_BLOCK_OR_NO_MINE_ITEMS.add(f"{mat}_{tool}")
for mat in ["leather", "iron", "golden", "diamond", "netherite"]:
    for arm in ["helmet", "chestplate", "leggings", "boots"]:
        NON_BLOCK_OR_NO_MINE_ITEMS.add(f"{mat}_{arm}")
for w in WOOD_TYPES:
    if w["boat"]:
        NON_BLOCK_OR_NO_MINE_ITEMS.add(w["boat"])
for meat in ["porkchop", "beef", "chicken", "mutton", "rabbit", "salmon", "cod"]:
    NON_BLOCK_OR_NO_MINE_ITEMS.add(meat)
    NON_BLOCK_OR_NO_MINE_ITEMS.add("cooked_" + meat)


def split_top_args(s: str) -> list[str]:
    args, cur, depth = [], [], 0
    in_str = False
    for i, ch in enumerate(s):
        if ch == '"' and (i == 0 or s[i - 1] != "\\"):
            in_str = not in_str
        if not in_str:
            if ch in "([{":
                depth += 1
            elif ch in ")]}":
                depth -= 1
            elif ch == "," and depth == 0:
                args.append("".join(cur).strip())
                cur = []
                continue
        cur.append(ch)
    if "".join(cur).strip():
        args.append("".join(cur).strip())
    return args


def resolve_var(expr: str, scopes: list[dict[str, str | None]]) -> str | None:
    expr = expr.strip()
    if expr == "null":
        return None
    if expr.startswith('"') and expr.endswith('"'):
        return expr[1:-1]
    for sc in reversed(scopes):
        if expr in sc:
            return sc[expr]
    return expr


def parse_item_or_block_list(expr: str) -> list[str]:
    expr = expr.strip()
    if expr in HELPER_LISTS:
        return list(HELPER_LISTS[expr])
    m = re.match(r"new\s+(?:Block|Item)\[\]\s*\{(.*)\}$", expr, re.S)
    if m:
        expr = m.group(1)
    m2 = re.match(r"ItemHelper\.itemsToBlocks\((.*)\)$", expr)
    if m2:
        return parse_item_or_block_list(m2.group(1))
    out = []
    for part in split_top_args(expr):
        part = part.strip()
        if part.startswith("Blocks.") or part.startswith("Items."):
            out.append(part.split(".", 1)[1].lower())
    return out


def parse_mining_req(expr: str) -> str:
    expr = expr.strip()
    if expr.startswith("MiningRequirement."):
        return expr.split(".", 1)[1]
    return "HAND"


def main():
    txt = SRC_JAVA.read_text(encoding="utf-8")
    # Locate the static registration block
    start = txt.index("/// DEFINE RESOURCE TASKS HERE")
    # Walk statements inside the static { { ... } } block
    brace_start = txt.index("{", start)
    depth = 0
    end = brace_start
    for i in range(brace_start, len(txt)):
        if txt[i] == "{":
            depth += 1
        elif txt[i] == "}":
            depth -= 1
            if depth == 0:
                end = i
                break
    body = txt[brace_start + 1:end]

    entries: dict[str, dict] = {}
    order: list[str] = []
    aliases: list[tuple[str, str]] = []
    scopes: list[dict[str, str | None]] = [{}]

    def add_entry(name: str, kind: str, **kw) -> dict:
        item_matches = kw.get("item_matches")
        if item_matches is None:
            item_matches = [name]
        mine_if_present = kw.get("mine_if_present")
        if mine_if_present is None:
            mine_if_present = any(m not in NON_BLOCK_OR_NO_MINE_ITEMS for m in item_matches)
        ent = {
            "name": name,
            "kind": kind,
            "req": kw.get("req", "HAND"),
            "output_count": int(kw.get("output_count", 1)),
            "mine_blocks": kw.get("mine_blocks", []),
            "item_matches": item_matches,
            "recipe_slots": kw.get("recipe_slots", []),
            "smelt_input": kw.get("smelt_input", ""),
            "mob_entity": kw.get("mob_entity", ""),
            "mine_if_present": bool(mine_if_present),
        }
        if name in entries:
            raise RuntimeError(f"Duplicate catalogue entry: {name}")
        entries[name] = ent
        order.append(name)
        return ent

    # Tokenize body into braces / statements while respecting nested new Type[]{...} inside parens
    pos = 0
    n = len(body)
    while pos < n:
        # Skip whitespace and comments
        while pos < n and body[pos].isspace():
            pos += 1
        if pos >= n:
            break
        if body[pos:pos + 2] == "//":
            nl = body.find("\n", pos)
            pos = n if nl == -1 else nl + 1
            continue
        if body[pos] == "{":
            scopes.append({})
            pos += 1
            continue
        if body[pos] == "}":
            if len(scopes) > 1:
                scopes.pop()
            pos += 1
            continue

        # Handle for(...) { ... } blocks used in TaskCatalogue.java (`leaves`, `planks`, `stripped_logs`)
        if body[pos:].startswith("for (") or body[pos:].startswith("for("):
            pdepth = 0
            bdepth = 0
            in_str = False
            j = pos
            entered = False
            while j < n:
                ch = body[j]
                if ch == '"' and (j == 0 or body[j - 1] != "\\"):
                    in_str = not in_str
                elif not in_str:
                    if ch == "(":
                        pdepth += 1
                    elif ch == ")":
                        pdepth -= 1
                    elif ch == "{":
                        bdepth += 1
                        if pdepth == 0:
                            entered = True
                    elif ch == "}":
                        bdepth -= 1
                        if entered and bdepth == 0 and pdepth == 0:
                            j += 1
                            break
                j += 1
            loop_txt = body[pos:j]
            if 'woodTasks(' in loop_txt:
                if '"leaves"' in loop_txt:
                    for w in WOOD_TYPES:
                        if not w["leaves"]:
                            continue
                        add_entry(
                            f"{w['prefix']}_leaves",
                            "MINE" if w["nether"] else "SHEAR",
                            mine_blocks=[w["leaves"]],
                            item_matches=[w["leaves"]],
                            mine_if_present=False,
                        )
                elif '"planks"' in loop_txt:
                    for w in WOOD_TYPES:
                        if w["prefix"] == "bamboo":
                            continue
                        src_log = w["log"]
                        slots = [src_log, "", "", ""]
                        add_entry(
                            w["planks"],
                            "CRAFT_2X2",
                            output_count=4,
                            recipe_slots=slots,
                            mine_if_present=False,
                        )
                elif '"stripped_logs"' in loop_txt:
                    for w in WOOD_TYPES:
                        add_entry(
                            f"{w['prefix']}_stripped_logs",
                            "MINE",
                            mine_blocks=[w["stripped"]],
                            item_matches=[w["stripped"]],
                            mine_if_present=False,
                        )
            pos = j
            continue

        # Read single statement ending with ';' at paren_depth == 0 & brace_depth == 0
        j = pos
        pdepth = 0
        bdepth = 0
        in_str = False
        while j < n:
            ch = body[j]
            if ch == '"' and (j == 0 or body[j - 1] != "\\"):
                in_str = not in_str
            elif not in_str:
                if ch == "(":
                    pdepth += 1
                elif ch == ")":
                    pdepth -= 1
                elif ch == "{":
                    bdepth += 1
                elif ch == "}":
                    bdepth -= 1
                elif ch == ";" and pdepth == 0 and bdepth == 0:
                    break
            j += 1
        stmt = body[pos:j].strip()
        pos = j + 1
        if not stmt:
            continue

        # Local String variable: `String p = "planks"`
        m_var = re.match(r"String\s+(\w+)\s*=\s*(.+)$", stmt)
        if m_var:
            scopes[-1][m_var.group(1)] = resolve_var(m_var.group(2), scopes)
            continue

        dont_mine = ".dontMineIfPresent()" in stmt
        clean = stmt.split(").")[0] + ")" if ")." in stmt else stmt
        m_call = re.match(r"(\w+)\s*\((.*)\)$", clean, re.S)
        if not m_call:
            continue
        fn = m_call.group(1)
        raw_args = split_top_args(m_call.group(2))

        if fn == "alias":
            aliases.append((resolve_var(raw_args[0], scopes), resolve_var(raw_args[1], scopes)))
        elif fn == "mine":
            name = resolve_var(raw_args[0], scopes)
            if len(raw_args) == 2:
                tgt = parse_item_or_block_list(raw_args[1])[0]
                add_entry(name, "MINE", mine_blocks=[tgt], item_matches=[tgt], mine_if_present=False)
            elif len(raw_args) == 3:
                blk = parse_item_or_block_list(raw_args[1])
                tgt = parse_item_or_block_list(raw_args[2])
                add_entry(name, "MINE", mine_blocks=blk, item_matches=tgt, mine_if_present=False)
            else:
                req = parse_mining_req(raw_args[1])
                blk = parse_item_or_block_list(raw_args[2])
                items = []
                for a in raw_args[3:]:
                    items.extend(parse_item_or_block_list(a))
                add_entry(name, "MINE", req=req, mine_blocks=blk, item_matches=items, mine_if_present=False)
        elif fn == "shear":
            name = resolve_var(raw_args[0], scopes)
            blk = parse_item_or_block_list(raw_args[1])
            items = []
            for a in raw_args[2:]:
                items.extend(parse_item_or_block_list(a))
            add_entry(name, "SHEAR", mine_blocks=blk, item_matches=items, mine_if_present=False)
        elif fn == "crop":
            name = resolve_var(raw_args[0], scopes)
            blk = parse_item_or_block_list(raw_args[2])
            tgt = parse_item_or_block_list(raw_args[1])
            add_entry(name, "CROP", mine_blocks=blk, item_matches=tgt, mine_if_present=False)
        elif fn == "smelt":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            in_mat = resolve_var(raw_args[2], scopes)
            kw = {"smelt_input": in_mat, "item_matches": matches}
            if dont_mine:
                kw["mine_if_present"] = False
            add_entry(name, "SMELT", **kw)
        elif fn == "mob":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            mob_cls = raw_args[2].strip()
            add_entry(name, "MOB_DROP", item_matches=matches, mob_entity=MOB_MAP[mob_cls], mine_if_present=False)
        elif fn == "mobCook":
            raw_name = resolve_var(raw_args[0], scopes)
            if len(raw_args) == 4:
                cooked_name = "cooked_" + raw_name
                raw_item = parse_item_or_block_list(raw_args[1])
                cooked_item = parse_item_or_block_list(raw_args[2])
                mob_cls = raw_args[3].strip()
            else:
                cooked_name = resolve_var(raw_args[1], scopes)
                raw_item = parse_item_or_block_list(raw_args[2])
                cooked_item = parse_item_or_block_list(raw_args[3])
                mob_cls = raw_args[4].strip()
            add_entry(raw_name, "MOB_DROP", item_matches=raw_item, mob_entity=MOB_MAP[mob_cls], mine_if_present=False)
            add_entry(cooked_name, "SMELT", item_matches=cooked_item, smelt_input=raw_name, mine_if_present=False)
        elif fn == "shapedRecipe2x2":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            out_c = int(raw_args[2])
            slots = [resolve_var(a, scopes) or "" for a in raw_args[3:7]]
            kw = {"output_count": out_c, "recipe_slots": slots, "item_matches": matches}
            if dont_mine:
                kw["mine_if_present"] = False
            add_entry(name, "CRAFT_2X2", **kw)
        elif fn == "shapedRecipe3x3":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            out_c = int(raw_args[2])
            slots = [resolve_var(a, scopes) or "" for a in raw_args[3:12]]
            kw = {"output_count": out_c, "recipe_slots": slots, "item_matches": matches}
            if dont_mine:
                kw["mine_if_present"] = False
            add_entry(name, "CRAFT_3X3", **kw)
        elif fn == "shapedRecipe2x2Block":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            if len(raw_args) == 4:
                out_c = int(raw_args[2])
                mat = resolve_var(raw_args[3], scopes)
            else:
                out_c = 1
                mat = resolve_var(raw_args[2], scopes)
            kw = {"output_count": out_c, "recipe_slots": [mat, mat, mat, mat], "item_matches": matches}
            if dont_mine:
                kw["mine_if_present"] = False
            add_entry(name, "CRAFT_2X2", **kw)
        elif fn == "shapedRecipe3x3Block":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            mat = resolve_var(raw_args[2], scopes)
            kw = {"output_count": 1, "recipe_slots": [mat] * 9, "item_matches": matches}
            if dont_mine:
                kw["mine_if_present"] = False
            add_entry(name, "CRAFT_3X3", **kw)
        elif fn == "shapedRecipeSlab":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            mat = resolve_var(raw_args[2], scopes)
            add_entry(name, "CRAFT_3X3", output_count=6, recipe_slots=["", "", "", "", "", "", mat, mat, mat], item_matches=matches, mine_if_present=(not dont_mine))
        elif fn == "shapedRecipeStairs":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            mat = resolve_var(raw_args[2], scopes)
            add_entry(name, "CRAFT_3X3", output_count=4, recipe_slots=[mat, "", "", mat, mat, "", mat, mat, mat], item_matches=matches, mine_if_present=(not dont_mine))
        elif fn == "shapedRecipeWall":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            mat = resolve_var(raw_args[2], scopes)
            add_entry(name, "CRAFT_3X3", output_count=6, recipe_slots=[mat, mat, mat, mat, mat, mat, "", "", ""], item_matches=matches, mine_if_present=(not dont_mine))
        elif fn == "tools":
            tname = resolve_var(raw_args[0], scopes)
            m = resolve_var(raw_args[1], scopes)
            s = "stick"
            add_entry(f"{tname}_pickaxe", "CRAFT_3X3", recipe_slots=[m, m, m, "", s, "", "", s, ""], mine_if_present=False)
            add_entry(f"{tname}_shovel", "CRAFT_3X3", recipe_slots=["", m, "", "", s, "", "", s, ""], mine_if_present=False)
            add_entry(f"{tname}_sword", "CRAFT_3X3", recipe_slots=["", m, "", "", m, "", "", s, ""], mine_if_present=False)
            add_entry(f"{tname}_axe", "CRAFT_3X3", recipe_slots=[m, m, "", m, s, "", "", s, ""], mine_if_present=False)
            add_entry(f"{tname}_hoe", "CRAFT_3X3", recipe_slots=[m, m, "", "", s, "", "", s, ""], mine_if_present=False)
        elif fn == "armor":
            aname = resolve_var(raw_args[0], scopes)
            m = resolve_var(raw_args[1], scopes)
            add_entry(f"{aname}_helmet", "CRAFT_3X3", recipe_slots=[m, m, m, m, "", m, "", "", ""], mine_if_present=False)
            add_entry(f"{aname}_chestplate", "CRAFT_3X3", recipe_slots=[m, "", m, m, m, m, m, m, m], mine_if_present=False)
            add_entry(f"{aname}_leggings", "CRAFT_3X3", recipe_slots=[m, m, m, m, "", m, m, "", m], mine_if_present=False)
            add_entry(f"{aname}_boots", "CRAFT_3X3", recipe_slots=["", "", "", m, "", m, m, "", m], mine_if_present=False)
        elif fn == "smith":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            # Represent smithing as CRAFT_3X3 placeholder requiring tool + netherite_ingot (no smithing table crash)
            add_entry(name, "CRAFT_3X3", item_matches=matches, recipe_slots=[resolve_var(raw_args[3], scopes), resolve_var(raw_args[2], scopes), "netherite_upgrade_smithing_template", "", "", "", "", "", ""], mine_if_present=False)
        elif fn == "woodTasks":
            base = resolve_var(raw_args[0], scopes)
            if base == "log":
                for w in WOOD_TYPES:
                    if not w["log"]:
                        continue
                    add_entry(w["log"], "MINE", mine_blocks=[w["log"]], item_matches=[w["log"]], mine_if_present=False)
            elif base == "boat":
                for w in WOOD_TYPES:
                    if not w["boat"]:
                        continue
                    add_entry(w["boat"], "CRAFT_3X3", recipe_slots=[w["planks"], "", w["planks"], w["planks"], w["planks"], w["planks"], "", "", ""], mine_if_present=False)
            elif base == "pressure_plate":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_pressure_plate", "CRAFT_2X2", recipe_slots=["", "", p, p], mine_if_present=True)
            elif base == "button":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_button", "CRAFT_2X2", recipe_slots=[p, "", "", ""], mine_if_present=True)
            elif base == "sign":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_sign", "CRAFT_3X3", output_count=3, recipe_slots=[p, p, p, p, p, p, "", "stick", ""], mine_if_present=False)
            elif base == "hanging_sign":
                for w in WOOD_TYPES:
                    sl = f"{w['prefix']}_stripped_logs"
                    add_entry(f"{w['prefix']}_hanging_sign", "CRAFT_3X3", output_count=6, recipe_slots=["chain", "", "chain", sl, sl, sl, sl, sl, sl], mine_if_present=False)
            elif base == "stairs":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_stairs", "CRAFT_3X3", output_count=4, recipe_slots=[p, "", "", p, p, "", p, p, p], mine_if_present=True)
            elif base == "slab":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_slab", "CRAFT_3X3", output_count=6, recipe_slots=["", "", "", "", "", "", p, p, p], mine_if_present=True)
            elif base == "door":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_door", "CRAFT_3X3", output_count=3, recipe_slots=[p, p, "", p, p, "", p, p, ""], mine_if_present=True)
            elif base == "trapdoor":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_trapdoor", "CRAFT_3X3", output_count=2, recipe_slots=["", "", "", p, p, p, p, p, p], mine_if_present=True)
            elif base == "fence":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_fence", "CRAFT_3X3", output_count=3, recipe_slots=["", "", "", p, "stick", p, p, "stick", p], mine_if_present=True)
            elif base == "fence_gate":
                for w in WOOD_TYPES:
                    p = w["planks"]
                    add_entry(f"{w['prefix']}_fence_gate", "CRAFT_3X3", output_count=1, recipe_slots=["", "", "", "stick", p, "stick", "stick", p, "stick"], mine_if_present=True)
        elif fn == "colorfulTasks":
            base = resolve_var(raw_args[0], scopes)
            if base == "wool":
                for c in DYE_COLORS:
                    add_entry(f"{c}_wool", "MOB_DROP", item_matches=[f"{c}_wool"], mob_entity="sheep", mine_if_present=False)
            elif base == "bed":
                for c in DYE_COLORS:
                    w = f"{c}_wool"
                    p = "planks"
                    add_entry(f"{c}_bed", "CRAFT_3X3", recipe_slots=[w, w, w, p, p, p, "", "", ""], mine_if_present=True)
        elif fn == "simple":
            name = resolve_var(raw_args[0], scopes)
            matches = parse_item_or_block_list(raw_args[1])
            if name == "cobblestone":
                add_entry("cobblestone", "MINE", req="WOOD", mine_blocks=["stone", "cobblestone"], item_matches=["cobblestone"], mine_if_present=False)
            elif name == "cobbled_deepslate":
                add_entry("cobbled_deepslate", "MINE", req="WOOD", mine_blocks=["deepslate", "cobbled_deepslate"], item_matches=["cobbled_deepslate"], mine_if_present=False)
            elif name == "planks":
                add_entry("planks", "CRAFT_2X2", output_count=4, recipe_slots=["log", "", "", ""], item_matches=HELPER_LISTS["ItemHelper.PLANKS"], mine_if_present=False)
            elif name == "stripped_logs":
                add_entry("stripped_logs", "MINE", mine_blocks=HELPER_LISTS["ItemHelper.STRIPPED_LOGS"], item_matches=HELPER_LISTS["ItemHelper.STRIPPED_LOGS"], mine_if_present=False)
            elif name == "stick":
                add_entry("stick", "CRAFT_2X2", output_count=4, recipe_slots=["planks", "", "planks", ""], item_matches=["stick"], mine_if_present=False)
            elif name == "iron_ingot":
                add_entry("iron_ingot", "SMELT", smelt_input="raw_iron", item_matches=["iron_ingot"], mine_if_present=False)
            elif name == "gold_ingot":
                add_entry("gold_ingot", "SMELT", smelt_input="raw_gold", item_matches=["gold_ingot"], mine_if_present=False)
            elif name == "gold_nugget":
                add_entry("gold_nugget", "CRAFT_2X2", output_count=9, recipe_slots=["gold_ingot", "", "", ""], item_matches=["gold_nugget"], mine_if_present=False)
            elif name == "sandstone":
                add_entry("sandstone", "CRAFT_2X2", recipe_slots=["sand", "sand", "sand", "sand"], mine_if_present=False)
            elif name == "red_sandstone":
                add_entry("red_sandstone", "CRAFT_2X2", recipe_slots=["red_sand", "red_sand", "red_sand", "red_sand"], mine_if_present=False)
            elif name == "coarse_dirt":
                add_entry("coarse_dirt", "CRAFT_2X2", output_count=4, recipe_slots=["dirt", "gravel", "gravel", "dirt"], mine_if_present=False)
            elif name == "amethyst_block":
                add_entry("amethyst_block", "CRAFT_2X2", recipe_slots=["amethyst_shard", "amethyst_shard", "amethyst_shard", "amethyst_shard"], mine_if_present=False)
            elif name == "dripstone_block":
                add_entry("dripstone_block", "CRAFT_2X2", recipe_slots=["pointed_dripstone", "pointed_dripstone", "pointed_dripstone", "pointed_dripstone"], mine_if_present=False)
            elif name == "flint":
                add_entry("flint", "MINE", mine_blocks=["gravel"], item_matches=["flint"], mine_if_present=False)
            elif name == "obsidian":
                add_entry("obsidian", "MINE", req="DIAMOND", mine_blocks=["obsidian"], item_matches=["obsidian"], mine_if_present=False)
            elif name == "wool":
                add_entry("wool", "MOB_DROP", item_matches=HELPER_LISTS["ItemHelper.WOOL"], mob_entity="sheep", mine_if_present=False)
            elif name == "egg":
                add_entry("egg", "MOB_DROP", item_matches=["egg"], mob_entity="chicken", mine_if_present=False)
            elif name == "ender_pearl":
                add_entry("ender_pearl", "MOB_DROP", item_matches=["ender_pearl"], mob_entity="enderman", mine_if_present=False)
            elif name == "blaze_rod":
                add_entry("blaze_rod", "MOB_DROP", item_matches=["blaze_rod"], mob_entity="blaze", mine_if_present=False)
            elif name == "cocoa_beans":
                add_entry("cocoa_beans", "CROP", mine_blocks=["cocoa"], item_matches=["cocoa_beans"], mine_if_present=False)
            elif name == "sapling":
                add_entry("sapling", "MINE", mine_blocks=HELPER_LISTS["ItemHelper.LEAVES"], item_matches=HELPER_LISTS["ItemHelper.SAPLINGS"], mine_if_present=False)
            elif name == "flower":
                add_entry("flower", "MINE", mine_blocks=HELPER_LISTS["ItemHelper.FLOWER"], item_matches=HELPER_LISTS["ItemHelper.FLOWER"], mine_if_present=False)
            elif name == "wheat":
                add_entry("wheat", "CROP", mine_blocks=["wheat"], item_matches=["wheat"], mine_if_present=False)
            elif name == "wheat_seeds":
                add_entry("wheat_seeds", "MINE", mine_blocks=["short_grass", "tall_grass", "wheat"], item_matches=["wheat_seeds"], mine_if_present=False)
            elif name == "netherite_upgrade_smithing_template":
                add_entry("netherite_upgrade_smithing_template", "MINE", mine_blocks=["chest"], item_matches=["netherite_upgrade_smithing_template"], mine_if_present=False)
            elif name == "hay_block":
                add_entry("hay_block", "CRAFT_3X3", recipe_slots=["wheat"] * 9, mine_if_present=False)
            elif name == "nether_bricks":
                add_entry("nether_bricks", "CRAFT_2X2", recipe_slots=["nether_brick"] * 4, mine_if_present=False)
            elif name == "magma_cream":
                add_entry("magma_cream", "CRAFT_2X2", recipe_slots=["blaze_powder", "slime_ball", "", ""], mine_if_present=False)
            elif name == "boat":
                add_entry("boat", "CRAFT_3X3", recipe_slots=["planks", "", "planks", "planks", "planks", "planks", "", "", ""], item_matches=matches, mine_if_present=False)
            elif name == "honeycomb":
                add_entry("honeycomb", "SHEAR", mine_blocks=["bee_nest", "beehive"], item_matches=["honeycomb"], mine_if_present=False)
            elif name == "wooden_pressure_plate":
                add_entry(name, "CRAFT_2X2", recipe_slots=["", "", "planks", "planks"], item_matches=matches, mine_if_present=True)
            elif name == "wooden_button":
                add_entry(name, "CRAFT_2X2", recipe_slots=["planks", "", "", ""], item_matches=matches, mine_if_present=True)
            elif name == "sign":
                add_entry(name, "CRAFT_3X3", output_count=3, recipe_slots=["planks"] * 6 + ["", "stick", ""], item_matches=matches, mine_if_present=False)
            elif name == "hanging_sign":
                add_entry(name, "CRAFT_3X3", output_count=6, recipe_slots=["chain", "", "chain"] + ["stripped_logs"] * 6, item_matches=matches, mine_if_present=False)
            elif name == "bed":
                add_entry(name, "CRAFT_3X3", recipe_slots=["wool", "wool", "wool", "planks", "planks", "planks", "", "", ""], item_matches=matches, mine_if_present=True)
            elif name == "carved_pumpkin":
                add_entry(name, "MINE", mine_blocks=["carved_pumpkin", "pumpkin"], item_matches=["carved_pumpkin"], mine_if_present=True)
            elif name == "wooden_stairs":
                add_entry(name, "CRAFT_3X3", output_count=4, recipe_slots=["planks", "", "", "planks", "planks", "", "planks", "planks", "planks"], item_matches=matches, mine_if_present=True)
            elif name == "wooden_slab":
                add_entry(name, "CRAFT_3X3", output_count=6, recipe_slots=["", "", "", "", "", "", "planks", "planks", "planks"], item_matches=matches, mine_if_present=True)
            elif name == "wooden_door":
                add_entry(name, "CRAFT_3X3", output_count=3, recipe_slots=["planks", "planks", "", "planks", "planks", "", "planks", "planks", ""], item_matches=matches, mine_if_present=True)
            elif name == "wooden_trapdoor":
                add_entry(name, "CRAFT_3X3", output_count=2, recipe_slots=["", "", "", "planks", "planks", "planks", "planks", "planks", "planks"], item_matches=matches, mine_if_present=True)
            elif name == "wooden_fence":
                add_entry(name, "CRAFT_3X3", output_count=3, recipe_slots=["", "", "", "planks", "stick", "planks", "planks", "stick", "planks"], item_matches=matches, mine_if_present=True)
            elif name == "wooden_fence_gate":
                add_entry(name, "CRAFT_3X3", output_count=1, recipe_slots=["", "", "", "stick", "planks", "stick", "stick", "planks", "stick"], item_matches=matches, mine_if_present=True)
            elif name == "water_bucket":
                add_entry("water_bucket", "MINE", mine_blocks=["water"], item_matches=["water_bucket"], mine_if_present=False)
            elif name == "lava_bucket":
                add_entry("lava_bucket", "MINE", mine_blocks=["lava"], item_matches=["lava_bucket"], mine_if_present=False)
            elif name == "milk":
                add_entry("milk", "CRAFT_3X3", recipe_slots=["bucket", "", "", "", "", "", "", "", ""], item_matches=["milk_bucket"], mine_if_present=False)
            else:
                raise RuntimeError(f"Unhandled simple(...) entry: {name}")

    # Validate aliases & recipe slot keys
    for a, target in aliases:
        if target not in entries:
            raise RuntimeError(f"Alias {a} -> missing target {target}")
    for e in entries.values():
        if e["kind"] == "SMELT" and e["smelt_input"] not in entries:
            raise RuntimeError(f"Missing smelt_input {e['smelt_input']} for {e['name']}")
        for slot in e["recipe_slots"]:
            if slot and slot not in entries and not any(a == slot for a, _ in aliases):
                raise RuntimeError(f"Missing recipe slot {slot} for {e['name']}")

    def c_str(s: str) -> str:
        return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'

    def c_vec(items: list[str]) -> str:
        return "{" + ", ".join(c_str(x) for x in items) + "}"

    lines = [
        "// AUTO-GENERATED by mc_native/tools/convert_altoclef_catalogue.py from TaskCatalogue.java",
        "#pragma once",
        "#include <array>",
        "#include <string>",
        "#include <unordered_map>",
        "#include <utility>",
        "#include <vector>",
        "",
        "namespace altoclef_cat {",
        "",
        "enum class MiningReq { HAND = 0, WOOD = 1, STONE = 2, IRON = 3, DIAMOND = 4 };",
        "enum class ResourceKind { MINE, CRAFT_2X2, CRAFT_3X3, SMELT, MOB_DROP, CROP, SHEAR };",
        "",
        "struct Entry {",
        "    std::string name;",
        "    ResourceKind kind;",
        "    MiningReq req;",
        "    int output_count;",
        "    bool mine_if_present;",
        "    std::string smelt_input;",
        "    std::string mob_entity;",
        "    std::vector<std::string> item_matches;",
        "    std::vector<std::string> mine_blocks;",
        "    std::array<std::string, 9> recipe_slots;",
        "};",
        "",
        "inline const std::vector<Entry>& all() {",
        "    static const std::vector<Entry> kEntries = {",
    ]

    for key in order:
        e = entries[key]
        slots9 = list(e["recipe_slots"]) + [""] * (9 - len(e["recipe_slots"]))
        slots_cpp = "{{" + ", ".join(c_str(x) for x in slots9[:9]) + "}}"
        lines.append(
            f"        {{{c_str(e['name'])}, ResourceKind::{e['kind']}, MiningReq::{e['req']}, "
            f"{e['output_count']}, {'true' if e['mine_if_present'] else 'false'}, "
            f"{c_str(e['smelt_input'])}, {c_str(e['mob_entity'])}, "
            f"{c_vec(e['item_matches'])}, {c_vec(e['mine_blocks'])}, {slots_cpp}}},"
        )

    lines += [
        "    };",
        "    return kEntries;",
        "}",
        "",
        "inline const std::vector<std::pair<std::string, std::string>>& aliases() {",
        "    static const std::vector<std::pair<std::string, std::string>> kAliases = {",
    ]
    for a, target in aliases:
        lines.append(f"        {{{c_str(a)}, {c_str(target)}}},")
    lines += [
        "    };",
        "    return kAliases;",
        "}",
        "",
        "inline const Entry* find(const std::string& raw_key) {",
        "    static const std::unordered_map<std::string, const Entry*> kMap = []() {",
        "        std::unordered_map<std::string, const Entry*> m;",
        "        for (const auto& e : all()) m[e.name] = &e;",
        "        for (const auto& a : aliases()) {",
        "            auto it = m.find(a.second);",
        "            if (it != m.end()) m[a.first] = it->second;",
        "        }",
        "        return m;",
        "    }();",
        "    auto it = kMap.find(raw_key);",
        "    if (it != kMap.end()) return it->second;",
        "    if (raw_key.rfind(\"minecraft:\", 0) == 0) {",
        "        it = kMap.find(raw_key.substr(10));",
        "        if (it != kMap.end()) return it->second;",
        "    }",
        "    return nullptr;",
        "}",
        "",
        "} // namespace altoclef_cat",
        "",
    ]

    OUT_HPP.write_text("\n".join(lines), encoding="utf-8")
    print(f"[CATALOGUE] Generated {len(order)} entries + {len(aliases)} aliases -> {OUT_HPP}")


if __name__ == "__main__":
    main()
