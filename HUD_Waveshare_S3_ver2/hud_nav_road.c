#include "hud_nav_road.h"
#include "hud_offroad_texture.h"
#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

/* Координаты дороги P4 467×180, ракурс за 100 м. На S3 прямоугольник
   занимает левую зону над строкой дистанции. */
enum { ROAD_W = 192, ROAD_H = 108, APPROACH_POINTS = 17, EXIT_POINTS = 25 };
static const float bend = 120.f / 128.f;
static const float radians[HUD_NAV_COURSES] = {0, -.785398f, -1.570796f, -2.356194f,
                                                .785398f, 1.570796f, 2.356194f};

typedef struct { float x, y; } Point;
typedef struct { Point center, normal; float half; } Section;
typedef struct { uint8_t lane, course; } Exit;
typedef struct { Exit paths[HUD_NAV_MAX_LANES]; unsigned count; } Group;
enum { LEFT, STRAIGHT, RIGHT, APPROACH_ONLY, UNSELECTED };
typedef enum { ROAD_SURFACE, ROAD_MARKINGS, ROAD_ROUTE } RoadPass;
typedef struct {
    lv_color_t pixels[ROAD_W * ROAD_H];
    uint8_t bed[ROAD_W * ROAD_H];
    uint8_t route[ROAD_W * ROAD_H];
} RoadBuffer;

static RoadBuffer *buffer;
static lv_img_dsc_t image, transparent_image;
static bool last_transparent;
static const NavImg *last_icon;
static bool last_arrow_only;
static lv_area_t last_arrow_bounds;
static struct {
    bool measuring;
    float left, right;
    float scale, offset;
} road_width;
static struct {
    uint8_t main, course, count, side_count;
    uint8_t sides[HUD_NAV_MAX_SIDE_STREETS];
    HudNavLane lanes[HUD_NAV_MAX_LANES];
} last;

static Point add(Point a, Point b) { return (Point){a.x + b.x, a.y + b.y}; }
static Point sub(Point a, Point b) { return (Point){a.x - b.x, a.y - b.y}; }
static Point scale(Point p, float s) { return (Point){p.x * s, p.y * s}; }
static float length(Point p) { return sqrtf(p.x * p.x + p.y * p.y); }
static float ease(float t) { return t * t * (3.f - 2.f * t); }
static float half_width(unsigned count, float d)
{
    return fminf(36, 216.f / count) * (.028f + .972f * powf(fmaxf(0, d), 1.12f));
}
static float lane_x(float i, unsigned count, float half)
{
    return 234.f + (2.f * i - count) * half;
}
static Point project(Point p)
{
    float x = p.x * road_width.scale + road_width.offset;
    return (Point){x * (ROAD_W - 1) / 467.f, p.y * (ROAD_H - 1) / 180.f};
}
/* Две подстроки на пиксель и точное покрытие по X. Каждый слой
   сводится один раз, поэтому на стыках сегментов нет тёмных швов. */
static void raster_polygon(const Point *points, unsigned n, uint8_t *mask, const uint8_t *opacity)
{
    if (road_width.measuring) {
        for (unsigned i = 0; i < n; ++i) {
            road_width.left = fminf(road_width.left, points[i].x);
            road_width.right = fmaxf(road_width.right, points[i].x);
        }
        return;
    }
    Point p[4];
    float top = ROAD_H, bottom = 0;
    for (unsigned i = 0; i < n; ++i) {
        p[i] = project(points[i]);
        top = fminf(top, p[i].y);
        bottom = fmaxf(bottom, p[i].y);
    }
    int first = (int)fmaxf(0, floorf(top));
    int end = (int)fminf(ROAD_H, ceilf(bottom));
    for (int y = first; y < end; ++y) {
        for (int sample = 0; sample < 2; ++sample) {
            float center = y + (sample + .5f) / 2;
            float left = INFINITY, right = -INFINITY;
            float left_opacity = 255, right_opacity = 255;
            for (unsigned i = 0, j = n - 1; i < n; j = i++) {
                Point a = p[j], b = p[i];
                if ((a.y > center) == (b.y > center)) continue;
                float y_offset = center - a.y, height = b.y - a.y;
                float x = a.x + y_offset * (b.x - a.x) / height;
                float alpha = opacity ? opacity[j] + y_offset * (opacity[i] - opacity[j]) / height : 255;
                if (x < left) { left = x; left_opacity = alpha; }
                if (x > right) { right = x; right_opacity = alpha; }
            }
            if (!(left < right)) continue;
            float step = opacity ? (right_opacity - left_opacity) / (right - left) : 0;
            int x0 = (int)fmaxf(0, floorf(left));
            int x1 = (int)fminf(ROAD_W, ceilf(right));
            for (int x = x0; x < x1; ++x) {
                unsigned i = y * ROAD_W + x;
                float lo = fmaxf(x, left), hi = fminf(x + 1, right);
                float alpha = left_opacity + ((lo + hi) * .5f - left) * step;
                unsigned coverage = (unsigned)((hi - lo) * ease(alpha / 255.f) * 127.5f + .5f);
                mask[i] = LV_MIN(255, mask[i] + coverage);
            }
        }
    }
}

static void polygon(const Point *points, unsigned n, uint8_t *mask)
{
    raster_polygon(points, n, mask, NULL);
}

static void composite_route(void)
{
    const lv_color_t white = lv_color_white();
    for (unsigned i = 0; i < ROAD_W * ROAD_H; ++i) {
        uint8_t opacity = buffer->route[i];
        if (opacity)
            buffer->pixels[i] = lv_color_mix(white, buffer->pixels[i], opacity);
    }
}

static void stroke(Point a, Point b, lv_color_t color);

static void band_segment(Section a, Section b, float fraction, uint8_t *mask, const uint8_t *opacity)
{
    Point na = scale(a.normal, a.half * fraction);
    Point nb = scale(b.normal, b.half * fraction);
    Point p[] = {sub(a.center, na), add(a.center, na), add(b.center, nb), sub(b.center, nb)};
    raster_polygon(p, 4, mask, opacity);
}

/* Въезд и съезд затухают вдоль оси в экранных пикселях. В стыке
   подъезда с веткой покрытие остаётся полным с обеих сторон. */
