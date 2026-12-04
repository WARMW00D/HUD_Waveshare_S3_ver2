#!/usr/bin/env python3
"""Generate HUD assistant assets. Run with Python 3 and Pillow."""

from pathlib import Path
from struct import iter_unpack

from PIL import Image, ImageChops, ImageDraw, ImageFilter

TOOLS = Path(__file__).resolve().parent
OUT = TOOLS.parent / "HUD_Waveshare_S3_ver2"
SUPERSAMPLE = 4
SWA_PAD = 3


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


def neon(core, hollow=False):
    def blur(radius, gain):
        return core.filter(ImageFilter.GaussianBlur(radius)).point(
            lambda value: min(255, round(value * gain))
        )

    halo = ImageChops.add(blur(1.15, .66), blur(2.05, .72))
    if hollow:
        interior = core.filter(ImageFilter.MinFilter(3)).point(lambda value: value // 2)
        return ImageChops.subtract(ImageChops.add(core, halo), interior)
    return ImageChops.add(core, halo)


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


def emit_neon(f, h, name, core, in_box=True, hollow=False):
    im = neon(core, hollow).point(lambda value: value if value >= 3 else 0)
    bounds = im.getbbox() if in_box else None
    if bounds:
        im = im.crop(bounds)
    emit(f, h, name, im, "LV_IMG_CF_ALPHA_8BIT", im.tobytes(), bounds)


def emit_car(f, h, name, im, position=None):
    # LVGL indexed images put 256 BGRA palette entries before the pixel indices.
    indexed = im.quantize(colors=128, method=Image.Quantize.FASTOCTREE)
    palette = bytearray(256 * 4)
    for index, (r, g, b, a) in zip(indexed.tobytes(), iter_unpack("4B", indexed.convert("RGBA").tobytes())):
        palette[4 * index:4 * index + 4] = bytes((b, g, r, a))
    emit(f, h, name, im, "LV_IMG_CF_INDEXED_8BIT", palette + indexed.tobytes(), position)


def tint(im, gains):
    channels = [ch.point(lambda value: min(255, round(value * gain)))
                for ch, gain in zip(im.split()[:3], gains)]
    return Image.merge("RGBA", (*channels, im.getchannel("A")))


def car_variants():
    own = Image.open(TOOLS / "assist_car.png").convert("RGBA")
    lit = own.copy()
    pen = ImageDraw.Draw(lit)
    pen.line([(4, 40), (9, 42), (17, 43)], fill=(218, 42, 52, 255), width=1)
    pen.line([(40, 43), (48, 42), (54, 40)], fill=(218, 42, 52, 255), width=1)
    grey = tint(own, (.61, .61, .61))
    lead = own.resize((33, 30), Image.Resampling.LANCZOS)
    red = tint(lead, (1.15, .13, .15))
    return lit, grey, lead, red


def layout(f, h, prefix, size, triangle, cars):
    w, height = size
    sx, sy = w / 157, height / 122
    h.write(f"\n#define {prefix.upper()}_ACC_W {w}\n#define {prefix.upper()}_ACC_H {height}\n")

    lane = [(2, 120), (13, 95), (24, 70), (34, 45), (44, 22)]
    for name, points in (
        ("lane_l", lane),
        ("lane_r", [(156 - x, y) for x, y in lane]),
    ):
        shapes = [([(x * sx, y * sy) for x, y in points], 2.45 * sx)]
        emit_neon(f, h, f"{prefix}_{name}", mask(size, shapes))

    arcs = []
    for half, top, drop in ((17, 39, 6), (11, 47, 4)):
        points = [((78 + half * t) * sx, (top + drop * t * t) * sy)
                  for t in (i / 10 - 1 for i in range(21))]
        arcs.append((points, 1.5 * sx))
    emit_neon(f, h, f"{prefix}_arcs", mask(size, arcs))

    tw, th = triangle
    if prefix == "m":
        h.write(f"#define M_SWA_W {tw}\n")
    p = SWA_PAD
    points = [(p + (tw - 1) / 2, p), (p, p + th - 1), (p + tw - 1, p + th - 1)]
    emit_neon(f, h, f"{prefix}_swa", mask((tw + p * 2, th + p * 2), [(points, 0)]),
              in_box=False, hollow=True)

    lit, grey, lead, red = cars
    for name, im, top, position in (
        ("own", lit, 59, True), ("own_grey", grey, 59, False),
        ("lead", lead, 0, True), ("lead_red", red, 0, False),
    ):
        dims = round(im.width * sx), round(im.height * sy)
        sprite = im.resize(dims, Image.Resampling.LANCZOS)
        origin = ((w - dims[0]) // 2, round(top * sy)) if position else None
        emit_car(f, h, f"{prefix}_{name}", sprite, origin)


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
        h.write(f"\n#define HUD_SWA_HALO_PAD {SWA_PAD}\n")
        cars = car_variants()
        layout(f, h, "m", (157, 122), (26, 22), cars)
        layout(f, h, "c", (125, 97), (18, 15), cars)
        door_assets(f, h)
        h.write("\n#endif\n")


if __name__ == "__main__":
    main()
