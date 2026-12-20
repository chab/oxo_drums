#!/usr/bin/env python3
"""Oxo Drums icon variants: Oxo Simple's wireframe OXO on top, a PAD or a
SEQUENCER motif below. Drawn on a 2048 canvas (same units as compose_icon.py),
saved at 1024 like every AppIcon.png.

    python3 design/drums_icon.py              # every variant + contact sheets -> design/out/
    python3 design/drums_icon.py seq_4x8_teal # only the named ones ('stairs2_*' = prefix)
    python3 design/drums_icon.py --sheet selection2 'stairs2_*'   # -> _sheet_selection2.png

Out: design/out/<name>.png (1024), _sheet.png (all, side by side) and
_sheet_small.png (all at 128 px = iPad home-screen check).

The shipped icon = stairs_bare (kept in git, design/out/stairs_bare.png), copied
as is (1024 RGB, no alpha) into both AppIcon.appiconset folders:

    python3 design/drums_icon.py stairs_bare
    cp design/out/stairs_bare.png OxoDrums/Assets.xcassets/AppIcon.appiconset/AppIcon.png
    cp design/out/stairs_bare.png OxoDrumsAudioUnit/Assets.xcassets/AppIcon.appiconset/AppIcon.png
"""
import math, os, sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont
sys.path.insert(0, os.path.dirname(__file__))
from compose_icon import draw_logo
from logo_wireframe import _resample_open
from kick_wireframe import kick

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "out")
BASE, FINAL, S = 2048, 1024, 2

# Oxo Simple's shipped logo (compose_icon.py docstring)
LOGO = dict(svg=os.path.join(HERE, "oxo_outline.svg"), logo_width=1400, logo_top=501,
            fill_mode="full", fill_color="#c8c8d0", line="#e0e0e6", dot="#ffffff",
            line_width=3, dot_radius=7, interval=70, corner_angle=25)
BG = "#0d0d0f"
WAVE_LINE, WAVE_DOT = "#e0e0e6", "#ffffff"
PURPLE = "#a878e8"            # OxoWaveformDialog playPointColor
# 01.Dark.json
TEAL = "#558d9b"              # seq_step_active / pad_selected_bg / accent
ORANGE = "#e0a15e"            # seq_selection
GRID = "#2d2d2f"              # seq_grid
CELL = "#16171b"              # seq_bg over bg
PLAYHEAD = (0x64, 0xa5, 0xb6, 0x1f)
PAD_BG, PAD_BORDER = "#1b1c1f", "#2e2f33"
PAD_LIT = "#f5feff"           # pad_activity

CY = 1420                     # centre of the motif (Simple's wave axis)

def s(v): return v * S

def rgba(c, a=255):
    c = c.lstrip("#"); return tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) + (a,)

def rounded_rect_poly(x, y, w, h, r, steps=24):
    pts = []
    for cx, cy, a0 in ((x + w - r, y + r, -90), (x + w - r, y + h - r, 0),
                       (x + r, y + h - r, 90), (x + r, y + r, 180)):
        for k in range(steps + 1):
            a = math.radians(a0 + 90 * k / steps)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts + [pts[0]]

def glow(img, draw_fn, radius, strength=1.0):
    """Blurred copy of what draw_fn paints, screened under the sharp one."""
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    draw_fn(ImageDraw.Draw(layer))
    g = layer.filter(ImageFilter.GaussianBlur(s(radius)))
    if strength != 1.0:
        a = g.getchannel("A").point(lambda v: min(255, int(v * strength)))
        g.putalpha(a)
    img.alpha_composite(g)
    img.alpha_composite(layer)