static void road_band(const Section *path, unsigned n, float fraction, uint8_t *mask,
                      bool fade_start, bool fade_end)
{
    float distance[EXIT_POINTS] = {0};
    if (!road_width.measuring && (fade_start || fade_end)) {
        for (unsigned i = 1; i < n; ++i)
            distance[i] = distance[i - 1] + length(sub(project(path[i].center), project(path[i - 1].center)));
    }
    uint8_t previous = fade_start ? 0 : 255;
    for (unsigned i = 1; i < n; ++i) {
        float alpha = fade_start ? fminf(1, distance[i] / 15.f) : 1;
        if (fade_end) alpha = fminf(alpha, (distance[n - 1] - distance[i]) / 6.f);
        uint8_t current = (uint8_t)(255 * alpha + .5f);
        uint8_t opacity[] = {previous, previous, current, current};
        band_segment(path[i - 1], path[i], fraction, mask, previous == 255 && current == 255 ? NULL : opacity);
        previous = current;
    }
}

static Point edge(Section s) { return add(s.center, scale(s.normal, s.half)); }

static void dashes(const Section *path, unsigned n, bool approach)
{
    static const unsigned approach_ranges[][2] = {{1, 5}, {8, 12}, {14, 16}};
    static const unsigned exit_ranges[][2] = {{3, 6}, {10, 13}, {16, 19}, {21, 23}};
    const unsigned (*ranges)[2] = approach ? approach_ranges : exit_ranges;
    lv_color_t color = lv_color_hex(0x658593);
    for (unsigned r = 0; r < (approach ? 3u : 4u); ++r)
        for (unsigned i = ranges[r][0]; i < ranges[r][1] && i + 1 < n; ++i)
            stroke(edge(path[i]), edge(path[i + 1]), color);
}

static void arrow(const Section *path, unsigned n, float width_scale, bool fade_start, bool continuous_taper)
{
    float distance[EXIT_POINTS];
    distance[0] = 0;
    for (unsigned i = 1; i < n; ++i)
        distance[i] = distance[i - 1] + length(sub(path[i].center, path[i - 1].center));
    unsigned tip = n - 1;
    while (tip > 2 && (distance[n - 1] - distance[tip] < 14 ||
                       path[tip].center.y < 30 || path[tip].half < 5.5f * width_scale)) --tip;
    unsigned neck = tip - 1;
    while (neck > 0 && distance[tip] - distance[neck] < 13) --neck;

    Point c = path[neck].center, end = path[tip].center, d = sub(end, c);
    float norm = length(d);
    if (norm < .01f) return;
    Point normal = scale((Point){-d.y, d.x}, 1 / norm);
    float half_wing = .86f * fminf(12 * width_scale, path[neck].half);
    if (continuous_taper) {
        /* Профиль NavRoad из P4 2.9.6: повторяем перспективу полотна,
           плавно доводя ширину до узкой шейки перед наконечником. */
        half_wing = .86f * fminf(10 * width_scale, .94f * path[neck].half);
        float stem = .38f * half_wing;
        float base = .5f * path[0].half;
        float taper_range = path[0].half - path[neck].half;
        Section shaft[EXIT_POINTS];
        for (unsigned i = 0; i < neck; ++i) {
            float fraction = taper_range > 0
                ? (path[i].half - path[neck].half) / taper_range
                : 1 - distance[i] / distance[neck];
            float half = stem + (base - stem) * powf(fmaxf(0, fminf(1, fraction)), 1.15f);
            shaft[i] = (Section){path[i].center, path[i].normal, half};
        }
        shaft[neck] = (Section){c, normal, stem};
        road_band(shaft, neck + 1, 1, buffer->route, fade_start, false);
    } else {
        road_band(path, neck + 1, .5f, buffer->route, fade_start, false);
    }

    Point wing = scale(normal, half_wing);
    Point p[] = {sub(c, wing), add(c, wing), end};
    polygon(p, 3, buffer->route);
}

static unsigned group_index(uint8_t course)
{
    return course == 0 ? STRAIGHT : course <= 3 ? LEFT : RIGHT;
}

static void add_exit(Group *groups, bool *added, unsigned lane, uint8_t course, uint8_t directions)
{
    if (course >= HUD_NAV_COURSES || !(directions & (1u << course))) return;
    unsigned g = group_index(course);
    if (added[g]) return;
    groups[g].paths[groups[g].count++] = (Exit){lane, course};
    added[g] = true;
}

static void collect_exits(const HudData *d, uint8_t course, Group *groups,
                          uint8_t *chosen, uint8_t *preferred)
{
    for (unsigned i = 0; i < d->nav_lane_count; ++i) {
        const HudNavLane *lane = &d->nav_lanes[i];
        chosen[i] = UNSELECTED;
        preferred[i] = lane->primary;
        if (lane->hidden || !lane->directions) {
            groups[STRAIGHT].paths[groups[STRAIGHT].count++] = (Exit){i, 0};
            continue;
        }

        bool added[3] = {0};
        add_exit(groups, added, i, lane->primary, lane->directions);
        for (unsigned j = 0; j < lane->course_count; ++j)
            add_exit(groups, added, i, lane->order[j], lane->directions);
        for (uint8_t j = 0; j < HUD_NAV_COURSES; ++j)
            add_exit(groups, added, i, j, lane->directions);

        if (!lane->recommended) continue;
        if (lane->primary < HUD_NAV_COURSES) {
            chosen[i] = group_index(lane->primary);
        } else if (course < HUD_NAV_COURSES && (lane->directions & (1u << course))) {
            chosen[i] = group_index(course);
            preferred[i] = course;
        } else if (added[LEFT] + added[STRAIGHT] + added[RIGHT] == 1) {
            chosen[i] = added[LEFT] ? LEFT : added[RIGHT] ? RIGHT : STRAIGHT;
            const Group *group = &groups[chosen[i]];
            preferred[i] = group->paths[group->count - 1].course;
        } else {
            chosen[i] = APPROACH_ONLY;
        }
    }
}

static float turn_reach(float y, float rise, float cosine)
{
    const float vertical = 218.f / 180.f;
    float reach = rise * vertical * (.28f + .95f * bend);
    if (cosine > .00001f) reach = fminf(reach, (y - rise - 6) * vertical / cosine);
    return reach;
}

static Point turn(float x, float y, float rise, Point shift, float t)
{
    float u = 1 - t, sweep = t * t * (2 - t);
    return (Point){x + shift.x * sweep, y - rise * (1 - u * u * u) + shift.y * sweep};
}

