#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Pure-code Bilibili intro video for disk-janitor.

No video templates, no stock footage, no Vibe-style skills.
Every frame is drawn with Pillow; narration is generated with local SAPI voice
(Microsoft Huihui, zh-CN) via pyttsx3; background music is synthesized with math;
ffmpeg only encodes/muxes the result.

Usage:
    python video/make_video.py

Requirements:
    pip install pillow pyttsx3
    ffmpeg on PATH, or set FFMPEG environment variable
"""

from __future__ import annotations

import array
import math
import os
import shutil
import subprocess
import sys
import time
import wave
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent
OUT = ROOT / "out"
OUT.mkdir(parents=True, exist_ok=True)

W, H, FPS = 1920, 1080, 30
TOTAL = 78.0
SR = 22050

BG = (247, 249, 252)
GRID = (236, 240, 246)
INK = (27, 36, 51)
MUTED = (107, 114, 128)
BLUE = (37, 99, 235)
RED = (239, 68, 68)
GREEN = (16, 185, 129)
PANEL = (17, 24, 39)
LIGHT = (233, 240, 250)
BORDER = (214, 222, 234)
WHITE = (255, 255, 255)
SOFT_BLUE = (219, 234, 254)

# ---------------------------------------------------------------- fonts
FONTS_DIR = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts"


def pick_font(names: list[str], fallback: str) -> str:
    for name in names:
        p = FONTS_DIR / name
        if p.exists():
            return str(p)
    return fallback


REG = pick_font(["msyh.ttc", "simhei.ttf"], "DejaVuSans.ttf")
BOLD = pick_font(["msyhbd.ttc", "simhei.ttf"], "DejaVuSans-Bold.ttf")
MONO = pick_font(["consola.ttf"], "DejaVuSansMono.ttf")
_FONT_CACHE: dict[tuple[str, int], ImageFont.FreeTypeFont] = {}


def font(kind: str, size: int) -> ImageFont.FreeTypeFont:
    key = (kind, size)
    if key not in _FONT_CACHE:
        path = {"reg": REG, "bold": BOLD, "mono": MONO}[kind]
        _FONT_CACHE[key] = ImageFont.truetype(path, size)
    return _FONT_CACHE[key]


def txt(d: ImageDraw.ImageDraw, xy, text, size=32, color=INK,
        kind="reg", anchor="la", spacing=8):
    d.text(xy, text, font=font(kind, size), fill=color, anchor=anchor, spacing=spacing)


# ---------------------------------------------------------------- scenes
SCENES = [
    {"start": 0.0,  "end": 6.0,  "narration": "C 盘又红了？我看了网上许许多多 C 盘清理教程。"},
    {"start": 6.0,  "end": 16.0, "narration": "综合之后，真正该清的就这几类：临时文件、错误报告、浏览器和显卡缓存、更新缓存和回收站。"},
    {"start": 16.0, "end": 23.0, "narration": "但手动清有三个坑：怕误删、文件被占用删不掉、每次还得重新找路径。"},
    {"start": 23.0, "end": 33.0, "narration": "所以我写了 disk-janitor，一个给 AI Agent 用的清理技能。白名单、默认干跑、排除表、报告，全都有。"},
    {"start": 33.0, "end": 44.0, "narration": "安全模型三条铁律：第一，只删白名单目录；第二，不写 -Apply 就一个文件都不删；第三，每次都留 JSON 报告。"},
    {"start": 44.0, "end": 56.0, "narration": "先看干跑报告，估算能释放八个多 G；确认没问题，再加 -Apply 真正清理。被占用的文件自动跳过。"},
    {"start": 56.0, "end": 69.0, "narration": "如果你还知道能清的目录，欢迎提建议，一起改进。也可以让 AI Agent 自己探索：系统自带的存储感知、磁盘清理和 DISM，能不能用？"},
    {"start": 69.0, "end": 78.0, "narration": "开源 MIT，仓库地址在屏幕上。欢迎 Star 和三连，我们下期见。"},
]


def clamp(x, lo=0.0, hi=1.0):
    return max(lo, min(hi, x))


def ease(x):
    x = clamp(x)
    return x * x * (3 - 2 * x)


def appear(local, delay=0.0, dur=0.5):
    return ease((local - delay) / dur)


def base_canvas(t: float):
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    for x in range(0, W, 80):
        d.line([(x, 0), (x, H)], fill=GRID, width=1)
    for y in range(0, H, 80):
        d.line([(0, y), (W, y)], fill=GRID, width=1)
    d.rounded_rectangle((70, 48, 82, 112), radius=6, fill=BLUE)
    txt(d, (104, 52), "disk-janitor", 30, INK, "bold")
    txt(d, (104, 92), "C DRIVE CLEANER FOR AI AGENTS", 14, MUTED, "mono")
    return img, d


def draw_progress(d, t):
    p = clamp(t / TOTAL)
    d.rounded_rectangle((70, H - 52, W - 70, H - 46), radius=3, fill=BORDER)
    d.rounded_rectangle((70, H - 52, 70 + int((W - 140) * p), H - 46), radius=3, fill=BLUE)
    txt(d, (W - 70, H - 88), "%02d / %02d s" % (int(t), int(TOTAL)), 16, MUTED,
        "mono", anchor="ra")


def draw_ring(d, cx, cy, r, frac, label, color=RED):
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=BORDER, width=28)
    d.arc((cx - r, cy - r, cx + r, cy + r), start=-90,
          end=-90 + 360 * clamp(frac), fill=color, width=28)
    txt(d, (cx, cy - 36), label, 74, INK, "bold", anchor="mm")
    txt(d, (cx, cy + 46), "%d%%" % int(clamp(frac) * 100), 28, color, "bold", anchor="mm")


def scene_hook(d, local):
    frac = ease(local / 3.4) * 0.86
    txt(d, (110, 250), "C 盘又红了？", 116, RED, "bold")
    txt(d, (114, 410), "我看了网上许许多多 C 盘清理教程", 44, INK, "reg")
    txt(d, (114, 480), "到底哪些文件夹，才是真的可以清？", 36, MUTED, "reg")
    draw_ring(d, 1470, 500, 190, frac, "C:")


CLEAN_LIST = [
    ("临时文件", "%TEMP% / Windows Temp / Prefetch"),
    ("崩溃转储与错误报告", "CrashDumps / WER"),
    ("浏览器与显卡缓存", "Edge / Chrome / NVIDIA"),
    ("更新缓存与回收站", "SoftwareDistribution / Recycle Bin"),
    ("缩略图与图标缓存", "thumbcache / iconcache"),
]


def scene_list(d, local):
    txt(d, (110, 130), "综合一下，真正该清的就这几类", 62, INK, "bold")
    txt(d, (114, 212), "我看了网上许多 C 盘清理教程，最终找到应该清理的是这几个文件夹", 30, MUTED)
    for i, (name, detail) in enumerate(CLEAN_LIST):
        a = appear(local, 0.35 + i * 0.5)
        if a <= 0:
            continue
        y = 290 + i * 112
        x = 116 - int((1 - a) * 40)
        d.rounded_rectangle((100, y - 12, 1500, y + 82), radius=18,
                            fill=WHITE, outline=BORDER, width=2)
        d.ellipse((124, y + 8, 164, y + 48), fill=SOFT_BLUE)
        txt(d, (144, y + 28), str(i + 1), 24, BLUE, "bold", anchor="mm")
        txt(d, (192, y + 4), name, 38, INK, "bold")
        txt(d, (700, y + 14), detail, 25, MUTED, "mono")
    d.rounded_rectangle((100, 872, 1160, 940), radius=16, fill=(254, 235, 235))
    txt(d, (128, 886), "桌面 / 文档 / 下载 / 系统目录：一律不碰", 30, RED, "bold")


PITFALLS = [
    ("01", "误删系统文件", "清理一时爽，开机火葬场"),
    ("02", "文件被占用", "删一半提示正在使用"),
    ("03", "每次重新找路径", "教程看完还是不敢动手"),
]


def scene_pitfalls(d, local):
    txt(d, (110, 150), "但手动清，有三个坑", 66, INK, "bold")
    for i, (num, title, sub) in enumerate(PITFALLS):
        a = appear(local, 0.3 + i * 0.7)
        if a <= 0:
            continue
        x = 110 + i * 585
        y = 330 - int((1 - a) * 30)
        d.rounded_rectangle((x, y, x + 545, y + 370), radius=26,
                            fill=WHITE, outline=BORDER, width=2)
        d.rounded_rectangle((x + 36, y + 36, x + 130, y + 108), radius=16, fill=SOFT_BLUE)
        txt(d, (x + 83, y + 72), num, 34, BLUE, "bold", anchor="mm")
        txt(d, (x + 36, y + 150), title, 40, INK, "bold")
        txt(d, (x + 36, y + 226), sub, 26, MUTED)
    txt(d, (110, 810), "所以：把“删什么”写死在白名单里，而不是靠记忆", 34, BLUE, "bold")


def scene_reveal(d, local):
    a = appear(local, 0.1)
    txt(d, (W // 2, 300 - int((1 - a) * 30)), "disk-janitor", 108, BLUE, "bold", anchor="mm")
    txt(d, (W // 2, 420), "一个给 AI Agent 用的 C 盘清理技能", 44, INK, "reg", anchor="mm")
    chips = ["白名单", "默认干跑", "排除表", "JSON 报告"]
    for i, c in enumerate(chips):
        b = appear(local, 0.9 + i * 0.35)
        if b <= 0:
            continue
        x = 300 + i * 350
        y = 560 - int((1 - b) * 24)
        d.rounded_rectangle((x, y, x + 300, y + 116), radius=22, fill=WHITE,
                            outline=BLUE, width=3)
        txt(d, (x + 150, y + 58), c, 34, BLUE, "bold", anchor="mm")
    txt(d, (W // 2, 790), "开源 · MIT · 任何能跑 PowerShell 的 Agent 都能用", 30, MUTED,
        "reg", anchor="mm")


RULES = [
    ("01", "只删白名单目录", "路径必须落在允许的根目录下，其他一律跳过"),
    ("02", "不写 -Apply 就不删", "默认干跑，统计给你看，一个文件都不动"),
    ("03", "每次都有 JSON 报告", "释放量、命中项、残留清单、错误全部留痕"),
]


def scene_rules(d, local):
    txt(d, (110, 140), "安全模型：三条铁律", 66, INK, "bold")
    for i, (num, title, sub) in enumerate(RULES):
        a = appear(local, 0.25 + i * 1.1)
        if a <= 0:
            continue
        y = 270 + i * 180 - int((1 - a) * 24)
        d.rounded_rectangle((110, y, 1800, y + 148), radius=22, fill=WHITE,
                            outline=BORDER, width=2)
        d.ellipse((146, y + 30, 226, y + 110), fill=BLUE)
        txt(d, (186, y + 70), num, 32, WHITE, "bold", anchor="mm")
        txt(d, (262, y + 24), title, 40, INK, "bold")
        txt(d, (262, y + 88), sub, 28, MUTED)
    txt(d, (110, 870), "被占用文件自动跳过 · 大体积残留只报告、不删除", 30, GREEN, "bold")


TERM_LINES = [
    "$ disk-janitor",
    "[DRYRUN] UserTemp       8135 files  4.88 GB",
    "[DRYRUN] NVIDIA OTA      478 files  3.14 GB",
    "[DRYRUN] estimated total: 8.1 GB (nothing deleted)",
    "",
    "$ disk-janitor -Apply",
    "[APPLY]  cleaned 11 targets, skipped locked files",
    "[APPLY]  C: free 119.6 GB -> 127.7 GB",
    "[OK]     report.json written",
]


def term_color(line):
    if line.startswith("$"):
        return GREEN
    if line.startswith("[DRYRUN]"):
        return LIGHT
    if line.startswith("[APPLY]"):
        return (96, 165, 250)
    if line.startswith("[OK]"):
        return GREEN
    return LIGHT


def scene_terminal(d, local):
    txt(d, (110, 110), "先看报告，再动手", 58, INK, "bold")
    d.rounded_rectangle((110, 200, 1810, 900), radius=26, fill=PANEL)
    for i, c in enumerate([(255, 95, 86), (255, 189, 46), (39, 201, 63)]):
        d.ellipse((150 + i * 42, 236, 174 + i * 42, 260), fill=c)
    txt(d, (1700, 248), "disk-janitor - PowerShell", 20, (148, 163, 184), "mono", anchor="ra")
    for i, line in enumerate(TERM_LINES):
        start = 0.8 + i * 0.72
        n = int(clamp((local - start) / 0.42) * len(line))
        if n > 0 and line:
            txt(d, (160, 310 + i * 60), line[:n], 30, term_color(line), "mono")
        if local >= start and local < start + 1.6 and line:
            cx = 160 + len(line[:n]) * 18
            d.rectangle((cx, 316 + i * 60, cx + 14, 344 + i * 60), fill=GREEN)
    if local > 7.4:
        a = appear(local, 7.4, 0.6)
        txt(d, (160, 850 - int((1 - a) * 12)), "+8.1 GB", 44, GREEN, "bold")


def bullet_card(d, x, y, w, title, items, accent):
    d.rounded_rectangle((x, y, x + w, y + 470), radius=24, fill=WHITE,
                        outline=BORDER, width=2)
    d.rounded_rectangle((x, y, x + w, y + 78), radius=24, fill=accent)
    d.rectangle((x, y + 50, x + w, y + 78), fill=accent)
    txt(d, (x + 32, y + 20), title, 34, WHITE, "bold")
    for i, item in enumerate(items):
        yy = y + 118 + i * 96
        d.ellipse((x + 34, yy + 10, x + 54, yy + 30), fill=accent)
        txt(d, (x + 76, yy), item, 28, INK, "reg")


def scene_explore(d, local):
    txt(d, (110, 100), "还能让 Agent 自己继续探索", 60, INK, "bold")
    bullet_card(d, 110, 190, 830, "让 AI Agent 去查", [
        "哪些目录是安全的临时目录",
        "哪些是软件卸载残留",
        "先干跑验证，再决定加不加",
    ], BLUE)
    bullet_card(d, 980, 190, 830, "系统自带也能清", [
        "存储感知 (Storage Sense)",
        "磁盘清理 cleanmgr",
        "DISM 组件清理",
    ], GREEN)
    a = appear(local, 1.4)
    if a > 0:
        y = 720 - int((1 - a) * 16)
        txt(d, (110, y), "大家如果知道还可以清理其他文件夹，欢迎提出建议，继续改进。", 30, MUTED)
        txt(d, (110, y + 48), "也可以让自己的 AI Agent 去探索：哪些文件夹可以删？系统自带的清理方法能不能用？", 28, MUTED)


def scene_cta(d, local):
    txt(d, (W // 2, 200), "有新的可清理目录？", 78, INK, "bold", anchor="mm")
    txt(d, (W // 2, 320), "欢迎提 Issue / PR，一起继续改进", 44, BLUE, "bold", anchor="mm")
    d.rounded_rectangle((390, 430, 1530, 550), radius=22, fill=PANEL)
    txt(d, (W // 2, 490), "github.com/mxa-123/disk-janitor", 44, WHITE, "mono", anchor="mm")
    txt(d, (W // 2, 640), "开源 MIT · 白名单清理 · 默认干跑", 34, MUTED, "reg", anchor="mm")
    a = appear(local, 1.5)
    if a > 0:
        txt(d, (W // 2, 740), "觉得有用，点个 Star ★ 和三连", 40, RED, "bold", anchor="mm")


def render_frame(t: float) -> Image.Image:
    img, d = base_canvas(t)
    if t < 6:
        scene_hook(d, t)
    elif t < 16:
        scene_list(d, t - 6)
    elif t < 23:
        scene_pitfalls(d, t - 16)
    elif t < 33:
        scene_reveal(d, t - 23)
    elif t < 44:
        scene_rules(d, t - 33)
    elif t < 56:
        scene_terminal(d, t - 44)
    elif t < 69:
        scene_explore(d, t - 56)
    else:
        scene_cta(d, t - 69)
    draw_progress(d, t)
    return img


# ---------------------------------------------------------------- narration
SAPI_SNIPPET = """
import pyttsx3, sys
e = pyttsx3.init()
voices = [v for v in e.getProperty('voices') if 'ZH-CN' in v.id or 'zh-CN' in str(v.languages)]
if not voices:
    raise SystemExit('no Chinese voice installed')
