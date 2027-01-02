import argparse
import concurrent.futures
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MC_NATIVE = ROOT / "mc_native"
SRC_DIR = MC_NATIVE / "src"
ANDROID_DIR = MC_NATIVE / "android"
OUT_ROOT = MC_NATIVE / "build_android"
PACK_BIN = MC_NATIVE / "assets_pack.bin"
FINAL_APK = ROOT / "mc_native-android.apk"

CPP_UNITS = [
    "main.cpp",
    "android_frame.cpp",
    "pathfinder.cpp",
    "mob_predictor.cpp",
    "altoclef.cpp",
    "altoclef_tasks.cpp",
    "items_and_combat.cpp",
    "ime_and_mining.cpp",
    "automation_bridge.cpp",
    "menu_ui.cpp",
    "input_wndproc.cpp",
    "ui_click_handlers.cpp",
    "game_tick.cpp",
    "world_render.cpp",
    "hud_render.cpp",
    "inventory_ui.cpp",
    "entity_renderer.cpp",
    "mesher.cpp",
    "client_conn.cpp",
    "client_chunks_items.cpp",
    "client_play_packets.cpp",
    "platform_android.cpp",
]

ABI_COMPILER = {
    "arm64-v8a": "aarch64-linux-android24-clang++.cmd",
    "x86_64": "x86_64-linux-android24-clang++.cmd",
}

ABI_PUMPKIN_CANDIDATES = {
    "arm64-v8a": [
        OUT_ROOT / "arm64-v8a" / "libpumpkin_embed.a",
        Path(r"C:\pumpkin_target\aarch64-linux-android\release\libpumpkin_embed.a"),
    ],
    "x86_64": [
        OUT_ROOT / "x86_64" / "libpumpkin_embed.a",
        Path(r"C:\pumpkin_target\x86_64-linux-android\release\libpumpkin_embed.a"),
    ],
}


def find_pumpkin_lib(abi: str) -> Path | None:
    for p in ABI_PUMPKIN_CANDIDATES.get(abi, []):
        if p.is_file():
            return p
    return None

def find_sdk() -> Path:
    for env in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        v = os.environ.get(env)
        if v and Path(v).is_dir():
            return Path(v)
    cand = Path(r"C:\Users\Administrator\AppData\Local\Android\Sdk")
    if cand.is_dir():
        return cand
    raise RuntimeError("Android SDK not found! Set ANDROID_HOME.")


def newest_dir(parent: Path) -> Path:
    dirs = [p for p in parent.iterdir() if p.is_dir()]
    if not dirs:
        raise RuntimeError(f"No versions found in {parent}")
    def key(p: Path):
        nums = [int(x) for x in re.findall(r"\d+", p.name)]
        return nums
    dirs.sort(key=key, reverse=True)
    return dirs[0]


def find_jdk_bin() -> Path:
    cand = Path(r"C:\Program Files\Android\openjdk\jdk-21.0.8\bin")
    if (cand / "javac.exe").is_file():
        return cand
    javac = shutil.which("javac")
    if javac:
        return Path(javac).parent
    for root in (Path(r"C:\Program Files\Android\openjdk"), Path(r"C:\Program Files\Java")):
        if root.is_dir():
            for sub in sorted(root.iterdir(), reverse=True):
                if (sub / "bin" / "javac.exe").is_file():
                    return sub / "bin"
    raise RuntimeError("JDK javac not found!")


def parse_depfile(d_path: Path) -> list[Path]:
    if not d_path.exists():
        return []
    lines = d_path.read_text(encoding="utf-8", errors="replace").splitlines()
    rule_parts = []
    for line in lines:
        cont = line.endswith("\\")
        rule_parts.append(line[:-1] if cont else line)
        if not cont:
            break
    joined = " ".join(rule_parts)
    idx = joined.find(": ")
    if idx == -1:
        idx = joined.find(":\t")
    if idx == -1:
        return []
    rhs = joined[idx + 1:]
    deps = []
    for tok in re.split(r"(?<!\\)\s+", rhs.strip()):
        if not tok:
            continue
        p = Path(tok.replace("\\ ", " "))
        deps.append(p if p.is_absolute() else (ROOT / p))
    return deps


def needs_recompile(cpp_path: Path, obj_path: Path, dep_path: Path) -> bool:
    if not obj_path.exists() or not dep_path.exists():
        return True
    om = obj_path.stat().st_mtime
    if cpp_path.stat().st_mtime > om:
        return True
    deps = parse_depfile(dep_path)
    if not deps:
        return True
    for d in deps:
        if not d.exists() or d.stat().st_mtime > om:
            return True
    return False