static void paint_path(const Section *path, unsigned n, RoadPass pass, bool approach, bool divider, bool selected)
{
    switch (pass) {
    case ROAD_SURFACE:
        road_band(path, n, 1, buffer->bed, approach, !approach);
        break;
    case ROAD_MARKINGS:
        if (divider) dashes(path, n, approach);
        break;
    case ROAD_ROUTE:
        if (!selected) break;
        if (approach) {
            road_band(path, n, .5f, buffer->route, true, false);
        } else {
            arrow(path, n, 1, false, false);
        }
        break;
    }
}

static Point cubic(Point a, Point b, Point c, Point d, float t)
{
    float u = 1 - t;
    return add(add(scale(a, u*u*u), scale(b, 3*u*u*t)),
               add(scale(c, 3*u*t*t), scale(d, t*t*t)));
}

enum { CUE_STEPS = 7 };

static float dot(Point a, Point b)
{
    return a.x * b.x + a.y * b.y;
}

/* Капсулы вокруг дуги и треугольник наконечника рисуются одним покрытием,
   поэтому на стыках сегментов нет более тёмных пятен. Координаты экранные. */
static void smooth_cue(const Point *path, unsigned n, const Point *head, float radius, lv_color_t color)
{
    float left = path[0].x, right = left, top = path[0].y, bottom = top;
    Point step[CUE_STEPS], inverse_step[CUE_STEPS], inward[3];
    for (unsigned i = 0; i + 1 < n; ++i) {
        step[i] = sub(path[i + 1], path[i]);
        inverse_step[i] = scale(step[i], 1 / fmaxf(dot(step[i], step[i]), .0001f));
    }
    for (unsigned i = 0; i < n; ++i) {
        left = fminf(left, path[i].x); right = fmaxf(right, path[i].x);
        top = fminf(top, path[i].y); bottom = fmaxf(bottom, path[i].y);
    }
    if (head) {
        Point a = sub(head[1], head[0]), b = sub(head[2], head[0]);
        float sign = a.x * b.y - a.y * b.x >= 0 ? 1 : -1;
        for (unsigned i = 0; i < 3; ++i) {
            left = fminf(left, head[i].x); right = fmaxf(right, head[i].x);
            top = fminf(top, head[i].y); bottom = fmaxf(bottom, head[i].y);
            Point edge = sub(head[(i + 1) % 3], head[i]);
            inward[i] = scale((Point){-edge.y, edge.x}, sign / length(edge));
        }
    }

    int x0 = (int)fmaxf(0, floorf(left - 1.5f)), x1 = (int)fminf(ROAD_W, ceilf(right + 1.5f));
    int y0 = (int)fmaxf(0, floorf(top - 1.5f)), y1 = (int)fminf(ROAD_H, ceilf(bottom + 1.5f));
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            unsigned index = y * ROAD_W + x;
            if (!buffer->bed[index]) continue;
            Point sample = {x + .5f, y + .5f};
            float dist_sq = INFINITY;
            for (unsigned i = 0; i + 1 < n; ++i) {
                Point delta = sub(sample, path[i]);
                float t = fmaxf(0, fminf(1, dot(delta, inverse_step[i])));
                Point rest = sub(delta, scale(step[i], t));
                dist_sq = fminf(dist_sq, dot(rest, rest));
            }
            float coverage = radius + .5f - sqrtf(dist_sq);
            if (head) {
                float edge = INFINITY;
                for (unsigned i = 0; i < 3; ++i)
                    edge = fminf(edge, dot(sub(sample, head[i]), inward[i]));
                coverage = fmaxf(coverage, edge + .5f);
            }
            if (coverage <= 0) continue;
            uint8_t opacity = (uint8_t)(buffer->bed[index] * fminf(1, coverage) + .5f);
            buffer->pixels[index] = lv_color_mix(color, buffer->pixels[index], opacity);
        }
    }
}

static void stroke(Point a, Point b, lv_color_t color)
{
    Point segment[] = {project(a), project(b)};
    smooth_cue(segment, 2, NULL, .5f, color);
}

static void thin_cue(Point joint, Point tip, float half, lv_color_t color)
{
    Point d = sub(tip, joint);
    float norm = length(d);
    if (norm < .01f) return;
    Point base = sub(tip, scale(d, 7 / norm));
    Point wing = scale((Point){-d.y, d.x}, fminf(5, half * .32f) / norm);
    Point head[] = {project(tip), project(add(base, wing)), project(sub(base, wing))};
    Point shaft[] = {project(joint), project(tip)};
    smooth_cue(shaft, 2, head, .5f, color);
}

static void curved_cue(Point joint, Point incoming, Point tip, float turn, lv_color_t color)
{
    Point lateral = {-incoming.y, incoming.x};
    Point outgoing = add(incoming, scale(lateral, 1.22f * turn));
    outgoing = scale(outgoing, 1 / length(outgoing));
    float reach = length(sub(tip, joint));
    Point neck = sub(tip, scale(outgoing, fminf(5, reach * .49f)));
    Point control1 = add(joint, scale(incoming, reach * .32f));
    Point control2 = sub(neck, scale(outgoing, reach * .20f));
    Point path[CUE_STEPS + 1];
    for (unsigned i = 0; i <= CUE_STEPS; ++i)
        path[i] = cubic(joint, control1, control2, neck, (float)i / CUE_STEPS);
    Point wing = scale((Point){-outgoing.y, outgoing.x}, 2.45f);
    Point head[] = {tip, add(neck, wing), sub(neck, wing)};
    smooth_cue(path, CUE_STEPS + 1, head, .95f, color);
}

