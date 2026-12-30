#!/usr/bin/env python3
"""
ZonaFilme PS4 — Asset, param.sfo & pkg.gp4 Generator
Generates:
  - pkg/sce_sys/icon0.png  (512x512 PNG)
  - pkg/sce_sys/pic0.png   (1920x1080 PNG)
  - pkg/sce_sys/param.sfo  (PS4 Binary SFO for ZNFL00001)
  - pkg/pkg.gp4            (OpenOrbis GP4 manifest)
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import urllib.request
from datetime import datetime, timezone
from pathlib import Path

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    print("ERROR: Pillow is required. Install with: pip install Pillow", file=sys.stderr)
    sys.exit(1)

ROOT = Path(__file__).resolve().parent.parent
PKG_DIR = ROOT / "pkg"
SCE_SYS_DIR = PKG_DIR / "sce_sys"
ASSETS_DIR = PKG_DIR / "assets"

APP_TITLE = "ZonaFilme PS4"
TITLE_ID = "ZNFL00001"
CONTENT_ID = "IV0000-ZNFL00001_00-ZONAFILMEPS4HBRW"
APP_VER = "01.01"
SYSTEM_VER = 1020  # 0x000003fc — proven SilTV PS4 value

BG_COLOR = (10, 10, 13)       # #0A0A0D
CARD_COLOR = (22, 22, 28)     # #16161C
RED_ACCENT = (229, 9, 20)     # #E50914
GOLD_ACCENT = (245, 197, 24)  # #F5C518
TEXT_WHITE = (245, 245, 247)  # #F5F5F7
TEXT_MUTED = (161, 161, 170)  # #A1A1AA


def find_system_font(bold: bool = False) -> Path | None:
    candidates = []
    if bold:
        candidates = [
            ASSETS_DIR / "font_bold.ttf",
            ROOT / "assets" / "font_bold.ttf",
            Path("C:/Windows/Fonts/segoeuib.ttf"),
            Path("C:/Windows/Fonts/arialbd.ttf"),
            Path("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"),
            Path("/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"),
            Path("/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"),
        ]
    else:
        candidates = [
            ASSETS_DIR / "font.ttf",
            ROOT / "assets" / "font.ttf",
            Path("C:/Windows/Fonts/segoeui.ttf"),
            Path("C:/Windows/Fonts/arial.ttf"),
            Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"),
            Path("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"),
            Path("/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"),
        ]
    for path in candidates:
        if path.is_file():
            return path
    return None


def load_font(size: int, bold: bool = False):
    font_path = find_system_font(bold=bold)
    if font_path:
        try:
            return ImageFont.truetype(str(font_path), size)
        except Exception:
            pass
    return ImageFont.load_default()


def ensure_runtime_assets():
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    fallback_assets_dir = Path("D:/ps4/ps4/assets")
    # Copy fonts with full Romanian diacritics support into pkg/assets/ if missing
    for fname, is_bold in [("font.ttf", False), ("font_bold.ttf", True)]:
        dst = ASSETS_DIR / fname
        if not dst.is_file():
            fb = fallback_assets_dir / fname
            if fb.is_file():
                shutil.copy2(fb, dst)
                print(f"[assets] Copied {fb} -> {dst}")
                continue
            src = find_system_font(bold=is_bold)
            if src and src != dst:
                shutil.copy2(src, dst)
                print(f"[assets] Copied {src} -> {dst}")
            else:
                print(f"[warn] Missing {dst}. Place a TTF font with Romanian diacritics there.")

    cacert = ASSETS_DIR / "cacert.pem"
    root_cacert = ROOT / "assets" / "cacert.pem"
    fb_cacert = fallback_assets_dir / "cacert.pem"
    if not cacert.is_file():
        if root_cacert.is_file():
            shutil.copy2(root_cacert, cacert)
            print(f"[assets] Copied {root_cacert} -> {cacert}")
        elif fb_cacert.is_file():
            shutil.copy2(fb_cacert, cacert)
            print(f"[assets] Copied {fb_cacert} -> {cacert}")
        else:
            try:
                print("[assets] Downloading Mozilla CA bundle -> pkg/assets/cacert.pem ...")
                urllib.request.urlretrieve("https://curl.se/ca/cacert.pem", str(cacert))
                print("[assets] Downloaded cacert.pem successfully.")
            except Exception as exc:
                print(f"[warn] Could not download cacert.pem automatically: {exc}")


def generate_icon0(out_path: Path):
    w, h = 512, 512
    img = Image.new("RGB", (w, h), BG_COLOR)
    draw = ImageDraw.Draw(img)

    # Subtle radial-like red spotlight bands at top
    for i in range(180):
        alpha = max(0.0, 1.0 - i / 180.0)
        r = int(BG_COLOR[0] + (58 - BG_COLOR[0]) * alpha * 0.75)
        g = int(BG_COLOR[1] + (8 - BG_COLOR[1]) * alpha * 0.5)
        b = int(BG_COLOR[2] + (14 - BG_COLOR[2]) * alpha * 0.5)
        draw.line([(0, i), (w, i)], fill=(r, g, b))

    # Red play emblem container
    box_x0, box_y0, box_x1, box_y1 = 166, 98, 346, 258
    draw.rounded_rectangle([box_x0, box_y0, box_x1, box_y1], radius=28, fill=RED_ACCENT)

    # Crisp white play triangle
    tri = [(232, 138), (232, 218), (300, 178)]
    draw.polygon(tri, fill=TEXT_WHITE)

    # Brand wordmark: ZONA (Red) + FILME (White)
    font_brand = load_font(62, bold=True)
    font_sub = load_font(24, bold=False)

    z_bbox = draw.textbbox((0, 0), "ZONA", font=font_brand)
    f_bbox = draw.textbbox((0, 0), "FILME", font=font_brand)
    z_w = z_bbox[2] - z_bbox[0]
    f_w = f_bbox[2] - f_bbox[0]
    total_w = z_w + f_w + 4
    start_x = (w - total_w) // 2
    draw.text((start_x, 294), "ZONA", font=font_brand, fill=RED_ACCENT)
    draw.text((start_x + z_w + 4, 294), "FILME", font=font_brand, fill=TEXT_WHITE)

    # Subtitle line
    sub_text = "FILME & SERIALE  •  PS4"
    s_bbox = draw.textbbox((0, 0), sub_text, font=font_sub)
    s_w = s_bbox[2] - s_bbox[0]
    draw.text(((w - s_w) // 2, 382), sub_text, font=font_sub, fill=TEXT_MUTED)

    # Bottom red accent line
    draw.rectangle([156, 434, 356, 440], fill=RED_ACCENT)

    img.save(out_path, "PNG")
    print(f"[assets] Generated {out_path} (512x512)")


def generate_pic0(out_path: Path):
    w, h = 1920, 1080
    img = Image.new("RGB", (w, h), BG_COLOR)
    draw = ImageDraw.Draw(img)

    # Cinematic subtle dark-red vertical atmosphere gradient
    for y in range(h):
        t = y / float(h - 1)
        boost = max(0.0, 1.0 - abs(t - 0.35) * 2.2)
        r = int(BG_COLOR[0] + 42 * boost)
        g = int(BG_COLOR[1] + 4 * boost)
        b = int(BG_COLOR[2] + 8 * boost)
        draw.line([(0, y), (w, y)], fill=(r, g, b))

    # Subtle framing hairlines at 48px safe area
    draw.rectangle([48, 48, w - 48, h - 48], outline=(38, 38, 48), width=2)

    # Center Play Badge
    cx, cy = w // 2, 390
    draw.rounded_rectangle([cx - 90, cy - 72, cx + 90, cy + 72], radius=26, fill=RED_ACCENT)
    draw.polygon([(cx - 26, cy - 38), (cx - 26, cy + 38), (cx + 42, cy)], fill=TEXT_WHITE)

    # Large ZonaFilme Wordmark
    font_hero = load_font(124, bold=True)
    font_tag = load_font(34, bold=False)
    font_meta = load_font(24, bold=False)

    z_box = draw.textbbox((0, 0), "ZONA", font=font_hero)
    f_box = draw.textbbox((0, 0), "FILME", font=font_hero)
    zw = z_box[2] - z_box[0]
    fw = f_box[2] - f_box[0]
    sx = (w - (zw + fw + 8)) // 2
    draw.text((sx, 500), "ZONA", font=font_hero, fill=RED_ACCENT)
    draw.text((sx + zw + 8, 500), "FILME", font=font_hero, fill=TEXT_WHITE)

    tagline = "Filme și seriale online subtitrate în română  •  1080p PlayStation 4"
    t_box = draw.textbbox((0, 0), tagline, font=font_tag)
    draw.text(((w - (t_box[2] - t_box[0])) // 2, 662), tagline, font=font_tag, fill=TEXT_MUTED)

    meta = "zonafilme.com   •   TITLE_ID: ZNFL00001   •   v1.0.0"
    m_box = draw.textbbox((0, 0), meta, font=font_meta)
    draw.text(((w - (m_box[2] - m_box[0])) // 2, 960), meta, font=font_meta, fill=(118, 118, 130))

    img.save(out_path, "PNG")
    print(f"[assets] Generated {out_path} (1920x1080)")


def build_param_sfo_python(out_path: Path):
    """Writes a standard PlayStation 4 binary param.sfo (PSF v1.1) matching proven SilTV PS4."""
    # Entries: (key, fmt, value, max_len_for_utf8)
    # fmt: 0x0204 = UTF-8 null-terminated, 0x0404 = uint32
    entries = [
        ("APP_TYPE",           0x0404, 1, 4),
        ("APP_VER",            0x0204, APP_VER, 8),
        ("ATTRIBUTE",          0x0404, 0, 4),
        ("CATEGORY",           0x0204, "gde", 4),
        ("CONTENT_ID",         0x0204, CONTENT_ID, 48),
        ("DOWNLOAD_DATA_SIZE", 0x0404, 0, 4),
        ("FORMAT",             0x0204, "obs", 4),
        ("PARENTAL_LEVEL",     0x0404, 1, 4),
        ("SYSTEM_VER",         0x0404, SYSTEM_VER, 4),
        ("TITLE",              0x0204, APP_TITLE, 128),
        ("TITLE_ID",           0x0204, TITLE_ID, 12),
        ("VERSION",            0x0204, APP_VER, 8),
    ]
    entries.sort(key=lambda e: e[0])

    key_table = bytearray()
    data_table = bytearray()
    index_entries = []

    for key, fmt, val, max_len in entries:
        key_offset = len(key_table)
        key_table.extend(key.encode("ascii") + b"\x00")

        # Align data offset to 4 bytes
        while len(data_table) % 4 != 0:
            data_table.append(0)
        data_offset = len(data_table)

        if fmt == 0x0404:
            raw = struct.pack("<I", int(val))
            data_len = 4
            data_max = 4
            data_table.extend(raw)
        else:
            raw = str(val).encode("utf-8")[: max_len - 1] + b"\x00"
            data_len = len(raw)
            data_max = max_len
            data_table.extend(raw)
            data_table.extend(b"\x00" * (data_max - data_len))

        index_entries.append((key_offset, fmt, data_len, data_max, data_offset))

    # Align key table to 4 bytes
    while len(key_table) % 4 != 0:
        key_table.append(0)

    header_size = 20
    index_size = 16 * len(index_entries)
    key_table_offset = header_size + index_size
    data_table_offset = key_table_offset + len(key_table)

    buf = bytearray()
    buf.extend(b"\x00PSF")
    buf.extend(struct.pack("<IIII", 0x00000101, key_table_offset, data_table_offset, len(index_entries)))
    for key_off, fmt, dlen, dmax, doff in index_entries:
        buf.extend(struct.pack("<HHIII", key_off, fmt, dlen, dmax, doff))
    buf.extend(key_table)
    buf.extend(data_table)

    out_path.write_bytes(bytes(buf))
    print(f"[assets] Generated {out_path} via Python fallback (TITLE_ID={TITLE_ID}, CONTENT_ID={CONTENT_ID})")


def generate_param_sfo(out_path: Path, pkgtool: str = ""):
    if pkgtool and os.path.exists(pkgtool):
        try:
            subprocess.run([pkgtool, "sfo_new", str(out_path)], check=True)
            kv_str = [
                ("APP_VER", APP_VER, "8"),
                ("CATEGORY", "gde", "4"),
                ("CONTENT_ID", CONTENT_ID, "48"),
                ("FORMAT", "obs", "4"),
                ("TITLE", APP_TITLE, "128"),
                ("TITLE_ID", TITLE_ID, "12"),
                ("VERSION", APP_VER, "8"),
            ]
            for k, v, max_sz in kv_str:
                subprocess.run(
                    [pkgtool, "sfo_setentry", str(out_path), k, "--type", "Utf8", "--maxsize", max_sz, "--value", v],
                    check=True,
                )
            kv_int = [
                ("APP_TYPE", "1"),
                ("ATTRIBUTE", "0"),
                ("DOWNLOAD_DATA_SIZE", "0"),
                ("PARENTAL_LEVEL", "1"),
                ("SYSTEM_VER", str(SYSTEM_VER)),
            ]
            for k, v in kv_int:
                subprocess.run(
                    [pkgtool, "sfo_setentry", str(out_path), k, "--type", "Integer", "--maxsize", "4", "--value", v],
                    check=True,
                )
            print(f"[assets] Generated {out_path} via PkgTool (TITLE_ID={TITLE_ID}, CONTENT_ID={CONTENT_ID})")
            return
        except Exception as exc:
            print(f"[warn] PkgTool param.sfo failed ({exc}), using Python fallback.")

    build_param_sfo_python(out_path)


def write_pkg_gp4(out_path: Path):
    timestamp = datetime.now(timezone.utc).strftime("%Y-%m-%d")

    files = [
        ("sce_sys/param.sfo", "sce_sys/param.sfo"),
        ("sce_sys/icon0.png", "sce_sys/icon0.png"),
        ("sce_sys/pic0.png",  "sce_sys/pic0.png"),
        ("eboot.bin",         "eboot.bin"),
    ]

    # Include runtime assets in pkg/assets/
    if ASSETS_DIR.is_dir():
        for f in sorted(ASSETS_DIR.iterdir()):
            if f.is_file():
                rel = f"assets/{f.name}"
                files.append((rel, rel))

    # Include optional PRX modules in pkg/sce_module/ (e.g. libSceFios2.prx, libc.prx)
    sce_mod_dir = PKG_DIR / "sce_module"
    if sce_mod_dir.is_dir():
        for f in sorted(sce_mod_dir.iterdir()):
            if f.is_file():
                rel = f"sce_module/{f.name}"
                files.append((rel, rel))

    # Include sce_sys/about/right.sprx if staged
    right_sprx = SCE_SYS_DIR / "about" / "right.sprx"
    has_about = right_sprx.is_file()
    if has_about:
        files.append(("sce_sys/about/right.sprx", "sce_sys/about/right.sprx"))

    files_xml = "\n".join(
        f'    <file targ_path="{targ}" orig_path="{orig}"/>'
        for targ, orig in files
    )

    sce_sys_dir_xml = (
        '    <dir targ_name="sce_sys">\n      <dir targ_name="about"/>\n    </dir>'
        if has_about
        else '    <dir targ_name="sce_sys"/>'
    )

    gp4 = f"""<?xml version="1.0" encoding="utf-8" standalone="yes"?>
