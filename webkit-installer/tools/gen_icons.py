#!/usr/bin/env python3
"""Render Vice Machine icon0.png (512x512) and icon.ico using Pillow."""

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PNG_PATH = os.path.join(ROOT, "assets", "icon0.png")
ICO_PATH = os.path.join(ROOT, "assets", "icon.ico")


def lerp(a, b, t):
    return int(round(a + (b - a) * t))


def render_icon(size=512):
    from PIL import Image, ImageDraw

    scale = size * 2
    img = Image.new("RGBA", (scale, scale), (11, 8, 22, 255))
    draw = ImageDraw.Draw(img)

    # Subtle diagonal Vice City dusk background gradient
    for y in range(scale):
        t = y / float(scale - 1)
        color = (lerp(11, 24, t), lerp(8, 12, t), lerp(22, 42, t), 255)
        draw.line([(0, y), (scale, y)], fill=color)

    # Neon gradient frame
    pad = int(scale * 0.07)
    radius = int(scale * 0.14)
    stroke = max(12, int(scale * 0.022))
    draw.rounded_rectangle(
        [pad, pad, scale - pad, scale - pad],
        radius=radius,
        outline=(255, 42, 133, 255),
        width=stroke,
    )

    # Geometric "V" (crisp white)
    def pt(x, y):
        return (int(x * scale / 1200.0), int(y * scale / 1200.0))

    v_poly = [
        pt(220, 310), pt(335, 310), pt(465, 680), pt(595, 310),
        pt(710, 310), pt(520, 810), pt(410, 810),
    ]
    draw.polygon(v_poly, fill=(247, 244, 255, 255))

    # Geometric "M" (neon cyan)
    m_poly = [
        pt(625, 810), pt(625, 310), pt(720, 310), pt(805, 540),
        pt(890, 310), pt(985, 310), pt(985, 810), pt(895, 810),
        pt(895, 495), pt(805, 715), pt(715, 495), pt(715, 810),
    ]
    draw.polygon(m_poly, fill=(0, 240, 255, 255))

    # Neon bottom bar (pink -> cyan)
    bar_x0, bar_y0 = pt(220, 882)
    bar_x1, bar_y1 = pt(985, 922)
    for x in range(bar_x0, bar_x1 + 1):
        t = (x - bar_x0) / float(max(1, bar_x1 - bar_x0))
        c = (lerp(255, 0, t), lerp(42, 240, t), lerp(133, 255, t), 255)
        draw.line([(x, bar_y0), (x, bar_y1)], fill=c)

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
    img.save(
        ICO_PATH,
        format="ICO",
        sizes=[(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (16, 16)],
    )
    print(f"Generated {PNG_PATH} and {ICO_PATH}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