static void cues(const HudData *d, const uint8_t *preferred, bool over_route)
{
    static const float offsets[] = {0, -.51f, -.84f, -1, .51f, .84f, 1};
    unsigned count = d->nav_lane_count;
    for (unsigned i = 0; i < count; ++i) {
        const HudNavLane *lane = &d->nav_lanes[i];
        bool recommended = lane->recommended != 0;
        if (lane->hidden || !lane->directions || recommended != over_route) continue;
        float index = i + .5f;
        lv_color_t primary = over_route ? lv_color_black() : lv_color_hex(0xd4d4d4);
        lv_color_t secondary = lv_color_hex(over_route ? 0x808080 : 0xa8a8a8);
        float half_joint = half_width(count, 142.f / 175);
        Point joint = {lane_x(index, count, half_joint), 142};
        Point base = {lane_x(index, count, half_width(count, 162.f / 175)), 162};
        lv_color_t stem_color = preferred[i] < HUD_NAV_COURSES ? primary : secondary;
        float lane_pixels = 2 * half_joint * road_width.scale * (ROAD_W - 1) / 467.f;
        bool wide = lane_pixels >= 13;
        Point stem[] = {project(base), project(joint)};
        Point incoming = sub(stem[1], stem[0]);
        incoming = scale(incoming, 1 / length(incoming));
        if (!wide) stroke(base, joint, stem_color);
        /* Основной наконечник рисуется последним и остаётся читаемым на общей ножке. */
        for (unsigned pass = 0; pass < 2; ++pass) {
            for (unsigned k = 0; k < HUD_NAV_COURSES; ++k) {
                bool main = k == preferred[i];
                if (!(lane->directions & (1u << k)) || main != (pass == 1)) continue;
                float y = 119 + 7 * fabsf(offsets[k]), half = half_width(count, y / 175);
                Point tip = {lane_x(index, count, half) + half * .68f * offsets[k], y};
                lv_color_t color = main ? primary : secondary;
                if (wide) curved_cue(stem[1], incoming, project(tip), offsets[k], color);
                else thin_cue(joint, tip, half, color);
            }
        }
        if (wide) smooth_cue(stem, 2, NULL, .95f, stem_color);
    }
}

/* Края соседних полос строятся на одном сечении. Наклон сечения по Y
   даёт разницу масштаба: ближняя (нижняя) полоса немного шире дальней. */
static float projected_lane_edge(float offset, float scale_gradient)
{
    return offset * (1 + .5f * scale_gradient * offset);
}

static void network(const HudData *d, uint8_t course, RoadPass pass)
{
    Group groups[3] = {0};
    uint8_t chosen[HUD_NAV_MAX_LANES], preferred[HUD_NAV_MAX_LANES];
    collect_exits(d, course, groups, chosen, preferred);
    unsigned count = d->nav_lane_count;
    float junction = groups[LEFT].count || groups[RIGHT].count ? .47f + .13f * bend : .56f;
    Section path[EXIT_POINTS];

    float approach_half[APPROACH_POINTS];
    for (unsigned j = 0; j < APPROACH_POINTS; ++j)
        approach_half[j] = half_width(count, 1 - (1 - junction) * j / (APPROACH_POINTS - 1));
    for (unsigned i = 0; i < count; ++i) {
        for (unsigned j = 0; j < APPROACH_POINTS; ++j) {
            float depth = 1 - (1 - junction) * j / (APPROACH_POINTS - 1);
            float half = approach_half[j];
            path[j] = (Section){{lane_x(i + .5f, count, half), 175 * depth}, {1, 0}, half};
        }
        paint_path(path, APPROACH_POINTS, pass, true, i + 1 < count, chosen[i] != UNSELECTED);
    }

    for (unsigned g = 0; g < 3; ++g) {
        const Group *group = &groups[g];
        if (!group->count) continue;
        float mid = 0;
        for (unsigned i = 0; i < group->count; ++i) mid += group->paths[i].lane + .5f;
        mid /= group->count;
        uint8_t heading = course < HUD_NAV_COURSES && group_index(course) == g
                          ? course : group->paths[group->count / 2].course;
        float angle = radians[heading], cosine = cosf(angle);
        float near = approach_half[APPROACH_POINTS - 1];
        float y0 = junction * 175, x0 = lane_x(mid, count, near), rise = .60f * y0;
        float reach = turn_reach(y0, rise, cosine);
        Point shift = {sinf(angle) * reach, -cosine * reach * (180.f / 218.f)};
        Section axis[EXIT_POINTS];
        float blend[EXIT_POINTS];
        float cross_gradient[EXIT_POINTS];
        float depth = y0;
        const float far_half = half_width(count, 0);
        const float lane_span = 2 * near * fmaxf(mid - group->paths[0].lane,
                                                 group->paths[group->count - 1].lane + 1 - mid);
        for (unsigned j = 0; j < EXIT_POINTS; ++j) {
            float t = (float)j / (EXIT_POINTS - 1), k = ease(t);
            Point c = g == STRAIGHT ? (Point){x0, y0 * (1 - t)} : turn(x0, y0, rise, shift, t);
            /* Ширина зависит от глубины кадра. На горизонтальной части
               глубина почти постоянна, длина пути на ширину не влияет. */
            depth = fmaxf(0, fminf(depth, c.y));
            float half = half_width(count, depth / 175);
            float perspective = lane_x(mid, count, half) - x0;
            c.x += g == STRAIGHT ? perspective : perspective * (1 - k);
            Point normal = {cosf(angle * k), sinf(angle * k)};
            axis[j] = (Section){c, normal, half};
            blend[j] = k;
            float gradient = depth > 0 ? 1.12f * (half - far_half) / (depth * half) : 0;
            cross_gradient[j] = normal.y * fminf(gradient, .5f / lane_span);
        }
        for (unsigned rank = 0; rank < group->count; ++rank) {
            unsigned i = group->paths[rank].lane;
            for (unsigned j = 0; j < EXIT_POINTS; ++j) {
                float k = blend[j];
                float offset = 2 * axis[j].half * ((i + .5f - mid) * (1 - k) +
                               (rank + .5f - group->count * .5f) * k);
                float lo = projected_lane_edge(offset - axis[j].half, cross_gradient[j]);
                float hi = projected_lane_edge(offset + axis[j].half, cross_gradient[j]);
                path[j] = axis[j];
                path[j].center = add(axis[j].center, scale(axis[j].normal, .5f * (lo + hi)));
                path[j].half = .5f * (hi - lo);
            }
            paint_path(path, EXIT_POINTS, pass, false, rank + 1 < group->count, chosen[i] == g);
        }
    }
    if (pass == ROAD_ROUTE) composite_route();
    if (pass != ROAD_SURFACE) cues(d, preferred, pass == ROAD_ROUTE);
}

/* Меряем всю схему, включая ответвления. Масштаб одинаков для полотна,
   разметки и стрелок. При асимметричной развилке сдвигаем схему только
   настолько, насколько требуется для сохранения полей по краям. */
