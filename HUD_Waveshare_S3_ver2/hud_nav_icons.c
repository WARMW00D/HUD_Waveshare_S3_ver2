#include "hud_nav_icons.h"
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
#include "hud_nav_icon_data.h"

typedef struct {
    const uint8_t *route;
    uint16_t branches;
    bool mirror, circle;
} Maneuver;

typedef struct {
    uint8_t pixels[NAV_ICON_W * NAV_ICON_H * LV_IMG_PX_SIZE_ALPHA_BYTE];
    uint8_t foreground[NAV_ICON_W * NAV_ICON_H];
    uint8_t background[NAV_ICON_W * NAV_ICON_H];
} Sprite;

static Sprite *sprite;
static lv_img_dsc_t image;
static lv_area_t last_bounds;
static Maneuver last;

static unsigned sector(uint8_t angle)
{
    return ((angle + 8u) >> 4) & 15;
}

static bool has_maneuver(uint8_t main)
{
    return main != 0 && main != 1 && main != 0x09 && main != 0x0A;
}

static uint8_t exit_course(uint8_t main, uint8_t course)
{
    if (main == 0x0F || main == 0x10 || !course || course == HUD_NAV_NO_COURSE)
        return (main == 0x0F || main == 0x13) ? 4 : 1;
    return course;
}

uint8_t hud_nav_next_shape(uint8_t main, uint8_t dir)
{
    if (!has_maneuver(main)) return HUD_NAV_NO_COURSE;
    uint8_t course = hud_nav_course(dir);
    switch (main) {
    case 0x03: return HUD_NAV_NEXT_FLAG;
    case 0x0B: return 0;
    case 0x19: return dir > 128 ? HUD_NAV_NEXT_UTURN_R : HUD_NAV_NEXT_UTURN_L;
    case 0x0D: case 0x1C:
        return dir == 128 ? HUD_NAV_NEXT_UTURN_L : course;
    case 0x0F: case 0x10: case 0x13: case 0x14:
        return exit_course(main, course);
    case 0x15: case 0x16: case 0x1A: case 0x1B:
        return dir == HUD_NAV_NO_COURSE ? HUD_NAV_NO_COURSE : HUD_NAV_NEXT_RING;
    case 0x1D: return HUD_NAV_NEXT_RING_AHEAD;
    default: return course;
    }
}

const char *hud_nav_instruction(const HudData *d, bool english)
{
    uint8_t course = hud_nav_course(d->man_dir);
    if (!has_maneuver(d->man_main)) return NULL;
    switch (d->man_main) {
    case 0x03:
        return english ? "Destination ahead" : "Вы приближаетесь к цели";
    case 0x0B:
        return english ? "Continue straight" : "Двигайтесь прямо";
    case 0x0D: case 0x1C:
        if (d->man_dir == 128) return english ? "Make a U-turn" : "Развернитесь";
        break;
    case 0x0F: case 0x10: case 0x13: case 0x14:
        if (exit_course(d->man_main, course) >= 4)
            return english ? "Take the exit on the right" : "Сверните на съезд справа";
        return english ? "Take the exit on the left" : "Сверните на съезд слева";
    case 0x15: case 0x16: case 0x1A: case 0x1B:
        return english ? "Follow the route at the roundabout" : "На кольце следуйте маршруту";
    case 0x19:
        return english ? "Make a U-turn" : "Развернитесь";
    case 0x1D:
        return english ? "Approach the roundabout" : "Приближаетесь к кольцу";
    }
    if (course == HUD_NAV_NO_COURSE)
        return english ? "Follow navigation guidance" : "Следуйте указаниям навигатора";
    if (course == 0) return english ? "Continue straight" : "Двигайтесь прямо";
    if (course == 1) return english ? "Bear left" : "Держитесь левее";
    if (course == 4) return english ? "Bear right" : "Держитесь правее";
    if (course < 4) return english ? "Turn left" : "Поверните налево";
    return english ? "Turn right" : "Поверните направо";
}

static Maneuver select_maneuver(const HudData *d)
{
    static const uint8_t *const turns[] = {icon_straight, icon_slight, icon_turn, icon_sharp};
    Maneuver m = {0};
    uint8_t course = hud_nav_course(d->man_dir);
    if (!has_maneuver(d->man_main)) return m;
    switch (d->man_main) {
    case 0x03: m.route = icon_flag; return m;
    case 0x19:
        m.route = icon_uturn;
        m.mirror = d->man_dir > 128;
        return m;
    case 0x0D: case 0x1C:
        if (d->man_dir == 128) {
            m.route = icon_uturn;
            return m;
        }
        break;
    case 0x0B: course = 0; break;
    case 0x0F: case 0x10: case 0x13: case 0x14:
        course = exit_course(d->man_main, course);
        m.route = icon_exit;
        break;
    case 0x15: case 0x16: case 0x1A: case 0x1B: case 0x1D: {
        if (d->man_main != 0x1D && d->man_dir == HUD_NAV_NO_COURSE) return m;
        m.circle = true;
        m.mirror = d->man_main == 0x16 || d->man_main == 0x1B;
        unsigned active = sector(d->man_dir);
        unsigned reference = m.mirror ? (16u - active) & 15 : active;
        m.route = d->man_main == 0x1D ? ring_ahead : ring_routes[reference];
        for (unsigned i = 0; i < LV_MIN(d->man_side_n, HUD_NAV_MAX_SIDE_STREETS); ++i) {
            if (d->man_side[i] == 255) continue;
            unsigned side = sector(d->man_side[i]);
            if (side != 8 && (d->man_main == 0x1D || side != active))
                m.branches |= 1u << side;
        }
        return m;
    }
    default: break;
    }
    if (course == HUD_NAV_NO_COURSE) return m;
    m.mirror = course >= 4;
    if (!m.route) m.route = turns[m.mirror ? course - 3 : course];
    if (d->man_main != HUD_NAV_OFFROAD) {
        for (unsigned i = 0; i < LV_MIN(d->man_side_n, HUD_NAV_MAX_SIDE_STREETS); ++i) {
            uint8_t side = hud_nav_course(d->man_side[i]);
            if (side < HUD_NAV_COURSES && side != course) m.branches |= 1u << side;
        }
    }
    return m;
}

