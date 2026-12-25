"""Generate lib/core/src/assets.cpp: 4-bit anti-aliased fonts and icons.

Fonts: Sofia Sans / Sofia Sans Condensed (SIL OFL 1.1, see tools/fonts/OFL-*.txt).
Icons: SVG paths on a 24x24 grid, stroke width 2, drawn for this project.
To add one, add a line to ICONS and run this file.
"""
import io
import math
import re
from pathlib import Path

from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont
from PIL import Image, ImageChops, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
FONTS = ROOT / "tools" / "fonts"
OUT = ROOT / "lib" / "core" / "src"

# name, file, weight, pixel size, characters (None: all)
DIGITS = "0123456789:%-\u00b0C"
FACES = (
    [(f"fontSemi{n}", "SofiaSans", 600, n, None) for n in (14, 15, 16, 17, 19)]
    + [(f"fontBold{n}", "SofiaSans", 700, n, None) for n in (14, 15, 16, 17, 18, 19, 20)]
    + [("fontBar", "SofiaSans", 700, 12.5, None)]
    + [(f"fontCond{n}", "SofiaSansCondensed", 800, n, None) for n in (24, 28, 32, 52)]
    + [(f"fontNum{n}", "SofiaSansCondensed", 800, n, DIGITS) for n in (29, 34, 36, 50, 70, 80, 84)]
)
CHARS = [chr(c) for c in range(32, 127)] + ["\u00b0"]


MIC = "M9 6a3 3 0 0 1 6 0v5a3 3 0 0 1-6 0zM5 11a7 7 0 0 0 14 0M12 18v3M8 21h8"
SPEAKER = "M3 9v6h4l5 4V5L7 9z"
HEADPHONES = "M4 15v-3a8 8 0 0 1 16 0v3M4 14h3v6H4zM17 14h3v6h-3z"
CROSS = "M6 6l12 12M18 6L6 18"
SLASH = "M3 3l18 18"
CIRCLE = "M3 12a9 9 0 0 1 18 0a9 9 0 0 1-18 0"