static void fit_lane_network(const HudData *d, uint8_t course)
{
    const float left_limit = 15, right_limit = 452, center = 234;
    road_width.left = INFINITY;
    road_width.right = -INFINITY;
    road_width.measuring = true;
    network(d, course, ROAD_SURFACE);
    road_width.measuring = false;

    float span = road_width.right - road_width.left;
    if (span <= 0) return;
    float factor = fminf(2, (right_limit - left_limit) / span);
    float centered = center * (1 - factor);
    float min_offset = left_limit - factor * road_width.left;
    float max_offset = right_limit - factor * road_width.right;
    road_width.scale = factor;
    road_width.offset = fmaxf(min_offset, fminf(max_offset, centered));
}

static void single_road(uint8_t course, bool paint)
{
    const float width_scale = 2;
    Section path[EXIT_POINTS];
    float depth = 1;
    float a = radians[course], cosine = cosf(a);
    float reach = turn_reach(175, 105, cosine);
    Point shift = {sinf(a) * reach, -cosine * reach * (180.f / 218.f)};
    for (unsigned i = 0; i < EXIT_POINTS; ++i) {
        float t = (float)i / (EXIT_POINTS - 1);
        Point c = course ? turn(234, 175, 105, shift, t) : (Point){234, 175 - t * (105 - shift.y)};
        path[i].center = c;
    }
    for (unsigned i = 0; i < EXIT_POINTS; ++i) {
        Point tangent = sub(path[i + (i + 1 < EXIT_POINTS)].center, path[i - (i > 0)].center);
        path[i].normal = scale((Point){-tangent.y, tangent.x}, 1 / length(tangent));
        depth = fmaxf(0, fminf(depth, (path[i].center.y - 6) / (175 - 6)));
        path[i].half = width_scale * (3 + 39 * powf(depth, course ? 2.35f : 1.24f));
    }
    if (paint) arrow(path, EXIT_POINTS, width_scale, true, true);
    else road_band(path, EXIT_POINTS, 1, buffer->bed, true, true);
}

static void offroad_track(uint8_t direction, lv_area_t *bounds)
{
    const unsigned top = 4;
    const float center = (ROAD_W - 1) * .5f;
    const float texture_center = (OFFROAD_TEX_W - 1) * .5f;
    const float zoom_x = bounds ? .65f : 1.f;
    /* BAP: 0x40 налево, 0xC0 направо. Для 0x80 берём левую сторону. */
    int angle = direction <= 128 ? direction : (int)direction - 256;
    float remaining = 1.f - fabsf(angle / 128.f);
    float bend_x = copysignf(78.f * (1.f - remaining * remaining * remaining), -angle);
    lv_color_t palette[sizeof offroad_palette / sizeof offroad_palette[0]];
    for (unsigned i = 0; i < sizeof palette / sizeof palette[0]; ++i) {
        const uint8_t *rgb = offroad_palette[i];
        palette[i] = lv_color_make(rgb[0], rgb[1], rgb[2]);
    }

    /* Смещаем поперечные сечения обеих колей вместе. Нижняя точка
       остаётся на оси зоны навигации при любом направлении. */
    for (unsigned y = 0; y < OFFROAD_TEX_H; ++y) {
        float distance = 1.f - (float)y / (OFFROAD_TEX_H - 1);
        float row_center = center + bend_x * distance * distance * zoom_x;
        const uint8_t *row = offroad_texels + y * OFFROAD_TEX_W;
        for (unsigned x = 0; x < ROAD_W; ++x) {
            float source_x = (x - row_center) / zoom_x + texture_center;
            if (source_x < 0 || source_x >= OFFROAD_TEX_W) continue;
            unsigned left = (unsigned)source_x;
            unsigned right = LV_MIN(left + 1, OFFROAD_TEX_W - 1);
            uint8_t weight = (uint8_t)((source_x - left) * 255.f + .5f);
            buffer->pixels[(top + y) * ROAD_W + x] = lv_color_mix(palette[row[right]], palette[row[left]], weight);
        }
    }
    if (bounds) {
        /* Общая рамка всех направлений удерживает ближний край по центру
           компактной зоны, когда изгиб меняется. */
        *bounds = (lv_area_t){34, top, ROAD_W - 35, top + OFFROAD_TEX_H - 1};
    }
}

static void color_bed(void)
{
    lv_color_t far = lv_color_hex(0x101923), near = lv_color_hex(0x214e63);
    lv_color_t rim = lv_color_hex(0x749daf);
    for (int y = 0; y < ROAD_H; ++y) {
        lv_color_t bed = lv_color_mix(near, far, y * 255 / (ROAD_H - 1));
        for (int x = 0; x < ROAD_W; ++x) {
            unsigned index = y * ROAD_W + x;
            unsigned coverage = buffer->bed[index];
            if (!coverage) continue;
            unsigned inner = coverage;
            if (x > 0) inner = LV_MIN(inner, buffer->bed[index - 1]);
            if (x + 1 < ROAD_W) inner = LV_MIN(inner, buffer->bed[index + 1]);
            if (y > 0) inner = LV_MIN(inner, buffer->bed[index - ROAD_W]);
            if (y < ROAD_H - 5) inner = LV_MIN(inner, buffer->bed[index + ROAD_W]);
            lv_color_t surface = lv_color_mix(rim, bed, (uint8_t)((coverage - inner) * 255 / coverage));
            buffer->pixels[index] = lv_color_mix(surface, lv_color_black(), (uint8_t)coverage);
        }
    }
}

/* Кольцо P4 за 100 м (15/16). Углы BAP идут против часовой стрелки:
   0x00 сверху, 0x40 слева, 0x80 на подъезде, 0xC0 справа. */
static const float ring_pi = 3.141592654f;
static const float ring_zoom = .90f + .12f * (15.f / 16.f);

static Point ring_polar(float angle, float radius)
{
    return (Point){-radius * sinf(angle), radius * cosf(angle)};
}

static Point ring_project(Point p)
{
    float k = ring_zoom / (1 + .24f * p.y);
    return (Point){234 + 112 * p.x * k, 71 - 38 * p.y * k};
}

static Point ring_rotate(Point p, Point axis)
{
    return (Point){p.x * axis.x + p.y * axis.y, p.x * axis.y - p.y * axis.x};
}

static void ring_arm_section(Point a, Point b, Point axis)
{
    Point quad[] = {a, b, {b.x, -b.y}, {a.x, -a.y}};
    for (unsigned i = 0; i < 4; ++i) quad[i] = ring_project(ring_rotate(quad[i], axis));
    polygon(quad, 4, buffer->bed);
}