def wave(dr, x0, x1, yc, amp, dots, line_w, dot_r, markers=(), marker_h=0, kick_kw=None):
    kw = dict(lead=0.06, attack=0.012, f_start=11, f_end=3, pitch_decay=0.22, amp_decay=0.3,
              click=0.2, click_decay=0.015, seed=1)
    kw.update(kick_kw or {})
    for f in markers:
        px = x0 + (x1 - x0) * f
        dr.line([(px, yc - marker_h), (px, yc + marker_h)], fill=PURPLE, width=max(1, round(s(3))))
    vals = kick(dots, **kw)
    pts = [(x0 + (x1 - x0) * i / (dots - 1), yc - v * amp) for i, v in enumerate(vals)]
    dr.line(pts, fill=WAVE_LINE, width=max(1, round(s(line_w))), joint="curve")
    for x, y in pts:
        dr.ellipse([x - s(dot_r), y - s(dot_r), x + s(dot_r), y + s(dot_r)], fill=WAVE_DOT)

# ---------------------------------------------------------------- pads

def pads(img, style="flat", size=300, gap=44, radius=30, lit=None, markers=False, wave_dots=40):
    """2 x 2 pads centred on CY; pad 4 (bottom-right) holds the Oxo Simple wave.
    style: flat (app's dark pads, brighter border), wire (logo-like dotted outline),
           teal (pad 4 = the selected pad, teal), grey (pads filled like the logo)."""
    dr = ImageDraw.Draw(img)
    total = 2 * size + gap
    x0, y0 = (BASE - total) / 2, CY - total / 2
    rects = [(x0 + c * (size + gap), y0 + r * (size + gap)) for r in range(2) for c in range(2)]
    for i, (x, y) in enumerate(rects):
        box = [s(x), s(y), s(x + size), s(y + size)]
        last = i == 3
        if style == "wire":
            dr.rounded_rectangle(box, s(radius), fill="#141518")
            poly = [(s(px), s(py)) for px, py in rounded_rect_poly(x, y, size, size, radius)]
            pts = _resample_open(poly, s(46), include_end=False)
            dr.line(pts + [pts[0]], fill=LOGO["line"], width=round(s(3)), joint="curve")
            for px, py in pts:
                dr.ellipse([px - s(7), py - s(7), px + s(7), py + s(7)], fill=LOGO["dot"])
        elif style == "grey":
            dr.rounded_rectangle(box, s(radius), fill="#2a2b30" if last else LOGO["fill_color"])
        elif style == "teal":
            dr.rounded_rectangle(box, s(radius), fill=TEAL if last else PAD_BG,
                                 outline=TEAL if last else "#3a3b40", width=round(s(5)))
        else:
            dr.rounded_rectangle(box, s(radius), fill=PAD_BG,
                                 outline="#8a8a90" if last else "#45464c", width=round(s(5)))
        if lit == i:
            def paint(d, box=box):
                d.rounded_rectangle(box, s(radius), fill=rgba(PAD_LIT))
            glow(img, paint, 28, 1.4)
            dr = ImageDraw.Draw(img)
    x, y = rects[3]
    m = size * 0.12
    amp = size * (0.30 if markers else 0.34)
    wave(dr, s(x + m), s(x + size - m), s(y + size / 2), s(amp), wave_dots,
         line_w=3, dot_r=4.5,
         markers=(0.06, 0.67, 0.97) if markers else (), marker_h=s(size * 0.38),
         kick_kw=dict(lead=0.06, f_start=6, f_end=2.4, pitch_decay=0.25, amp_decay=0.32, click=0))

# ---------------------------------------------------------------- sequencer

