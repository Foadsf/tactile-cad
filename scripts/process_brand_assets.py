#!/usr/bin/env python3
"""
Process Gemini-generated TactileCAD logo & 3x3 CAD tool icon sheet into
production transparent RGBA PNGs, HiDPI web icons, and multi-resolution .ico.
"""

from __future__ import annotations

import argparse
import collections
import pathlib
import shutil
from PIL import Image, ImageDraw

REPO = pathlib.Path(__file__).resolve().parents[1]
RAW_DIR = REPO / "assets" / "brand" / "raw"
ICON_DIR = REPO / "assets" / "icons"
PWA_ICON_DIR = REPO / "apps" / "web-pwa" / "icons"


def remove_outer_white_bg(img: Image.Image, white_thresh: int = 236, feather_low: int = 205) -> Image.Image:
    """Flood-fill remove exterior near-white background with anti-aliased edge feathering,
    preserving any bright interior highlights (e.g. brushed aluminum or white gaps inside shapes)."""
    rgba = img.convert("RGBA")
    w, h = rgba.size
    px = rgba.load()

    def is_bg_seed(r: int, g: int, b: int) -> bool:
        return r >= white_thresh and g >= white_thresh and b >= white_thresh and max(r, g, b) - min(r, g, b) <= 18

    visited = [[False] * w for _ in range(h)]
    q: collections.deque[tuple[int, int]] = collections.deque()

    for x in range(w):
        for y in (0, h - 1):
            r, g, b, _ = px[x, y]
            if is_bg_seed(r, g, b) and not visited[y][x]:
                visited[y][x] = True
                q.append((x, y))
    for y in range(h):
        for x in (0, w - 1):
            r, g, b, _ = px[x, y]
            if is_bg_seed(r, g, b) and not visited[y][x]:
                visited[y][x] = True
                q.append((x, y))

    while q:
        x, y = q.popleft()
        px[x, y] = (255, 255, 255, 0)
        for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)):
            if 0 <= nx < w and 0 <= ny < h and not visited[ny][nx]:
                r, g, b, _ = px[nx, ny]
                if is_bg_seed(r, g, b):
                    visited[ny][nx] = True
                    q.append((nx, ny))

    # Feather 1-2px anti-aliased boundary pixels adjacent to transparent exterior
    for _ in range(2):
        to_feather = []
        for y in range(1, h - 1):
            for x in range(1, w - 1):
                r, g, b, a = px[x, y]
                if a == 0:
                    continue
                if any(px[nx, ny][3] == 0 for nx, ny in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1))):
                    lum = (r + g + b) / 3.0
                    sat = max(r, g, b) - min(r, g, b)
                    if lum >= feather_low and sat <= 26:
                        alpha = int(max(0, min(255, (white_thresh - lum) / max(1, white_thresh - feather_low) * 255)))
                        to_feather.append((x, y, r, g, b, alpha))
        for x, y, r, g, b, alpha in to_feather:
            px[x, y] = (r, g, b, alpha)

    return rgba


def remove_all_white_bg_for_line_icon(img: Image.Image) -> Image.Image:
    """For flat geometric icons (including enclosed white holes inside circles/rings/boxes),
    convert neutral near-white pixels smoothly to alpha while keeping navy/slate/teal solid."""
    rgba = img.convert("RGBA")
    w, h = rgba.size
    px = rgba.load()
    for y in range(h):
        for x in range(w):
            r, g, b, _ = px[x, y]
            lum = (r + g + b) / 3.0
            sat = max(r, g, b) - min(r, g, b)
            if lum >= 242 and sat <= 14:
                px[x, y] = (r, g, b, 0)
            elif lum >= 210 and sat <= 18:
                alpha = int(max(0, min(255, (242.0 - lum) / 32.0 * 255.0)))
                px[x, y] = (r, g, b, alpha)
    return rgba


