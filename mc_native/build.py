import argparse
import concurrent.futures
import os
import re
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path

IS_WIN = sys.platform == "win32"

ROOT = Path(__file__).resolve().parent.parent
MC_NATIVE = ROOT / "mc_native"
SRC_DIR = MC_NATIVE / "src"
BUILD_DIR = MC_NATIVE / "build" if IS_WIN else MC_NATIVE / "build_linux"

DEFAULT_WIN_GPP = r"d:\VSCode-win32-x64\resources\app\toolchain\gcc\bin\g++.exe"
DEFAULT_WIN_WINDRES = r"d:\VSCode-win32-x64\resources\app\toolchain\gcc\bin\windres.exe"

GPP = shutil.which("g++") or (DEFAULT_WIN_GPP if IS_WIN else "g++")
if IS_WIN and Path(DEFAULT_WIN_GPP).is_file():
    GPP = DEFAULT_WIN_GPP
WINDRES = DEFAULT_WIN_WINDRES if (IS_WIN and Path(DEFAULT_WIN_WINDRES).is_file()) else (shutil.which("windres") or "windres")

CPP_UNITS = [
    "main.cpp",
    "headless_tests.cpp",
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
]
if not IS_WIN:
    CPP_UNITS.append("platform_linux.cpp")

BASE_CXXFLAGS = ["-O3", "-std=c++17", "-ffunction-sections", "-fdata-sections", "-MMD", "-MP", "-I", "mc_native/src"]

if IS_WIN:
    # Note: -lwinhttp and -lgdiplus are no longer needed (replaced by OpenSSL HTTPS + pure C++ zlib PNG decoder)
    LINK_LIBS = [
        "-mwindows",
        "-lssl",
        "-lcrypto",
        "-lz",
        "-lopengl32",
        "-lgdi32",
        "-lws2_32",
        "-lwinmm",
        "-lcrypt32",
        "-lbcrypt",
    ]
    PUMPKIN_LIB_CANDIDATES = [
        MC_NATIVE / "build" / "libpumpkin_embed.a",
        Path(r"C:\pumpkin_target\x86_64-pc-windows-gnu\release\libpumpkin_embed.a"),
    ]
    PUMPKIN_SYS_LIBS = [
        "-liphlpapi",
        "-lcfgmgr32",
        "-lcredui",
        "-lmsimg32",
        "-lsecur32",
        "-lshell32",
        "-lwinspool",
        "-luser32",
        "-ladvapi32",
        "-lntdll",
        "-luserenv",
        "-lws2_32",
        "-ldbghelp",
        "-lsynchronization",
        "-lbcrypt",
        "-lcrypt32",
        "-lole32",
        "-lgdi32",
        "-lopengl32",
        "-lkernel32",
        "-Wl,--gc-sections",
        "-Wl,-s",
    ]
else:
    LINK_LIBS = [
        "-lX11",
        "-lGL",
        "-lGLX",
        "-lssl",
        "-lcrypto",
        "-lz",
        "-lpthread",
        "-ldl",
    ]
    PUMPKIN_LIB_CANDIDATES = [
        MC_NATIVE / "build_linux" / "libpumpkin_embed.a",
    ]
    PUMPKIN_SYS_LIBS = ["-Wl,--gc-sections", "-Wl,-s"]


def find_pumpkin_lib() -> Path | None:
    for p in PUMPKIN_LIB_CANDIDATES:
        if p.is_file():
            return p
    return None


def parse_depfile(d_path: Path) -> list[Path]:
    if not d_path.exists():
        return []
    lines = d_path.read_text(encoding="utf-8", errors="replace").splitlines()
    rule_parts: list[str] = []
    for line in lines:
        cont = line.endswith("\\")
        part = line[:-1] if cont else line
        rule_parts.append(part)
        if not cont:
            break
    joined = " ".join(rule_parts)
    idx = joined.find(": ")
    if idx == -1:
        idx = joined.find(":\t")
    if idx == -1:
        idx = joined.find(":")
    if idx == -1:
        return []
    rhs = joined[idx + 1 :]
    deps: list[Path] = []
    tokens = re.split(r"(?<!\\)\s+", rhs.strip())
    for tok in tokens:
        if not tok:
            continue
        raw_p = Path(tok.replace("\\ ", " "))
        deps.append(raw_p if raw_p.is_absolute() else (ROOT / raw_p))
    return deps


