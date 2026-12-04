#!/usr/bin/env python3
"""
gen_hud_images.py — генератор графики HUD (маски ALPHA_8BIT для LVGL 8)
------------------------------------------------------------------------------
Все картинки — одноцветные маски прозрачности (LV_IMG_CF_ALPHA_8BIT). Цвет
задаётся в прошивке стилем img_recolor, поэтому одна маска даёт и зелёную,
и красную мигалку.

Выход: HUD_Waveshare_S3_ver2/hud_images.c / hud_images.h.
Запуск из корня репозитория: python3 tools/gen_hud_images.py   (нужен Pillow)
"""
import math, os
from PIL import Image, ImageDraw

S = 8                      # суперсэмплинг
TOOLS = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(TOOLS, "..", "HUD_Waveshare_S3_ver2")      # папка скетча

def canvas(w, h):
    return Image.new("L", (w * S, h * S), 0)

def down(img, w, h):
    return img.resize((w, h), Image.LANCZOS)

def P(pts):
    return [(x * S, y * S) for x, y in pts]

# ---------------------------------------------------------------- мигалки ----
BW = BH = 46

def arrow_shape(d, grow=0.0):
    """Стрелка влево в стиле контрольной лампы: треугольная голова + хвост."""
    g = grow
    cy = BH / 2
    tip, neck, tail = 4 - g, 22, 42 + g
    head_h, shaft_h = 19 + g, 7.5 + g
    pts = [(tip, cy), (neck + g * 0.4, cy - head_h), (neck + g * 0.4, cy - shaft_h),
           (tail, cy - shaft_h), (tail, cy + shaft_h), (neck + g * 0.4, cy + shaft_h),
           (neck + g * 0.4, cy + head_h)]
    d.polygon(P(pts), fill=255)

def blinker_masks():
    fill = canvas(BW, BH); arrow_shape(ImageDraw.Draw(fill))
    outl = canvas(BW, BH); arrow_shape(ImageDraw.Draw(outl), grow=2.6)
    # мягкий блик сверху на заливке (яркость через альфу: 1.0 -> 0.82 к низу)
    grad = Image.linear_gradient("L").resize((BW * S, BH * S)).point(lambda v: 255 - int(v * 0.18))
    fill = Image.composite(grad, Image.new("L", fill.size, 0), fill)
    return down(outl, BW, BH), down(fill, BW, BH)

# ---------------------------------------------------------------- значки -----
def presense_tri():
    """Предупреждающий треугольник со скруглёнными углами и вырезанным '!'.
    Скругление: внутренний треугольник + обводка толщиной 2r (сумма Минковского)."""
    W, H = 92, 80
    r = 5.0
    m = canvas(W, H); d = ImageDraw.Draw(m)
    A, B, C = (W / 2, 1.5 + r * 1.9), (W - 1.5 - r * 1.1, H - 1.5 - r), (1.5 + r * 1.1, H - 1.5 - r)
    d.polygon(P([A, B, C]), fill=255)
    d.line(P([A, B, C, A]), fill=255, width=int(2 * r * S), joint="curve")
    for x, y in (A, B, C):
        d.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill=255)
    cx = W / 2
    d.polygon(P([(cx - 5.2, 24), (cx + 5.2, 24), (cx + 3.4, 54), (cx - 3.4, 54)]), fill=0)
    d.ellipse([(cx - 5) * S, 59 * S, (cx + 5) * S, 69 * S], fill=0)
    return down(m, W, H)

def text_mask(text, px):
    from PIL import ImageFont
    fp = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fonts", "Montserrat-Bold.ttf")
    f = ImageFont.truetype(fp, px * S)
    im = Image.new("L", (len(text) * px * S, px * 2 * S), 0)
    ImageDraw.Draw(im).text((2 * S, 2 * S), text, font=f, fill=255)
    im = im.crop(im.getbbox())
    return im.resize((round(im.width / S), round(im.height / S)), Image.LANCZOS)

def sign_car():
    """Машина сзади, залитая — для знака «обгон запрещён» (3.20)."""
    W, H = 18, 15
    m = canvas(W, H); d = ImageDraw.Draw(m)
    cx = W / 2
    d.polygon(P([(cx - 5.5, 6.5), (cx - 4, 1), (cx + 4, 1), (cx + 5.5, 6.5)]), fill=255)       # кабина
    d.polygon(P([(cx - 4.0, 5.8), (cx - 3, 2.2), (cx + 3, 2.2), (cx + 4.0, 5.8)]), fill=0)     # стекло
    rrect(d, (0.5, 6, W - 0.5, 12.5), 1.5, fill=255)                                          # кузов
    for sx in (-1, 1):
        x = cx + sx * 6
        d.rectangle([(x - 1.6) * S, 8 * S, (x + 1.6) * S, 9.6 * S], fill=0)                   # фонари
        rrect(d, (x - 1.8, 11.5, x + 1.8, 14.8), 0.6, fill=255)                                # колёса
    return down(m, W, H)