static void ring_arm(float angle, float outer, float end, float near, float far)
{
    Point axis = ring_polar(angle, 1);
    float r = (near + .24f) / outer;
    float theta = acosf(fmaxf(.65f, fminf(.96f, 1 - .5f * r*r)));
    Point start = {outer * cosf(theta), outer * sinf(theta)};
    Point tangent = add(start, (Point){.16f * sinf(theta), -.16f * cosf(theta)});
    Point join = {1.56f, near}, control = {1.39f, near};
    Point previous = start;
    for (unsigned i = 1; i <= 14; ++i) {
        Point next = cubic(start, tangent, control, join, i / 14.f);
        ring_arm_section(previous, next, axis);
        previous = next;
    }
    ring_arm_section(join, (Point){end, far}, axis);
}

static void ring_marking(float radius, float start, float end, lv_color_t color)
{
    Point previous = ring_project(ring_polar(start, radius));
    for (unsigned i = 1; i <= 3; ++i) {
        Point next = ring_project(ring_polar(start + (end - start) * i / 3.f, radius));
        stroke(previous, next, color);
        previous = next;
    }
}

enum { RING_JOIN_POINTS = 14, RING_ARC_POINTS = 64 };

static Point ring_tangent(float angle, float radius, float step)
{
    return sub(ring_polar(angle, radius), scale((Point){cosf(angle), sinf(angle)}, step));
}

static void ring_route(float bearing, float sign, float radius, float start_offset,
                       float exit_length, float width, float entry_width)
{
    Point route[2 * RING_JOIN_POINTS + RING_ARC_POINTS + 4];
    unsigned n = 0;
    float sweep = fmodf(sign * (bearing - ring_pi) + 2 * ring_pi, 2 * ring_pi);
    if (sweep < .00001f) sweep = 2 * ring_pi;
    float trim = fminf(.40f, sweep * .35f);
    float first = ring_pi + sign * trim, last = ring_pi + sign * (sweep - trim);

    route[n++] = (Point){start_offset, -2.2f};
    Point start = {start_offset * .75f, -1.56f}, control = {start_offset * .66f, -1.12f};
    Point before = ring_tangent(first, radius, -sign * trim * .52f);
    for (unsigned i = 0; i <= RING_JOIN_POINTS; ++i)
        route[n++] = cubic(start, control, before, ring_polar(first, radius), i / (float)RING_JOIN_POINTS);
    for (unsigned i = 1; i <= RING_ARC_POINTS; ++i)
        route[n++] = ring_polar(first + (last - first) * i / RING_ARC_POINTS, radius);

    float neck = exit_length - .18f, join = fminf(neck, 1.43f);
    Point end = ring_polar(bearing, join), into_exit = ring_tangent(last, radius, sign * trim * .52f);
    Point exit_control = ring_polar(bearing, 1 + (join - 1) * .36f);
    Point arc_end = route[n - 1];
    for (unsigned i = 1; i <= RING_JOIN_POINTS; ++i)
        route[n++] = cubic(arc_end, into_exit, exit_control, end, i / (float)RING_JOIN_POINTS);
    if (neck > join) route[n++] = ring_polar(bearing, neck);

    Point prev_left = {0}, prev_right = {0};
    for (unsigned i = 0; i < n; ++i) {
        Point tangent = sub(route[i + (i + 1 < n)], route[i - (i > 0)]);
        float norm = length(tangent);
        Point normal = norm > .00001f ? scale((Point){-tangent.y, tangent.x},
                                               (i ? width : entry_width) / norm) : (Point){width, 0};
        Point left = ring_project(add(route[i], normal)), right = ring_project(sub(route[i], normal));
        if (i) polygon((Point[]){prev_left, prev_right, right, left}, 4, buffer->route);
        prev_left = left;
        prev_right = right;
    }
    Point dir = ring_polar(bearing, 1), wing = scale((Point){dir.y, -dir.x}, .145f);
    Point base = scale(dir, neck);
    polygon((Point[]){ring_project(add(base, wing)), ring_project(scale(dir, exit_length - .02f)),
                      ring_project(sub(base, wing))}, 3, buffer->route);
}