def needs_recompile(cpp_path: Path, obj_path: Path, dep_path: Path) -> bool:
    if not obj_path.exists() or not dep_path.exists():
        return True
    obj_mtime = obj_path.stat().st_mtime
    if cpp_path.stat().st_mtime > obj_mtime:
        return True
    deps = parse_depfile(dep_path)
    if not deps:
        return True
    for d in deps:
        if not d.exists() or d.stat().st_mtime > obj_mtime:
            return True
    return False


def rel(p: Path) -> str:
    return os.path.relpath(p, ROOT).replace("\\", "/")


def compile_one(cpp_name: str, obj_dir: Path, extra_flags: list[str]) -> tuple[str, bool, float, str]:
    cpp_path = SRC_DIR / cpp_name
    stem = cpp_path.stem
    obj_path = obj_dir / f"{stem}.o"
    dep_path = obj_dir / f"{stem}.d"
    if not needs_recompile(cpp_path, obj_path, dep_path):
        return (cpp_name, False, 0.0, "")

    t0 = time.perf_counter()
    cmd = [
        GPP,
        *BASE_CXXFLAGS,
        *extra_flags,
        "-MF",
        rel(dep_path),
        "-c",
        rel(cpp_path),
        "-o",
        rel(obj_path),
    ]
    res = subprocess.run(cmd, cwd=str(ROOT), capture_output=True, text=True, errors="replace")
    dt = time.perf_counter() - t0
    if res.returncode != 0:
        raise RuntimeError(f"Compile failed for {cpp_name}:\n{res.stderr or res.stdout}")
    return (cpp_name, True, dt, res.stderr.strip())


def ensure_icon_obj(force: bool = False) -> Path | None:
    if not IS_WIN:
        return None
    icon_rc = MC_NATIVE / "app_icon.rc"
    icon_ico = MC_NATIVE / "mc_icon.ico"
    icon_obj = BUILD_DIR / "app_icon.o"
    if not icon_rc.is_file() or not icon_ico.is_file():
        return None
    need = force or not icon_obj.exists()
    if not need:
        om = icon_obj.stat().st_mtime
        if icon_rc.stat().st_mtime > om or icon_ico.stat().st_mtime > om:
            need = True
    if need:
        icon_obj.parent.mkdir(parents=True, exist_ok=True)
        r = subprocess.run([WINDRES, rel(icon_rc), rel(icon_obj)], cwd=str(ROOT), capture_output=True, text=True, errors="replace")
        if r.returncode != 0:
            raise RuntimeError(f"Icon resource build failed:\n{r.stdout}\n{r.stderr}")
    return icon_obj


