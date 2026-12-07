"""Generate static maneuver sprites for the HUD (requires Pillow)."""
from math import cos, sin, pi, hypot
from pathlib import Path
from PIL import Image, ImageDraw

W, H, SS = 128, 112, 5
TARGET = Path(__file__).resolve().parents[1] / "HUD_Waveshare_S3_ver2" / "hud_nav_icon_data.h"


def canvas():
    return Image.new("L", (W * SS, H * SS))


def poly(img, points):
    ImageDraw.Draw(img).polygon([(round(x * SS), round(y * SS)) for x, y in points], fill=255)


def cubic(a, b, c, d):
    points = []
    for step in range(25):
        t = step / 24
        u = 1 - t
        points.append(tuple(u**3*a[i] + 3*u*u*t*b[i] + 3*u*t*t*c[i] + t**3*d[i] for i in range(2)))
    return points


def ribbon(img, path, start, end, tip=None, wing=1.9):
    sides = [[], []]
    lengths = [0]
    for a, b in zip(path, path[1:]):
        lengths.append(lengths[-1] + hypot(b[0]-a[0], b[1]-a[1]))
    for i, (x, y) in enumerate(path):
        ax, ay = path[max(0, i-1)]
        bx, by = tip if tip is not None and i == len(path)-1 else path[min(len(path)-1, i+1)]
        dx, dy = bx-ax, by-ay
        if tip is not None and i == len(path)-1:
            dx, dy = bx-x, by-y
        k = (start + (end-start) * lengths[i] / lengths[-1]) / max(.001, hypot(dx, dy))
        sides[0].append((x-dy*k, y+dx*k))
        sides[1].append((x+dy*k, y-dx*k))
    poly(img, sides[0] + sides[1][::-1])
    if tip is not None:
        x, y = path[-1]
        a, b = sides[0][-1], sides[1][-1]
        poly(img, [(x+(a[0]-x)*wing,y+(a[1]-y)*wing), tip,
                   (x+(b[0]-x)*wing,y+(b[1]-y)*wing)])


def plain(kind):
    img = canvas()
    if kind == "straight":
        ribbon(img, [(64, 101), (64, 30)], 10, 4.8, (64, 9), 2)
    if kind == "turn":
        # Rounded 90° elbow with a long, level upper stroke.
        p = [(64, 101)] + cubic((64, 51), (64, 42), (59, 39), (49, 39)) + [(26, 39)]
        ribbon(img, p, 10.5, 5.3, (6, 39), 2)
    if kind == "slight":
        p = [(70, 101), (70, 74)] + cubic((70, 71), (70, 57), (54, 43), (35, 29))
        ribbon(img, p, 10, 5, (22, 18))
    if kind == "sharp":
        p = [(70, 101), (70, 57)] + cubic((70, 56), (70, 24), (43, 26), (31, 41)) + [(23, 50)]
        ribbon(img, p, 10, 5, (10, 65))
    if kind == "uturn":
        p = [(81, 102), (79, 45)] + cubic((79, 44), (79, 19), (37, 17), (30, 43)) + [(25, 61)]
        ribbon(img, p, 10.5, 6, (20, 79), 1.8)
    if kind == "exit":
        p = [(76, 101), (74, 73)] + cubic((74, 70), (72, 53), (55, 39), (35, 32))
        ribbon(img, p, 10, 5.4, (17, 26))
    if kind == "flag":
        poly(img, [(43, 16), (49, 16), (49, 99), (43, 99)])
        for y in range(3):
            for x in range(4):
                if (x + y) % 2 == 0:
                    left, top = 49 + 9*x, 16 + 9*y
                    poly(img, [(left, top), (left+9, top), (left+9, top+9), (left, top+9)])
    return img


def ring_point(theta, radius=1):
    return 64 - 34 * radius * sin(theta), 51 - 23 * radius * cos(theta)


def ring_base():
    img = canvas()
    img_draw = ImageDraw.Draw(img)
    for r, fill in ((1.15, 255), (.85, 0)):
        img_draw.ellipse(tuple(round(v*SS) for v in (64-34*r, 51-23*r, 64+34*r, 51+23*r)), fill=fill)
    return img


