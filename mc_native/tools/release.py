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
    has_arm64 = apk_arm64_bytes > 0
    file_count = "3 FILES" if has_arm64 else "2 FILES"
    arm64_noscript = ""
    arm64_js_item = ""
    if has_arm64:
        arm64_mb = f"{apk_arm64_bytes / 1048576:.2f} MB"
        arm64_noscript = f'        <li><a href="/mc_native-android-arm64.apk">Android 真机精简版 · mc_native-android-arm64.apk · {arm64_mb}</a></li>\n'
        arm64_js_item = (
            "    {key:'android',id:'android-lite',title:'Android 真机精简版',file:'mc_native-android-arm64.apk',size:'__ARM64_MB__',\n"
            "     desc:'仅含 arm64-v8a 并压缩封装，功能与完整版完全一致（含单人服务端与全部资源）。',href:'/mc_native-android-arm64.apk',btnId:'dl-apk-lite',btn:'下载精简 APK',\n"
            "     icon:'<svg viewBox=\"0 0 24 24\" fill=\"currentColor\"><path d=\"M17.6 9.5H6.4a.9.9 0 0 0-.9.9V17a1.5 1.5 0 0 0 1.5 1.5h.8V21a1.2 1.2 0 0 0 2.4 0v-2.5h3.6V21a1.2 1.2 0 0 0 2.4 0v-2.5h.8A1.5 1.5 0 0 0 18.5 17v-6.6a.9.9 0 0 0-.9-.9ZM3.6 9.5a1.2 1.2 0 0 0-1.2 1.2v4.8a1.2 1.2 0 0 0 2.4 0v-4.8a1.2 1.2 0 0 0-1.2-1.2Zm16.8 0a1.2 1.2 0 0 0-1.2 1.2v4.8a1.2 1.2 0 0 0 2.4 0v-4.8a1.2 1.2 0 0 0-1.2-1.2ZM15.4 4.2l1-1.6a.3.3 0 0 0-.5-.3l-1 1.7A6 6 0 0 0 12 3.4a6 6 0 0 0-2.9.6l-1-1.7a.3.3 0 0 0-.5.3l1 1.6A5 5 0 0 0 5.6 8.5h12.8a5 5 0 0 0-3-4.3ZM9.3 6.9a.7.7 0 1 1 0-1.4.7.7 0 0 1 0 1.4Zm5.4 0a.7.7 0 1 1 0-1.4.7.7 0 0 1 0 1.4Z\"/></svg>'},\n"
        ).replace("__ARM64_MB__", arm64_mb)
    full_apk_key = "null" if has_arm64 else "'android'"

    tpl = r'''<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Minecraft Native C++ 客户端下载</title>
<meta name="description" content="原生 C++17 / OpenGL 实现的 Minecraft Java 版客户端，支持 26.2 ~ 26.4，内嵌 Pumpkin 单人服务端。提供 Windows 与 Android 下载。">
<meta name="theme-color" content="#efeadf">
<style>
:root{
  --paper:#efeadf;
  --panel:#f8f5ee;
  --ink:#1d3a2a;
  --ink-2:#4b5f53;
  --ink-3:#7d8a80;
  --rule:#d3cbb9;
  --forest:#1f4a33;
  --forest-2:#2b5d42;
  --cream:#f4efe2;
  --grass:#5b9a3c;
  --clay:#b4602c;
  --serif:"Songti SC","Noto Serif SC","Source Han Serif SC","STSong","SimSun",Georgia,serif;
  --sans:-apple-system,BlinkMacSystemFont,"Segoe UI","PingFang SC","Microsoft YaHei","Noto Sans SC",sans-serif;
  --mono:ui-monospace,"SF Mono","Cascadia Code",Consolas,monospace;
  --ease:cubic-bezier(.2,.7,.2,1);
}
*{box-sizing:border-box}
html{-webkit-text-size-adjust:100%}
body{margin:0;background:var(--paper);color:var(--ink);font-family:var(--sans);-webkit-font-smoothing:antialiased;line-height:1.5}
.page{max-width:880px;margin:0 auto;padding:28px 24px 48px}

/* top bar */
.bar{display:flex;justify-content:space-between;align-items:center;gap:12px;padding-bottom:16px;border-bottom:1px solid var(--ink);font-family:var(--mono);font-size:12px;letter-spacing:.06em;text-transform:uppercase;color:var(--ink-2)}
.bar b{color:var(--ink);font-weight:600}
.bar .sq{display:inline-block;width:9px;height:9px;background:var(--grass);margin-right:9px}

/* hero */
.hero{display:grid;grid-template-columns:1fr auto;gap:32px;align-items:end;padding:56px 0 44px}
h1{margin:0;font-family:var(--serif);font-weight:800;font-size:clamp(40px,8.5vw,76px);line-height:1.02;letter-spacing:-.025em;color:var(--ink)}
h1 em{font-style:normal;color:var(--grass)}
.lead{margin:24px 0 0;max-width:32em;font-size:16px;line-height:1.75;color:var(--ink-2)}
.logo{width:clamp(84px,14vw,128px);height:auto;display:block}

/* spec strip */
.specs{display:grid;grid-template-columns:repeat(4,1fr);border-top:1px solid var(--rule);border-bottom:1px solid var(--rule);margin:0 0 56px}
.spec{padding:16px 18px 16px 0}
.spec+.spec{padding-left:18px;border-left:1px solid var(--rule)}
.spec dt{font-size:12px;letter-spacing:.12em;color:var(--ink-2);margin:0 0 6px}
.spec dd{margin:0;font-size:14.5px;font-weight:600;color:var(--ink)}

/* section label */
.label{display:flex;align-items:baseline;justify-content:space-between;margin:0 0 16px}
.label h2{margin:0;font-family:var(--serif);font-size:22px;font-weight:800;letter-spacing:-.01em}
.label span{font-family:var(--mono);font-size:12px;color:var(--ink-3);letter-spacing:.04em}

/* featured */
.feature{
  display:grid;grid-template-columns:1fr auto;gap:28px;align-items:center;
  background:var(--forest);color:var(--cream);padding:32px 34px;margin-bottom:40px;
  box-shadow:8px 8px 0 var(--grass);
  transition:transform .25s var(--ease),box-shadow .25s var(--ease);
}
.feature:hover{transform:translate(-2px,-2px);box-shadow:11px 11px 0 var(--grass)}
.kicker{display:inline-block;font-family:var(--mono);font-size:11px;font-weight:600;letter-spacing:.1em;text-transform:uppercase;background:var(--cream);color:var(--forest);padding:3px 8px;margin-bottom:14px}
.feature h3{margin:0 0 6px;font-family:var(--serif);font-size:28px;font-weight:800;letter-spacing:-.01em}
.feature .file{font-family:var(--mono);font-size:12.5px;color:#b9cfbf;margin:0 0 12px}
.feature .desc{margin:0;font-size:14px;line-height:1.7;color:#dbe6dc;max-width:34em;text-wrap:pretty}
.size{font-family:var(--mono);font-size:12px;color:#b9cfbf;text-align:center;margin-top:10px}

.btn{display:inline-flex;align-items:center;justify-content:center;gap:10px;text-decoration:none;font-weight:700;font-size:15px;padding:15px 26px;transition:background .2s,color .2s,transform .15s var(--ease)}
.btn svg{width:17px;height:17px;transition:transform .25s var(--ease)}
.btn:hover svg{transform:translateY(2px)}
.btn:active{transform:translateY(1px)}
.btn:focus-visible{outline:2px solid var(--clay);outline-offset:3px}
.btn.solid{background:var(--cream);color:var(--forest)}
.btn.solid:hover{background:#fff}
.btn.line{border:1.5px solid var(--ink);color:var(--ink);padding:12px 20px;font-size:14px}
.btn.line:hover{background:var(--ink);color:var(--cream)}
.cta{display:flex;flex-direction:column;align-items:stretch}

/* rows */
.rows{border-top:1px solid var(--ink)}
.row{display:grid;grid-template-columns:44px 1fr auto;gap:20px;align-items:center;padding:22px 0;border-bottom:1px solid var(--rule);transition:background .2s,padding .25s var(--ease)}
.row:hover{background:var(--panel);padding-left:12px;padding-right:12px}
.row .ico{width:44px;height:44px;display:grid;place-items:center;background:var(--ink);color:var(--cream)}
.row .ico svg{width:21px;height:21px}
.row h3{margin:0 0 3px;font-size:17px;font-weight:700}
.row .file{font-family:var(--mono);font-size:12px;color:var(--ink-3);margin:0 0 5px}
.row .file b{color:var(--ink-2);font-weight:500}
.row .desc{margin:0;font-size:13.5px;color:var(--ink-2)}

.match{display:none;font-family:var(--mono);font-size:10.5px;font-weight:600;letter-spacing:.08em;background:var(--clay);color:#fff;padding:2px 7px;margin-left:8px;vertical-align:2px;text-transform:uppercase}
.is-match .match{display:inline-block}

footer{margin-top:44px;padding-top:16px;border-top:1px solid var(--ink);display:flex;flex-wrap:wrap;justify-content:space-between;gap:8px 20px;font-size:12.5px;color:var(--ink-2)}
footer a{color:var(--ink);font-weight:600;text-decoration:none;border-bottom:1.5px solid var(--grass)}
footer a:hover{background:var(--grass);color:#fff}

.rise{opacity:0;transform:translateY(12px);animation:rise .7s var(--ease) forwards}
.d1{animation-delay:.05s}.d2{animation-delay:.15s}.d3{animation-delay:.25s}.d4{animation-delay:.35s}
@keyframes rise{to{opacity:1;transform:none}}
@media (prefers-reduced-motion:reduce){*{animation:none!important;transition:none!important}.rise{opacity:1;transform:none}}

@media (max-width:720px){
  .specs{grid-template-columns:1fr 1fr}
  .spec:nth-child(3){padding-left:0;border-left:0}
  .spec:nth-child(n+3){border-top:1px solid var(--rule)}
  .hero{grid-template-columns:1fr;padding:32px 0 28px;gap:20px}
  .logo{order:-1;width:72px}
  .feature{grid-template-columns:1fr;padding:24px 22px;box-shadow:6px 6px 0 var(--grass);margin-bottom:32px}
  .row{grid-template-columns:40px 1fr;gap:14px}
  .row .ico{width:40px;height:40px}
  .row .btn{grid-column:1/-1}
  .bar span:last-child{display:none}
}
</style>
</head>
<body>
<div class="page">
  <div class="bar rise"><span><i class="sq"></i><b>MC Native</b> / Download</span><span>Build <b>__BUILD_SHA__</b> · __BUILD_TIME__</span></div>

  <header class="hero rise d1">
    <div>
      <h1>Minecraft<br>Native <em>C++</em></h1>
      <p class="lead">用原生 C++ 重写的 Java 版客户端。<br>资源与单人服务端全部内置，下载即玩。</p>
    </div>
    <svg class="logo" viewBox="0 0 64 64" shape-rendering="crispEdges" aria-hidden="true">
      <polygon points="32,4 60,18 32,32 4,18" fill="#6fae47"/>
      <polygon points="4,18 32,32 32,60 4,46" fill="#8a5a33"/>
      <polygon points="60,18 32,32 32,60 60,46" fill="#6a4324"/>
      <polygon points="4,18 32,32 32,38 4,24" fill="#4f8d35"/>
      <polygon points="60,18 32,32 32,38 60,24" fill="#3f7a2a"/>
      <rect x="10" y="32" width="4" height="4" fill="#a6784a"/><rect x="20" y="42" width="4" height="4" fill="#6f4a2a"/>
      <rect x="44" y="38" width="4" height="4" fill="#553620"/><rect x="50" y="30" width="4" height="4" fill="#7d5535"/>
    </svg>
  </header>

  <dl class="specs rise d2">
    <div class="spec"><dt>版本</dt><dd>Java 版 26.2 ~ 26.4</dd></div>
    <div class="spec"><dt>渲染</dt><dd>C++17 / OpenGL</dd></div>
    <div class="spec"><dt>服务端</dt><dd>内嵌 Pumpkin</dd></div>
    <div class="spec"><dt>工具</dt><dd>寻路与自动化</dd></div>
  </dl>

  <div class="label rise d3"><h2>选择下载</h2><span>__FILE_COUNT__</span></div>

  <section aria-label="下载" class="rise d3" id="downloads">
    <noscript>
      <ul>
        <li><a href="/mc_native_standalone.exe">Windows 单文件版 · mc_native_standalone.exe · __EXE_MB__</a></li>
__ARM64_NOSCRIPT__        <li><a href="/mc_native-android.apk">Android 全架构版 · mc_native-android.apk · __APK_MB__</a></li>
      </ul>
    </noscript>
  </section>

  <footer class="rise d4">
    <span>源码 <a href="__GITHUB_URL__" id="link-source">github.com/zh591/minecraft-native-cpp</a></span>
    <span>由 Cloudflare R2 与边缘节点加速分发</span>
  </footer>
</div>
<script>
(function(){
  var ICON_DL='<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="square"><path d="M12 4v11m0 0-4.5-4.5M12 15l4.5-4.5M5 20h14"/></svg>';
  var ITEMS=[
    {key:'windows',id:'windows',title:'Windows 单文件版',file:'mc_native_standalone.exe',size:'__EXE_MB__',
     desc:'内含全部资源与单人服务端，下载后双击即玩。',href:'/mc_native_standalone.exe',btnId:'dl-exe',btn:'下载 EXE',
     icon:'<svg viewBox="0 0 24 24" fill="currentColor"><path d="M3 5.5 10.5 4.4v7.1H3zM11.5 4.3 21 3v8.5h-9.5zM3 12.5h7.5v7.1L3 18.5zM11.5 12.5H21V21l-9.5-1.3z"/></svg>'},
__ARM64_JS_ITEM__    {key:__FULL_APK_KEY__,id:'android-full',title:'Android 全架构版',file:'mc_native-android.apk',size:'__APK_MB__',
     desc:'含 arm64-v8a / x86_64（兼容模拟器）与全部资源，未压缩直载。',href:'/mc_native-android.apk',btnId:'dl-apk-full',btn:'下载 APK',
     icon:'<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round"><path d="M12 3 3 7.5l9 4.5 9-4.5z"/><path d="m3 12 9 4.5 9-4.5M3 16.5 12 21l9-4.5"/></svg>'}
  ];
  var ua=navigator.userAgent;
  var platform=/Android/i.test(ua)?'android':/Windows/i.test(ua)?'windows':null;
  /* 识别到的设备优先；其它设备默认推荐 Windows 版 */
  var main=ITEMS.filter(function(i){return i.key===(platform||'windows')})[0];
  var rest=ITEMS.filter(function(i){return i!==main});
  var kicker=platform?'适合你的设备':'推荐';
  var html=
    '<article class="feature" id="card-'+main.id+'"><div>'+
      '<span class="kicker">'+kicker+'</span>'+
      '<h3>'+main.title+'</h3><p class="file">'+main.file+'</p><p class="desc">'+main.desc+'</p></div>'+
      '<div class="cta"><a class="btn solid" id="'+main.btnId+'" href="'+main.href+'" download>'+ICON_DL+main.btn+'</a>'+
      '<div class="size">'+main.size+'</div></div></article>'+
    '<div class="rows">'+rest.map(function(i){
      return '<article class="row" id="card-'+i.id+'"><div class="ico">'+i.icon+'</div><div><h3>'+i.title+'</h3>'+
        '<p class="file"><b>'+i.file+'</b> · '+i.size+'</p><p class="desc">'+i.desc+'</p></div>'+
        '<a class="btn line" id="'+i.btnId+'" href="'+i.href+'" download>'+i.btn+'</a></article>';
    }).join('')+'</div>';
  document.getElementById('downloads').innerHTML=html;
})();
</script>
</body>
</html>
'''
    return (
        tpl.replace("__BUILD_SHA__", sha_esc)
        .replace("__BUILD_TIME__", time_esc)
        .replace("__FILE_COUNT__", file_count)
        .replace("__EXE_MB__", exe_mb)
        .replace("__APK_MB__", apk_mb)
        .replace("__ARM64_NOSCRIPT__", arm64_noscript)
        .replace("__ARM64_JS_ITEM__", arm64_js_item)
        .replace("__FULL_APK_KEY__", full_apk_key)
        .replace("__GITHUB_URL__", GITHUB_REPO_URL)
    )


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