def ensure_assets_pack(force: bool = False) -> Path:
    pack_obj = MC_NATIVE / ("assets_pack.o" if IS_WIN else "assets_pack_linux.o")
    pack_py = MC_NATIVE / "pack_assets.py"
    pack_bin = MC_NATIVE / "assets_pack.bin"
    pack_rc = MC_NATIVE / "assets_pack.rc"
    icon_ico = MC_NATIVE / "mc_icon.ico"
    scan_dirs = [MC_NATIVE / "data", MC_NATIVE / "assets"]

    need_pack = force or not pack_obj.exists() or not pack_bin.exists()
    if not need_pack:
        obj_m = pack_obj.stat().st_mtime
        if pack_py.exists() and pack_py.stat().st_mtime > obj_m:
            need_pack = True
        elif IS_WIN and ((pack_rc.exists() and pack_rc.stat().st_mtime > obj_m) or (icon_ico.exists() and icon_ico.stat().st_mtime > obj_m)):
            need_pack = True
        else:
            for sdir in scan_dirs:
                if not sdir.exists():
                    continue
                for p in sdir.rglob("*"):
                    if p.is_file() and p.stat().st_mtime > obj_m:
                        need_pack = True
                        break
                if need_pack:
                    break
    if need_pack:
        t0 = time.perf_counter()
        print("[ASSETS] Packing embedded assets via pack_assets.py ...")
        r1 = subprocess.run([sys.executable, str(pack_py)], cwd=str(ROOT), capture_output=True, text=True, errors="replace")
        if r1.returncode != 0:
            raise RuntimeError(f"pack_assets.py failed:\n{r1.stdout}\n{r1.stderr}")
        if r1.stdout.strip():
            print(r1.stdout.strip())
        if IS_WIN:
            pack_rc = MC_NATIVE / "assets_pack.rc"
            print("[ASSETS] Compiling assets_pack.rc -> assets_pack.o ...")
            r2 = subprocess.run([WINDRES, rel(pack_rc), rel(pack_obj)], cwd=str(ROOT), capture_output=True, text=True, errors="replace")
        else:
            pack_s = SRC_DIR / "assets_pack_linux.S"
            print("[ASSETS] Assembling assets_pack_linux.S -> assets_pack_linux.o ...")
            r2 = subprocess.run([GPP, "-I", rel(MC_NATIVE), "-c", rel(pack_s), "-o", rel(pack_obj)], cwd=str(ROOT), capture_output=True, text=True, errors="replace")
        if r2.returncode != 0:
            raise RuntimeError(f"Asset object build failed:\n{r2.stdout}\n{r2.stderr}")
        print(f"[ASSETS] Ready in {time.perf_counter() - t0:.2f}s")
    return pack_obj


def check_pe_subsystem(exe_path: Path) -> int:
    data = exe_path.read_bytes()
    if data[:2] != b"MZ":
        raise RuntimeError(f"{exe_path} is not a valid PE file")
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_off : pe_off + 4] != b"PE\x00\x00":
        raise RuntimeError(f"{exe_path} missing PE signature")
    opt_off = pe_off + 24
    subsys = struct.unpack_from("<H", data, opt_off + 68)[0]
    if subsys != 2:
        raise RuntimeError(f"{exe_path} has Subsystem={subsys} (expected 2 = Windows GUI)")
    return subsys


def build_variant(name: str, out_exe: Path, extra_cxx: list[str], extra_objs: list[Path], extra_ld: list[str]) -> Path:
    t_total = time.perf_counter()
    obj_dir = BUILD_DIR / name
    obj_dir.mkdir(parents=True, exist_ok=True)

    workers = min(len(CPP_UNITS), max(4, os.cpu_count() or 8))
    compiled_count = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
        futs = [ex.submit(compile_one, unit, obj_dir, extra_cxx) for unit in CPP_UNITS]
        for fut in concurrent.futures.as_completed(futs):
            unit, did, dt, warn = fut.result()
            if did:
                compiled_count += 1
                print(f"  [{name}] CC {unit} ({dt:.2f}s)")
                if warn:
                    print(warn)

    objs = [obj_dir / f"{Path(u).stem}.o" for u in CPP_UNITS] + list(extra_objs)

    need_link = compiled_count > 0 or not out_exe.exists()
    if not need_link:
        exe_m = out_exe.stat().st_mtime
        for o in objs:
            if o.stat().st_mtime > exe_m:
                need_link = True
                break

    actual_exe = out_exe
    if need_link:
        t_link = time.perf_counter()
        cmd = [GPP, *[rel(o) for o in objs], "-o", rel(out_exe), *LINK_LIBS, *extra_ld]
        res = subprocess.run(cmd, cwd=str(ROOT), capture_output=True, text=True, errors="replace")
        if res.returncode != 0:
            err = res.stderr or res.stdout or ""
            if IS_WIN and ("Permission denied" in err or "cannot open output file" in err):
                fallback = out_exe.with_name(f"{out_exe.stem}_new{out_exe.suffix}")
                print(f"[WARN] {out_exe.name} is locked (in use); linking to {fallback.name} instead.")
                cmd_fb = [GPP, *[rel(o) for o in objs], "-o", rel(fallback), *LINK_LIBS, *extra_ld]
                res_fb = subprocess.run(cmd_fb, cwd=str(ROOT), capture_output=True, text=True, errors="replace")
                if res_fb.returncode != 0:
                    raise RuntimeError(f"Link failed for {fallback}:\n{res_fb.stderr or res_fb.stdout}")
                actual_exe = fallback
            else:
                raise RuntimeError(f"Link failed for {out_exe}:\n{err}")
        print(f"  [{name}] LD {actual_exe.name} ({time.perf_counter() - t_link:.2f}s)")
    else:
        print(f"  [{name}] Up-to-date: {actual_exe.name}")

    if IS_WIN:
        subsys = check_pe_subsystem(actual_exe)
        print(f"[{name}] Done in {time.perf_counter() - t_total:.2f}s ({compiled_count}/{len(CPP_UNITS)} recompiled, Subsystem={subsys} GUI) -> {actual_exe}")
    else:
        print(f"[{name}] Done in {time.perf_counter() - t_total:.2f}s ({compiled_count}/{len(CPP_UNITS)} recompiled, Linux ELF) -> {actual_exe}")
    return actual_exe