def ring_exit(theta):
    # Radial exit whose tip stays within the sprite, including the near side.
    x, y = ring_point(theta)
    dx, dy = x-64, y-51
    norm = hypot(dx, dy)
    dx, dy = dx/norm, dy/norm
    neck = (x + 10*dx, y + 10*dy)
    tip = (x + 22*dx, y + 22*dy)
    return neck, tip


def ring_arm(sector):
    img = canvas()
    theta = sector*pi/8
    neck, tip = ring_exit(theta)
    stop = tuple((a+b)/2 for a,b in zip(neck,tip))
    ribbon(img, [ring_point(theta, .99), stop], 4.3, 3.2)
    return img


def ring_route(sector):
    img = canvas()
    theta = sector*pi/8
    sweep = (theta-pi) % (2*pi) or 2*pi
    trim = min(.43, sweep*.37)
    first, last = pi+trim, pi+sweep-trim
    if sector == 8:
        # Rückfahrt: ring path finishes parallel to the entry, each on one side.
        start_x = 56
        neck, tip = (73, 91), (73, 107)
    else:
        start_x = 64
        neck, tip = ring_exit(theta)
    start, end = ring_point(first), ring_point(last)
    after = ring_point(last+.14)
    before = ring_point(first-.15)
    p = [(start_x, 103)] + cubic((start_x, 85), (start_x, 76), before, start)
    p += [ring_point(first+(last-first)*i/40) for i in range(1, 41)]
    p += cubic(end, after, ring_point(theta, 1.2) if sector != 8 else (73, 79), neck)[1:]
    ribbon(img, p, 7.5, 3.7, tip, 2.15)
    return img


def ring_ahead():
    img = canvas()
    ribbon(img, [(64, 103), (64, 89)], 7.5, 4.2, (64, 72))
    return img


def branch(course):
    img = canvas()
    if course == 0:
        ribbon(img, [(64, 73), (64, 31)], 5, 3.1, (64, 16), 1.8)
    else:
        tips = [(24, 21), (11, 48), (22, 78)]
        tip = tips[course-1]
        end = (tip[0]+10, tip[1]+(8 if course==1 else 0))
        ribbon(img, cubic((64, 74), (60, 53), (end[0]+12, end[1]), end), 4.5, 3, tip, 1.65)
    return img


def encode(img):
    pixels = img.resize((W,H), Image.Resampling.BOX).tobytes()
    data = []
    run = 0
    prev = pixels[0]
    for value in pixels:
        if value != prev or run == 255:
            data.extend((run, prev))
            prev, run = value, 0
        run += 1
    data.extend((run, prev))
    return data


def main():
    sprites = {f"icon_{kind}": plain(kind) for kind in
               ("straight", "slight", "turn", "sharp", "uturn", "exit", "flag")}
    sprites.update(ring_base=ring_base(), ring_ahead=ring_ahead())
    sprites.update({f"ring_route_{i}": ring_route(i) for i in range(16)})
    sprites.update({f"ring_arm_{i}": ring_arm(i) for i in range(16) if i != 8})
    sprites.update({f"branch_{i}": branch(i) for i in range(4)})
    lines = ["/* Generated by tools/gen_nav_icons.py. Coverage spans: count, alpha. */",
             f"enum {{ NAV_ICON_W = {W}, NAV_ICON_H = {H} }};", ""]
    for name, img in sprites.items():
        data = encode(img)
        lines.append(f"static const uint8_t {name}[] = {{")
        for i in range(0,len(data),24):
            lines.append("    " + ", ".join(map(str,data[i:i+24])) + ",")
        lines.extend(("};", ""))
    lines += ["static const uint8_t *const ring_routes[16] = {",
              "    " + ", ".join(f"ring_route_{i}" for i in range(8)) + ",",
              "    " + ", ".join(f"ring_route_{i}" for i in range(8,16)) + ",", "};", "",
              "static const uint8_t *const ring_arms[16] = {",
              "    " + ", ".join(f"ring_arm_{i}" for i in range(8)) + ",",
              "    NULL, " + ", ".join(f"ring_arm_{i}" for i in range(9,16)) + ",", "};", "",
              "static const uint8_t *const branches[4] = {branch_0, branch_1, branch_2, branch_3};", ""]
    TARGET.write_text("\n".join(lines))


if __name__ == "__main__":
    main()