def seq(img, rows, width=1400, height=None, color_of=None, lengths=None, playhead=None,
        glow_px=0, gate_h=0.58, gate_w=0.86, radius=10, frame=True, line_w=3,
        cell_bg=True, lines=True, grid=GRID, dots=0):
    """Sequencer grid centred on CY, dark theme. `rows` = list of strings, one char
    per step: '.' empty, 't' teal, 'o' orange, 'w' logo grey. `lengths` (same shape,
    digits) lets a gate span several steps. Grid: `cell_bg` (dark cell fill), `lines`
    (inner lines), `frame` (outer border), `grid` (their colour), `dots` (radius of a
    dot on every grid intersection instead of lines, 0 = none)."""
    nr, nc = len(rows), len(rows[0])
    cw = width / nc
    height = height or min(600, cw * nr * 0.8)
    rh = height / nr
    x0, y0 = (BASE - width) / 2, CY - height / 2
    dr = ImageDraw.Draw(img)
    fr = [s(x0), s(y0), s(x0 + width), s(y0 + height)]
    if cell_bg: dr.rounded_rectangle(fr, s(8), fill=CELL)
    if playhead is not None:
        ov = Image.new("RGBA", img.size, (0, 0, 0, 0))
        ImageDraw.Draw(ov).rectangle([s(x0 + playhead * cw), s(y0), s(x0 + (playhead + 1) * cw), s(y0 + height)],
                                     fill=PLAYHEAD[:3] + (0x38,))
        img.alpha_composite(ov)
        dr = ImageDraw.Draw(img)
    lw = max(1, round(s(line_w)))
    for c in range(1, nc) if lines else ():
        x = s(x0 + c * cw)
        dr.line([(x, fr[1]), (x, fr[3])], fill=grid, width=lw * (2 if c % 4 == 0 and nc > 4 else 1))
    for r in range(1, nr) if lines else ():
        y = s(y0 + r * rh)
        dr.line([(fr[0], y), (fr[2], y)], fill=grid, width=lw)
    if frame:
        dr.rounded_rectangle(fr, s(8), outline=grid, width=lw)
    for r in range(nr + 1) if dots else ():
        for c in range(nc + 1):
            x, y = s(x0 + c * cw), s(y0 + r * rh)
            dr.ellipse([x - s(dots), y - s(dots), x + s(dots), y + s(dots)], fill=grid)
    colors = {"t": TEAL, "o": ORANGE, "w": LOGO["fill_color"], "l": "#7fb6c4"}
    gates = []
    for r, row in enumerate(rows):
        for c, ch in enumerate(row):
            if ch == ".": continue
            n = int(lengths[r][c]) if lengths else 1
            col = colors[ch]
            if playhead is not None and playhead == c and ch == "t": col = "#8fd0e0"
            pw = cw * (1 - gate_w) / 2
            ph = rh * (1 - gate_h) / 2
            gates.append(([s(x0 + c * cw + pw), s(y0 + r * rh + ph),
                           s(x0 + (c + n) * cw - pw), s(y0 + (r + 1) * rh - ph)], col))
    def paint(d):
        for box, col in gates: d.rounded_rectangle(box, s(radius), fill=col)
    if glow_px:
        glow(img, paint, glow_px, 1.2)
    else:
        paint(ImageDraw.Draw(img))

# ---------------------------------------------------------------- variants

BEAT_4x8 = [".t.t.t.t",    # hat
            "..t...t.",    # snare
            "...t.t..",    # perc
            "t...t..t"]    # kick
STAIRS = ["...o", "..t.", ".t..", "t..."]
BEAT_4x8_ACC = [".t.t.t.t",
                "..o...o.",
                "...t.t..",
                "t...t..t"]

VARIANTS = {
    # ---- pads: 2 x 2, pad 4 = Oxo Simple's wave
    "pads_flat":          lambda im: pads(im, "flat"),
    "pads_flat_markers":  lambda im: pads(im, "flat", markers=True),
    "pads_wire":          lambda im: pads(im, "wire", radius=44),
    "pads_teal":          lambda im: pads(im, "teal"),
    "pads_teal_lit":      lambda im: pads(im, "teal", lit=1),
    "pads_grey":          lambda im: pads(im, "grey"),
    "pads_flat_big":      lambda im: pads(im, "flat", size=330, gap=40, radius=34, wave_dots=44),
    # ---- sequencer: dark theme grid + gates
    "seq_4x8_teal":       lambda im: seq(im, BEAT_4x8),
    "seq_4x8_accent":     lambda im: seq(im, BEAT_4x8_ACC),
    "seq_4x8_playhead":   lambda im: seq(im, BEAT_4x8_ACC, playhead=4),
    "seq_4x8_glow":       lambda im: seq(im, BEAT_4x8_ACC, glow_px=14),
    "seq_4x8_mono":       lambda im: seq(im, [".w.w.w.w", "..t...t.", "...w.w..", "w...w..w"]),
    "seq_4x8_lengths":    lambda im: seq(im, ["t.t.t.t.", "..o...o.", ".t....t.", "t...t..."],
                                         lengths=["11111111", "00100010", "02000010", "30003000"]),
    "seq_4x8_narrow":     lambda im: seq(im, BEAT_4x8_ACC, width=1160),
    "seq_2x4_teal":       lambda im: seq(im, [".t.t", "t.tt"], width=1160, gate_h=0.5, radius=14),
    "seq_2x4_accent":     lambda im: seq(im, [".t.o", "t.t."], width=1160, gate_h=0.5, radius=14),
    "seq_4x6_scatter":    lambda im: seq(im, [".t....", "......", "...o..", ".o...t"], width=1240, radius=12),
}