def cam_icon():
    """Значок «фотовидеофиксация»: фотоаппарат с объективом из колец и вспышкой (свой рисунок, без рамки)."""
    W, H = 38, 29
    m = canvas(W, H); d = ImageDraw.Draw(m)
    def disc(cx, cy, r, v):
        d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=v)
    rrect(d, (0.4, 9.0, 30.0, 27.8), 2.0, fill=255)                # корпус
    rrect(d, (14.6, 5.6, 19.0, 9.6), 0.5, fill=255)                # видоискатель
    d.ellipse([2.6 * S, 12.0 * S, 7.4 * S, 14.4 * S], fill=0)      # окошко слева
    cx, cy = 24.6, 18.6
    disc(cx, cy, 10.6, 0)                                          # светлый зазор вокруг объектива
    disc(cx, cy, 9.2, 255); disc(cx, cy, 7.0, 0)                   # внешнее кольцо
    disc(cx, cy, 5.6, 255); disc(cx, cy, 3.9, 0)                   # среднее кольцо
    disc(cx, cy, 2.7, 255)                                         # зрачок
    pts = []                                                       # вспышка — семилучевая звезда
    for k in range(14):
        r = 5.0 if k % 2 == 0 else 2.3
        a = math.radians(-100 + k * 360 / 14)
        pts.append((33.0 + r * math.cos(a), 5.2 + r * math.sin(a)))
    d.polygon(P(pts), fill=255)
    return down(m, W, H)

def lim_mask():
    """Лимитер: надпись LIM (Montserrat Bold, OFL)."""
    from PIL import ImageFont
    fp = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fonts", "Montserrat-Bold.ttf")
    f = ImageFont.truetype(fp, 18 * S)
    im = Image.new("L", (60 * S, 30 * S), 0)
    ImageDraw.Draw(im).text((2 * S, 2 * S), "LIM", font=f, fill=255)
    im = im.crop(im.getbbox())
    return im.resize((round(im.width / S), round(im.height / S)), Image.LANCZOS)

def c_array(name, img):
    w, h = img.size
    data = list(img.tobytes())
    rows = []
    for i in range(0, len(data), 24):
        rows.append("    " + ",".join(f"0x{v:02x}" for v in data[i:i + 24]) + ",")
    return (f"static const uint8_t {name}_map[] = {{\n" + "\n".join(rows) + "\n};\n"
            f"const lv_img_dsc_t {name} = {{\n"
            f"    .header.cf = LV_IMG_CF_ALPHA_8BIT, .header.always_zero = 0, .header.reserved = 0,\n"
            f"    .header.w = {w}, .header.h = {h}, .data_size = {w * h}, .data = {name}_map,\n}};\n\n")

ICON_SRC = os.environ.get("HUD_ICON_DIR", os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons"))

def main():
    items = []
    outl, fill = blinker_masks()
    items += [("img_blink_l_outline", outl), ("img_blink_l_fill", fill),
              ("img_blink_r_outline", outl.transpose(Image.FLIP_LEFT_RIGHT)),
              ("img_blink_r_fill", fill.transpose(Image.FLIP_LEFT_RIGHT))]

    lim_icon = lim_mask()
    items.append(("img_limiter", lim_icon))
    items.append(("img_presense_tri", presense_tri()))
    items.append(("img_sign_car", sign_car()))
    items.append(("img_cam_icon", cam_icon()))
    items.append(("img_presense_txt", text_mask("PreSense", 22)))

    with open(os.path.join(OUT, "hud_images.c"), "w") as f:
        f.write("/* Сгенерировано tools/gen_hud_images.py — не править вручную */\n")
        f.write("#define LV_LVGL_H_INCLUDE_SIMPLE\n#include \"lvgl.h\"\n\n")
        for n, im in items: f.write(c_array(n, im))
    with open(os.path.join(OUT, "hud_images.h"), "w") as f:
        f.write("/* Сгенерировано tools/gen_hud_images.py — не править вручную */\n"
                "#ifndef HUD_IMAGES_H\n#define HUD_IMAGES_H\n#include \"lvgl.h\"\n\n")
        for n, _ in items: f.write(f"LV_IMG_DECLARE({n});\n")
        f.write("\n#endif\n")

    total = sum(im.size[0] * im.size[1] for _, im in items)
    print(f"картинок {len(items)}, данных {total} байт")

if __name__ == "__main__":
    main()
