#!/usr/bin/env python3
"""Generate the THERMO NANO launcher icon (256 px and 96 px)."""
import math
import os

from PIL import Image, ImageDraw, ImageFilter, ImageFont

OUT_DIR = os.path.join(os.path.dirname(os.path.dirname(__file__)), "assets", "icon")
FONT_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"

IRON = [
    (0.00, (0, 0, 0)),
    (0.12, (30, 0, 50)),
    (0.28, (95, 10, 80)),
    (0.45, (165, 25, 55)),
    (0.62, (225, 70, 10)),
    (0.80, (255, 165, 0)),
    (0.92, (255, 232, 90)),
    (1.00, (255, 255, 235)),
]


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def iron_color(t):
    t = max(0.0, min(1.0, t))
    for i in range(1, len(IRON)):
        if t <= IRON[i][0]:
            u = (t - IRON[i - 1][0]) / (IRON[i][0] - IRON[i - 1][0])
            return lerp(IRON[i - 1][1], IRON[i][1], u)
    return IRON[-1][1]


def make_thermal_tile(w, h):
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        for x in range(w):
            # 32x24-like cool scene with a warm hand/flame blob.
            u = x / (w - 1)
            v = y / (h - 1)
            base = 0.10 + 0.12 * (1.0 - v)
            d1 = math.hypot((u - 0.48) / 0.24, (v - 0.56) / 0.32)
            d2 = math.hypot((u - 0.66) / 0.13, (v - 0.42) / 0.18)
            warm = 0.72 * math.exp(-d1 * d1 * 1.8) + 0.38 * math.exp(-d2 * d2 * 2.2)
            stripe = 0.04 * math.sin(u * 40.0 + v * 12.0)
            px[x, y] = iron_color(base + warm + stripe)
    return img


def draw_icon(size):
    S = 4
    W = size * S
    img = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    mask = Image.new("L", (W, W), 0)
    ImageDraw.Draw(mask).rounded_rectangle(
        (0, 0, W - 1, W - 1), radius=int(W * 0.18), fill=255
    )
    base = Image.new("RGBA", (W, W), (0, 0, 0, 0))
    bd = ImageDraw.Draw(base)
    top = (7, 22, 29)
    bot = (2, 7, 11)
    for y in range(W):
        t = y / (W - 1)
        c = lerp(top, bot, t)
        bd.line((0, y, W, y), fill=c + (255,))
    # Faint grid.
    step = max(8, W // 16)
    for i in range(step, W, step):
        bd.line((i, 0, i, W), fill=(16, 64, 62, 55), width=1)
        bd.line((0, i, W, i), fill=(16, 64, 62, 55), width=1)
    img.paste(base, (0, 0), mask)

    d = ImageDraw.Draw(img, "RGBA")
    # Thermal viewport.
    tw = int(W * 0.72)
    th = int(tw * 3 / 4)
    tx = (W - tw) // 2
    ty = int(W * 0.115)
    tile = make_thermal_tile(tw, th)
    img.paste(tile, (tx, ty))

    # Viewport border + corner brackets.
    d.rectangle((tx - 2, ty - 2, tx + tw + 2, ty + th + 2),
                outline=(30, 120, 112, 230), width=max(2, S))
    c = (84, 245, 220, 255)
    L = int(W * 0.055)
    w = max(3, W // 100)
    for x0, y0, sx, sy in (
        (tx, ty, 1, 1),
        (tx + tw - 1, ty, -1, 1),
        (tx, ty + th - 1, 1, -1),
        (tx + tw - 1, ty + th - 1, -1, -1),
    ):
        d.line((x0, y0, x0 + sx * L, y0), fill=c, width=w)
        d.line((x0, y0, x0, y0 + sy * L), fill=c, width=w)

    # Crosshair and hot/cold rings.
    cx = tx + tw // 2
    cy = ty + th // 2
    if True:
        rr = int(W * 0.030)
        d.line((cx - rr, cy, cx - 3, cy), fill=(245, 255, 252, 230), width=max(2, S // 2))
        d.line((cx + 3, cy, cx + rr, cy), fill=(245, 255, 252, 230), width=max(2, S // 2))
        d.line((cx, cy - rr, cx, cy - 3), fill=(245, 255, 252, 230), width=max(2, S // 2))
        d.line((cx, cy + 3, cx, cy + rr), fill=(245, 255, 252, 230), width=max(2, S // 2))
        # Hot spot marker.
        hx = tx + int(tw * 0.48)
        hy = ty + int(th * 0.56)
        for rad, alpha in ((int(W * 0.043), 90), (int(W * 0.030), 220)):
            d.ellipse((hx - rad, hy - rad, hx + rad, hy + rad),
                      outline=(255, 210, 100, alpha), width=max(2, S // 2))
        d.ellipse((hx - W * 0.011, hy - W * 0.011, hx + W * 0.011, hy + W * 0.011),
                  fill=(255, 250, 220, 255))
        # Cold spot marker.
        mx = tx + int(tw * 0.22)
        my = ty + int(th * 0.72)
        rad = int(W * 0.026)
        d.ellipse((mx - rad, my - rad, mx + rad, my + rad),
                  outline=(84, 245, 220, 230), width=max(2, S // 2))

    # Wordmark.
    try:
        f1 = ImageFont.truetype(FONT_BOLD, int(W * 0.105))
        f2 = ImageFont.truetype(FONT_BOLD, int(W * 0.115))
    except Exception:
        f1 = f2 = ImageFont.load_default()

    def centered(text, baseline_y, font, fill):
        bbox = d.textbbox((0, 0), text, font=font)
        tw_ = bbox[2] - bbox[0]
        th_ = bbox[3] - bbox[1]
        d.text(((W - tw_) / 2 - bbox[0], baseline_y - th_ - bbox[1]), text,
               font=font, fill=fill)

    centered("THERMO", int(W * 0.845), f1, (230, 255, 249, 255))
    centered("NANO", int(W * 0.955), f2, (84, 245, 220, 255))

    d.rounded_rectangle(
        (int(W * 0.012), int(W * 0.012), int(W * 0.988), int(W * 0.988)),
        radius=int(W * 0.17), outline=(30, 110, 102, 200),
        width=max(2, W // 128),
    )
    return img.resize((size, size), Image.LANCZOS)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    draw_icon(256).save(os.path.join(OUT_DIR, "thermonano.png"))
    draw_icon(96).save(os.path.join(OUT_DIR, "thermonano-96.png"))
    print("wrote", OUT_DIR)


if __name__ == "__main__":
    main()