static void roundabout(const HudData *d, unsigned side_count, bool arrow_only)
{
    unsigned visible_lanes = 0;
    int selected = -1;
    for (unsigned i = 0; !arrow_only && i < d->nav_lane_count; ++i) {
        const HudNavLane *lane = &d->nav_lanes[i];
        if (lane->hidden) continue;
        if (lane->recommended && selected < 0) selected = visible_lanes;
        ++visible_lanes;
    }
    unsigned lanes = visible_lanes ? visible_lanes : 1;
    float half = fminf(.38f, .20f + .08f * (lanes - 1));
    float outer = 1 + half, inner = 1 - half;
    float entry = fmaxf(.26f, fminf(1.15f, .20f * visible_lanes));
    float offset = selected < 0 ? 0 : (2.f*selected + 1) / lanes - 1;
    float sign = d->man_main == 0x16 || d->man_main == 0x1B ? -1 : 1;
    float bearing = d->man_dir * (2 * ring_pi / 256);
    bool ahead = d->man_main == 0x1D;

    Point exit = ring_polar(bearing, 1);
    float exit_length = 1.85f;
    if (exit.y < 0) exit_length = fminf(exit_length, 75 / (-exit.y * (38 * ring_zoom + .24f * 75)));
    exit_length = fminf(exit_length,
                        200 / fmaxf(.01f, 112 * ring_zoom * fabsf(exit.x) - 200 * .24f * exit.y));
    if (!arrow_only) {
        Point in = ring_project(ring_polar(0, inner)), out = ring_project(ring_polar(0, outer));
        for (unsigned i = 1; i <= 96; ++i) {
            float angle = i * (2 * ring_pi / 96);
            Point next_in = ring_project(ring_polar(angle, inner));
            Point next_out = ring_project(ring_polar(angle, outer));
            polygon((Point[]){in, out, next_out, next_in}, 4, buffer->bed);
            in = next_in;
            out = next_out;
        }
        ring_arm(ring_pi, outer, 2.2f, entry * .7f, entry);
        bool drawn[256] = {0};
        drawn[128] = true;
        if (!ahead) drawn[d->man_dir] = true;
        for (unsigned i = 0; i < side_count; ++i) {
            uint8_t side = d->man_side[i];
            if (drawn[side]) continue;
            ring_arm(side * (2 * ring_pi / 256), outer, 2.06f, .16f, .18f);
            drawn[side] = true;
        }

        if (!ahead && d->man_dir != 128) ring_arm(bearing, outer, exit_length + .42f, .19f, .22f);

        color_bed();

        lv_color_t dash = lv_color_hex(0x658593);
        for (unsigned i = 1; i < visible_lanes; ++i) {
            float radius = inner + (outer - inner) * i / visible_lanes;
            for (unsigned j = 0; j < 24; ++j) {
                float a = j * (2 * ring_pi / 24);
                ring_marking(radius, a, a + .125f, dash);
            }
            float lane_offset = (2.f*i / visible_lanes - 1) * entry;
            float outside_ring = (outer + .02f - .99f) / 1.21f;
            for (unsigned j = 0; j < 4; ++j) {
                float start = fmaxf(j / 4.f, outside_ring), end = j / 4.f + .13f;
                if (start < end)
                    stroke(ring_project((Point){lane_offset * (.7f+.3f*start), -(.99f+1.21f*start)}),
                           ring_project((Point){lane_offset * (.7f+.3f*end), -(.99f+1.21f*end)}), dash);
            }
        }
    }
    if (ahead) {
        float pos = offset * entry;
        polygon((Point[]){ring_project((Point){pos-.13f, -2.2f}), ring_project((Point){pos+.13f, -2.2f}),
                          ring_project((Point){pos*.7f+.08f, -1}), ring_project((Point){pos*.7f-.08f, -1})},
                4, buffer->route);
    } else {
        ring_route(bearing, sign, 1 + sign*offset*half, offset * entry, exit_length,
                   arrow_only ? .11f : fminf(.08f, half * .70f / lanes),
                   fminf(.13f, entry * .66f / lanes));
    }
    if (arrow_only) return;
    composite_route();
    /* Затухание на обрезанных краях выездов и у ближнего края подъезда. */
    for (unsigned y = 0; y < ROAD_H; ++y) {
        for (unsigned x = 0; x < 10; ++x) {
            unsigned left = y * ROAD_W + x, right = y * ROAD_W + ROAD_W - 1 - x;
            uint8_t opacity = x * 255 / 10;
            buffer->pixels[left] = lv_color_mix(buffer->pixels[left], lv_color_black(), opacity);
            buffer->pixels[right] = lv_color_mix(buffer->pixels[right], lv_color_black(), opacity);
        }
    }
    for (unsigned y = ROAD_H - 17; y < ROAD_H; ++y)
        for (unsigned x = 0; x < ROAD_W; ++x)
            buffer->pixels[y * ROAD_W + x] = lv_color_mix(buffer->pixels[y * ROAD_W + x], lv_color_black(),
                                                         (ROAD_H - 1 - y) * 255 / 16);
}

static bool prepare_buffer(void)
{
    if (buffer) return true;
#ifdef ESP_PLATFORM
    buffer = heap_caps_malloc(sizeof *buffer, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buffer) return false;
#else
    static RoadBuffer storage;
    buffer = &storage;
#endif
    image.header.cf = LV_IMG_CF_TRUE_COLOR;
    image.header.w = ROAD_W;
    image.header.h = ROAD_H;
    image.data_size = sizeof buffer->pixels;
    image.data = (const uint8_t *)buffer->pixels;
    transparent_image = image;
    transparent_image.header.cf = LV_IMG_CF_TRUE_COLOR_CHROMA_KEYED;
    return true;
}

static const lv_img_dsc_t *road_image(bool transparent)
{
    return transparent ? &transparent_image : &image;
}

/* Чёрный фон дорожного растра пропускает подложку Side Assist. */
static void finish_road(bool transparent)
{
    if (transparent) {
        lv_color_t key = LV_COLOR_CHROMA_KEY;
        for (size_t i = 0; i < ROAD_W * ROAD_H; ++i)
            if (buffer->pixels[i].full == 0) buffer->pixels[i] = key;
    }
    last_transparent = transparent;
}

static void uturn_arrow(bool right)
{
    Section path[EXIT_POINTS];
    float sign = right ? 1 : -1;
    const unsigned arc_steps = 16;
    for (unsigned i = 0; i < EXIT_POINTS; ++i) {
        float t = (float)i / (EXIT_POINTS - 1);
        Point center, normal;
        if (i < 4) {
            center = (Point){234 - 70 * sign, 175 - 22.f * i};
            normal = (Point){1, 0};
        } else if (i <= arc_steps + 4) {
            float angle = (i - 4) * ring_pi / arc_steps;
            center = (Point){234 - 70 * sign * cosf(angle), 87 - 53 * sinf(angle)};
            normal = (Point){cosf(angle), sign * sinf(angle)};
        } else {
            center = (Point){234 + 70 * sign, 87 + 20.f * (i - arc_steps - 4)};
            normal = (Point){-1, 0};
        }
        path[i] = (Section){center, normal, 38 - 14 * t};
    }
    arrow(path, EXIT_POINTS, 1.5f, true, false);
}

static void arrival_flag(void)
{
    polygon((Point[]){{180, 33}, {190, 33}, {190, 154}, {180, 154}}, 4, buffer->route);
    for (unsigned y = 0; y < 3; ++y) {
        for (unsigned x = 0; x < 5; ++x) {
            if ((x + y) & 1u) continue;
            float left = 190 + 22 * x, top = 33 + 19 * y;
            polygon((Point[]){{left, top}, {left + 22, top}, {left + 22, top + 19}, {left, top + 19}},
                    4, buffer->route);
        }
    }
}