# name: path, style, sizes. "slash" cuts a gap and strikes the icon through.
CPU = "M6 6h12v12H6zM10 10h4v4h-4zM9 2v4M15 2v4M9 18v4M15 18v4M2 9h4M2 15h4M18 9h4M18 15h4"
TEMP = "M10 14V5a2 2 0 0 1 4 0v9a4 4 0 1 1-4 0M12 11v6"
RAM = "M2 7h20v9H2zM7 10v3M12 10v3M17 10v3M5 16v3M10 16v3M14 16v3M19 16v3"
GPU = "M2 4v17M2 7h20v10H2M10 12a3 3 0 0 1 6 0a3 3 0 0 1-6 0M5.5 10v4"
GLOBE = CIRCLE + "M3 12h18M12 3c-6 5-6 13 0 18M12 3c6 5 6 13 0 18"
APP = "M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z"
ROBOT = "M5 8h14v12H5zM12 8V3M9 3h6M9 12v3M15 12v3M2 12v4M22 12v4"
ICONS = {
    "Mic": (MIC, "", (26, 32)),
    "MicOff": (MIC, "slash", (26, 32)),
    "All": (SPEAKER + "M15.5 9a4 4 0 0 1 0 6M18.5 6a8 8 0 0 1 0 12", "", (26, 32)),
    "AllOff": (SPEAKER + "M15.5 9a4 4 0 0 1 0 6", "slash", (26, 32)),
    "Deaf": (HEADPHONES, "", (26, 32)),
    "DeafOff": (HEADPHONES + "M9.8 13.6l4.4 4.4M14.2 13.6l-4.4 4.4", "", (26, 32)),
    "Hotkey": ("M2 6h20v12H2zM6 10h1M10 10h1M14 10h1M17.5 10h1M7 14h10", "", (32,)),
    "Cross": (CROSS, "", (24, 32)),
    "Task": ("M3 3v18h18M7 16v-4M12 16V7M17 16v-6", "", (32,)),
    "Play": ("M4 5v14l9-7zM16 5v14M20 5v14", "", (32,)),
    "Pause": ("M8 5v14M16 5v14", "", (32,)),
    "Back": ("M19 5v14l-11-7zM5 5v14", "", (32,)),
    "Skip": ("M5 5v14l11-7zM19 5v14", "", (32,)),
    "Snip": ("M3 8V4h4M17 4h4v4M21 16v4h-4M7 20H3v-4M8 12a4 4 0 0 1 8 0a4 4 0 0 1-8 0", "", (32,)),
    "Screens": ("M2 3h20v14H2zM12 17v4M8 21h8M12.6 6.6a3.5 3.5 0 1 0 3 5a3 3 0 0 1-3-5", "", (32,)),
    "Ai": (ROBOT, "", (18, 20, 22, 24, 26)),
    "Globe": (GLOBE, "", (18, 21, 24)),
    "House": ("M3 11l9-8 9 8M5 9.5V21h5v-6h4v6h5V9.5", "", (18,)),
    "Dots": ("M1.5 12a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0M9.5 12a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0M17.5 12a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0", "fill", (18,)),
    "App": (APP, "", (18, 21, 24)),
    "Cpu": (CPU, "", (15, 16, 18)),
    "Temp": (TEMP, "", (15, 16, 18, 24)),
    "Ram": (RAM, "", (15, 16, 18)),
    "Gpu": (GPU, "", (15, 16, 18, 19, 24)),
    "Need": ("M12 3L2 20h20zM12 9v5M12 16v2", "", (24,)),
    "Done": ("M4 13l5 5L20 6", "", (32,)),
    "Printer": ("M7 8V3h10v5M7 17H3V8h18v9h-4M7 13h10v8H7z", "", (19, 24)),
    "Model": ("M12 2l10 10-10 10L2 12zM12 8l4 4-4 4-4-4z", "", (19, 24)),
    "Disk": ("M3 13l3-9h12l3 9v7H3zM3 13h18M7 17h2", "", (19, 24)),
    "Server": ("M3 4h18v7H3zM3 13h18v7H3zM7 7.5h2M7 16.5h2", "", (19, 24)),
    "Film": ("M3 4h18v16H3zM8 4v16M16 4v16M3 9h5M3 15h5M16 9h5M16 15h5", "", (19, 21, 24)),
    "Warning": ("M12 3L2 20h20zM12 9v5M12 16v2", "", (19, 24)),
    "Backup": ("M4 12a8 8 0 1 0 3-6.2M7 2v4h4M12 8v5h4", "", (19, 24)),
    "Check": ("M4 13l5 5L20 6", "", (19, 24)),
    "Stop": (CIRCLE + "M8.5 8.5l7 7M15.5 8.5l-7 7", "", (19, 24)),
    "Clock": (CIRCLE + "M12 7v5l4 2", "", (19, 24)),
    "Cube": ("M12 2l9 5v10l-9 5-9-5V7zM3 7l9 5 9-5M12 12v10", "", (19, 24)),
}
# the icons that the PC can name serve the More page and the notes
for name in ("Printer", "Disk", "Server", "Warning", "Backup", "Cube", "Model", "Film"):
    path, style, sizes = ICONS[name]
    ICONS[name] = (path, style, tuple(sorted(set(sizes) | {19, 24})))


def pack4(values):
    out = bytearray()
    for i in range(0, len(values), 2):
        hi = (values[i] + 8) // 17
        lo = (values[i + 1] + 8) // 17 if i + 1 < len(values) else 0
        out.append(hi << 4 | lo)
    return out


def load(name, weight, size):
    var = TTFont(FONTS / f"{name}.ttf")
    static = instantiateVariableFont(var, {"wght": weight})
    buf = io.BytesIO()
    static.save(buf)
    buf.seek(0)
    return ImageFont.truetype(buf, size, layout_engine=ImageFont.Layout.BASIC)


def font_data(font, chars=None):
    ascent, descent = font.getmetrics()
    bits = bytearray()
    glyphs = []
    for ch in CHARS:
        adv = round(font.getlength(ch) * 16)
        if chars and ch not in chars and ch != " ":
            glyphs.append((len(bits), 0, 0, 0, 0, adv))
            continue
        box = font.getbbox(ch, anchor="ls")
        x0, y0, x1, y1 = box
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        if ch == " " or not w or not h:
            glyphs.append((len(bits), 0, 0, 0, 0, adv))
            continue
        img = Image.new("L", (w, h), 0)
        ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
        glyphs.append((len(bits), w, h, x0, y0, adv))
        bits += pack4(list(img.tobytes()))
    return ascent, descent, glyphs, bits