<psproject fmt="gp4" version="1000">
  <volume>
    <volume_type>pkg_ps4_app</volume_type>
    <volume_id>PS4VOLUME</volume_id>
    <volume_ts>{timestamp} 00:00:00</volume_ts>
    <package content_id="{CONTENT_ID}" passcode="00000000000000000000000000000000" storage_type="digital50" app_type="full"/>
    <chunk_info chunk_count="1" scenario_count="1">
      <chunks>
        <chunk id="0" layer_no="0" label="Chunk #0"/>
      </chunks>
      <scenarios default_id="0">
        <scenario id="0" type="sp" initial_chunk_count="1" label="Scenario #0">0</scenario>
      </scenarios>
    </chunk_info>
  </volume>
  <files img_no="0">
{files_xml}
  </files>
  <rootdir>
{sce_sys_dir_xml}
    <dir targ_name="assets"/>
    <dir targ_name="sce_module"/>
  </rootdir>
</psproject>
"""
    out_path.write_text(gp4, encoding="utf-8")
    print(f"[assets] Generated {out_path}")


def main():
    parser = argparse.ArgumentParser(description="ZonaFilme PS4 asset & param.sfo generator")
    parser.add_argument("--pkgtool", default="", help="Path to PkgTool.exe")
    args = parser.parse_args()

    SCE_SYS_DIR.mkdir(parents=True, exist_ok=True)
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    (PKG_DIR / "sce_module").mkdir(parents=True, exist_ok=True)

    ensure_runtime_assets()
    generate_icon0(SCE_SYS_DIR / "icon0.png")
    generate_pic0(SCE_SYS_DIR / "pic0.png")
    generate_param_sfo(SCE_SYS_DIR / "param.sfo", args.pkgtool)
    write_pkg_gp4(PKG_DIR / "pkg.gp4")
    print("[assets] All PS4 package assets are ready.")


if __name__ == "__main__":
    main()
