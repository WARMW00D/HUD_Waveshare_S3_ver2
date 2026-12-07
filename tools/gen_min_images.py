#!/usr/bin/env python3
"""Generate HUD assistant assets. Run with Python 3 and Pillow."""

from pathlib import Path
from struct import iter_unpack

from PIL import Image, ImageDraw

TOOLS = Path(__file__).resolve().parent
OUT = TOOLS.parent / "HUD_Waveshare_S3_ver2"
SUPERSAMPLE = 4


S4 = 4                         # сглаживание
OX, OY = 44, 154               # начало иконки в координатах рисунка
WI = HI = K = 0           # Размер рамки и масштаб, задаваемые set_scale().
def set_scale(sc):
    global WI, HI, K
    WI, HI = round(1166 * sc), round(902 * sc); K = sc * S4
CX0 = 626                       # ось машины в координатах рисунка

def T(x, y): return ((x - OX) * K, (y - OY) * K)

def own_car(d, cx, top, s):
    """машина как на присланной картинке; s — масштаб относительно «своей» машины"""
    X = lambda x: T(cx + (x - CX0) * s, 0)[0]
    Y = lambda y: T(0, top + (y - 651) * s)[1]
    w = lambda v: max(1, int(round(v * s * K)))
    col = 255
    pts = [(X(CX0 - 250), Y(786)), (X(CX0 - 172), Y(666)), (X(CX0 + 172), Y(666)), (X(CX0 + 250), Y(786))]
    d.line(pts, fill=col, width=w(32), joint="curve")                       # кабина
    for (px, py) in pts:
        r = w(32) / 2; d.ellipse([px - r, py - r, px + r, py + r], fill=col)
    d.rounded_rectangle([X(289), Y(775), X(962), Y(807)], radius=w(16), fill=col)                 # пояс с зеркалами
    d.rounded_rectangle([X(314), Y(790), X(936), Y(978)], radius=w(55), outline=col, width=w(35)) # кузов
    d.rounded_rectangle([X(314), Y(864), X(471), Y(896)], radius=w(16), fill=col)                 # фары-«чёрточки»
    d.rounded_rectangle([X(780), Y(864), X(936), Y(896)], radius=w(16), fill=col)
    d.rounded_rectangle([X(314), Y(950), X(394), Y(1050)], radius=w(20), fill=col)                # колёса-«ножки»
    d.rounded_rectangle([X(856), Y(950), X(936), Y(1050)], radius=w(20), fill=col)

def layer(fn):
    im = Image.new("L", (WI * S4, HI * S4), 0)
    fn(ImageDraw.Draw(im))
    return im.resize((WI, HI), Image.Resampling.LANCZOS)

P = lambda pts: [T(x, y) for x, y in pts]
def lane_l(d): d.polygon(P([(352, 313), (394, 313), (152, 1050), (50, 1050)]), fill=255)
def lane_r(d): d.polygon(P([(902, 313), (860, 313), (1102, 1050), (1204, 1050)]), fill=255)
def lead(d): own_car(d, 626, 160, 0.652)
def own(d): own_car(d, 626, 651, 1.0)
def arcs(d):
    for apex, half, drop, th in ((445, 209, 40, 15), (498, 182, 32, 15), (550, 155, 26, 14), (598, 118, 20, 12)):
        line = [T(626 + half * u, apex + drop * u * u) for u in [i / 24 * 2 - 1 for i in range(25)]]
        d.line(line, fill=255, width=max(1, int(th * K)), joint="curve")

def swa_tri(w=26, h=22):
    im = Image.new("L", (w * 4, h * 4), 0); d = ImageDraw.Draw(im)
    d.polygon([(w * 2, 0), (0, h * 4 - 1), (w * 4 - 1, h * 4 - 1)], fill=255)
    return im.resize((w, h), Image.Resampling.LANCZOS)

def pack4(im):
    w, h = im.size
    px = im.tobytes()
    out = bytearray()
    for y in range(h):
        row = px[y * w:(y + 1) * w]
        for x in range(0, w, 2):
            a = (row[x] + 8) // 17
            b = (row[x + 1] + 8) // 17 if x + 1 < w else 0
            out.append((min(a, 15) << 4) | min(b, 15))
    return bytes(out)

def emit_masks(f, h, items):
    total = 0
    for n, im, in_box in items:
        bb = im.getbbox() or (0, 0, 1, 1)
        c = im.crop(bb)
        data = pack4(c); total += len(data)
        rows = [", ".join(f"0x{b:02x}" for b in data[i:i + 24]) for i in range(0, len(data), 24)]
        f.write(f"static const uint8_t {n}_map[] = {{\n    " + ",\n    ".join(rows) + "\n};\n")
        f.write(f"const lv_img_dsc_t img_{n} = {{\n    .header.cf = LV_IMG_CF_ALPHA_4BIT, .header.always_zero = 0, .header.reserved = 0,\n"
                f"    .header.w = {c.width}, .header.h = {c.height}, .data_size = {len(data)}, .data = {n}_map,\n}};\n\n")
        h.write(f"extern const lv_img_dsc_t img_{n};\n")
        if in_box: h.write(f"#define {n.upper()}_X {bb[0]}\n#define {n.upper()}_Y {bb[1]}\n")
    return total