def arc_points(p0, rx, ry, rot, large, sweep, p1, steps=48):
    """SVG endpoint arc to points (SVG 1.1 appendix F.6)."""
    phi = math.radians(rot)
    cos, sin = math.cos(phi), math.sin(phi)
    dx, dy = (p0[0] - p1[0]) / 2, (p0[1] - p1[1]) / 2
    x = cos * dx + sin * dy
    y = -sin * dx + cos * dy
    scale = x * x / (rx * rx) + y * y / (ry * ry)
    if scale > 1:
        rx, ry = rx * math.sqrt(scale), ry * math.sqrt(scale)
    num = rx * rx * ry * ry - rx * rx * y * y - ry * ry * x * x
    den = rx * rx * y * y + ry * ry * x * x
    k = math.sqrt(max(0.0, num / den))
    if large == sweep:
        k = -k
    cx_, cy_ = k * rx * y / ry, -k * ry * x / rx
    cx = cos * cx_ - sin * cy_ + (p0[0] + p1[0]) / 2
    cy = sin * cx_ + cos * cy_ + (p0[1] + p1[1]) / 2
    a0 = math.atan2((y - cy_) / ry, (x - cx_) / rx)
    a1 = math.atan2((-y - cy_) / ry, (-x - cx_) / rx)
    span = a1 - a0
    if sweep and span < 0:
        span += 2 * math.pi
    if not sweep and span > 0:
        span -= 2 * math.pi
    pts = []
    for i in range(1, steps + 1):
        a = a0 + span * i / steps
        ex, ey = rx * math.cos(a), ry * math.sin(a)
        pts.append((cos * ex - sin * ey + cx, sin * ex + cos * ey + cy))
    return pts


def bezier(points, steps=16):
    out = []
    for i in range(1, steps + 1):
        t, level = i / steps, points
        while len(level) > 1:
            level = [(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)
                     for a, b in zip(level, level[1:])]
        out.append(level[0])
    return out


def parse_path(d):
    """Return a list of (points, closed) polylines."""
    tokens = re.findall(r"[MmLlHhVvAaCcSsQqTtZz]|-?\d*\.?\d+", d)
    paths, pts, pos, cmd, i = [], [], (0.0, 0.0), "", 0
    handle = None  # last control point, for the S and T shorthands

    def take():
        nonlocal i
        i += 1
        return float(tokens[i - 1])

    def flush(closed=False):
        nonlocal pts
        if len(pts) > 1:
            paths.append((pts, closed))
        pts = []

    while i < len(tokens):
        if tokens[i].isalpha():
            cmd = tokens[i]
            i += 1
            if cmd in "Zz":
                pos = pts[0]
                if math.dist(pts[-1], pos) < 1e-6:
                    pts.pop()
                flush(True)
                pts = [pos]
                continue
        rel = cmd.islower()
        c = cmd.upper()
        bx, by = pos if rel else (0.0, 0.0)
        if c == "M":
            flush()
            pos = (bx + take(), by + take())
            pts = [pos]
            cmd = "l" if rel else "L"
            continue
        if not pts:
            pts = [pos]
        if c in "CSQT":
            mirrored = (2 * pos[0] - handle[0], 2 * pos[1] - handle[1]) if handle else pos
            if c == "C":
                controls = [(bx + take(), by + take()), (bx + take(), by + take())]
            elif c == "S":
                controls = [mirrored, (bx + take(), by + take())]
            elif c == "Q":
                controls = [(bx + take(), by + take())]
            else:
                controls = [mirrored]
            end = (bx + take(), by + take())
            pts += bezier([pos, *controls, end])
            pos, handle = end, controls[-1]
            continue
        handle = None
        if c == "L":
            pos = (bx + take(), by + take())
        elif c == "H":
            pos = (bx + take(), pos[1])
        elif c == "V":
            pos = (pos[0], by + take())
        elif c == "A":
            rx, ry, rot, large, sweep = take(), take(), take(), take(), take()
            end = (bx + take(), by + take())
            pts += arc_points(pos, rx, ry, rot, int(large), int(sweep), end)
            pos = end
            continue
        pts.append(pos)
    flush()
    return paths


def icon_data(d, size, style="", ss=8):
    k = size * ss / 24
    img = Image.new("L", (size * ss, size * ss), 0)
    draw = ImageDraw.Draw(img)

    def poly(points, fill=255):
        draw.polygon([(x * k, y * k) for x, y in points], fill=fill)

    if style == "fill":  # even-odd
        for pts, _ in parse_path(d):
            layer = Image.new("1", img.size, 0)
            ImageDraw.Draw(layer).polygon([(x * k, y * k) for x, y in pts], fill=1)
            img = ImageChops.difference(img, layer.convert("L"))
        return shrink(img, size)

    stroke(parse_path(d), 1.0, poly)  # stroke width 2
    if style == "slash":
        stroke(parse_path(SLASH), 2.8, lambda points: poly(points, 0))
        stroke(parse_path(SLASH), 1.0, poly)
    return shrink(img, size)


