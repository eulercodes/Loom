#!/usr/bin/env python3
"""Builds every icon and image from branding/logo.jpeg.

    pip install pillow && python scripts/make_brand.py

Outputs: resources/icons, packaging/{linux,windows,macos} icons, docs/assets banner + social preview.
"""
import math, os
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
SRC = Image.open(ROOT / "branding" / "logo.jpeg").convert("RGB")
BG = (15, 16, 21)
COLS = [(74, 144, 232), (61, 214, 200), (62, 186, 214)]
FONT_DIRS = ["/usr/share/fonts/opentype/inter/", "/usr/share/fonts/truetype/dejavu/"]

def font(name, size):
    for d in FONT_DIRS:
        for n in (name, "DejaVuSans-Bold.ttf" if "Bold" in name else "DejaVuSans.ttf"):
            try:
                return ImageFont.truetype(d + n, size)
            except OSError:
                pass
    return ImageFont.load_default()

def rounded(size, frac=0.2237):
    im = SRC.resize((size, size), Image.LANCZOS).convert("RGBA")
    m = Image.new("L", (size * 4, size * 4), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, size * 4 - 1, size * 4 - 1], radius=int(size * 4 * frac), fill=255)
    im.putalpha(m.resize((size, size), Image.LANCZOS))
    return im

def icons():
    (ROOT / "resources/icons").mkdir(parents=True, exist_ok=True)
    rounded(512).save(ROOT / "resources/icons/loom.png")
    SRC.resize((256, 256), Image.LANCZOS).save(ROOT / "resources/icons/logo.png")
    for s in (16, 24, 32, 48, 64, 128, 256, 512):
        d = ROOT / f"packaging/linux/icons/hicolor/{s}x{s}/apps"
        d.mkdir(parents=True, exist_ok=True)
        rounded(s).save(d / "loom.png")
    sizes = (16, 24, 32, 48, 64, 128, 256)
    imgs = [rounded(s) for s in sizes]
    imgs[-1].save(ROOT / "packaging/windows/loom.ico", format="ICO",
                  sizes=[(s, s) for s in sizes], append_images=imgs[:-1])
    rounded(512).save(ROOT / "packaging/macos/loom.icns", format="ICNS")

def banner(w, h, out, tag, title, logo_h, chips=None):
    im = Image.new("RGB", (w, h), BG)
    d = ImageDraw.Draw(im)
    r = 26
    for row in range(-1, h // int(r * 1.5) + 2):
        for col in range(-1, w // int(r * 1.74) + 2):
            cx = col * r * 1.74 + (r * 0.87 if row % 2 else 0)
            cy = row * r * 1.5
            if cx < w * 0.52:
                continue
            fade = min(1, (cx - w * 0.52) / (w * 0.48))
            c = COLS[(row + col) % 3]
            a = int(10 + 36 * fade * ((math.sin(row * 1.3 + col * 0.7) + 1) / 2))
            pts = [(cx + r * .78 * math.cos(math.radians(60 * i + 30)), cy + r * .78 * math.sin(math.radians(60 * i + 30))) for i in range(6)]
            d.polygon(pts, outline=tuple(int(BG[j] + (c[j] - BG[j]) * a / 100) for j in range(3)))
    lg = SRC.resize((logo_h, logo_h), Image.LANCZOS)
    lx, ly = int(w * .075), (h - logo_h) // 2
    im.paste(lg, (lx, ly))
    tx = lx + logo_h + int(w * .03)
    ft, fs = font("Inter-Bold.otf", title), font("Inter-Regular.otf", tag)
    y = ly + logo_h * .18
    d.text((tx, y), "Loom", font=ft, fill=(236, 240, 245))
    d.text((tx, y + title * 1.25), "Weave machine learning pipelines", font=fs, fill=(170, 180, 196))
    d.text((tx, y + title * 1.25 + tag * 1.5), "from any Python package. Watch data flow.", font=fs, fill=(170, 180, 196))
    if chips:                                           # feature chips under the tagline
        cf, cx = font("Inter-SemiBold.otf", int(tag * 0.68)), tx
        cy = int(y + title * 1.25 + tag * 1.5 + tag * 1.9)
        for i, label in enumerate(chips):
            tw = d.textlength(label, font=cf)
            box = (cx, cy, cx + tw + 30, cy + int(tag * 1.25))
            d.rounded_rectangle(box, radius=int(tag * 0.62), outline=COLS[i % 3], width=2, fill=(22, 24, 32))
            d.text((cx + 15, cy + int(tag * 0.2)), label, font=cf, fill=(236, 240, 245))
            cx = box[2] + 12
    for x in range(w):
        t = x / w
        d.line([(x, h - 6), (x, h)], fill=tuple(int(COLS[0][j] * (1 - t) + COLS[1][j] * t) for j in range(3)))
    im.save(out, optimize=True)

if __name__ == "__main__":
    icons()
    (ROOT / "docs/assets").mkdir(parents=True, exist_ok=True)
    banner(1600, 480, ROOT / "docs/assets/banner.png", 34, 92, 300)
    banner(1280, 640, ROOT / "docs/assets/social-preview.png", 34, 104, 330)
    banner(1280, 640, ROOT / "docs/assets/social-preview-v2.png", 34, 104, 330,
           chips=["Time every step", "Code to bricks", "Train", "ONNX inspector"])
    print("brand assets written")