e.setProperty('voice', voices[0].id)
e.setProperty('rate', 205)
e.setProperty('volume', 1.0)
e.save_to_file(sys.argv[1], sys.argv[2])
e.runAndWait()
"""


def baidu_tts(text: str, path: Path) -> bool:
    """Natural-sounding online Chinese voice. Returns False on any failure."""
    import urllib.parse
    import urllib.request
    url = (
        "https://fanyi.baidu.com/gettts?lan=zh&text="
        + urllib.parse.quote(text) + "&spd=7&source=web"
    )
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
        with urllib.request.urlopen(req, timeout=30) as response:
            data = response.read()
        if len(data) < 1000:
            return False
        mp3 = path.with_suffix(".mp3")
        mp3.write_bytes(data)
        result = subprocess.run(
            [find_ffmpeg(), "-y", "-hide_banner", "-loglevel", "error",
             "-i", str(mp3), "-ar", str(SR), "-ac", "1",
             "-c:a", "pcm_s16le", str(path)],
            capture_output=True,
        )
        mp3.unlink(missing_ok=True)
        return result.returncode == 0 and path.exists() and path.stat().st_size > 1000
    except Exception:
        return False


def build_narration():
    """Baidu voice first, local SAPI as fallback. One process per SAPI line."""
    wavs = []
    for i, scene in enumerate(SCENES):
        path = OUT / ("narration_%02d.wav" % i)
        if path.exists() and path.stat().st_size > 1000:
            print("  narration %d/%d cached: %s" % (i + 1, len(SCENES), path.name), flush=True)
            wavs.append(path)
            continue
        ok = baidu_tts(scene["narration"], path)
        backend = "baidu"
        if not ok:
            result = subprocess.run(
                [sys.executable, "-c", SAPI_SNIPPET, scene["narration"], str(path)],
                capture_output=True, text=True, timeout=120,
            )
            ok = result.returncode == 0 and path.exists() and path.stat().st_size > 1000
            backend = "sapi"
        if not ok:
            print("WARN narration %d failed" % (i + 1))
            wavs.append(None)
            continue
        wavs.append(path)
        print("  narration %d/%d [%s] -> %s" % (i + 1, len(SCENES), backend, path.name), flush=True)
        time.sleep(0.3)
    return wavs


def read_wav(path: Path):
    with wave.open(str(path), "rb") as w:
        if w.getframerate() != SR or w.getnchannels() != 1 or w.getsampwidth() != 2:
            raise ValueError("unexpected wav format: " + str(path))
        return array.array("h", w.readframes(w.getnframes()))


def compose_audio(wavs):
    n = int(TOTAL * SR)
    master = array.array("h", [0]) * n

    # synthesized soft background pad
    chords = [
        (261.63, 329.63, 392.00),
        (220.00, 261.63, 329.63),
        (174.61, 220.00, 261.63),
        (196.00, 246.94, 293.66),
    ]
    for i in range(n):
        t = i / SR
        chord = chords[int(t / 4) % 4]
        v = sum(math.sin(2 * math.pi * f * t) for f in chord) / 3.0
        pulse = 0.65 + 0.35 * math.sin(2 * math.pi * 0.5 * t)
        master[i] = int(v * pulse * 0.075 * 32767)

    # place narration at each scene start
    for i, path in enumerate(wavs):
        if path is None or not path.exists():
            continue
        data = read_wav(path)
        start = int((SCENES[i]["start"] + 0.25) * SR)
        for j, sample in enumerate(data):
            k = start + j
            if k >= n:
                break
            mixed = master[k] + sample
            master[k] = max(-32768, min(32767, mixed))

    fade = int(SR * 0.8)
    for i in range(fade):
        master[i] = int(master[i] * i / fade)
        master[n - 1 - i] = int(master[n - 1 - i] * i / fade)

    out = OUT / "soundtrack.wav"
    with wave.open(str(out), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(master.tobytes())
    print("  soundtrack ->", out)
    return out


# ---------------------------------------------------------------- encode
def find_ffmpeg():
    env = os.environ.get("FFMPEG")
    if env and Path(env).exists():
        return env
    local = Path("C:/Program Files (x86)/FormatFactory/ffmpeg.exe")
    if local.exists():
        return str(local)
    found = shutil.which("ffmpeg")
    if found:
        return found
    raise RuntimeError("ffmpeg not found")


def encode(soundtrack):
    ffmpeg = find_ffmpeg()
    mp4 = OUT / "disk-janitor-bilibili.mp4"
    log = (OUT / "ffmpeg.log").open("wb")
    cmd = [
        ffmpeg, "-y",
        "-f", "rawvideo", "-pix_fmt", "rgb24",
        "-s", "%dx%d" % (W, H), "-r", str(FPS), "-i", "-",
        "-i", str(soundtrack),
        "-c:v", "libx264", "-preset", "veryfast", "-crf", "23",
        "-pix_fmt", "yuv420p",
        "-c:a", "aac", "-b:a", "128k",
        "-shortest", "-movflags", "+faststart",
        str(mp4),
    ]
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=log, stderr=log)
    total_frames = int(TOTAL * FPS)
    for i in range(total_frames):
        proc.stdin.write(render_frame(i / FPS).tobytes())
        if i % 450 == 0:
            print("  frame %d/%d" % (i, total_frames), flush=True)
    proc.stdin.close()
    code = proc.wait()
    log.close()
    if code != 0:
        print((OUT / "ffmpeg.log").read_text(errors="ignore")[-2000:])
        raise RuntimeError("ffmpeg failed")
    print("  video ->", mp4, "(%.1f MB)" % (mp4.stat().st_size / 1024 / 1024))
    return mp4


def make_cover():
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    for x in range(0, W, 80):
        d.line([(x, 0), (x, H)], fill=GRID, width=1)
    for y in range(0, H, 80):
        d.line([(0, y), (W, y)], fill=GRID, width=1)
    d.rounded_rectangle((110, 150, 132, 214), radius=10, fill=BLUE)
    txt(d, (164, 158), "disk-janitor", 54, INK, "bold")
    txt(d, (110, 330), "C 盘又红了？", 150, RED, "bold")
    txt(d, (116, 540), "给 AI Agent 的 C 盘清理技能", 68, INK, "bold")
    txt(d, (116, 650), "白名单 · 默认干跑 · 排除表 · JSON 报告", 42, MUTED)
    d.rounded_rectangle((110, 790, 1420, 900), radius=22, fill=PANEL)
    txt(d, (150, 818), "github.com/mxa-123/disk-janitor", 46, WHITE, "mono")
    draw_ring(d, 1640, 590, 210, 0.86, "C:")
    path = OUT / "cover.png"
    img.save(path)
    print("  cover ->", path)
    return path


def main():
    print("Generating narration ...")
    wavs = build_narration()
    print("Composing soundtrack ...")
    soundtrack = compose_audio(wavs)
    print("Rendering frames ...")
    encode(soundtrack)
    print("Drawing cover ...")
    make_cover()
    print("Done.")


if __name__ == "__main__":
    main()