# ---- stairs (the chosen one), grid variations, notes unchanged.
# stairs_* = 1000 wide; stairs2_* = as wide as the logo (the grid box, or for the
# bare one the gates' outer edges, aligned on the OXO's edges).
STAIRS_GRIDS = {
    "grid":              dict(),
    "lines":             dict(cell_bg=False),
    "lines_light":       dict(cell_bg=False, grid="#3e3f45"),
    "lines_open":        dict(cell_bg=False, frame=False),
    "lines_open_light":  dict(cell_bg=False, frame=False, grid="#3e3f45"),
    "dots":              dict(cell_bg=False, frame=False, lines=False, dots=6, grid="#55565c"),
    "bare":              dict(cell_bg=False, frame=False, lines=False),
}
GATE_W = 0.86
for _k, _kw in STAIRS_GRIDS.items():
    _bare = not (_kw.get("lines", True) or _kw.get("frame", True) or _kw.get("dots"))
    _w2 = LOGO["logo_width"] / (1 - (1 - GATE_W) / 2 / len(STAIRS[0]) * 2) if _bare else LOGO["logo_width"]
    for _name, _w in (("seq_4x4_stairs" if _k == "grid" else "stairs_" + _k, 1000), ("stairs2_" + _k, _w2)):
        VARIANTS[_name] = lambda im, kw=_kw, w=_w: seq(im, STAIRS, width=w, radius=12, gate_w=GATE_W, **kw)

def render(name):
    img = Image.new("RGBA", (s(BASE), s(BASE)), rgba(BG))
    draw_logo(img, BASE, S, **LOGO)
    VARIANTS[name](img)
    img = img.convert("RGB").resize((FINAL, FINAL), Image.LANCZOS)
    path = os.path.join(OUT, name + ".png")
    img.save(path)
    return img

def sheet(imgs, cell, out, label=True):
    cols = 4
    rows = -(-len(imgs) // cols)
    pad, lab = cell // 16, (28 if label else 0)
    sh = Image.new("RGB", (cols * (cell + pad) + pad, rows * (cell + pad + lab) + pad), "#2a2a2e")
    dr = ImageDraw.Draw(sh)
    font = ImageFont.load_default(size=20)
    for k, (name, im) in enumerate(imgs):
        x, y = pad + (k % cols) * (cell + pad), pad + (k // cols) * (cell + pad + lab)
        sh.paste(im.resize((cell, cell), Image.LANCZOS), (x, y))
        if label: dr.text((x, y + cell + 4), name, fill="#c8c8d0", font=font)
    sh.save(out)

if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    args = sys.argv[1:]
    tag = ""
    if "--sheet" in args:
        k = args.index("--sheet"); tag = "_" + args[k + 1]; del args[k:k + 2]
    elif args:
        tag = "_selection"
    names = []
    for a in args or ["*"]:
        hit = [n for n in VARIANTS if n == a or (a.endswith("*") and n.startswith(a[:-1]))]
        if not hit: sys.exit(f"unknown variant {a}")
        names += hit
    imgs = [(n, render(n)) for n in names]
    for n, _ in imgs: print(os.path.join(OUT, n + ".png"))
    if len(imgs) > 1:
        sheet(imgs, 360, os.path.join(OUT, f"_sheet{tag}.png"))
        sheet(imgs, 128, os.path.join(OUT, f"_sheet{tag}_small.png"), label=False)
        print(os.path.join(OUT, f"_sheet{tag}.png"))
