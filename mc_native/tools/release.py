#!/usr/bin/env python3
"""One-click release tool for Minecraft Native C++.

Refreshes the Pumpkin patch, optionally rebuilds Windows/Android binaries,
commits & pushes source changes to GitHub (with safety checks), uploads
mc_native_standalone.exe, mc_native-android.apk, and a refreshed index.html
to Cloudflare R2, and optionally purges Cloudflare edge cache.

Credentials for R2/Cloudflare are read from environment variables first,
falling back to <repo>/r2_release.local.ini (git-ignored):
  R2_ACCESS_KEY_ID=...
  R2_SECRET_ACCESS_KEY=...
  R2_SESSION_TOKEN=...   (optional; only for temporary credentials)
  CF_API_TOKEN=...       (optional; enables automatic edge cache purge)
"""

from __future__ import annotations

import argparse
import datetime as dt
import html
import json
import os
import re
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
MC_NATIVE = ROOT / "mc_native"
TOOLS_DIR = MC_NATIVE / "tools"
PUMPKIN_DIR = MC_NATIVE / "third_party" / "pumpkin"
PATCH_FILE = MC_NATIVE / "third_party" / "pumpkin_embed_patch" / "pumpkin_changes.patch"
EXE_FILE = ROOT / "mc_native_standalone.exe"
APK_FILE = ROOT / "mc_native-android.apk"
APK_ARM64_FILE = ROOT / "mc_native-android-arm64.apk"
LOCAL_CFG = ROOT / "r2_release.local.ini"
UPLOADER_MJS = TOOLS_DIR / "r2_upload.mjs"

R2_ACCOUNT_ID = "b3e7935115bd00069f5c9a0c0127a2b8"
R2_BUCKET = "file-transfer"
CF_ZONE_ID = "a2d6b4f0319cdb45164d3daf9caa5d81"
PUBLIC_BASE = "https://mc.wxjb.win"
GITHUB_REPO_URL = "https://github.com/zh591/minecraft-native-cpp"

FORBIDDEN_STAGE_PATTERNS = [
    re.compile(r"(^|/)mc_client\.ini$", re.I),
    re.compile(r"(^|/)servers_native\.txt$", re.I),
    re.compile(r"(^|/)r2_release\.local\.ini$", re.I),
    re.compile(r"(^|/)meteor_config\.txt$", re.I),
    re.compile(r"(^|/)options\.txt$", re.I),
    re.compile(r"\.(exe|apk|jar|a|o|so|jks|pem|key)$", re.I),
]


def run(cmd: list[str], cwd: Path = ROOT, env: dict[str, str] | None = None, check: bool = True) -> subprocess.CompletedProcess:
    print(f"$ {' '.join(cmd)}")
    return subprocess.run(cmd, cwd=str(cwd), env=env, check=check)


def load_local_config() -> dict[str, str]:
    vals: dict[str, str] = {}
    if LOCAL_CFG.is_file():
        for raw in LOCAL_CFG.read_text(encoding="utf-8", errors="ignore").splitlines():
            line = raw.strip()
            if not line or line.startswith("#") or line.startswith(";") or "=" not in line:
                continue
            k, v = line.split("=", 1)
            vals[k.strip()] = v.strip().strip('"').strip("'")
    return vals


def get_cfg(key: str, file_cfg: dict[str, str], default: str = "") -> str:
    return os.environ.get(key) or file_cfg.get(key) or default