def fit_square(img: Image.Image, size: int, pad_ratio: float = 0.08) -> Image.Image:
    bbox = img.getbbox()
    if bbox:
        img = img.crop(bbox)
    iw, ih = img.size
    inner = max(1, int(round(size * (1.0 - 2.0 * pad_ratio))))
    scale = min(inner / max(1, iw), inner / max(1, ih))
    nw, nh = max(1, int(round(iw * scale))), max(1, int(round(ih * scale)))
    resized = img.resize((nw, nh), Image.Resampling.LANCZOS)
    canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    canvas.paste(resized, ((size - nw) // 2, (size - nh) // 2), resized)
    return canvas


def main() -> None:
    parser = argparse.ArgumentParser(description="Process TactileCAD brand logo and 3x3 tool icon sheet.")
    parser.add_argument("--logo", type=pathlib.Path, default=RAW_DIR / "tactilecad_logo_gemini.jpg")
    parser.add_argument("--grid", type=pathlib.Path, default=RAW_DIR / "tactilecad_icons_3x3_gemini.jpg")
    parser.add_argument("--contact-sheet", type=pathlib.Path, default=None, help="Optional verification contact sheet PNG path")
    args = parser.parse_args()

    for d in [RAW_DIR, ICON_DIR, PWA_ICON_DIR]:
        d.mkdir(parents=True, exist_ok=True)

    logo_src = args.logo.resolve()
    grid_src = args.grid.resolve()
    raw_logo = (RAW_DIR / "tactilecad_logo_gemini.jpg").resolve()
    raw_grid = (RAW_DIR / "tactilecad_icons_3x3_gemini.jpg").resolve()
    if logo_src != raw_logo:
        shutil.copy2(logo_src, raw_logo)
    if grid_src != raw_grid:
        shutil.copy2(grid_src, raw_grid)

    # 1. Process App Logo (clean tight crop of navy squircle + crisp rounded-rect alpha mask)
    logo_raw = Image.open(logo_src).convert("RGBA")
    # Locate the solid navy squircle bounding box strictly (ignore soft gray outer drop shadow)
    lw, lh = logo_raw.size
    lpx = logo_raw.load()
    x0, y0, x1, y1 = lw, lh, 0, 0
    for y in range(lh):
        for x in range(lw):
            r, g, b, _ = lpx[x, y]
            # Navy squircle pixels have strong blue dominance over red (b - r > 18) and dark-to-mid tone
            if (b - r) > 18 and b < 170:
                if x < x0: x0 = x
                if x > x1: x1 = x
                if y < y0: y0 = y
                if y > y1: y1 = y
    # Inset by 2px to trim any light anti-aliased shadow halo
    crop = logo_raw.crop((x0 + 2, y0 + 2, x1 - 1, y1 - 1))
    side = min(crop.width, crop.height)
    crop = crop.resize((512, 512), Image.Resampling.LANCZOS)
    # Apply crisp super-smooth macOS/iPadOS squircle rounded-rect mask
    mask = Image.new("L", (512, 512), 0)
    ImageDraw.Draw(mask).rounded_rectangle([8, 8, 504, 504], radius=108, fill=255)
    logo_512 = Image.new("RGBA", (512, 512), (0, 0, 0, 0))
    logo_512.paste(crop, (0, 0), mask)
    logo_192 = logo_512.resize((192, 192), Image.Resampling.LANCZOS)
    logo_64  = logo_512.resize((64, 64), Image.Resampling.LANCZOS)

    logo_512.save(ICON_DIR / "tactilecad_logo_512.png")
    logo_192.save(ICON_DIR / "tactilecad_logo_192.png")
    logo_64.save(ICON_DIR / "tactilecad_logo_64.png")
    logo_512.save(PWA_ICON_DIR / "logo-512.png")
    logo_192.save(PWA_ICON_DIR / "logo-192.png")
    logo_64.save(PWA_ICON_DIR / "logo-64.png")
    logo_512.save(ICON_DIR / "tactilecad.ico", format="ICO", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    print(f"[LOGO] Exported 512/192/64 PNG + multi-res ICO ({(ICON_DIR / 'tactilecad.ico').stat().st_size} bytes)")

    # 2. Slice & process 3x3 CAD Tool Icon Sheet
    grid_raw = Image.open(grid_src)
    gw, gh = grid_raw.size
    cw, ch = gw // 3, gh // 3
    names = [
        ["sketch", "extrude", "fillet"],
        ["revolve", "shell", "tree"],
        ["undo", "redo", "fit"],
    ]
    processed: list[tuple[str, Image.Image]] = [("logo", logo_64)]
    for r in range(3):
        for c in range(3):
            name = names[r][c]
            cell = grid_raw.crop((c * cw, r * ch, (c + 1) * cw, (r + 1) * ch))
            clean = remove_all_white_bg_for_line_icon(cell)
            icon_128 = fit_square(clean, 128, pad_ratio=0.07)
            icon_64 = fit_square(clean, 64, pad_ratio=0.07)
            icon_128.save(ICON_DIR / f"icon_{name}_128.png")
            icon_64.save(ICON_DIR / f"icon_{name}.png")
            icon_64.save(PWA_ICON_DIR / f"icon-{name}.png")
            processed.append((name, icon_64))
            print(f"[ICON] {name:8s} -> 64x64 & 128x128 RGBA PNG")

    # 3. Optional dual-theme verification contact sheet (Light + Dark backgrounds)
    if args.contact_sheet is not None:
        args.contact_sheet.parent.mkdir(parents=True, exist_ok=True)
        sheet = Image.new("RGB", (len(processed) * 80 + 20, 180), (238, 242, 246))
        dark_band = Image.new("RGB", (sheet.width, 90), (22, 29, 39))
        sheet.paste(dark_band, (0, 90))
        for i, (_, im) in enumerate(processed):
            x = 18 + i * 80
            sheet.paste(im, (x, 13), im)
            sheet.paste(im, (x, 103), im)
        sheet.save(args.contact_sheet)
        print(f"[CONTACT SHEET] Saved {args.contact_sheet} ({sheet.width}x{sheet.height})")


if __name__ == "__main__":
    main()