static bool allocate_sprite(void)
{
    if (sprite) return true;
#ifdef ESP_PLATFORM
    sprite = heap_caps_malloc(sizeof *sprite, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!sprite) return false;
#else
    static Sprite storage;
    sprite = &storage;
#endif
    image.header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA;
    image.header.w = NAV_ICON_W;
    image.header.h = NAV_ICON_H;
    image.data_size = sizeof sprite->pixels;
    image.data = sprite->pixels;
    return true;
}

/* Читаем готовые растры. Зеркалим строки, чтобы левый и правый символы имели одинаковый ракурс. */
static void unpack(const uint8_t *spans, uint8_t *mask, bool mirror)
{
    unsigned i = 0;
    while (i < NAV_ICON_W * NAV_ICON_H) {
        unsigned count = *spans++, alpha = *spans++;
        unsigned end = i + count;
        if (alpha) {
            for (; i < end; ++i) {
                unsigned pos = mirror ? i ^ (NAV_ICON_W - 1) : i;
                if (mask[pos] < alpha) mask[pos] = alpha;
            }
        }
        i = end;
    }
}

static lv_area_t blend_sprite(void)
{
    const unsigned gray = 0x50;
    lv_area_t bounds = {NAV_ICON_W, NAV_ICON_H, -1, -1};
    for (unsigned i = 0; i < NAV_ICON_W * NAV_ICON_H; ++i) {
        unsigned fg = sprite->foreground[i];
        unsigned bg = (sprite->background[i] * (255 - fg) + 127) / 255;
        unsigned alpha = fg + bg;
        uint8_t *p = sprite->pixels + i * LV_IMG_PX_SIZE_ALPHA_BYTE;
        p[LV_IMG_PX_SIZE_ALPHA_BYTE - 1] = alpha;
        if (!alpha) continue;
        unsigned tone = (255 * fg + gray * bg + alpha / 2) / alpha;
        lv_color_t color = lv_color_make(tone, tone, tone);
        memcpy(p, &color, sizeof color);
        int x = i % NAV_ICON_W, y = i / NAV_ICON_W;
        bounds.x1 = LV_MIN(bounds.x1, x);
        bounds.x2 = LV_MAX(bounds.x2, x);
        bounds.y1 = LV_MIN(bounds.y1, y);
        bounds.y2 = LV_MAX(bounds.y2, y);
    }
    return bounds;
}

const lv_img_dsc_t *hud_nav_icon(const HudData *d, lv_area_t *bounds, bool *changed)
{
    *changed = false;
    Maneuver m = select_maneuver(d);
    if (!m.route || !allocate_sprite()) return NULL;

    if (m.route != last.route || m.branches != last.branches || m.mirror != last.mirror || m.circle != last.circle) {
        memset(sprite, 0, sizeof *sprite);
        if (m.circle) {
            unpack(ring_base, sprite->background, false);
            for (unsigned i = 0; i < 16; ++i)
                if (m.branches & (1u << i)) unpack(ring_arms[i], sprite->background, false);
        } else {
            for (unsigned i = 0; i < HUD_NAV_COURSES; ++i)
                if (m.branches & (1u << i)) unpack(branches[i >= 4 ? i - 3 : i], sprite->background, i >= 4);
        }
        unpack(m.route, sprite->foreground, m.mirror);
        last_bounds = blend_sprite();
        last = m;
        *changed = true;
    }
    if (last_bounds.x1 > last_bounds.x2 || last_bounds.y1 > last_bounds.y2) return NULL;
    *bounds = last_bounds;
    return &image;
}

bool hud_nav_rect_clear(const lv_area_t *area)
{
    lv_area_t overlap;
    if (!last.route || !_lv_area_intersect(&overlap, area, &last_bounds)) return true;
    for (int y = overlap.y1; y <= overlap.y2; ++y)
        for (int x = overlap.x1; x <= overlap.x2; ++x) {
            unsigned i = (y * NAV_ICON_W + x) * LV_IMG_PX_SIZE_ALPHA_BYTE;
            if (sprite->pixels[i + LV_IMG_PX_SIZE_ALPHA_BYTE - 1]) return false;
        }
    return true;
}