def refresh_pumpkin_patch() -> None:
    if not (PUMPKIN_DIR / ".git").exists():
        return
    res = subprocess.run(
        ["git", "-C", str(PUMPKIN_DIR), "diff"],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if res.returncode != 0:
        print(f"[WARN] git diff in pumpkin failed: {res.stderr.strip()}")
        return
    new_text = res.stdout
    PATCH_FILE.parent.mkdir(parents=True, exist_ok=True)
    old_text = PATCH_FILE.read_text(encoding="utf-8", errors="replace") if PATCH_FILE.is_file() else ""
    if old_text != new_text:
        PATCH_FILE.write_text(new_text, encoding="utf-8")
        print(f"[PATCH] Updated {PATCH_FILE.relative_to(ROOT)} ({len(new_text)} chars)")
    else:
        print("[PATCH] pumpkin_changes.patch is already up to date")


def git_commit_and_push(message: str) -> None:
    run(["git", "add", "-A"])
    staged = subprocess.check_output(["git", "diff", "--cached", "--name-only"], cwd=str(ROOT), text=True, encoding="utf-8")
    files = [f.strip() for f in staged.splitlines() if f.strip()]
    bad = [f for f in files if any(p.search(f) for p in FORBIDDEN_STAGE_PATTERNS)]
    if bad:
        print("[ERROR] Refusing to commit forbidden/sensitive files:")
        for f in bad:
            print(f"  - {f}")
        sys.exit(2)
    if files:
        print(f"[GIT] Committing {len(files)} file(s): {message}")
        run(["git", "commit", "-m", message])
    else:
        print("[GIT] No staged changes to commit")
    run(["git", "push", "origin", "main"])
    print(f"[GIT] Pushed to {GITHUB_REPO_URL}")


def build_index_html(exe_bytes: int, apk_bytes: int, commit_sha: str, build_time: str, apk_arm64_bytes: int = 0) -> str:
    exe_mb = f"{exe_bytes / 1048576:.2f} MB"
    apk_mb = f"{apk_bytes / 1048576:.2f} MB"
    sha_esc = html.escape(commit_sha)
    time_esc = html.escape(build_time)
    arm64_card = ""
    if apk_arm64_bytes > 0:
        arm64_mb = f"{apk_arm64_bytes / 1048576:.2f} MB"
        arm64_card = f'<div class="card"><div><h2>Android 真机精简版（推荐）</h2><small>mc_native-android-arm64.apk · {arm64_mb}<br>仅含手机 arm64-v8a 并压缩封装，功能与完整版完全一致（含单人服务端与全部资源）</small></div><a class="btn" href="/mc_native-android-arm64.apk">下载精简 APK</a></div>\n'
    return f"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Minecraft Native C++ 客户端下载</title>
<style>
*{{box-sizing:border-box}}
body{{margin:0;min-height:100vh;background:#15171c;color:#e8eaed;font-family:-apple-system,"Segoe UI","Microsoft YaHei",sans-serif;display:flex;align-items:center;justify-content:center;padding:24px}}
.wrap{{max-width:720px;width:100%}}
h1{{margin:0 0 8px;font-size:28px}}
p.sub{{margin:0 0 24px;color:#9aa0a6;font-size:14px;line-height:1.6}}
.meta{{margin:0 0 20px;padding:8px 12px;border-radius:8px;background:#1c1f26;border:1px solid #2b2f38;font-size:13px;color:#a8b0bc}}
.meta code{{color:#8ab4f8;font-family:ui-monospace,Consolas,monospace}}
.card{{display:flex;align-items:center;justify-content:space-between;gap:16px;background:#20232a;border:1px solid #2e323b;border-radius:12px;padding:18px 20px;margin-bottom:14px}}
.card h2{{margin:0 0 4px;font-size:18px}}
.card small{{color:#9aa0a6;line-height:1.5;display:block}}
a.btn{{flex:none;background:#4caf50;color:#fff;text-decoration:none;padding:10px 20px;border-radius:8px;font-weight:600}}
a.btn:hover{{background:#43a047}}
footer{{margin-top:22px;font-size:13px;color:#7b8088}}
footer a{{color:#8ab4f8;text-decoration:none}}
@media(max-width:520px){{.card{{flex-direction:column;align-items:flex-start}}a.btn{{width:100%;text-align:center}}}}
</style>
</head>
<body>
<div class="wrap">
<h1>Minecraft Native C++ 客户端</h1>
<p class="sub">支持 Java 版 26.2 ~ 26.4 · 原生 C++17 / OpenGL · 内嵌 Pumpkin 单人服务端 · 内置寻路与自动化</p>
<div class="meta">当前构建：<code>{sha_esc}</code> · 更新时间：{time_esc}</div>
<div class="card"><div><h2>Windows 单文件版</h2><small>mc_native_standalone.exe · {exe_mb}<br>内含全部资源与单人服务端，下载后双击即玩</small></div><a class="btn" href="/mc_native_standalone.exe">下载 EXE</a></div>
{arm64_card}<div class="card"><div><h2>Android 全架构版</h2><small>mc_native-android.apk · {apk_mb}<br>含 arm64-v8a / x86_64（兼容模拟器）与全部资源，未压缩直载</small></div><a class="btn" href="/mc_native-android.apk">下载 APK</a></div>
<footer>源码：<a href="{GITHUB_REPO_URL}">github.com/zh591/minecraft-native-cpp</a> · 由 Cloudflare R2 与边缘节点加速分发</footer>
</div>
</body>
</html>
"""


def purge_cf_cache(api_token: str, zone_id: str, urls: list[str]) -> None:
    req = urllib.request.Request(
        f"https://api.cloudflare.com/client/v4/zones/{zone_id}/purge_cache",
        data=json.dumps({"files": urls}).encode("utf-8"),
        headers={
            "Authorization": f"Bearer {api_token}",
            "Content-Type": "application/json",
        },
        method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=30) as resp:
            body = json.loads(resp.read().decode("utf-8"))
            if body.get("success"):
                print(f"[CF] Purged edge cache for {len(urls)} URL(s)")
            else:
                print(f"[WARN] Cache purge returned failure: {body}")
    except urllib.error.HTTPError as e:
        print(f"[WARN] Cache purge HTTP {e.code}: {e.read().decode('utf-8', errors='replace')[:300]}")


def upload_to_r2(file_cfg: dict[str, str], skip_index: bool, only_files: set[str] | None = None) -> None:
    access_key = get_cfg("R2_ACCESS_KEY_ID", file_cfg)
    secret_key = get_cfg("R2_SECRET_ACCESS_KEY", file_cfg)
    session_token = get_cfg("R2_SESSION_TOKEN", file_cfg)
    account_id = get_cfg("R2_ACCOUNT_ID", file_cfg, R2_ACCOUNT_ID)
    bucket = get_cfg("R2_BUCKET", file_cfg, R2_BUCKET)
    zone_id = get_cfg("CF_ZONE_ID", file_cfg, CF_ZONE_ID)
    cf_token = get_cfg("CF_API_TOKEN", file_cfg)

    if only_files is None:
        selected = {"exe", "apk"}
        if APK_ARM64_FILE.is_file():
            selected.add("arm64")
        if not skip_index:
            selected.add("index")
    else:
        selected = set(only_files)
        if skip_index:
            selected.discard("index")

    if not access_key or not secret_key:
        print(
            "[ERROR] Missing R2 credentials. Set R2_ACCESS_KEY_ID and R2_SECRET_ACCESS_KEY "
            f"in environment variables or {LOCAL_CFG.name} (git-ignored)."
        )
        sys.exit(3)
    if "exe" in selected and not EXE_FILE.is_file():
        print("[ERROR] Missing mc_native_standalone.exe. Run with --build first.")
        sys.exit(4)
    if "apk" in selected and not APK_FILE.is_file():
        print("[ERROR] Missing mc_native-android.apk. Run with --build first.")
        sys.exit(4)
    if "arm64" in selected and not APK_ARM64_FILE.is_file():
        print("[ERROR] Missing mc_native-android-arm64.apk. Build it first.")
        sys.exit(4)
    if "index" in selected and (not EXE_FILE.is_file() or not APK_FILE.is_file()):
        print("[ERROR] Missing mc_native_standalone.exe or mc_native-android.apk needed for index.html.")
        sys.exit(4)

    env = os.environ.copy()
    env["R2_ACCOUNT_ID"] = account_id
    env["R2_BUCKET"] = bucket
    env["R2_ACCESS_KEY_ID"] = access_key
    env["R2_SECRET_ACCESS_KEY"] = secret_key
    if session_token:
        env["R2_SESSION_TOKEN"] = session_token
    else:
        env.pop("R2_SESSION_TOKEN", None)

    specs: list[str] = []
    purge_urls: list[str] = []
    if "exe" in selected:
        specs.append(f"{EXE_FILE}|mc_native_standalone.exe|application/vnd.microsoft.portable-executable")
        purge_urls.append(f"{PUBLIC_BASE}/mc_native_standalone.exe")
    if "apk" in selected:
        specs.append(f"{APK_FILE}|mc_native-android.apk|application/vnd.android.package-archive")
        purge_urls.append(f"{PUBLIC_BASE}/mc_native-android.apk")
    if "arm64" in selected:
        specs.append(f"{APK_ARM64_FILE}|mc_native-android-arm64.apk|application/vnd.android.package-archive")
        purge_urls.append(f"{PUBLIC_BASE}/mc_native-android-arm64.apk")

    tmp_index: Path | None = None
    try:
        if "index" in selected:
            try:
                sha = subprocess.check_output(
                    ["git", "rev-parse", "--short", "HEAD"], cwd=str(ROOT), text=True
                ).strip()
            except Exception:
                sha = "local"
            ts = dt.datetime.now().strftime("%Y-%m-%d %H:%M")
            arm64_bytes = APK_ARM64_FILE.stat().st_size if APK_ARM64_FILE.is_file() else 0
            html_str = build_index_html(
                EXE_FILE.stat().st_size,
                APK_FILE.stat().st_size,
                sha,
                ts,
                apk_arm64_bytes=arm64_bytes,
            )
            fd, name = tempfile.mkstemp(prefix="mc_index_", suffix=".html")
            os.close(fd)
            tmp_index = Path(name)
            tmp_index.write_text(html_str, encoding="utf-8")
            specs.append(f"{tmp_index}|index.html|text/html; charset=utf-8")
            purge_urls.extend([f"{PUBLIC_BASE}/", f"{PUBLIC_BASE}/index.html"])

        if not specs:
            print("[R2] Nothing selected to upload")
            return
        run(["node", str(UPLOADER_MJS), *specs], env=env)
    finally:
        if tmp_index and tmp_index.exists():
            tmp_index.unlink(missing_ok=True)

    if cf_token:
        purge_cf_cache(cf_token, zone_id, purge_urls)
    else:
        print("[CF] CF_API_TOKEN not set; skipping automatic edge cache purge")


def main() -> None:
    ap = argparse.ArgumentParser(description="Build, push to GitHub, upload to R2, and purge Cloudflare cache.")
    ap.add_argument("-m", "--message", default=None, help="Git commit message")
    ap.add_argument("--build", action="store_true", help="Build both Windows EXEs and Android APKs first")
    ap.add_argument("--build-win", action="store_true", help="Build Windows EXEs first")
    ap.add_argument("--build-android", action="store_true", help="Build Android APKs (dual-ABI + compact arm64) first")
    ap.add_argument("--skip-git", action="store_true", help="Skip git commit and push")
    ap.add_argument("--skip-r2", action="store_true", help="Skip R2 upload and cache purge")
    ap.add_argument("--skip-index", action="store_true", help="Skip regenerating/uploading index.html")
    ap.add_argument("--only-files", default=None, help="Comma-separated subset of exe,apk,arm64,index to upload")
    args = ap.parse_args()

    only_files: set[str] | None = None
    if args.only_files:
        valid = {"exe", "apk", "arm64", "index"}
        only_files = {x.strip().lower() for x in args.only_files.split(",") if x.strip()}
        unknown = only_files - valid
        if unknown:
            print(f"[ERROR] Unknown --only-files key(s): {', '.join(sorted(unknown))} (valid: exe,apk,arm64,index)")
            sys.exit(5)

    refresh_pumpkin_patch()

    if args.build or args.build_win:
        run([sys.executable, str(MC_NATIVE / "build.py")])
    if args.build or args.build_android:
        run([sys.executable, str(MC_NATIVE / "build_android.py")])
        run([
            sys.executable,
            str(MC_NATIVE / "build_android.py"),
            "--abi", "arm64-v8a",
            "--compress-libs",
            "--out", "mc_native-android-arm64.apk",
        ])

    if not args.skip_git:
        msg = args.message or f"Release {dt.datetime.now().strftime('%Y-%m-%d %H:%M')}"
        git_commit_and_push(msg)

    if not args.skip_r2:
        upload_to_r2(load_local_config(), args.skip_index, only_files=only_files)

    print("[ALL DONE]")


if __name__ == "__main__":
    main()