def main() -> int:
    ap = argparse.ArgumentParser(description="Parallel incremental cross-platform builder for mc_native")
    ap.add_argument("--normal", action="store_true", help="Build normal binary")
    ap.add_argument("--standalone", action="store_true", help="Build standalone binary with embedded assets")
    ap.add_argument("--both", action="store_true", help="Build both targets (default)")
    ap.add_argument("--no-server", action="store_true", help="Skip embedding Pumpkin 26.2 server staticlib")
    ap.add_argument("--clean", action="store_true", help="Remove cached object files before building")
    args = ap.parse_args()

    if not args.normal and not args.standalone:
        args.both = True
    do_normal = args.normal or args.both
    do_standalone = args.standalone or args.both

    pumpkin_lib = None if args.no_server else find_pumpkin_lib()
    if pumpkin_lib:
        print(f"[SERVER] Embedding Pumpkin 26.2 staticlib: {pumpkin_lib} ({pumpkin_lib.stat().st_size / (1024 * 1024):.2f} MB)")
    else:
        print("[SERVER] Building without embedded server.")

    srv_cxx = ["-DMC_EMBED_SERVER"] if pumpkin_lib else []
    srv_objs = [pumpkin_lib] if pumpkin_lib else []
    srv_ld = PUMPKIN_SYS_LIBS if pumpkin_lib else []

    if args.clean and BUILD_DIR.exists():
        shutil.rmtree(BUILD_DIR)
        print("[CLEAN] Removed", BUILD_DIR)

    ext = ".exe" if IS_WIN else ""
    out_dir = ROOT if IS_WIN else (BUILD_DIR / "bin")
    out_dir.mkdir(parents=True, exist_ok=True)

    if do_normal:
        icon_obj = ensure_icon_obj(force=args.clean)
        normal_objs = ([icon_obj] if icon_obj else []) + list(srv_objs)
        build_variant(
            "normal",
            out_dir / f"mc_native{ext}",
            srv_cxx,
            normal_objs,
            srv_ld,
        )

    if do_standalone:
        pack_obj = ensure_assets_pack(force=args.clean)
        static_ld = ["-static", "-static-libgcc", "-static-libstdc++"] if IS_WIN else []
        build_variant(
            "standalone",
            out_dir / f"mc_native_standalone{ext}",
            ["-DMC_EMBED_ASSETS", *srv_cxx],
            [pack_obj, *srv_objs],
            [*static_ld, *srv_ld],
        )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
