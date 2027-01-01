import io
import json
import pathlib
import struct
import zipfile
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_BIN = ROOT / "mc_native" / "data" / "vanilla_font.bin"
JAR = pathlib.Path(r"D:\a\.minecraft\versions\26.2\26.2.jar")
IDX = pathlib.Path(r"D:\a\.minecraft\assets\indexes\32.json")
OBJ_ROOT = pathlib.Path(r"D:\a\.minecraft\assets\objects")


def main():
    seen = {0x20, 0x200C}  # space provider
    bmp_records = []
    uni_records = []

    with zipfile.ZipFile(JAR) as z:
        djson = json.loads(z.read("assets/minecraft/font/include/default.json").decode("utf-8"))
        for p in djson["providers"]:
            if p.get("type") != "bitmap":
                continue
            fn = "assets/minecraft/textures/" + p["file"].replace("minecraft:", "")
            im = Image.open(io.BytesIO(z.read(fn))).convert("RGBA")
            rows = p["chars"]
            n_rows = len(rows)
            n_cols = len(rows[0])
            cell_w = im.size[0] // n_cols
            cell_h = im.size[1] // n_rows
            ascent = int(p.get("ascent", 7))
            height = int(p.get("height", cell_h))
            scale = height / float(cell_h)
            px = im.load()

            for r_idx, row_str in enumerate(rows):
                for c_idx, ch in enumerate(row_str):
                    cp = ord(ch)
                    if cp == 0 or cp in seen:
                        continue
                    seen.add(cp)
                    x0 = c_idx * cell_w
                    y0 = r_idx * cell_h
                    # Exact Vanilla BitmapProvider.getActualGlyphWidth
                    actual_w = 0
                    for x in range(cell_w - 1, -1, -1):
                        found = False
                        for y in range(cell_h):
                            if px[x0 + x, y0 + y][3] > 0:
                                found = True
                                break
                        if found:
                            actual_w = x + 1
                            break
                    advance = int(0.5 + actual_w * scale) + 1
                    buf = bytearray(cell_w * cell_h)
                    for y in range(cell_h):
                        for x in range(cell_w):
                            a = px[x0 + x, y0 + y][3]
                            buf[y * cell_w + x] = a
                    bmp_records.append((cp, cell_w, cell_h, ascent, advance, bytes(buf)))

    # Parse unifont.json size_overrides for non-jp unifont.zip provider
    idx = json.loads(IDX.read_text(encoding="utf-8"))["objects"]
    h_j = idx["minecraft/font/include/unifont.json"]["hash"]
    ujson = json.loads((OBJ_ROOT / h_j[:2] / h_j).read_text(encoding="utf-8"))
    overrides = []
    for p in ujson["providers"]:
        if p.get("hex_file") == "minecraft:font/unifont.zip":
            for ov in p.get("size_overrides", []):
                overrides.append((ord(ov["from"]), ord(ov["to"]), int(ov["left"]), int(ov["right"])))

    def find_override(cp):
        for a, b, l, r in overrides:
            if a <= cp <= b:
                return (l, r)
        return None

    h_z = idx["minecraft/font/unifont.zip"]["hash"]
    with zipfile.ZipFile(OBJ_ROOT / h_z[:2] / h_z) as z:
        hex_name = [n for n in z.namelist() if n.endswith(".hex")][0]
        raw_lines = z.read(hex_name).decode("ascii").splitlines()
        for line in raw_lines:
            if ":" not in line:
                continue
            cp_hex, data_hex = line.split(":", 1)
            try:
                cp = int(cp_hex, 16)
            except ValueError:
                continue
            if cp > 0xFFFF or cp in seen:
                continue
            data_hex = data_hex.strip()
            if len(data_hex) == 32:
                width_bytes = 1
            elif len(data_hex) == 64:
                width_bytes = 2
            else:
                continue
            raw_bytes = bytes.fromhex(data_hex)
            if len(raw_bytes) != 16 * width_bytes:
                continue
            ov = find_override(cp)
            if ov is not None:
                left, right = ov
                if width_bytes == 1:
                    right = min(right, 7)
            else:
                max_w = 8 * width_bytes
                left = max_w
                right = -1
                for r in range(16):
                    row_val = raw_bytes[r] if width_bytes == 1 else ((raw_bytes[r * 2] << 8) | raw_bytes[r * 2 + 1])
                    if row_val == 0:
                        continue
                    for c in range(max_w):
                        bit = (row_val >> (max_w - 1 - c)) & 1
                        if bit:
                            if c < left:
                                left = c
                            if c > right:
                                right = c
                if right < left:
                    left = 0
                    right = 0
            seen.add(cp)
            uni_records.append((cp, left, right, width_bytes, raw_bytes))

    out = bytearray()
    out += struct.pack("<4sIII", b"MCFN", 1, len(bmp_records), len(uni_records))
    for cp, w, h, ascent, advance, pixels in bmp_records:
        out += struct.pack("<IBBBB", cp, w, h, ascent, advance)
        out += pixels
    for cp, left, right, width_bytes, raw_bytes in uni_records:
        out += struct.pack("<IBBBB", cp, left, right, width_bytes, 0)
        out += raw_bytes

    OUT_BIN.write_bytes(bytes(out))
    print(f"Wrote {OUT_BIN}: {len(out):,} bytes (bmp={len(bmp_records)}, uni={len(uni_records)})")

    # Sanity check key glyphs
    bmp_map = {r[0]: r for r in bmp_records}
    uni_map = {r[0]: r for r in uni_records}
    for ch in "A01\u00a9\u00b7\u00d7\u80cc\u5305\u5408\u6210\u7269\u54c1\u680f\uff1a":
        cp = ord(ch)
        if cp in bmp_map:
            _, w, h, asc, adv, _ = bmp_map[cp]
            print(f"  BMP '{ch}' U+{cp:04X}: {w}x{h} asc={asc} adv={adv}")
        elif cp in uni_map:
            _, l, r, wb, _ = uni_map[cp]
            pw = r - l + 1
            print(f"  UNI '{ch}' U+{cp:04X}: wb={wb} [{l}..{r}] pw={pw} adv={pw*0.5+1:.1f}")
        else:
            print(f"  MISSING '{ch}' U+{cp:04X}")


if __name__ == "__main__":
    main()