def ensure_launcher_icon() -> Path:
    icon_dir = ANDROID_DIR / "res" / "mipmap-xxxhdpi"
    icon_dir.mkdir(parents=True, exist_ok=True)
    icon_path = icon_dir / "ic_launcher.png"
    if icon_path.is_file():
        return icon_path
    # Generate a crisp 192x192 Minecraft grass block icon with pure Python zlib PNG
    w = h = 192
    grid = 16
    px = w // grid
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        gy = y // px
        for x in range(w):
            gx = x // px
            # Subtle pixel variation
            hashv = ((gx * 37 + gy * 17) ^ (gx * gy * 13)) & 7
            # Grass edge drops down irregularly like classic MC grass_side
            edge = 4 + ((gx * 5 + 3) % 3)
            if gy < edge:
                r, g, b = 96 + hashv * 3, 162 + hashv * 4, 62 + hashv * 2
            elif gy == edge:
                r, g, b = 82 + hashv * 2, 134 + hashv * 3, 50 + hashv * 2
            else:
                r, g, b = 128 + hashv * 3, 88 + hashv * 2, 56 + hashv * 2
            if gx == 0 or gx == 15 or gy == 0 or gy == 15:
                r = int(r * 0.85)
                g = int(g * 0.85)
                b = int(b * 0.85)
            raw.extend((min(255, r), min(255, g), min(255, b), 255))

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    png = bytearray(b"\x89PNG\r\n\x1a\n")
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    icon_path.write_bytes(bytes(png))
    return icon_path


def ensure_assets_pack():
    if not PACK_BIN.is_file():
        print("[android] assets_pack.bin missing, running pack_assets.py ...")
        subprocess.run([sys.executable, str(MC_NATIVE / "pack_assets.py")], cwd=ROOT, check=True)


def run(cmd: list[str], env=None, cwd=ROOT):
    res = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if res.returncode != 0:
        print(f"\n[ERROR] Command failed ({res.returncode}): {' '.join(cmd)}")
        if res.stdout:
            print(res.stdout)
        if res.stderr:
            print(res.stderr)
        raise SystemExit(res.returncode)
    return res


def build_abi(abi: str, ndk_bin: Path, jobs: int, embed_server: bool = True) -> Path:
    t0 = time.time()
    clang = ndk_bin / ABI_COMPILER[abi]
    if not clang.is_file():
        # Try without .cmd fallback
        alt = ndk_bin / ABI_COMPILER[abi].replace(".cmd", "")
        if alt.is_file():
            clang = alt
        else:
            raise RuntimeError(f"NDK compiler not found: {clang}")

    abi_dir = OUT_ROOT / abi
    obj_dir = abi_dir / "obj"
    obj_dir.mkdir(parents=True, exist_ok=True)
    so_path = abi_dir / "libmc_native.so"

    pumpkin_lib = find_pumpkin_lib(abi) if embed_server else None

    cflags = [
        "-O3",
        "-std=c++17",
        "-fPIC",
        "-MMD",
        "-MP",
        "-DMC_EMBED_ASSETS",
        "-DMC_NO_OPENSSL",
        "-D__ANDROID__",
        "-I", "mc_native/src",
        "-ffunction-sections",
        "-fdata-sections",
    ]
    if pumpkin_lib is not None:
        cflags.append("-DMC_EMBED_SERVER")
        pm_mb = pumpkin_lib.stat().st_size / (1024 * 1024)
        print(f"[{abi}] embedding Pumpkin server: {pumpkin_lib} ({pm_mb:.2f} MB)")
    else:
        print(f"[{abi}] embedding Pumpkin server: OFF")

    sig_path = abi_dir / "cflags.sig"
    cflags_sig = " ".join(cflags)
    prev_sig = sig_path.read_text(encoding="utf-8") if sig_path.is_file() else None
    force_recompile = (prev_sig != cflags_sig)
    if force_recompile and prev_sig is not None:
        print(f"[{abi}] cflags changed -> forcing full recompile")

    to_compile = []
    objs = []
    for unit in CPP_UNITS:
        cpp = SRC_DIR / unit
        obj = obj_dir / (unit[:-4] + ".o")
        dep = obj_dir / (unit[:-4] + ".d")
        objs.append(obj)
        if force_recompile or needs_recompile(cpp, obj, dep):
            to_compile.append((unit, cpp, obj, dep))

    print(f"[{abi}] compiling {len(to_compile)}/{len(CPP_UNITS)} units ...")

    def compile_one(item):
        unit, cpp, obj, dep = item
        cmd = [str(clang), *cflags, "-c", str(cpp), "-o", str(obj), "-MF", str(dep)]
        run(cmd)
        return unit

    if to_compile:
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
            futs = [ex.submit(compile_one, it) for it in to_compile]
            for f in concurrent.futures.as_completed(futs):
                u = f.result()
                print(f"  [{abi}] compiled {u}")

    if force_recompile:
        sig_path.write_text(cflags_sig, encoding="utf-8")

    need_link = bool(to_compile) or not so_path.is_file()
    if not need_link:
        so_m = so_path.stat().st_mtime
        if any(o.stat().st_mtime > so_m for o in objs):
            need_link = True
        elif pumpkin_lib is not None and pumpkin_lib.stat().st_mtime > so_m:
            need_link = True

    if need_link:
        print(f"[{abi}] linking {so_path.name} ...")
        link_inputs = [str(o) for o in objs]
        if pumpkin_lib is not None:
            link_inputs.append(str(pumpkin_lib))
        extra_libs = ["-ldl"] if pumpkin_lib is not None else []
        link_cmd = [
            str(clang),
            "-shared",
            "-static-libstdc++",
            *link_inputs,
            "-o", str(so_path),
            "-lGLESv3",
            "-lEGL",
            "-landroid",
            "-llog",
            "-lz",
            "-lm",
            *extra_libs,
            "-Wl,--gc-sections",
            "-Wl,--no-undefined",
            "-Wl,-s",
        ]
        run(link_cmd)

    mb = so_path.stat().st_size / (1024 * 1024)
    print(f"[{abi}] done in {time.time() - t0:.1f}s -> {so_path.name} ({mb:.2f} MB)")
    return so_path


