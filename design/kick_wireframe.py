#!/usr/bin/env python3
"""Synthesize a kick-drum waveform and render it as a wireframe (thin line + dots).

    python3 design/kick_wireframe.py --out design/out/kick.png
    python3 design/kick_wireframe.py --dots 90 --transparent --out design/out/kick_alpha.png

Only needs Pillow. Same look as logo_wireframe.py so both can be composited.
"""
import argparse, math, os, random
from PIL import Image, ImageDraw

# ---------- kick synthesis ----------

def kick(n, f_start=180.0, f_end=45.0, pitch_decay=0.12, amp_decay=0.35,
         click=0.25, click_decay=0.015, seed=1, lead=0.0, attack=0.01):
    """n samples over 1 "second": flat `lead`, then a kick (pitch-swept sine, short attack,
    exp amp decay, tiny noisy click)."""
    rnd = random.Random(seed)
    out, phase = [], 0.0
    for i in range(n):
        t = i / n - lead
        if t < 0: out.append(0.0); continue
        f = f_end + (f_start - f_end) * math.exp(-t / pitch_decay)
        phase += 2 * math.pi * f / n
        env = math.exp(-t / amp_decay) * (1 - math.exp(-t / attack)) if attack > 0 else math.exp(-t / amp_decay)
        body = math.sin(phase) * env
        noise = (rnd.random() * 2 - 1) * click * math.exp(-t / click_decay)
        out.append(body + noise)
    peak = max(abs(v) for v in out) or 1
    return [v / peak for v in out]

# ---------- rendering ----------

def render(out, width, height, dots, line_width, dot_radius, bg, line_color, dot_color,
           transparent, supersample, axis, amp, **synth):
    S = supersample
    W, H = width * S, height * S
    img = Image.new("RGBA", (W, H), (0, 0, 0, 0) if transparent else bg)
    dr = ImageDraw.Draw(img)
    ys = kick(dots, **synth)
    mid = H / 2
    xs = [W * i / (dots - 1) for i in range(dots)]
    pts = [(x, mid - y * amp * H / 2) for x, y in zip(xs, ys)]
    if axis:
        dr.line([(0, mid), (W, mid)], fill=axis, width=max(1, round(S * 0.6)))
    lw = max(1, round(line_width * S)); r = dot_radius * S
    dr.line(pts, fill=line_color, width=lw, joint="curve")
    for x, y in pts:
        dr.ellipse([x - r, y - r, x + r, y + r], fill=dot_color)
    img = img.resize((width, height), Image.LANCZOS)
    if not transparent: img = img.convert("RGB")
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    img.save(out)
    print(f"{out}  {width}x{height}  dots={dots}")

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="design/out/kick.png")
    ap.add_argument("--width", type=int, default=2400)
    ap.add_argument("--height", type=int, default=800)
    ap.add_argument("--dots", type=int, default=160, help="number of samples = dots across the width")
    ap.add_argument("--line-width", type=float, default=1.5)
    ap.add_argument("--dot-radius", type=float, default=4.0)
    ap.add_argument("--amp", type=float, default=0.9, help="peak as fraction of half height")
    ap.add_argument("--bg", default="#0d0d0f")
    ap.add_argument("--line", default="#8a8a8e")
    ap.add_argument("--dot", default="#d0d0d4")
    ap.add_argument("--axis", default="#3a3a3e", help="centre line colour, '' for none")
    ap.add_argument("--transparent", action="store_true", help="RGBA with no background (for compositing)")
    ap.add_argument("--supersample", type=int, default=4)
    # synth
    ap.add_argument("--f-start", type=float, default=180.0, help="cycles across the width at t=0")
    ap.add_argument("--f-end", type=float, default=45.0)
    ap.add_argument("--pitch-decay", type=float, default=0.12)
    ap.add_argument("--amp-decay", type=float, default=0.35)
    ap.add_argument("--click", type=float, default=0.25, help="0 = pure sine sweep")
    ap.add_argument("--click-decay", type=float, default=0.015)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--lead", type=float, default=0.0, help="flat silence before the hit, fraction of width")
    ap.add_argument("--attack", type=float, default=0.01, help="attack time constant, 0 = instant")
    a = ap.parse_args()
    render(a.out, a.width, a.height, a.dots, a.line_width, a.dot_radius, a.bg, a.line, a.dot,
           a.transparent, a.supersample, a.axis or None, a.amp,
           f_start=a.f_start, f_end=a.f_end, pitch_decay=a.pitch_decay,
           amp_decay=a.amp_decay, click=a.click, click_decay=a.click_decay, seed=a.seed,
           lead=a.lead, attack=a.attack)