def shrink(img, size):
    return pack4(list(img.resize((size, size), Image.Resampling.BOX).tobytes()))


def stroke(paths, half, poly):
    for pts, closed in paths:
        segs = list(zip(pts, pts[1:]))
        if closed:
            segs.append((pts[-1], pts[0]))
        normals = []
        for (ax, ay), (bx, by) in segs:
            length = math.hypot(bx - ax, by - ay)
            if length < 1e-9:
                normals.append(None)
                continue
            ux, uy = (bx - ax) / length, (by - ay) / length
            nx, ny = -uy * half, ux * half
            normals.append((ux, uy, nx, ny))
            poly([(ax + nx, ay + ny), (bx + nx, by + ny), (bx - nx, by - ny), (ax - nx, ay - ny)])
        # miter joins, as SVG draws them by default
        count = len(segs) if closed else len(segs) - 1
        for i in range(count):
            a, b = normals[i], normals[(i + 1) % len(segs)]
            if not a or not b:
                continue
            vx, vy = segs[i][1]
            cross = a[0] * b[1] - a[1] * b[0]
            if abs(cross) < 1e-3:
                continue
            side = -1 if cross > 0 else 1
            p = (vx + side * a[2], vy + side * a[3])
            q = (vx + side * b[2], vy + side * b[3])
            t = ((q[0] - p[0]) * b[1] - (q[1] - p[1]) * b[0]) / cross
            tip = (p[0] + a[0] * t, p[1] + a[1] * t)
            if math.dist(tip, (vx, vy)) <= 4 * half:
                poly([(vx, vy), p, tip, q])
            else:
                poly([(vx, vy), p, q])


def c_bytes(name, data):
    rows = [", ".join(f"0x{b:02x}" for b in data[i:i + 16]) for i in range(0, len(data), 16)]
    return f"static const uint8_t {name}[] = {{\n    " + ",\n    ".join(rows) + "};\n"


def main():
    cpp = ['// Generated by tools/gen_assets.py. Do not edit.\n'
           '// Font data derived from Sofia Sans and Sofia Sans Condensed,\n'
           '// Copyright 2019 The Sofia Sans Project Authors, SIL Open Font License 1.1.\n'
           '#include "assets.h"\n\nnamespace deck {\n']
    hdr = ["// Generated by tools/gen_assets.py. Do not edit.\n#pragma once\n#include <stdint.h>\n\n"
           "namespace deck {\n\n"
           "struct Glyph { uint32_t offset; uint8_t w, h; int8_t x, y; uint16_t adv16; };\n"
           "// Glyphs cover ASCII 32..126, then the degree sign.\n"
           "struct Font { int8_t ascent, descent; const Glyph* glyphs; const uint8_t* bits; };\n\n"
           "constexpr int kGlyphCount = 96;\n"
           "struct Icon { uint8_t size; const uint8_t* bits; };\n"
           "\n"]
    total = 0
    for name, file, weight, size, chars in FACES:
        ascent, descent, glyphs, bits = font_data(load(file, weight, size), chars)
        total += len(bits) + len(glyphs) * 12
        cpp.append(c_bytes(f"{name}Bits", bits))
        rows = ",\n    ".join("{%d, %d, %d, %d, %d, %d}" % g for g in glyphs)
        cpp.append(f"static const Glyph {name}Glyphs[] = {{\n    {rows}}};\n")
        cpp.append(f"const Font {name} = {{{ascent}, {descent}, {name}Glyphs, {name}Bits}};\n\n")
        hdr.append(f"extern const Font {name};  // {file} {weight}, {size} px\n")
    for name, (path, style, sizes) in ICONS.items():
        for size in sizes:
            data = icon_data(path, size, style)
            total += len(data)
            cpp.append(c_bytes(f"icon{name}{size}Bits", data))
            cpp.append(f"const Icon icon{name}{size} = {{{size}, icon{name}{size}Bits}};\n\n")
            hdr.append(f"extern const Icon icon{name}{size};\n")
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "assets.h").write_text("".join(hdr) + "\n}  // namespace deck\n", "utf-8", newline="\n")
    (OUT / "assets.cpp").write_text("".join(cpp) + "}  // namespace deck\n", "utf-8", newline="\n")
    print(f"asset data: {total} bytes")


main()
