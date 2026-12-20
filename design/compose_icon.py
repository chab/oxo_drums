#!/usr/bin/env python3
"""Compose the Oxo Simple icon: wireframe OXO + kick waveform on an axis, 2048x2048.

    python3 design/compose_icon.py --fill none --out design/out/icon_wire.png
    python3 design/compose_icon.py --fill dim  --out design/out/icon_dim.png
    python3 design/compose_icon.py --fill full --out design/out/icon_fill.png

The shipped icon (design/out/icon_wire.png, "bold" so it survives the 130 px
iPad home screen — the thin wire alone vanished there, see design/_ipad.png):

    python3 design/compose_icon.py --out design/out/icon_wire.png \
        --logo-width 1400 --logo-top 501 --interval 70 --line-width 3 --dot-radius 7 \
        --fill full --fill-color "#c8c8d0" --line "#e0e0e6" --dot "#ffffff" \
        --wave-y 1420 --wave-amp 240 --wave-dots 100 --wave-line-width 4 --wave-dot-radius 8 \
        --play-height 272 --play-width 4 --axis "#5a5a60"

(logo + wave ~15% narrower than the first cut, which was wider than the Steps /
Sample icons on the iPad home screen; centres kept)

then downscale to 1024 RGB into both AppIcon.appiconset folders.
"""
import argparse, os, re, sys
from PIL import Image, ImageDraw
sys.path.insert(0, os.path.dirname(__file__))
from logo_wireframe import parse_path, resample
from kick_wireframe import kick

HERE = os.path.dirname(os.path.abspath(__file__))

def draw_logo(img, size, S, svg, logo_width, logo_top, fill_mode, fill_color, line, dot,
              line_width, dot_radius, interval, corner_angle):
    """Wireframe OXO, centred, `logo_width` wide, top at `logo_top` (size-px units).
    Returns (x0, bottom) in supersampled px."""
    W = img.size[0]
    dr = ImageDraw.Draw(img)
    d = re.search(r'\bd="([^"]+)"', open(svg).read()).group(1)
    subpaths = parse_path(d)
    xs = [p[0] for sp in subpaths for p in sp]; ys = [p[1] for sp in subpaths for p in sp]
    minx, maxx, miny = min(xs), max(xs), min(ys)
    scale = logo_width * S / (maxx - minx)
    x0 = (size - logo_width) / 2 * S
    y0 = logo_top * S
    def tx(p): return (x0 + (p[0] - minx) * scale, y0 + (p[1] - miny) * scale)

    if fill_mode != "none":
        # even-odd fill: contours whose bbox sits inside another contour's bbox are holes
        def bbox(sp):
            return (min(p[0] for p in sp), min(p[1] for p in sp), max(p[0] for p in sp), max(p[1] for p in sp))
        boxes = [bbox(sp) for sp in subpaths]
        def inside(a, b): return a[0] > b[0] and a[1] > b[1] and a[2] < b[2] and a[3] < b[3]
        mask = Image.new("L", (W, W), 0)
        md = ImageDraw.Draw(mask)
        holes = [any(inside(boxes[i], boxes[j]) for j in range(len(boxes)) if j != i) for i in range(len(boxes))]
        for sp, hole in zip(subpaths, holes):
            if not hole: md.polygon([tx(p) for p in sp], fill=255)
        for sp, hole in zip(subpaths, holes):
            if hole: md.polygon([tx(p) for p in sp], fill=0)
        img.paste(Image.new("RGB", (W, W), fill_color), (0, 0), mask)

    lw = max(1, round(line_width * S)); r = dot_radius * S
    for sp in subpaths:
        pts = [tx(p) for p in resample(sp, interval, corner_angle)]
        dr.line(pts + [pts[0]], fill=line, width=lw, joint="curve")
        for x, y in pts:
            dr.ellipse([x - r, y - r, x + r, y + r], fill=dot)
    return x0, y0 + (max(ys) - miny) * scale

