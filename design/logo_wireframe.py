#!/usr/bin/env python3
"""Render oxo_outline.svg as a "wireframe": thin lines + dots at a fixed interval.

    python3 design/logo_wireframe.py --interval 40 --out design/out/oxo_wire_40.png

Only needs Pillow. Path parser handles M/L/Q/Z (what the outline uses).
"""
import argparse, math, os, re, sys
from PIL import Image, ImageDraw

# ---------- SVG path -> list of closed polylines (flattened) ----------

def parse_path(d, curve_steps=48):
    toks = re.findall(r"[MLQZ]|-?\d*\.?\d+(?:e-?\d+)?", d)
    i, cur, subpaths, pts = 0, (0.0, 0.0), [], []
    def num():
        nonlocal i
        v = float(toks[i]); i += 1; return v
    while i < len(toks):
        c = toks[i]; i += 1
        if c == "M":
            if pts: subpaths.append(pts)
            cur = (num(), num()); pts = [cur]
        elif c == "L":
            cur = (num(), num()); pts.append(cur)
        elif c == "Q":
            cx, cy, x, y = num(), num(), num(), num()
            x0, y0 = cur
            for s in range(1, curve_steps + 1):
                t = s / curve_steps; u = 1 - t
                pts.append((u*u*x0 + 2*u*t*cx + t*t*x, u*u*y0 + 2*u*t*cy + t*t*y))
            cur = (x, y)
        elif c == "Z":
            if pts and pts[0] != pts[-1]: pts.append(pts[0])
            subpaths.append(pts); pts = []; cur = subpaths[-1][0]
    if pts: subpaths.append(pts)
    return subpaths

def _resample_open(poly, interval, include_end):
    """Evenly spaced points along an open polyline, step adjusted so it lands on both ends."""
    seg = [math.dist(poly[k], poly[k+1]) for k in range(len(poly)-1)]
    total = sum(seg)
    n = max(1, round(total / interval))
    step = total / n
    out, k, acc = [], 0, 0.0
    for j in range(n + (1 if include_end else 0)):
        target = min(j * step, total)
        while k < len(seg) - 1 and acc + seg[k] < target:
            acc += seg[k]; k += 1
        t = (target - acc) / seg[k] if seg[k] else 0
        (x0, y0), (x1, y1) = poly[k], poly[k+1]
        out.append((x0 + (x1-x0)*t, y0 + (y1-y0)*t))
    return out

def _corner_indexes(poly, min_angle_deg):
    """Indexes of vertices where the direction changes by more than min_angle_deg."""
    n = len(poly) - 1  # closed: last == first
    idx = []
    for k in range(n):
        a, b, c = poly[k-1], poly[k], poly[(k+1) % n]
        v1 = (b[0]-a[0], b[1]-a[1]); v2 = (c[0]-b[0], c[1]-b[1])
        l1, l2 = math.hypot(*v1), math.hypot(*v2)
        if not l1 or not l2: continue
        cosang = max(-1, min(1, (v1[0]*v2[0] + v1[1]*v2[1]) / (l1*l2)))
        if math.degrees(math.acos(cosang)) >= min_angle_deg: idx.append(k)
    return idx

def resample(poly, interval, corner_angle=None):
    """Points along a closed polyline every ~`interval` units.
    With corner_angle set, every sharp vertex gets a dot and the spacing is
    adjusted per edge so the wireframe hugs the corners."""
    if corner_angle is None:
        return _resample_open(poly, interval, include_end=False)
    corners = _corner_indexes(poly, corner_angle)
    if len(corners) < 2:
        return _resample_open(poly, interval, include_end=False)
    n = len(poly) - 1
    out = []
    for c0, c1 in zip(corners, corners[1:] + [corners[0] + n]):
        piece = [poly[k % n] for k in range(c0, c1 + 1)]
        out += _resample_open(piece, interval, include_end=False)
    return out

# ---------- rendering ----------

def render(svg_file, out, interval, width, line_width, dot_radius, margin,
           bg, line_color, dot_color, supersample, corner_angle):
    d = re.search(r'\bd="([^"]+)"', open(svg_file).read()).group(1)
    subpaths = parse_path(d)
    xs = [p[0] for sp in subpaths for p in sp]; ys = [p[1] for sp in subpaths for p in sp]
    minx, maxx, miny, maxy = min(xs), max(xs), min(ys), max(ys)
    bw, bh = maxx - minx, maxy - miny
    scale = (width - 2*margin) / bw
    height = int(round(bh * scale + 2*margin))
    S = supersample
    img = Image.new("RGB", (width*S, height*S), bg)
    dr = ImageDraw.Draw(img)
    def tx(p): return ((p[0]-minx)*scale*S + margin*S, (p[1]-miny)*scale*S + margin*S)
    lw = max(1, round(line_width * S)); r = dot_radius * S
    for sp in subpaths:
        pts = [tx(p) for p in resample(sp, interval, corner_angle)]
        dr.line(pts + [pts[0]], fill=line_color, width=lw, joint="curve")
        for x, y in pts:
            dr.ellipse([x-r, y-r, x+r, y+r], fill=dot_color)
    img = img.resize((width, height), Image.LANCZOS)
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    img.save(out)
    print(f"{out}  {width}x{height}  interval={interval}  dots={sum(len(resample(sp, interval, corner_angle)) for sp in subpaths)}")

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--svg", default=os.path.join(os.path.dirname(__file__), "oxo_outline.svg"))
    ap.add_argument("--out", default="design/out/oxo_wire.png")
    ap.add_argument("--interval", type=float, default=40, help="dot spacing in SVG units (path is ~3032 wide)")
    ap.add_argument("--width", type=int, default=4096, help="output png width")
    ap.add_argument("--line-width", type=float, default=1.5, help="px in output")
    ap.add_argument("--dot-radius", type=float, default=4.0, help="px in output")
    ap.add_argument("--margin", type=int, default=200, help="px in output")
    ap.add_argument("--bg", default="#0d0d0f")
    ap.add_argument("--line", default="#8a8a8e")
    ap.add_argument("--dot", default="#d0d0d4")
    ap.add_argument("--supersample", type=int, default=4)
    ap.add_argument("--corner-angle", type=float, default=25,
                    help="force a dot on vertices sharper than this (deg); 0 = plain arc-length spacing")
    a = ap.parse_args()
    render(a.svg, a.out, a.interval, a.width, a.line_width, a.dot_radius, a.margin,
           a.bg, a.line, a.dot, a.supersample, a.corner_angle or None)