def rel(p: Path) -> str:
    return os.path.relpath(p, ROOT).replace("\\", "/")


def package_apk(sdk: Path, jdk_bin: Path, so_map: dict[str, Path], out_apk: Path = FINAL_APK, compress_libs: bool = False):
    t0 = time.time()
    bt_dir = newest_dir(sdk / "build-tools")
    plat_dir = newest_dir(sdk / "platforms")
    android_jar = plat_dir / "android.jar"
    if not android_jar.is_file():
        raise RuntimeError(f"android.jar not found at {android_jar}")

    aapt2 = bt_dir / "aapt2.exe"
    d8 = bt_dir / "d8.bat"
    zipalign = bt_dir / "zipalign.exe"
    apksigner = bt_dir / "apksigner.bat"
    javac = jdk_bin / "javac.exe"
    keytool = jdk_bin / "keytool.exe"

    java_env = os.environ.copy()
    java_env["PATH"] = str(jdk_bin) + os.pathsep + java_env.get("PATH", "")
    java_env["JAVA_HOME"] = str(jdk_bin.parent)

    stage = OUT_ROOT / "pkg"
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True, exist_ok=True)
    res_flat = stage / "res.zip"
    gen_dir = stage / "gen"
    cls_dir = stage / "classes"
    dex_dir = stage / "dex"
    gen_dir.mkdir(parents=True, exist_ok=True)
    cls_dir.mkdir(parents=True, exist_ok=True)
    dex_dir.mkdir(parents=True, exist_ok=True)

    # Use relative paths from cwd=ROOT so Windows ANSI tools (aapt2, etc.) handle non-ASCII workspace paths cleanly
    print("[apk] aapt2 compile ...")
    run([str(aapt2), "compile", "--dir", rel(ANDROID_DIR / "res"), "-o", rel(res_flat)])

    manifest_path = ANDROID_DIR / "AndroidManifest.xml"
    if compress_libs:
        manifest_text = manifest_path.read_text(encoding="utf-8")
        if "android:extractNativeLibs" not in manifest_text:
            manifest_text = re.sub(
                r"<application\b",
                '<application\n        android:extractNativeLibs="true"',
                manifest_text,
                count=1,
            )
        manifest_path = stage / "AndroidManifest.xml"
        manifest_path.write_text(manifest_text, encoding="utf-8")

    base_apk = stage / "base.apk"
    print("[apk] aapt2 link ...")
    run([
        str(aapt2), "link",
        "-I", str(android_jar),
        "--manifest", rel(manifest_path),
        "--java", rel(gen_dir),
        "--auto-add-overlay",
        "-o", rel(base_apk),
        rel(res_flat),
    ])

    java_sources = [rel(p) for p in (ANDROID_DIR / "src").rglob("*.java")]
    java_sources += [rel(p) for p in gen_dir.rglob("*.java")]
    print(f"[apk] javac ({len(java_sources)} files) ...")
    run([
        str(javac),
        "--release", "11",
        "-encoding", "UTF-8",
        "-cp", str(android_jar),
        "-d", rel(cls_dir),
        *java_sources,
    ], env=java_env)

    class_files = [rel(p) for p in cls_dir.rglob("*.class")]
    print(f"[apk] d8 ({len(class_files)} classes) ...")
    run([
        str(d8),
        "--min-api", "24",
        "--lib", str(android_jar),
        "--output", rel(dex_dir),
        *class_files,
    ], env=java_env)

    unaligned = stage / "unaligned.apk"
    print("[apk] merging classes.dex + native libs + uncompressed assets_pack.bin ...")
    with zipfile.ZipFile(base_apk, "r") as zin, zipfile.ZipFile(unaligned, "w") as zout:
        for info in zin.infolist():
            data = zin.read(info.filename)
            zout.writestr(info, data)
        zout.write(dex_dir / "classes.dex", "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
        for abi, so_path in so_map.items():
            if compress_libs:
                # Deflate .so for smaller download; requires android:extractNativeLibs="true"
                zout.write(so_path, f"lib/{abi}/libmc_native.so", compress_type=zipfile.ZIP_DEFLATED, compresslevel=6)
            else:
                # Store .so uncompressed for Android direct mmap & page alignment
                zout.write(so_path, f"lib/{abi}/libmc_native.so", compress_type=zipfile.ZIP_STORED)
        # Store assets_pack.bin uncompressed so AAssetManager_open(AASSET_MODE_BUFFER) is zero-copy!
        zout.write(PACK_BIN, "assets/assets_pack.bin", compress_type=zipfile.ZIP_STORED)

    aligned = stage / "aligned.apk"
    print("[apk] zipalign ...")
    run([str(zipalign), "-f", "-p", "4", rel(unaligned), rel(aligned)])

    keystore = OUT_ROOT / "debug.keystore"
    if not keystore.is_file():
        print("[apk] creating debug keystore ...")
        run([
            str(keytool), "-genkeypair", "-v",
            "-keystore", rel(keystore),
            "-storepass", "android",
            "-alias", "androiddebugkey",
            "-keypass", "android",
            "-keyalg", "RSA",
            "-keysize", "2048",
            "-validity", "10000",
            "-dname", "CN=Android Debug,O=Android,C=US",
        ], env=java_env)

    print("[apk] apksigner sign ...")
    run([
        str(apksigner), "sign",
        "--ks", rel(keystore),
        "--ks-pass", "pass:android",
        "--ks-key-alias", "androiddebugkey",
        "--key-pass", "pass:android",
        "--out", rel(out_apk),
        rel(aligned),
    ], env=java_env)

    print("[apk] apksigner verify ...")
    v = run([str(apksigner), "verify", "--verbose", rel(out_apk)], env=java_env)
    mb = out_apk.stat().st_size / (1024 * 1024)
    print(f"[apk] SUCCESS in {time.time() - t0:.1f}s -> {out_apk} ({mb:.2f} MB)")
    for line in v.stdout.splitlines()[:6]:
        print("  " + line)


def main():
    parser = argparse.ArgumentParser(description="Build signed multi-ABI mc_native Android APK (offline, zero Gradle)")
    parser.add_argument("--abi", choices=["both", "arm64-v8a", "x86_64"], default="both")
    parser.add_argument("--jobs", type=int, default=max(2, os.cpu_count() or 4))
    parser.add_argument("--no-embed-server", action="store_true", help="Do not link embedded Pumpkin server even if available")
    parser.add_argument("--out", default=None, help="Output APK path (default: mc_native-android.apk)")
    parser.add_argument("--compress-libs", action="store_true", help="Deflate native .so libs and inject extractNativeLibs=true")
    args = parser.parse_args()

    out_apk = Path(args.out) if args.out else FINAL_APK
    if not out_apk.is_absolute():
        out_apk = ROOT / out_apk

    sdk = find_sdk()
    ndk_dir = newest_dir(sdk / "ndk")
    ndk_bin = ndk_dir / "toolchains" / "llvm" / "prebuilt" / "windows-x86_64" / "bin"
    jdk_bin = find_jdk_bin()

    print(f"SDK: {sdk}")
    print(f"NDK: {ndk_dir.name}")
    print(f"JDK: {jdk_bin}")

    ensure_assets_pack()
    ensure_launcher_icon()

    abis = ["arm64-v8a", "x86_64"] if args.abi == "both" else [args.abi]
    so_map = {}
    for abi in abis:
        so_map[abi] = build_abi(abi, ndk_bin, args.jobs, embed_server=not args.no_embed_server)

    package_apk(sdk, jdk_bin, so_map, out_apk=out_apk, compress_libs=args.compress_libs)


if __name__ == "__main__":
    main()