def acc_set(pre):
    return [(pre + "lane_l", layer(lane_l), True), (pre + "lane_r", layer(lane_r), True), (pre + "lead", layer(lead), True),
            (pre + "arcs", layer(arcs), True), (pre + "own", layer(own), True)]

def mask(size, shapes):
    high = Image.new("L", tuple(n * SUPERSAMPLE for n in size))
    pen = ImageDraw.Draw(high)
    for points, width in shapes:
        points = [(x * SUPERSAMPLE, y * SUPERSAMPLE) for x, y in points]
        if width:
            pen.line(points, fill=255, width=round(width * SUPERSAMPLE), joint="curve")
        else:
            pen.polygon(points, fill=255)
    return high.resize(size, Image.Resampling.LANCZOS)


def emit(f, h, name, im, color_format, data, position=None):
    rows = (", ".join(f"0x{v:02x}" for v in data[i:i + 24]) for i in range(0, len(data), 24))
    f.write(f"static const uint8_t {name}_map[] = {{\n    " + ",\n    ".join(rows) + "\n};\n")
    f.write(
        f"const lv_img_dsc_t img_{name} = {{\n"
        f"    .header.cf = {color_format},\n"
        f"    .header.w = {im.width}, .header.h = {im.height},\n"
        f"    .data_size = sizeof {name}_map, .data = {name}_map,\n}};\n\n"
    )
    h.write(f"extern const lv_img_dsc_t img_{name};\n")
    if position is not None:
        h.write(f"#define {name.upper()}_X {position[0]}\n#define {name.upper()}_Y {position[1]}\n")


def emit_car(f, h, name, im, position=None):
    # LVGL indexed images put 256 BGRA palette entries before the pixel indices.
    indexed = im.quantize(colors=128, method=Image.Quantize.FASTOCTREE)
    palette = bytearray(256 * 4)
    for index, (r, g, b, a) in zip(indexed.tobytes(), iter_unpack("4B", indexed.convert("RGBA").tobytes())):
        palette[4 * index:4 * index + 4] = bytes((b, g, r, a))
    emit(f, h, name, im, "LV_IMG_CF_INDEXED_8BIT", palette + indexed.tobytes(), position)


def door_assets(f, h):
    closed = Image.open(TOOLS / "door_car_closed.png").convert("RGBA")
    opened = Image.open(TOOLS / "door_car_open.png").convert("RGBA")
    emit_car(f, h, "doors_body", closed, (0, 0))

    # Polygons cover the old panel as well as the new opening. Adjacent
    # panels share boundaries so the six states can be composited independently.
    front = [(0, 34), (26, 34), (27, 40), (31, 45), (37, 46), (39, 73), (0, 73)]
    rear = [(0, 73), (39, 73), (39, 101), (33, 108), (0, 108)]
    parts = {
        "fl": front,
        "fr": [(closed.width - x, y) for x, y in front],
        "rl": rear,
        "rr": [(closed.width - x, y) for x, y in rear],
        "hood": [(22, 0), (86, 0), (86, 34), (81, 41), (79, 45), (29, 45), (27, 41), (22, 34)],
        "trunk": [(39, 103), (69, 103), (89, 113), (89, 140), (19, 140), (19, 113)],
    }
    for name, points in parts.items():
        coverage = mask(closed.size, [(points, 0)])
        bounds = coverage.getbbox()
        patch = opened.copy()
        patch.putalpha(coverage)
        emit_car(f, h, "doors_" + name, patch.crop(bounds), bounds)


def main():
    warning = "/* Generated by tools/gen_min_images.py. */\n"
    with (OUT / "hud_min_images.c").open("w") as f, (OUT / "hud_min_images.h").open("w") as h:
        f.write(warning + '#include "hud_min_images.h"\n\n')
        h.write(warning + '#ifndef HUD_MIN_IMAGES_H\n#define HUD_MIN_IMAGES_H\n#include "lvgl.h"\n')
        for prefix, scale, triangle in (("m", 0.135, (26, 22)), ("c", 0.107, (18, 15))):
            set_scale(scale)
            h.write(f"\n#define {prefix.upper()}_ACC_W {WI}\n#define {prefix.upper()}_ACC_H {HI}\n")
            items = acc_set(prefix + "_") + [(prefix + "_swa", swa_tri(*triangle), False)]
            emit_masks(f, h, items)
        door_assets(f, h)
        h.write("\n#endif\n")


if __name__ == "__main__":
    main()
