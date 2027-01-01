import io
import json
import os
import struct
import urllib.request
import zipfile
from pathlib import Path
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
DATA_DIR = ROOT / "mc_native" / "data"
MC_DIR = Path(os.environ.get("APPDATA", "")) / ".minecraft"
JAR_PATH = MC_DIR / "versions" / "1.21.1" / "1.21.1.jar"
INDEX_PATH = MC_DIR / "assets" / "indexes" / "17.json"

SPRITES = {
    "ui_button.raw": "assets/minecraft/textures/gui/sprites/widget/button.png",
    "ui_button_highlighted.raw": "assets/minecraft/textures/gui/sprites/widget/button_highlighted.png",
    "ui_button_disabled.raw": "assets/minecraft/textures/gui/sprites/widget/button_disabled.png",
    "ui_slider.raw": "assets/minecraft/textures/gui/sprites/widget/slider.png",
    "ui_slider_highlighted.raw": "assets/minecraft/textures/gui/sprites/widget/slider_highlighted.png",
    "ui_slider_handle.raw": "assets/minecraft/textures/gui/sprites/widget/slider_handle.png",
    "ui_slider_handle_highlighted.raw": "assets/minecraft/textures/gui/sprites/widget/slider_handle_highlighted.png",
    "ui_header_sep.raw": "assets/minecraft/textures/gui/header_separator.png",
    "ui_footer_sep.raw": "assets/minecraft/textures/gui/footer_separator.png",
    "ui_unknown_server.raw": "assets/minecraft/textures/misc/unknown_server.png",
    "ui_srv_join.raw": "assets/minecraft/textures/gui/sprites/server_list/join.png",
    "ui_srv_join_hl.raw": "assets/minecraft/textures/gui/sprites/server_list/join_highlighted.png",
    "ui_ping_1.raw": "assets/minecraft/textures/gui/sprites/server_list/ping_1.png",
    "ui_ping_2.raw": "assets/minecraft/textures/gui/sprites/server_list/ping_2.png",
    "ui_ping_3.raw": "assets/minecraft/textures/gui/sprites/server_list/ping_3.png",
    "ui_ping_4.raw": "assets/minecraft/textures/gui/sprites/server_list/ping_4.png",
    "ui_ping_5.raw": "assets/minecraft/textures/gui/sprites/server_list/ping_5.png",
    "ui_ping_unreachable.raw": "assets/minecraft/textures/gui/sprites/server_list/unreachable.png",
    "ui_pinging_1.raw": "assets/minecraft/textures/gui/sprites/server_list/pinging_1.png",
    "ui_pinging_2.raw": "assets/minecraft/textures/gui/sprites/server_list/pinging_2.png",
    "ui_pinging_3.raw": "assets/minecraft/textures/gui/sprites/server_list/pinging_3.png",
    "ui_pinging_4.raw": "assets/minecraft/textures/gui/sprites/server_list/pinging_4.png",
    "ui_pinging_5.raw": "assets/minecraft/textures/gui/sprites/server_list/pinging_5.png",
}


def write_raw(out_path: Path, img: Image.Image) -> None:
    rgba = img.convert("RGBA")
    w, h = rgba.size
    out_path.write_bytes(struct.pack("<II", w, h) + rgba.tobytes())


def main() -> None:
    if not JAR_PATH.is_file():
        raise FileNotFoundError(f"Missing Vanilla 1.21.1 jar: {JAR_PATH}")
    DATA_DIR.mkdir(parents=True, exist_ok=True)

    with zipfile.ZipFile(JAR_PATH, "r") as zf:
        for out_name, inner in SPRITES.items():
            raw_png = zf.read(inner)
            with Image.open(io.BytesIO(raw_png)) as im:
                write_raw(DATA_DIR / out_name, im)

        # Build seamless 360-degree blurred Vanilla panorama (panorama_0..3)
        idx_objs = json.loads(INDEX_PATH.read_text(encoding="utf-8")).get("objects", {}) if INDEX_PATH.is_file() else {}
        pan_imgs = []
        for idx in range(4):
            key = f"minecraft/textures/gui/title/background/panorama_{idx}.png"
            obj_info = idx_objs.get(key)
            loaded = False
            if obj_info:
                h = obj_info["hash"]
                obj_path = MC_DIR / "assets" / "objects" / h[:2] / h
                if obj_path.is_file() and obj_path.stat().st_size > 1024:
                    pan_imgs.append(Image.open(obj_path).convert("RGBA"))
                    loaded = True
                else:
                    try:
                        url = f"https://resources.download.minecraft.net/{h[:2]}/{h}"
                        with urllib.request.urlopen(url, timeout=8) as resp:
                            pan_imgs.append(Image.open(io.BytesIO(resp.read())).convert("RGBA"))
                            loaded = True
                    except Exception:
                        pass
            if not loaded:
                raw_png = zf.read(f"assets/{key}")
                pan_imgs.append(Image.open(io.BytesIO(raw_png)).convert("RGBA"))
        pw, ph = pan_imgs[0].size
        strip = Image.new("RGBA", (pw * 4, ph))
        for idx, im in enumerate(pan_imgs):
            strip.paste(im, (idx * pw, 0))
            im.close()

        resized = strip.resize((1024, 256), Image.Resampling.LANCZOS)
        padded = Image.new("RGBA", (1024 + 64, 256))
        padded.paste(resized.crop((1024 - 32, 0, 1024, 256)), (0, 0))
        padded.paste(resized, (32, 0))
        padded.paste(resized.crop((0, 0, 32, 256)), (32 + 1024, 0))

        blurred = padded.filter(ImageFilter.GaussianBlur(radius=4.5))
        final_pan = blurred.crop((32, 0, 1024 + 32, 256))
        write_raw(DATA_DIR / "menu_panorama.raw", final_pan)

    print(f"Extracted {len(SPRITES) + 1} Vanilla UI assets to {DATA_DIR}")


if __name__ == "__main__":
    main()