const lv_img_dsc_t *hud_nav_road(const HudData *d, lv_area_t *arrow_bounds, bool transparent, bool *changed)
{
    *changed = false;
    bool arrow_only = arrow_bounds != NULL;
    bool offroad = d->man_main == HUD_NAV_OFFROAD;
    bool circle = false, uturn = false, arrived = false;
    uint8_t course = hud_nav_course(d->man_dir);
    switch (d->man_main) {
    case 0: case 1: case 0x09: case 0x0A: return NULL;
    case HUD_NAV_OFFROAD: course = d->man_dir; break;
    case 0x03:
        if (!arrow_only) return NULL;
        arrived = true;
        break;
    case 0x19:
        if (!arrow_only) return NULL;
        uturn = true;
        break;
    case 0x0B: course = 0; break;  /* FollowStreet */
    case 0x0F: course = 4; break;  /* ExitRight */
    case 0x10: course = 1; break;  /* ExitLeft */
    case 0x13: case 0x14:
        if (course == 0 || course == HUD_NAV_NO_COURSE) course = d->man_main == 0x13 ? 4 : 1;
        break;
    case 0x15: case 0x16: case 0x1A: case 0x1B: case 0x1D:
        circle = true;
        course = d->man_dir;
        break;
    case 0x0D: case 0x1C: break;  /* Turn, PrepareTurn */
    default:
        if (!arrow_only) return NULL;
        break;
    }
    if (arrow_only && !offroad && !circle && course == HUD_NAV_NO_COURSE && d->man_dir != 255)
        uturn = !arrived;
    if (uturn) course = d->man_dir > 0x80;
    if (arrived) course = 0;
    if (arrow_only && d->man_main == 0x1D) {
        circle = false;
        course = 0;
    }
    unsigned count = arrow_only || offroad ? 0 : d->nav_lane_count;
    if (count > HUD_NAV_MAX_LANES || (!offroad && !circle && !count && course == HUD_NAV_NO_COURSE)) return NULL;

    if (!prepare_buffer()) return NULL;
    size_t bytes = count * sizeof d->nav_lanes[0];
    unsigned side_count = circle && !arrow_only ? d->man_side_n : 0;
    if (side_count > sizeof d->man_side) side_count = sizeof d->man_side;
    if (!last_icon && last_transparent == transparent && last_arrow_only == arrow_only && last.main == d->man_main && last.course == course && last.count == count &&
        last.side_count == side_count && !memcmp(last.sides, d->man_side, side_count) &&
        !memcmp(last.lanes, d->nav_lanes, bytes)) {
        if (arrow_bounds) *arrow_bounds = last_arrow_bounds;
        return road_image(transparent);
    }

    memset(buffer, 0, sizeof *buffer);
    road_width.scale = 1;
    road_width.offset = 0;
    if (offroad) {
        offroad_track(course, arrow_bounds);
        if (arrow_bounds) last_arrow_bounds = *arrow_bounds;
    } else if (arrived) {
        arrival_flag();
    } else if (uturn) {
        uturn_arrow(course != 0);
    } else if (circle) {
        roundabout(d, side_count, arrow_only);
    } else if (arrow_only) {
        single_road(course, true);
    } else {
        if (count) {
            fit_lane_network(d, course);
            network(d, course, ROAD_SURFACE);
        } else single_road(course, false);
        color_bed();
        if (count) network(d, course, ROAD_MARKINGS);
        /* Стрелка рисуется поверх полотна, чтобы наконечник был белым. */
        if (count) {
            network(d, course, ROAD_ROUTE);
        } else {
            single_road(course, true);
            composite_route();
        }
    }

    /* Приглушаем узкий горизонт, чтобы он не мешал заголовку. */
    for (unsigned y = 0; !arrow_only && !offroad && y < 14; ++y)
        for (unsigned x = 0; x < ROAD_W; ++x)
            buffer->pixels[y * ROAD_W + x] = lv_color_mix(buffer->pixels[y * ROAD_W + x],
                                                         lv_color_black(), 40 + y * 215 / 14);

    if (arrow_bounds && !offroad) {
        lv_area_t bounds = {ROAD_W, ROAD_H, -1, -1};
        for (int y = 0; y < ROAD_H; ++y) {
            for (int x = 0; x < ROAD_W; ++x) {
                unsigned i = y * ROAD_W + x;
                unsigned opacity = buffer->route[i];
                if (circle && y >= ROAD_H - 17) opacity = opacity * (ROAD_H - 1 - y) / 16;
                if (!opacity) continue;
                buffer->pixels[i] = lv_color_mix(lv_color_white(), lv_color_black(), (uint8_t)opacity);
                if (!buffer->pixels[i].full) continue;
                if (x < bounds.x1) bounds.x1 = x;
                if (x > bounds.x2) bounds.x2 = x;
                if (y < bounds.y1) bounds.y1 = y;
                if (y > bounds.y2) bounds.y2 = y;
            }
        }
        if (bounds.x2 < bounds.x1) { last.main = 0; return NULL; }
        *arrow_bounds = last_arrow_bounds = bounds;
    }
    last_icon = NULL;
    last_arrow_only = arrow_only;
    last.main = d->man_main;
    last.course = course;
    last.count = count;
    last.side_count = side_count;
    memcpy(last.sides, d->man_side, side_count);
    memcpy(last.lanes, d->nav_lanes, bytes);
    finish_road(transparent);
    *changed = true;
    return road_image(transparent);
}

/* LVGL 8 не масштабирует индексированные изображения. Уменьшаем штатный
   символ в тот же RGB565-буфер, чтобы под заголовком помещались круг и разворот. */
const lv_img_dsc_t *hud_nav_compact_icon(const NavImg *icon, bool transparent, bool *changed)
{
    *changed = false;
    if (!icon || icon->img->header.cf != LV_IMG_CF_INDEXED_4BIT || !prepare_buffer()) return NULL;
    if (last_icon == icon && last_transparent == transparent) return road_image(transparent);

    const lv_img_dsc_t *src = icon->img;
    lv_color_t palette[16];
    for (unsigned i = 0; i < 16; ++i) {
        const uint8_t *bgra = src->data + 4 * i;
        /* У штатных стрелок насыщенный синий, у полотна и разметки — серые оттенки. */
        bool route = bgra[0] >= bgra[1] + 24 && bgra[1] >= bgra[2] + 22;
        lv_color_t color = route ? lv_color_white() : lv_color_make(bgra[2], bgra[1], bgra[0]);
        palette[i] = lv_color_mix(color, lv_color_black(), bgra[3]);
    }
    memset(buffer->pixels, 0, sizeof buffer->pixels);
    const int width = NAV_AREA_W * ROAD_H / NAV_AREA_H;
    for (int y = 0; y < ROAD_H; ++y) {
        int sy = (2 * y + 1) * NAV_AREA_H / (2 * ROAD_H) - icon->y;
        if (sy < 0 || sy >= src->header.h) continue;
        for (int x = 0; x < width; ++x) {
            int sx = (2 * x + 1) * NAV_AREA_W / (2 * width) - icon->x;
            if (sx < 0 || sx >= src->header.w) continue;
            unsigned index = lv_img_buf_get_px_color(src, sx, sy, lv_color_black()).full;
            buffer->pixels[y * ROAD_W + (ROAD_W - width) / 2 + x] = palette[index];
        }
    }
    last_icon = icon;
    finish_road(transparent);
    *changed = true;
    return road_image(transparent);
}
