#!/usr/bin/env python3
"""Render monochrome minimal Vice Machine icon0.png (512x512), brand-icon.png (128x128), and icon.ico."""

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PNG_PATH = os.path.join(ROOT, "assets", "icon0.png")
BRAND_PNG_PATH = os.path.join(ROOT, "assets", "brand-icon.png")
ICO_PATH = os.path.join(ROOT, "assets", "icon.ico")


def render_icon(size=512):
    from PIL import Image, ImageDraw

    scale = size * 2
    img = Image.new("RGBA", (scale, scale), (0, 0, 0, 255))
    draw = ImageDraw.Draw(img)

    def pt(x, y):
        return (int(x * scale / 1200.0), int(y * scale / 1200.0))

    pad = int(scale * 0.08)
    radius = int(scale * 0.12)
    stroke = max(12, int(scale * 0.023))
    draw.rounded_rectangle(
        [pad, pad, scale - pad, scale - pad],
        radius=radius,
        outline=(255, 255, 255, 255),
        width=stroke,
    )

    # Crisp geometric monochrome emblem
    v_poly = [
        pt(240, 320), pt(355, 320), pt(480, 695), pt(605, 320),
        pt(720, 320), pt(535, 830), pt(425, 830),
    ]
    draw.polygon(v_poly, fill=(255, 255, 255, 255))
    draw.rectangle([pt(775, 320), pt(895, 830)], fill=(255, 255, 255, 255))
    draw.rounded_rectangle([pt(240, 896), pt(895, 926)], radius=12, fill=(255, 255, 255, 255))

    return img.resize((size, size), Image.Resampling.LANCZOS)


def main():
    try:
        from PIL import Image  # noqa: F401
    except ImportError:
        print("Error: Pillow (PIL) is required to build icon0.png and icon.ico", file=sys.stderr)
        return 1

    os.makedirs(os.path.dirname(PNG_PATH), exist_ok=True)
    img = render_icon(512)
    img.save(PNG_PATH, format="PNG")
    # 128x128 lightweight brand icon for WebKit AppCache (~64 KiB RGBA vs 1 MiB for 512px)
    brand = img.resize((128, 128), Image.Resampling.LANCZOS)
    brand.save(BRAND_PNG_PATH, format="PNG", optimize=True)
    img.save(
        ICO_PATH,
        format="ICO",
        sizes=[(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (16, 16)],
    )
    print(f"Generated {PNG_PATH}, {BRAND_PNG_PATH}, and {ICO_PATH}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