def compose(out, size, bg, line, dot, fill_color, fill_mode, line_width, dot_radius,
            logo_width, logo_top, interval, corner_angle,
            wave_y, wave_amp, wave_dots, axis_color, axis_width, wave_line_width, wave_dot_radius,
            supersample, svg, kick_kw, play_points=(), play_color="#a878e8",
            play_height=200, play_width=2.0):
    S = supersample
    W = size * S
    img = Image.new("RGB", (W, W), bg)
    dr = ImageDraw.Draw(img)
    x0, _ = draw_logo(img, size, S, svg, logo_width, logo_top, fill_mode, fill_color, line, dot,
                      line_width, dot_radius, interval, corner_angle)

    # ---- waveform on an axis spanning exactly the logo width
    ax0, ax1 = x0, x0 + logo_width * S
    yc = wave_y * S
    if axis_color:
        dr.line([(ax0, yc), (ax1, yc)], fill=axis_color, width=max(1, round(axis_width * S)))
    # play points (S / L / E), the plugin's purple markers, behind the wave
    for frac in play_points:
        px = ax0 + (ax1 - ax0) * frac
        dr.line([(px, yc - play_height * S), (px, yc + play_height * S)], fill=play_color,
                width=max(1, round(play_width * S)))
    vals = kick(wave_dots, **kick_kw)
    pts = [(ax0 + (ax1 - ax0) * i / (wave_dots - 1), yc - v * wave_amp * S) for i, v in enumerate(vals)]
    lw = max(1, round(wave_line_width * S)); r = wave_dot_radius * S
    dr.line(pts, fill=line, width=lw, joint="curve")
    for x, y in pts:
        dr.ellipse([x - r, y - r, x + r, y + r], fill=dot)

    img = img.resize((size, size), Image.LANCZOS)
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    img.save(out)
    print(out)

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="design/out/icon.png")
    ap.add_argument("--size", type=int, default=2048)
    ap.add_argument("--svg", default=os.path.join(HERE, "oxo_outline.svg"))
    ap.add_argument("--bg", default="#0d0d0f")
    ap.add_argument("--line", default="#9a9a9e")
    ap.add_argument("--dot", default="#e6e6ea")
    ap.add_argument("--fill", choices=["none", "dim", "full"], default="none")
    ap.add_argument("--fill-color", default=None, help="override; defaults per --fill mode")
    ap.add_argument("--line-width", type=float, default=1.6)
    ap.add_argument("--dot-radius", type=float, default=4.5)
    ap.add_argument("--logo-width", type=int, default=1360)
    ap.add_argument("--logo-top", type=int, default=560)
    ap.add_argument("--interval", type=float, default=80)
    ap.add_argument("--corner-angle", type=float, default=25)
    ap.add_argument("--wave-y", type=int, default=1440)
    ap.add_argument("--wave-amp", type=int, default=190, help="peak px from the axis")
    ap.add_argument("--wave-dots", type=int, default=150)
    ap.add_argument("--wave-line-width", type=float, default=1.6)
    ap.add_argument("--wave-dot-radius", type=float, default=4.0)
    ap.add_argument("--axis", default="#4a4a4e")
    ap.add_argument("--axis-width", type=float, default=1.2)
    ap.add_argument("--supersample", type=int, default=3)
    ap.add_argument("--play-points", default="0.06,0.67,0.97",
                    help="S,L,E marker positions as fractions of the axis; '' for none")
    ap.add_argument("--play-color", default="#a878e8", help="OxoWaveformDialog playPointColor")
    ap.add_argument("--play-height", type=int, default=200, help="half height of the markers, px")
    ap.add_argument("--play-width", type=float, default=2.0)
    # kick (defaults = kick_c)
    ap.add_argument("--lead", type=float, default=0.06)
    ap.add_argument("--attack", type=float, default=0.012)
    ap.add_argument("--f-start", type=float, default=11)
    ap.add_argument("--f-end", type=float, default=3)
    ap.add_argument("--pitch-decay", type=float, default=0.22)
    ap.add_argument("--amp-decay", type=float, default=0.3)
    ap.add_argument("--click", type=float, default=0.2)
    ap.add_argument("--click-decay", type=float, default=0.015)
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    fill_color = a.fill_color or {"none": None, "dim": "#1c1c20", "full": "#3a3a40"}[a.fill]
    compose(a.out, a.size, a.bg, a.line, a.dot, fill_color, a.fill, a.line_width, a.dot_radius,
            a.logo_width, a.logo_top, a.interval, a.corner_angle or None,
            a.wave_y, a.wave_amp, a.wave_dots, a.axis or None, a.axis_width,
            a.wave_line_width, a.wave_dot_radius, a.supersample, a.svg,
            dict(lead=a.lead, attack=a.attack, f_start=a.f_start, f_end=a.f_end,
                 pitch_decay=a.pitch_decay, amp_decay=a.amp_decay, click=a.click,
                 click_decay=a.click_decay, seed=a.seed),
            play_points=[float(f) for f in a.play_points.split(",") if f.strip()],
            play_color=a.play_color, play_height=a.play_height, play_width=a.play_width)
