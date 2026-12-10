/* Экран HUD 640×172. Обновляется из снимка CAN-данных каждые 50 мс. */

#include "lvgl.h"
#include "esp_system.h"
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#include "hud_config.h"

/* Проверка конфигурации LVGL для дисплея Waveshare. */
#ifdef ESP_PLATFORM
#if LV_MEM_CUSTOM || (LV_MEM_SIZE < (96U * 1024U))
#error "lv_conf.h: LV_MEM_SIZE < 96 КБ — используйте lv_conf.h рядом с HUD_Waveshare_S3_ver2.ino"
#endif
#endif
#include "hud_mockup.h"
#include "hud_data.h"
#include "vze_table.h"
#include "hud_images.h"
#include "hud_nav_icons.h"
#include "hud_sound.h"
#include "hud_light.h"
#include "hud_ota.h"
#include "hud_source.h"
#include "hud_sounds.h"
#include "psd_speedlimit.h"
#include "hud_log.h"
#include "cam_alert.h"
#include "hud_diag.h"
#include "hud_cams.h"
#include "hud_min_images.h"
#include "src/lcd_bl_bsp/lcd_bl_pwm_bsp.h"
LV_FONT_DECLARE(hud_font_splash);      /* заставка «HUD VAG» (Inter Display Medium 72 px, только нужные буквы) */
LV_FONT_DECLARE(hud_font_splash_sub);  /* подпись платформы под ней (22 px) */

/* Шрифты: Montserrat Bold (SIL OFL 1.1) с табличными цифрами — см. tools/fonts/ */
LV_FONT_DECLARE(hud_font_menu);

#ifdef __cplusplus
extern "C" {
#endif
    void arduino_printf(const char *format, ...);
#ifdef __cplusplus
}
#endif

/* ---------- цвета ---------- */
#define C_GREEN      0x4ad94a
#define C_BLINK_GRN  0x00cc00
#define C_BLINK_RED  0xe00000
#define C_GRAY       0x888888
#define C_LABEL_GRAY 0x8c8c8c
#define C_ORANGE     0xffa500
#define C_YELLOW     0xffcc00
#define C_NAV_ARROW  0x30b0f0
#define C_OVERSPEED  0xff1a1a   /* обводка скорости при превышении */
#define C_SWA        0xff2020   /* Side Assist                     */
#define C_SIGN_RED   0xcc0000
#define C_SIGN_WARN  0xff8080
static lv_obj_t *ps_box, *ps_tri;           /* предупреждение pre sense */

static lv_obj_t *turn_left_container, *turn_right_container;
static lv_obj_t *turn_left_sym, *turn_right_sym;
static lv_obj_t *car_box, *car_part[6];   /* FL FR RL RR HOOD TRUNK — как биты DOOR_* */

/* ---------- мелкие помощники ---------- */
static void vis(lv_obj_t *o, bool v)
{
    bool hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
    if (v && hidden)        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else if (!v && !hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void set_text(lv_obj_t *l, const char *s)
{
    const char *cur = lv_label_get_text(l);
    if (!cur || strcmp(cur, s) != 0) lv_label_set_text(l, s);
}

static void set_text_color(lv_obj_t *o, uint32_t hex)
{
    lv_color_t c = lv_color_hex(hex);
    if (lv_obj_get_style_text_color(o, LV_PART_MAIN).full != c.full)
        lv_obj_set_style_text_color(o, c, 0);
}

static void set_bg_color(lv_obj_t *o, uint32_t hex)
{
    lv_color_t c = lv_color_hex(hex);
    if (lv_obj_get_style_bg_color(o, LV_PART_MAIN).full != c.full)
        lv_obj_set_style_bg_color(o, c, 0);
}

static void set_border_color(lv_obj_t *o, uint32_t hex)
{
    lv_color_t c = lv_color_hex(hex);
    if (lv_obj_get_style_border_color(o, LV_PART_MAIN).full != c.full)
        lv_obj_set_style_border_color(o, c, 0);
}

static void set_font(lv_obj_t *o, const lv_font_t *f)
{
    if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != f)
        lv_obj_set_style_text_font(o, f, 0);
}

static void set_img_color(lv_obj_t *o, uint32_t hex)
{
    /* Для альфа-масок цвет картинки = img_recolor, НО LVGL 8 берёт его,
       только если img_recolor_opa > 0 (иначе маска рисуется чёрной).
       Поэтому у всех таких картинок recolor_opa = COVER. */
    lv_color_t c = lv_color_hex(hex);
    if (lv_obj_get_style_img_recolor(o, LV_PART_MAIN).full != c.full)
        lv_obj_set_style_img_recolor(o, c, 0);
}

enum { SIGN_HIDE, SIGN_LIMIT, SIGN_END, SIGN_RAW, SIGN_NOOVT };

typedef struct { uint8_t mode; uint16_t val; } SignItem;

/* Код VZE -> знак. allow_fallback: для основного знака можно взять ACC_Tempolimit
   и показать сырой код; для дополнительных знаков 2/3 — только то, что точно известно. */
static SignItem vze_eval(uint8_t code, bool suppress, uint8_t tl, bool allow_fallback)
{
    SignItem it = { SIGN_HIDE, 0 };
    if (!code || suppress) return it;
    const VzeEntry *e = &vze_table[code];
    if (e->type == VZE_LIMIT)               { it.mode = SIGN_LIMIT; it.val = e->value; }
    else if (e->type == VZE_END_LIMIT)      { it.mode = SIGN_END; }
    else if (e->type == VZE_NO_OVERTAKE)    { it.mode = SIGN_NOOVT; }
    else if (e->type != VZE_UNKNOWN)        { it.mode = SIGN_HIDE; }
    else if (vze_linear_kmh(code))          { it.mode = SIGN_LIMIT; it.val = vze_linear_kmh(code); }
    else if (!allow_fallback)               { it.mode = SIGN_HIDE; }
    else if (tl == ACC_TEMPOLIMIT_END)      { it.mode = SIGN_END; }
    else if (acc_tempolimit_kmh(tl))        { it.mode = SIGN_LIMIT; it.val = acc_tempolimit_kmh(tl); }
    else                                    { it.mode = SIGN_RAW; it.val = code; }
    return it;
}

/* ---------- камеры фиксации скорости (HUD_CAMS), на месте дорожного знака ---------- */
static bool    g_cam_hit;
static uint8_t g_cam_lim;
static bool    g_cam_over;
static char    g_cam_txt[16];
static volatile uint8_t g_units, g_tol;   /* определены ниже (tentative definition) */
static volatile bool g_cams_on, g_cam_beep;
static lv_obj_t *car_img(lv_obj_t *parent, const lv_img_dsc_t *src, int x, int y, uint32_t col);
static lv_obj_t *sprite_img(lv_obj_t *parent, const lv_img_dsc_t *src, int x, int y);
#if HUD_CAMS
static volatile uint8_t g_lang;
static void cams_update(uint32_t now, const HudData *d, uint16_t *lim_for_speed)
{
    static uint32_t beeped = 0xFFFFFFFFu;
    cam_hit_t h; bool hit = false;
    g_diag.ticks++;
    if (d->valid & V_SPEED) { if (d->speed_kmh > g_diag.max_spd) g_diag.max_spd = d->speed_kmh; }
    bool gate = false;
    if (!g_cams_on)                          g_diag.no_cams_on++;
    else if (!hud_cams_ready())              g_diag.no_db++;
    else if (!(d->valid & V_GPS))            g_diag.no_gps++;
    else if (!(d->valid & V_HDG))            g_diag.no_hdg++;
    else if (!(d->valid & V_SPEED))          g_diag.no_spd++;
    else if (d->gps_fix != 3)                g_diag.no_fix++;
    else if (d->gps_sat < 4)                 g_diag.no_sat++;
    else if (d->gps_hdop_x10 > HUD_CAM_MAX_HDOP_X10) g_diag.no_hdop++;
    else if (d->gps_hdg_x10 == 0xFFFF)       g_diag.no_hdg_val++;
    else if (d->speed_kmh < HUD_CAM_MIN_SPEED_KMH)   g_diag.too_slow++;
    else gate = true;
    if (gate) {
        g_diag.q_run++; g_diag.lat_e6 = d->gps_lat_e6; g_diag.lon_e6 = d->gps_lon_e6;
        hit = cam_query(now, d->gps_lat_e6 / 1e6, d->gps_lon_e6 / 1e6, d->gps_hdg_x10 / 10.0f, (float)d->speed_kmh, &h);
        if (hit) g_diag.q_hit++;
    }
    /* Условия допуска на миг не выполнились (курс/HDOP/скорость/GNSS мигнули) — камеру не гасим сразу,
       иначе на её месте на мгновение вспыхивает обычный знак (VZE/PSD). Если запрос шёл и камеры нет — это настоящий конец. */
    static cam_hit_t s_h_last; static uint32_t s_t_last = 0; static bool s_was = false;
    if (hit)                      { s_h_last = h; s_t_last = now; s_was = true; }
    else if (!gate && g_cams_on && s_was && (now - s_t_last) <= 1500) {
        float left = s_h_last.dist_m - d->speed_kmh / 3.6f * (now - s_t_last) / 1000.0f;   /* расстояние продолжает уменьшаться */
        if (left > 0) { h = s_h_last; h.dist_m = left; hit = true; } else s_was = false;
    }
    else                          s_was = false;

    g_cam_hit = hit;
    if (!hit) return;

    char b[16];
    if (g_units == HUD_UNITS_MI) snprintf(b, sizeof b, "%dft", (int)(h.dist_m * 3.281f / 50) * 50);
    else                         snprintf(b, sizeof b, "%d%s",  (int)(h.dist_m / 10) * 10, g_lang == HUD_LANG_EN ? "m" : "м");   /* без пробела: 330м / 330m */
    snprintf(g_cam_txt, sizeof g_cam_txt, "%s", b);
    g_cam_lim = h.limit;
    bool over = h.limit && d->speed_kmh > h.limit + g_tol;
    g_cam_over = over;
    if (h.idx != beeped) {                              /* новая камера */
        beeped = h.idx;
        g_diag.shown++; g_diag.last_idx = h.idx; g_diag.last_lim = h.limit; g_diag.last_dist_m = (uint16_t)h.dist_m; g_diag.last_spd = d->speed_kmh;
        arduino_printf("[cam] #%lu лимит %u с %.0f м, v=%u, курс %u/кам %d\n", (unsigned long)h.idx, h.limit,
                       h.dist_m, d->speed_kmh, d->gps_hdg_x10 / 10, (int)h.dir_deg);
        if (g_cam_beep && h.limit && d->speed_kmh > h.limit) hud_sound_play(hud_snd_swa_beep, hud_snd_swa_beep_len);
    }
    if (h.limit && h.dist_m <= HUD_CAM_OVERSPEED_M && (*lim_for_speed == 0 || h.limit < *lim_for_speed))
        *lim_for_speed = h.limit;
}
#endif

/* ---------- язык и единицы ---------- */
static volatile uint8_t g_lang  = HUD_LANG;
static volatile uint8_t g_units = HUD_UNITS;

void    hud_set_lang(uint8_t lang)   { g_lang  = lang  == HUD_LANG_EN  ? HUD_LANG_EN  : HUD_LANG_RU;  }
void    hud_set_units(uint8_t units) { g_units = units == HUD_UNITS_MI ? HUD_UNITS_MI : HUD_UNITS_KM; }
uint8_t hud_get_lang(void)           { return g_lang;  }
uint8_t hud_get_units(void)          { return g_units; }
static volatile bool    g_psd   = HUD_PSD_LIMITS;
static volatile bool    g_vze   = HUD_VZE_SIGNS;
void    hud_set_vze(bool on)         { g_vze = on; }
bool    hud_get_vze(void)            { return g_vze; }
static volatile bool    g_cams_on  = HUD_CAMS_ON;         /* камеры: показ */
static volatile bool    g_cam_beep = HUD_CAM_BEEP;        /* камеры: сигнал */
void    hud_set_cams(bool on)        { g_cams_on = on; }
bool    hud_get_cams(void)           { return g_cams_on; }
void    hud_set_cam_beep(bool on)    { g_cam_beep = on; }
bool    hud_get_cam_beep(void)       { return g_cam_beep; }
void    hud_set_psd(bool on)         { g_psd = on; }
bool    hud_get_psd(void)            { return g_psd; }
static volatile uint8_t g_tol   = HUD_OVERSPEED_TOL_KMH;   /* допуск превышения, км/ч (меню 0..20) */
void    hud_set_overspeed_tol(uint8_t kmh) { g_tol = kmh > 20 ? 20 : kmh; }
uint8_t hud_get_overspeed_tol(void)  { return g_tol; }

typedef struct { const char *kmh, *m, *km, *h; } HudTxt;
static const HudTxt TXT_RU = { "км/ч", "м", "км", "ч" };
static const HudTxt TXT_EN = { "km/h", "m", "km", "h" };
static inline const HudTxt *txt(void) { return g_lang == HUD_LANG_EN ? &TXT_EN : &TXT_RU; }

/* скорость для показа: км/ч -> mph в режиме миль. Знаки не пересчитываются:
   на знаке — то, что написано на дорожном знаке */
static inline unsigned spd(unsigned kmh)
{
    return g_units == HUD_UNITS_MI ? (kmh * 1000u + 804u) / 1609u : kmh;
}

/* Дистанция BAP (x10 + единица MIB: 0 м, 1 км, 2 ярд, 3 фут, 4 миля, 5 1/4 мили) -> текст.
   В режиме миль метрика переводится: до 0.1 мили — футы (шаг 10), дальше — мили.
   Имперские единицы (если так настроен MMI) показываются как есть, ярды — в футах.
   Для имперских единиц сокращения латиницей на обоих языках (mi, ft). */
static void fmt_dist(char *b, size_t n, uint32_t x10, uint8_t unit)
{
    const HudTxt *t = txt();
    if (g_units == HUD_UNITS_MI && (unit == 0 || unit == 1)) {
        uint32_t m = (unit == 0) ? x10 / 10 : x10 * 100;            /* метры */
        if (m < 161) {
            uint32_t ft = ((m * 3281u + 500u) / 1000u + 5u) / 10u * 10u;
            snprintf(b, n, "%luft", (unsigned long)ft);
            return;
        }
        x10 = (m * 10u + 804u) / 1609u;                               /* мили x10 */
        unit = 4;
    }
    if (unit == 5) { x10 = x10 / 4; unit = 4; }                       /* 1/4 мили -> мили */
    if (unit == 2) { x10 = x10 * 3; unit = 3; }                       /* ярды -> футы (в шрифте нет 'y') */
    const char *u = (unit == 0) ? t->m : (unit == 1) ? t->km : (unit == 2) ? "" :
                    (unit == 3) ? "ft" : (unit == 4) ? "mi" : "";
    if (unit == 0 || unit == 2 || unit == 3 || x10 >= 100)
        snprintf(b, n, "%lu%s", (unsigned long)(x10 / 10), u);
    else
        snprintf(b, n, "%lu.%lu%s", (unsigned long)(x10 / 10), (unsigned long)(x10 % 10), u);
}

/* ---------- автояркость по Dimmung_01 ---------- */
/* освещённость, лк: LS_Helligkeit_FW x6 (до 6126); когда датчик в потолке —
   верхняя граница диапазона по RLS_Vorfeldhelligkeit_Boost (0 — ярче 24413) */
static int light_lux(const HudData *d)
{
    static const uint16_t boost_lux[16] = { 30000, 24413, 22193, 20176, 18342, 16647, 15158, 13780,
                                            12527, 11388, 10353, 9412, 8556, 7778, 7071, 6428 };
    if ((d->valid & V_RLS) && d->rls_fw <= 1021) {
        if (d->rls_fw >= 1020 && d->rls_boost <= 15) return boost_lux[d->rls_boost];
        return d->rls_fw * 6;
    }
    /* нет RLS_01 — свой фоторезистор (GPIO5), если включён и откалиброван */
    { int l = hud_light_lux(); if (l >= 0) return l; }
    /* иначе — оценка по авто-яркости дисплеев (0 лк -> ~99, 6000 лк -> 253) */
    if ((d->valid & V_DIM) && d->dim_raw <= 253)
        return d->dim_raw <= 99 ? 0 : (d->dim_raw - 99) * 6000 / 154;
    return -1;
}

static void update_brightness(const HudData *d, uint32_t now)
{
    static int cur = -1;
    hud_light_poll();
    int lux = light_lux(d);
    /* колёсико 0..1: BCM1_04; нет — DI_KL_58xd в темноте (там он = колёсико 10..100); нет — по умолчанию */
    float w;
    if (d->valid & V_WHEEL)                                   w = (d->wheel_pct - 1) / 99.0f;
    else if ((d->valid & V_DIM) && d->dim_raw <= 100 && lux <= 0) w = (d->dim_raw - 10) / 90.0f;
    else                                                      w = (HUD_WHEEL_DEFAULT - 1) / 99.0f;
    if (w < 0) w = 0;
    if (w > 1) w = 1;
    int target = HUD_BRIGHT_NO_DATA;
    float t = 0;
    if (lux >= 0) {
        /* освещённость 0..1, логарифмически между DARK и BRIGHT */
        float lo = log10f(HUD_LIGHT_LUX_DARK + 10.0f), hi = log10f(HUD_LIGHT_LUX_BRIGHT + 10.0f);
        t = (log10f(lux + 10.0f) - lo) / (hi - lo);
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        float dark   = HUD_BR_DARK_WHEEL_MIN   + (HUD_BR_DARK_WHEEL_MAX   - HUD_BR_DARK_WHEEL_MIN)   * w;
        float bright = HUD_BR_BRIGHT_WHEEL_MIN + (HUD_BR_BRIGHT_WHEEL_MAX - HUD_BR_BRIGHT_WHEEL_MIN) * w;
        target = (int)(dark + (bright - dark) * t + 0.5f);
    }
    if (now < 1500) return;                      /* подсветка ещё не инициализирована в setup() */
    int next = (cur < 0) ? target
             : (target > cur) ? (target - cur > HUD_BRIGHT_STEP ? cur + HUD_BRIGHT_STEP : target)
             : (cur - target > HUD_BRIGHT_STEP ? cur - HUD_BRIGHT_STEP : target);
    if (next != cur) {
        cur = next;
        setUpduty((uint16_t)(255 - cur));        /* ШИМ подсветки инвертирован: 0 = максимум */
    }
    /* диагностика: раз в 10 с, что пришло и что выставлено */
    static uint32_t last_log;
    if (HUD_LOG_DIM && now - last_log > 10000) {
        last_log = now;
        arduino_printf("[dim] свет %d лк (FW %s%u, Boost %u; фоторез. %d мВ) -> %.0f%%, колёсико %s%u%% -> подсветка %d/255\n",
                       lux, (d->valid & V_RLS) ? "" : "нет ", d->rls_fw * 6u, d->rls_boost, hud_light_mv(), t * 100.0f,
                       (d->valid & V_WHEEL) ? "" : "нет ", d->wheel_pct, cur);
    }
}

/* Три зоны экрана: навигация, скорость со знаком и ассистенты. */
LV_FONT_DECLARE(hud_font_mstreet);  /* улица следующего манёвра */
LV_FONT_DECLARE(hud_font_fullspeed);
LV_FONT_DECLARE(hud_font_mspeed);   /* скорость: Overpass Medium, цифры около 100 px */
LV_FONT_DECLARE(hud_font_mdist);    /* расстояние до манёвра, заданная скорость ACC: цифры 34 px    */
LV_FONT_DECLARE(hud_font_munit22);  /* «км/ч» рядом со скоростью                                    */
LV_FONT_DECLARE(hud_font_munit20);  /* единицы у расстояния и заданной скорости                     */
LV_FONT_DECLARE(hud_font_mcam);     /* расстояние до камеры                                         */
LV_FONT_DECLARE(hud_font_msign2);   /* цифры знака 56 px: 2 цифры (максимум, что влезает в белое поле) */
LV_FONT_DECLARE(hud_font_msign3);   /*   3 цифры                                                    */
LV_FONT_DECLARE(hud_font_mcdisc2);  /* цифры круга камеры: 2 цифры                                   */
LV_FONT_DECLARE(hud_font_mcdisc3);  /*   3 цифры                                                    */

#define MN_LZ_CX    102      /* ось левой зоны 0..205                */
#define MN_CZ_CX    320      /* ось крупной скорости */
#define MN_SPD_CX   332      /* ось скорости в обычной раскладке */
#define MN_ACC_RIGHT_MARGIN 2
#define MN_RZ_CX    (640 - MN_ACC_RIGHT_MARGIN - M_ACC_W + M_ACC_W / 2)
#define MN_ARROW_X  6        /* кадр стрелки 192x130: по центру левой зоны */
#define MN_LANES_Y  146
#define MN_LANES_ABOVE_DIST_Y 106
#define MN_NEXT_GAP   5
#define MN_DIST_BASE 168     /* базовая линия расстояния и заданной скорости ACC */
#define MN_SPD_BASE  106      /* базовая линия скорости               */
#define MN_SIGN_D    56      /* знак / камера                        */
#define MN_SIGN_Y    (172 - MN_SIGN_D)
#define MN_ICON_Y    4
#define MN_SWA_Y     29
#define FULL_SIDE_W  135
#define FULL_SPEED_W (640 - 2 * FULL_SIDE_W)
#define FULL_NAV_CX  (FULL_SIDE_W / 2)
#define FULL_ACC_CX  (640 - FULL_SIDE_W / 2)
#define FULL_ICON_Y  20

static bool full_speed;
static bool swa_gradient;

void hud_set_swa_gradient(bool enabled) { swa_gradient = enabled; }
bool hud_get_swa_gradient(void) { return swa_gradient; }

void hud_set_full_speed(bool enabled)
{
    full_speed = enabled;
}

#define MN_LANE_GREY   0xb0b4be
#define MN_LANE_DARK   0x46464a
#define MN_GREEN       0x2ee64a
#define MN_CAR_GREY 0x787878
#define C_OBJ_WARN 0xe01414
#define MN_YELLOW      0xffc400
#define MN_SWA         0xe22020
#define MN_UNIT_SPEED  0x969696
#define MN_UNIT_SMALL  0xc8c8c8

#define SWA_GLOW_W 112
#define SWA_GLOW_COLOR 0x7c2418

static lv_obj_t *mn_box, *mn_swa_glow_l, *mn_swa_glow_r;
static lv_obj_t *mn_arrow, *mn_nav_lanes, *mn_street, *mn_instruction, *mn_dist_num, *mn_dist_unit, *mn_follow_arrow, *mn_calc;
// Маска бензоколонки из исходного Waveshare HUD.
static const uint8_t img_fuel_icon_map[] = {
    0x00,0x24,0x45,0x41,0x42,0x42,0x41,0x44,0x2f,0x00,0x00,0x00,0x00,0x02,0x00,0x27,0xea,0xff,0xff,0xff,0xff,0xff,0xff,0xf6,
    0x3c,0x01,0x66,0x76,0x00,0x04,0x4a,0xff,0xd5,0x9e,0x9f,0x9f,0x9e,0xc6,0xff,0x60,0x0b,0xf8,0xff,0x60,0x00,0x41,0xfe,0x5a,
    0x00,0x00,0x00,0x00,0x38,0xfe,0x60,0x02,0x46,0xf8,0xfb,0x55,0x42,0xff,0x60,0x08,0x0c,0x0b,0x08,0x41,0xff,0x59,0x00,0x00,
    0x59,0xfd,0xe1,0x42,0xff,0x56,0x00,0x00,0x00,0x00,0x34,0xff,0x73,0x26,0x1c,0x00,0xf3,0xed,0x45,0xff,0xc5,0x7f,0x81,0x81,
    0x7f,0xb7,0xff,0xff,0xff,0xf1,0x45,0xe9,0xee,0x47,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xd2,0xd7,0xff,0x73,0xe1,0xf0,
    0x47,0xff,0xfc,0xfb,0xfb,0xfb,0xfb,0xf8,0xff,0x45,0x65,0xfe,0x6a,0xe2,0xf0,0x47,0xff,0xfe,0xff,0xff,0xff,0xff,0xfb,0xff,
    0x4f,0x6d,0xff,0x6b,0xe2,0xf0,0x47,0xff,0xfe,0xff,0xff,0xff,0xff,0xfb,0xff,0x4d,0x6c,0xff,0x6d,0xe2,0xee,0x47,0xff,0xfe,
    0xff,0xff,0xff,0xff,0xfb,0xff,0x4d,0x6c,0xff,0x62,0xdf,0xf6,0x44,0xff,0xfe,0xff,0xff,0xff,0xff,0xfb,0xff,0x4a,0x6d,0xfe,
    0x9e,0xef,0xcb,0xd2,0xfd,0xfc,0xfd,0xfd,0xfd,0xfd,0xfb,0xfd,0xce,0x52,0xff,0xff,0xff,0x3f,0xff,0xff,0xff,0xff,0xff,0xff,
    0xff,0xff,0xff,0xff,0x22,0x4b,0x98,0x4f,0x00,0xa5,0xcb,0xca,0xcb,0xcb,0xcb,0xcb,0xc9,0xcb,0xa7,0x0b,0x00,0x00,0x00,0x01,
};
static const lv_img_dsc_t img_fuel_icon = {
    .header.cf = LV_IMG_CF_ALPHA_8BIT, .header.always_zero = 0, .header.reserved = 0,
    .header.w = 15, .header.h = 16, .data_size = 240, .data = img_fuel_icon_map,
};

static lv_obj_t *mn_refill_icon, *mn_refill_lbl;
static lv_obj_t *mn_spd, *mn_spd_unit, *mn_spd_ol[8];   /* mn_spd_ol — красная обводка цифр скорости при превышении */
static lv_obj_t *mn_sign, *mn_sign_lbl, *mn_sign_end, *mn_sign_car_l, *mn_sign_car_r;
static lv_obj_t *mn_cam_sq, *mn_cam_disc, *mn_cam_lbl, *mn_cam_eye, *mn_cam_dist;
static lv_obj_t *mn_acc_box, *mn_lane_l, *mn_lane_r, *mn_lead, *mn_arcs, *mn_own, *mn_swa_l, *mn_swa_r;
static lv_obj_t *mn_set_num, *mn_set_unit, *mn_lim;
static lv_obj_t *mn_link, *mn_pair;

typedef struct {
    bool        nav;                 /* навигация ведёт, поверх стрелки ничего нет */
    bool        calc;                /* идёт расчёт маршрута */
    bool        acc_on, acc_set;
    uint8_t     acc_status;
    bool        lim_on, lim_set;
    bool        lka_on, aca_on;
    bool        obj, obj_warn, arcs;
    uint8_t     swa_i, swa_w;
    int         smode;               /* знак по приоритету: SIGN_* */
    uint16_t    sval;
    bool        sign_warn;
    int         ov_opa;              /* превышение: 0..255 */
} MinCtx;

static lv_obj_t *mn_label(lv_obj_t *parent, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

static lv_obj_t *mn_img(lv_obj_t *parent, const lv_img_dsc_t *src, int x, int y, uint32_t col)
{
    lv_obj_t *i = car_img(parent, src, x, y, col);
    lv_obj_add_flag(i, LV_OBJ_FLAG_HIDDEN);
    return i;
}

/* границы чернил строки (от начала надписи): первая и последняя ненулевые колонки глифов */
static void mn_ink(const lv_font_t *f, const char *s, int space, int *x0, int *x1)
{
    int adv = 0, a = 0, b = 0;
    bool first = true;
    for (const char *p = s; *p; p++) {
        lv_font_glyph_dsc_t g;
        if (!lv_font_get_glyph_dsc(f, &g, (uint32_t)(uint8_t)*p, 0)) continue;
        if (g.box_w > 0) {
            if (first) { a = adv + g.ofs_x; first = false; }
            b = adv + g.ofs_x + g.box_w;
        }
        adv += g.adv_w + space;
    }
    *x0 = a; *x1 = b;
}

/* надпись цифр: чернила по центру cx, базовая линия base; возвращает ширину чернил и левый край чернил */
static int mn_dx, mn_dy;                  /* смещение надписи (для обводки скорости), сбрасывается после вызова */
static int mn_digits(lv_obj_t *l, const lv_font_t *f, const char *s, int cx, int base, int *left)
{
    int a, b;
    set_text(l, s);
    mn_ink(f, s, lv_obj_get_style_text_letter_space(l, LV_PART_MAIN), &a, &b);
    int w = b - a;
    int x = cx - w / 2;                       /* левый край чернил */
    lv_obj_set_pos(l, x - a + mn_dx, base - (f->line_height - f->base_line) + mn_dy);
    vis(l, s[0] != 0);
    if (left) *left = x;
    return w;
}

/* цифры в круге: чернила по центру поля (cx, cy в координатах родителя) */
static void mn_center_ink(lv_obj_t *l, const lv_font_t *f, const char *s, int cx, int cy)
{
    int a, b;
    mn_ink(f, s, 0, &a, &b);
    lv_font_glyph_dsc_t g;
    int top = 0, h = 0;
    if (lv_font_get_glyph_dsc(f, &g, '0', 0)) { h = g.box_h; top = (f->line_height - f->base_line) - g.ofs_y - g.box_h; }
    lv_obj_set_align(l, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(l, cx - (a + b) / 2, cy - (top + h / 2));
}

/* надпись на базовой линии, левый край чернил = x */
static void mn_text_at(lv_obj_t *l, const lv_font_t *f, const char *s, int x, int base)
{
    set_text(l, s);
    lv_obj_set_pos(l, x, base - (f->line_height - f->base_line));
    vis(l, s[0] != 0);
}

/* Верх видимой части строки относительно базовой линии. */
static int mn_ink_ascent(const lv_font_t *font, const char *s)
{
    int ascent = 0;
    for (uint32_t i = 0; s[i];) {
        uint32_t letter = _lv_txt_encoded_next(s, &i);
        lv_font_glyph_dsc_t glyph;
        if (lv_font_get_glyph_dsc(font, &glyph, letter, 0) && glyph.box_h) {
            int top = (int)glyph.box_h + glyph.ofs_y;
            if (top > ascent) ascent = top;
        }
    }
    return ascent;
}

static int mn_text_w(const lv_font_t *f, const char *s)
{
    lv_point_t p = { 0, 0 };
    lv_txt_get_size(&p, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p.x;
}

static lv_obj_t *mn_disc(lv_obj_t *parent, int d, int ring, int x, int y)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, d, d);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(C_SIGN_RED), 0);
    lv_obj_set_style_border_width(o, ring, 0);
    lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

/* Подложка создаётся перед дорогой, цифрами и ассистентами. */
static lv_obj_t *mn_swa_glow(lv_obj_t *parent, bool right)
{
    lv_obj_t *glow = lv_obj_create(parent);
    lv_obj_remove_style_all(glow);
    lv_obj_set_size(glow, SWA_GLOW_W, 172);
    lv_obj_set_pos(glow, right ? 640 - SWA_GLOW_W : 0, 0);
    lv_obj_clear_flag(glow, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(glow, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(glow, right ? lv_color_black() : lv_color_hex(SWA_GLOW_COLOR), 0);
    lv_obj_set_style_bg_grad_color(glow, right ? lv_color_hex(SWA_GLOW_COLOR) : lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(glow, LV_GRAD_DIR_HOR, 0);
    lv_obj_add_flag(glow, LV_OBJ_FLAG_HIDDEN);
    return glow;
}

/* Подсказки по полосам имеют собственную строку внизу зоны навигации. */
static HudNavLane mn_lanes[HUD_NAV_MAX_LANES];
static unsigned mn_lane_count;

static void mn_draw_arrow_tip(lv_draw_ctx_t *draw, const lv_draw_line_dsc_t *line,
                              lv_point_t joint, lv_point_t tip, int size)
{
    lv_draw_line(draw, line, &joint, &tip);
    int dx = tip.x - joint.x, dy = tip.y - joint.y;
    if (!dx && !dy) return;
    float wing = size / sqrtf(dx * dx + dy * dy);
    int wing_a = (int)lroundf((dx + dy) * wing);
    int wing_b = (int)lroundf((dx - dy) * wing);
    lv_point_t a = {tip.x - wing_a, tip.y + wing_b};
    lv_point_t b = {tip.x - wing_b, tip.y - wing_a};
    lv_draw_line(draw, line, &tip, &a);
    lv_draw_line(draw, line, &tip, &b);
}

static int mn_lane_tip_offset(unsigned dir)
{
    if (!dir) return 0;
    unsigned kind = (dir - 1) % 3;
    return (int)kind * 5;
}

static void mn_draw_lane_direction(lv_draw_ctx_t *draw, const lv_draw_line_dsc_t *line,
                                   lv_point_t joint, int top, int reach, unsigned dir, int wing)
{
    int side = dir < 4 ? -1 : 1;
    lv_point_t tip = {joint.x + (dir ? side * reach : 0),
                      top + mn_lane_tip_offset(dir)};
    mn_draw_arrow_tip(draw, line, joint, tip, wing);
}

static int mn_follow_width(int height)
{
    return (height * 2 + 2) / 3;
}

static uint8_t mn_follow_shape, mn_follow_dir;

static void mn_draw_follow_arrow(lv_event_t *event)
{
    lv_draw_ctx_t *draw = lv_event_get_draw_ctx(event);
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_target(event), &area);
    int size = lv_area_get_height(&area);
    int width = lv_area_get_width(&area);
    int x = area.x1 + width / 2;
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.width = size >= 28 ? 3 : 2;
    int inset = line.width / 2;
    int top = area.y1 + inset, base = area.y2 - inset;
    int wing = LV_MAX(2, size / 8);
    line.color = lv_color_white();
    line.round_start = line.round_end = 1;

    if (mn_follow_shape < HUD_NAV_COURSES) {
        lv_point_t tail = {x, base}, joint = {x, base - size / 2};
        lv_draw_line(draw, &line, &tail, &joint);
        mn_draw_lane_direction(draw, &line, joint, top - mn_lane_tip_offset(mn_follow_shape),
                               (width - 1) / 2 - inset, mn_follow_shape, wing);
    } else if (mn_follow_shape == HUD_NAV_NEXT_UTURN_L || mn_follow_shape == HUD_NAV_NEXT_UTURN_R) {
        int side = mn_follow_shape == HUD_NAV_NEXT_UTURN_L ? -1 : 1;
        int half = size / 5;
        lv_point_t tail = {x - side * half, base}, a = {tail.x, top};
        lv_point_t b = {x + side * half, top}, tip = {b.x, base};
        lv_draw_line(draw, &line, &tail, &a);
        lv_draw_line(draw, &line, &a, &b);
        mn_draw_arrow_tip(draw, &line, b, tip, wing);
    } else if (mn_follow_shape == HUD_NAV_NEXT_FLAG) {
        lv_point_t a = {x - size / 6, base}, b = {a.x, top}, c = {x + size / 4, top};
        lv_point_t d = {c.x, top + size / 3}, e = {a.x, d.y};
        lv_draw_line(draw, &line, &a, &b);
        lv_draw_line(draw, &line, &b, &c);
        lv_draw_line(draw, &line, &c, &d);
        lv_draw_line(draw, &line, &d, &e);
    } else {
        const int radius = size / 4, cy = area.y1 + size / 2;
        lv_draw_arc_dsc_t ring;
        lv_draw_arc_dsc_init(&ring);
        ring.width = line.width;
        ring.color = lv_color_white();
        lv_point_t center = {x, cy};
        lv_draw_arc(draw, &ring, &center, radius, 0, 360);
        lv_point_t tail = {x, base}, inlet = {x, cy + radius - 1};
        lv_draw_line(draw, &line, &tail, &inlet);
        if (mn_follow_shape == HUD_NAV_NEXT_RING) {
            unsigned angle = mn_follow_dir * 360u / 256u;
            int dx = -lv_trigo_sin(angle), dy = -lv_trigo_sin(angle + 90);
            lv_point_t joint = {x + dx * (radius - 1) / LV_TRIGO_SIN_MAX,
                               cy + dy * (radius - 1) / LV_TRIGO_SIN_MAX};
            int exit_radius = size / 2 - inset;
            int exit_width = (width - 1) / 2 - inset;
            lv_point_t tip = {x + dx * exit_width / LV_TRIGO_SIN_MAX,
                             cy + dy * exit_radius / LV_TRIGO_SIN_MAX};
            mn_draw_arrow_tip(draw, &line, joint, tip, wing);
        }
    }
}

static void mn_draw_lanes(lv_event_t *event)
{
    lv_obj_t *obj = lv_event_get_target(event);
    lv_draw_ctx_t *draw = lv_event_get_draw_ctx(event);
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    int width = lv_area_get_width(&area);
    int top = area.y1 + 2, base = area.y2 - 2;
    int slot = LV_MIN(33, width / (int)LV_MAX(1, mn_lane_count));
    int left = area.x1 + (width - slot * (int)mn_lane_count) / 2;
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.width = slot < 13 ? 1 : 2;
    line.round_start = line.round_end = 1;
    for (unsigned i = 0; i < mn_lane_count; ++i) {
        const HudNavLane *lane = &mn_lanes[i];
        if (!lane->directions) continue;
        int x = left + (int)i * slot + slot / 2;
        int reach = LV_MAX(2, (slot - 4) / 2);
        lv_point_t joint = {x, base - 7};
        for (unsigned dir = 0; dir < HUD_NAV_COURSES; ++dir) {
            if (!(lane->directions & (1u << dir))) continue;
            bool selected = lane->recommended && (dir == lane->primary ||
                            !(lane->directions & (1u << LV_MIN(lane->primary, 7))));
            line.color = lv_color_hex(selected ? 0xffffff : 0x777777);
            mn_draw_lane_direction(draw, &line, joint, top, reach, dir, slot < 13 ? 2 : 3);
        }
        line.color = lv_color_hex(lane->recommended ? 0xffffff : 0x777777);
        lv_point_t tail = {x, base};
        lv_draw_line(draw, &line, &joint, &tail);
    }
}

static void mn_update_lanes(const HudData *d, unsigned count, int width)
{
    HudNavLane visible[HUD_NAV_MAX_LANES];
    unsigned n = 0;
    for (unsigned i = 0; i < count; ++i)
        if (!d->nav_lanes[i].hidden) visible[n++] = d->nav_lanes[i];
    vis(mn_nav_lanes, n > 1);
    lv_obj_set_width(mn_nav_lanes, width);
    if (mn_lane_count != n || memcmp(mn_lanes, visible, n * sizeof visible[0])) {
        mn_lane_count = n;
        memcpy(mn_lanes, visible, n * sizeof visible[0]);
        lv_obj_invalidate(mn_nav_lanes);
    }
}

static void mn_build(lv_obj_t *scr)
{
    mn_box = lv_obj_create(scr);
    lv_obj_remove_style_all(mn_box);
    lv_obj_set_size(mn_box, 640, 172);
    lv_obj_set_pos(mn_box, 0, 0);
    lv_obj_clear_flag(mn_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    mn_swa_glow_l = mn_swa_glow(mn_box, false);
    mn_swa_glow_r = mn_swa_glow(mn_box, true);

    /* слева */
    mn_arrow = lv_img_create(mn_box);
    lv_img_set_pivot(mn_arrow, 0, 0);
    lv_img_set_antialias(mn_arrow, true);
    lv_obj_add_flag(mn_arrow, LV_OBJ_FLAG_HIDDEN);
    mn_street = mn_label(mn_box, &hud_font_mstreet, 0xe1e8eb);
    lv_label_set_long_mode(mn_street, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(mn_street, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(mn_street, 192);
    lv_obj_set_pos(mn_street, MN_ARROW_X, 0);
    mn_instruction = mn_label(mn_box, &hud_font_mstreet, 0xffffff);
    lv_label_set_long_mode(mn_instruction, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(mn_instruction, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_anim_speed(mn_instruction, 44, 0);
    lv_obj_add_flag(mn_instruction, LV_OBJ_FLAG_HIDDEN);
    mn_dist_num  = mn_label(mn_box, &hud_font_mdist, 0xffffff);
    mn_dist_unit = mn_label(mn_box, &hud_font_munit20, MN_UNIT_SMALL);
    mn_follow_arrow = lv_obj_create(mn_box);
    lv_obj_remove_style_all(mn_follow_arrow);
    lv_obj_clear_flag(mn_follow_arrow, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(mn_follow_arrow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(mn_follow_arrow, mn_draw_follow_arrow, LV_EVENT_DRAW_MAIN, NULL);
    mn_calc      = mn_label(mn_box, &hud_font_mdist, C_GRAY);
    mn_nav_lanes = lv_obj_create(mn_box);
    lv_obj_remove_style_all(mn_nav_lanes);
    lv_obj_set_pos(mn_nav_lanes, 0, MN_LANES_Y);
    lv_obj_set_size(mn_nav_lanes, 204, 24);
    lv_obj_clear_flag(mn_nav_lanes, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(mn_nav_lanes, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(mn_nav_lanes, mn_draw_lanes, LV_EVENT_DRAW_MAIN, NULL);

    /* центр */
    for (int i = 0; i < 8; i++) mn_spd_ol[i] = mn_label(mn_box, &hud_font_mspeed, C_OVERSPEED);   /* под цифрами */
    mn_spd      = mn_label(mn_box, &hud_font_mspeed, 0xffffff);
    mn_spd_unit = mn_label(mn_box, &hud_font_munit22, MN_UNIT_SPEED);
    mn_refill_icon = mn_img(mn_box, &img_fuel_icon, 0, 0, MN_UNIT_SPEED);
    mn_refill_lbl = mn_label(mn_box, &hud_font_munit22, MN_UNIT_SPEED);
    vis(mn_refill_icon, false);
    vis(mn_refill_lbl, false);

    /* знак: красное кольцо, белое поле; конец ограничения — серая диагональ; «обгон запрещён» — две машины */
    mn_sign = mn_disc(mn_box, MN_SIGN_D, 6, MN_SPD_CX - MN_SIGN_D / 2, MN_SIGN_Y);
    mn_sign_lbl = lv_label_create(mn_sign);
    lv_label_set_text(mn_sign_lbl, "");
    lv_obj_set_style_text_font(mn_sign_lbl, &hud_font_msign2, 0);
    lv_obj_set_style_text_color(mn_sign_lbl, lv_color_black(), 0);
    lv_obj_center(mn_sign_lbl);
    {
        static lv_point_t end_pts[2] = { {13, MN_SIGN_D - 13}, {MN_SIGN_D - 13, 13} };
        mn_sign_end = lv_line_create(mn_sign);
        lv_line_set_points(mn_sign_end, end_pts, 2);
        lv_obj_set_style_line_width(mn_sign_end, 4, 0);
        lv_obj_set_style_line_color(mn_sign_end, lv_color_hex(C_GRAY), 0);
        lv_obj_set_pos(mn_sign_end, 0, 0);
        lv_obj_add_flag(mn_sign_end, LV_OBJ_FLAG_HIDDEN);
    }
    mn_sign_car_l = car_img(mn_sign, &img_sign_car, (MN_SIGN_D - 38) / 2 - 6,      (MN_SIGN_D - 15) / 2 - 6, C_SIGN_RED);
    mn_sign_car_r = car_img(mn_sign, &img_sign_car, (MN_SIGN_D - 38) / 2 - 6 + 20, (MN_SIGN_D - 15) / 2 - 6, 0x000000);
    lv_obj_add_flag(mn_sign_car_l, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(mn_sign_car_r, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(mn_sign, LV_OBJ_FLAG_HIDDEN);

    /* камера: жёлтый квадрат с круглым знаком лимита (80 %), справа значок камеры, под ним расстояние */
    mn_cam_sq = lv_obj_create(mn_box);
    lv_obj_remove_style_all(mn_cam_sq);
    lv_obj_set_size(mn_cam_sq, MN_SIGN_D, MN_SIGN_D);
    lv_obj_set_pos(mn_cam_sq, MN_CZ_CX - MN_SIGN_D / 2, MN_SIGN_Y);
    lv_obj_set_style_radius(mn_cam_sq, 6, 0);
    lv_obj_set_style_bg_color(mn_cam_sq, lv_color_hex(MN_YELLOW), 0);
    lv_obj_set_style_bg_opa(mn_cam_sq, LV_OPA_COVER, 0);
    lv_obj_clear_flag(mn_cam_sq, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    mn_cam_disc = mn_disc(mn_cam_sq, 44, 5, 6, 6);
    mn_cam_lbl = lv_label_create(mn_cam_disc);
    lv_label_set_text(mn_cam_lbl, "");
    lv_obj_set_style_text_font(mn_cam_lbl, &hud_font_mcdisc2, 0);
    lv_obj_set_style_text_color(mn_cam_lbl, lv_color_black(), 0);
    lv_obj_add_flag(mn_cam_sq, LV_OBJ_FLAG_HIDDEN);
    mn_cam_eye  = mn_img(mn_box, &img_cam_icon, 0, 0, MN_YELLOW);   /* значок камеры 38×29 */
    mn_cam_dist = mn_label(mn_box, &hud_font_mcam, MN_YELLOW);

    /* справа: маски полос и дуг, спрайты машин, Side Assist и заданная скорость */
    mn_acc_box = lv_obj_create(mn_box);
    lv_obj_remove_style_all(mn_acc_box);
    lv_obj_set_size(mn_acc_box, M_ACC_W, M_ACC_H);
    lv_obj_set_pos(mn_acc_box, MN_RZ_CX - M_ACC_W / 2, MN_ICON_Y);
    lv_obj_clear_flag(mn_acc_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    mn_lane_l = car_img(mn_acc_box, &img_m_lane_l, M_LANE_L_X, M_LANE_L_Y, MN_LANE_GREY);
    mn_lane_r = car_img(mn_acc_box, &img_m_lane_r, M_LANE_R_X, M_LANE_R_Y, MN_LANE_GREY);
    mn_lead   = car_img(mn_acc_box, &img_m_lead,   M_LEAD_X,   M_LEAD_Y,   MN_GREEN);
    mn_arcs   = car_img(mn_acc_box, &img_m_arcs,   M_ARCS_X,   M_ARCS_Y,   MN_GREEN);
    mn_own    = car_img(mn_acc_box, &img_m_own,    M_OWN_X,    M_OWN_Y,    MN_GREEN);
    lv_obj_add_flag(mn_acc_box, LV_OBJ_FLAG_HIDDEN);
    int acc_left = MN_RZ_CX - M_ACC_W / 2;
    mn_swa_l = mn_img(mn_box, &img_m_swa, acc_left + M_LANE_L_X + 2, MN_SWA_Y, MN_SWA);
    mn_swa_r = mn_img(mn_box, &img_m_swa,
                      acc_left + M_LANE_R_X + img_m_lane_r.header.w - img_m_swa.header.w - 2,
                      MN_SWA_Y, MN_SWA);
    mn_set_num  = mn_label(mn_box, &hud_font_mdist, 0xffffff);
    mn_set_unit = mn_label(mn_box, &hud_font_munit20, MN_UNIT_SMALL);
    mn_lim = mn_img(mn_box, &img_limiter, MN_RZ_CX - 15, 60, 0xffffff);

    /* нет связи */
    mn_link = mn_label(mn_box, LV_FONT_DEFAULT, 0x666666);
    mn_pair = mn_label(mn_box, &hud_font_menu, C_ORANGE);
    lv_label_set_long_mode(mn_pair, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(mn_pair, 344);
    lv_obj_set_pos(mn_pair, 148, 34);
}

static void mn_acc_layout(bool compact)
{
    static const struct {
        const lv_img_dsc_t *normal, *small;
        int x, y, sx, sy;
    } masks[] = {
        {&img_m_lane_l, &img_c_lane_l, M_LANE_L_X, M_LANE_L_Y, C_LANE_L_X, C_LANE_L_Y},
        {&img_m_lane_r, &img_c_lane_r, M_LANE_R_X, M_LANE_R_Y, C_LANE_R_X, C_LANE_R_Y},
        {&img_m_lead, &img_c_lead, M_LEAD_X, M_LEAD_Y, C_LEAD_X, C_LEAD_Y},
        {&img_m_arcs, &img_c_arcs, M_ARCS_X, M_ARCS_Y, C_ARCS_X, C_ARCS_Y},
        {&img_m_own, &img_c_own, M_OWN_X, M_OWN_Y, C_OWN_X, C_OWN_Y},
    };
    lv_obj_t *layers[] = {mn_lane_l, mn_lane_r, mn_lead, mn_arcs, mn_own};
    int cx = compact ? FULL_ACC_CX : MN_RZ_CX;
    int w = compact ? C_ACC_W : M_ACC_W;
    lv_obj_set_size(mn_acc_box, w, compact ? C_ACC_H : M_ACC_H);
    lv_obj_set_pos(mn_acc_box, cx - w / 2, compact ? FULL_ICON_Y : MN_ICON_Y);
    for (unsigned i = 0; i < sizeof layers / sizeof layers[0]; ++i) {
        lv_img_set_src(layers[i], compact ? masks[i].small : masks[i].normal);
        lv_obj_set_pos(layers[i], compact ? masks[i].sx : masks[i].x, compact ? masks[i].sy : masks[i].y);
    }
    lv_img_set_src(mn_swa_l, compact ? &img_c_swa : &img_m_swa);
    lv_img_set_src(mn_swa_r, compact ? &img_c_swa : &img_m_swa);
    int left = cx - w / 2;
    lv_obj_set_pos(mn_swa_l, compact ? cx - 59 : left + M_LANE_L_X + 2, compact ? 46 : MN_SWA_Y);
    lv_obj_set_pos(mn_swa_r, compact ? cx + 42 : left + M_LANE_R_X + img_m_lane_r.header.w - img_m_swa.header.w - 2,
                   compact ? 46 : MN_SWA_Y);
    lv_obj_set_x(mn_lim, cx - 15);
}

static int mn_readout(lv_obj_t *digits, lv_obj_t *unit_label, const char *num, const char *unit,
                      int cx, int right, int base, int *arrow_size)
{
    const lv_font_t *const fonts[] = {&hud_font_mdist, &hud_font_menu, LV_FONT_DEFAULT};
    const lv_font_t *font;
    const int gap = 7;
    int a, b, reserve;
    int unit_w = unit[0] ? mn_text_w(&hud_font_munit20, unit) + gap : 0;
    for (unsigned i = 0; ; ++i) {
        font = fonts[i];
        mn_ink(font, num, 0, &a, &b);
        reserve = 0;
        if (arrow_size) {
            *arrow_size = mn_ink_ascent(font, num);
            reserve = MN_NEXT_GAP + mn_follow_width(*arrow_size);
        }
        if (!full_speed || b - a + unit_w + reserve <= FULL_SIDE_W - 6 || i == 2) break;
    }
    cx -= reserve / 2;
    right -= reserve;
    set_font(digits, font);
    if (full_speed) cx -= (unit_w + (b - a) % 2) / 2;
    cx = LV_MIN(cx, right - unit_w - (b - a + 1) / 2);
    int left;
    int w = mn_digits(digits, font, num, cx, base, &left);
    mn_text_at(unit_label, &hud_font_munit20, unit, left + w + gap, base);
    return left + w + unit_w;
}

/* Подгоняем видимый контур символа к прямоугольнику левой зоны. */
static lv_point_t mn_nav_position(const lv_area_t *bounds, int left, int right,
                                  int top, int bottom, int *zoom)
{
    int w = lv_area_get_width(bounds), h = lv_area_get_height(bounds);
    *zoom = LV_MAX(1, LV_MIN((right - left) * LV_IMG_ZOOM_NONE / w,
                             (bottom - top) * LV_IMG_ZOOM_NONE / h));
    return (lv_point_t){
        left + (right - left - w * *zoom / LV_IMG_ZOOM_NONE) / 2 -
            bounds->x1 * *zoom / LV_IMG_ZOOM_NONE,
        top + (bottom - top - h * *zoom / LV_IMG_ZOOM_NONE) / 2 -
            bounds->y1 * *zoom / LV_IMG_ZOOM_NONE
    };
}

static bool mn_nav_distance_slot(int x, int w, int base, int ascent, lv_point_t origin, int zoom)
{
    const int gap = 3;
    lv_area_t area = {
        (x - gap - origin.x) * LV_IMG_ZOOM_NONE / zoom - 1,
        (base - ascent - gap - origin.y) * LV_IMG_ZOOM_NONE / zoom - 1,
        (x + w + gap - origin.x) * LV_IMG_ZOOM_NONE / zoom + 1,
        (base + gap - origin.y) * LV_IMG_ZOOM_NONE / zoom + 1
    };
    return hud_nav_rect_clear(&area);
}

static void mn_update(const HudData *d, uint32_t now, const MinCtx *c)
{
    char buf[40];
    const HudTxt *tx = txt();
    static bool compact_layout;
    bool layout_changed = compact_layout != full_speed;
    if (layout_changed) {
        compact_layout = full_speed;
        mn_acc_layout(full_speed);
        lv_obj_set_x(car_box, full_speed ? FULL_NAV_CX - 96 : MN_ARROW_X);
        lv_obj_set_x(ps_box, full_speed ? FULL_NAV_CX - 96 : MN_ARROW_X);
    }

    /* ---- левая зона: стрелка, подсказки по полосам и расстояние ---- */
    {
        bool changed = false;
        lv_area_t bounds;
        const lv_img_dsc_t *src = c->nav ? hud_nav_icon(d, &bounds, &changed) : NULL;
        const char *instruction = c->nav && !src && !c->calc
            ? hud_nav_instruction(d, g_lang == HUD_LANG_EN) : NULL;
        bool maneuver = src || instruction;
        bool street = !full_speed && maneuver && d->man_main != HUD_NAV_OFFROAD && d->nav_next_street[0];
        vis(mn_street, street);
        if (street) set_text(mn_street, d->nav_next_street);

        int width = full_speed ? FULL_SIDE_W : 204;
        unsigned lane_count = maneuver && d->man_main != HUD_NAV_OFFROAD
            ? LV_MIN(d->nav_lane_count, HUD_NAV_MAX_LANES) : 0;
        mn_update_lanes(d, lane_count, width);
        bool show_lanes = mn_lane_count > 1;
        bool distance = maneuver && (d->valid & V_MDIST);
        vis(mn_arrow, src != NULL);
        vis(mn_dist_num, distance);
        vis(mn_dist_unit, distance);

        int left = 5, right = width - 5, top = street ? 28 : 5;
        bool lanes_above_dist = full_speed && show_lanes && distance;
        int lanes_y = lanes_above_dist ? MN_LANES_ABOVE_DIST_Y : MN_LANES_Y;
        lv_obj_set_y(mn_nav_lanes, lanes_y);
        int distance_base = show_lanes && !lanes_above_dist ? 139 : MN_DIST_BASE;
        uint8_t follow = maneuver && !c->calc
            ? hud_nav_next_shape(d->man2_main, d->man2_dir) : HUD_NAV_NO_COURSE;
        bool show_follow = follow != HUD_NAV_NO_COURSE;
        int follow_size = show_follow ? mn_ink_ascent(&hud_font_mdist, "0") : 0;
        int *follow_readout_size = show_follow ? &follow_size : NULL;
        int follow_x = right - mn_follow_width(follow_size);
        char num[16] = {0}, unit[12] = {0};
        if (distance) {
            char formatted[24];
            fmt_dist(formatted, sizeof formatted, d->man_dist_x10, d->man_unit);
            int split = (int)strspn(formatted, "0123456789.");
            snprintf(num, sizeof num, "%.*s", split, formatted);
            snprintf(unit, sizeof unit, "%s", formatted + split);
        }

        vis(mn_instruction, instruction != NULL);
        const char *label = instruction ? instruction : "";
        if (lv_label_get_text(mn_instruction) != label)
            lv_label_set_text_static(mn_instruction, label);
        if (instruction) {
            int bottom = distance || show_follow ? distance_base - 39 : show_lanes ? 141 : 164;
            if (lanes_above_dist) bottom = lanes_y - 5;
            lv_obj_set_width(mn_instruction, right - left);
            lv_obj_set_pos(mn_instruction, left, (top + bottom - hud_font_mstreet.line_height) / 2);
            if (distance)
                follow_x = mn_readout(mn_dist_num, mn_dist_unit, num, unit, width / 2,
                                      width - 4, distance_base, follow_readout_size) + MN_NEXT_GAP;
        } else if (src) {
            int bottom = show_follow ? distance_base - 39 : show_lanes ? 141 : distance ? 122 : 164;
            if (lanes_above_dist) bottom = lanes_y - 5;
            int zoom;
            lv_point_t origin = mn_nav_position(&bounds, left, right, top, bottom, &zoom);
            if (distance) {
                if (show_lanes && !show_follow && !lanes_above_dist) {
                    const lv_font_t *font = &hud_font_menu;
                    int a, b;
                    mn_ink(font, num, 0, &a, &b);
                    int unit_w = unit[0] ? mn_text_w(&hud_font_munit20, unit) + 3 : 0;
                    if (b - a + unit_w > width / 2) {
                        font = LV_FONT_DEFAULT;
                        mn_ink(font, num, 0, &a, &b);
                    }
                    int readout_width = b - a + unit_w;
                    bool on_left = bounds.x1 + bounds.x2 > src->header.w - 1;
                    int edge[] = { left, right - readout_width };
                    int ascent = LV_MAX(mn_ink_ascent(font, num), mn_ink_ascent(&hud_font_munit20, unit));
                    int middle = (top + bottom) / 2 + 8;
                    int levels[] = {middle, middle + 16, middle - 16, bottom - 4, top + ascent + 3};
                    int x = edge[on_left ? 0 : 1], base = middle;
                    bool found = false;
                    for (unsigned i = 0; i < sizeof levels / sizeof levels[0] && !found; ++i) {
                        for (unsigned side = 0; side < 2; ++side) {
                            int candidate = edge[on_left ? side : 1 - side];
                            if (!mn_nav_distance_slot(candidate, readout_width, levels[i], ascent, origin, zoom)) continue;
                            x = candidate;
                            base = levels[i];
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        if (on_left) left += readout_width + 5;
                        else right -= readout_width + 5;
                        origin = mn_nav_position(&bounds, left, right, top, bottom, &zoom);
                    }
                    set_font(mn_dist_num, font);
                    mn_digits(mn_dist_num, font, num, x + (b - a) / 2, base, NULL);
                    mn_text_at(mn_dist_unit, &hud_font_munit20, unit, x + b - a + 3, base);
                } else {
                    follow_x = mn_readout(mn_dist_num, mn_dist_unit, num, unit, width / 2,
                                          width - 4, distance_base, follow_readout_size) + MN_NEXT_GAP;
                }
            }
            if (lv_img_get_src(mn_arrow) != src) {
                lv_img_set_src(mn_arrow, src);
                lv_img_set_pivot(mn_arrow, 0, 0);
            }
            if (lv_img_get_zoom(mn_arrow) != zoom) lv_img_set_zoom(mn_arrow, (uint16_t)zoom);
            lv_obj_set_pos(mn_arrow, origin.x, origin.y);
            if (changed) lv_obj_invalidate(mn_arrow);
        }
        vis(mn_follow_arrow, show_follow);
        if (show_follow) {
            lv_obj_set_size(mn_follow_arrow, mn_follow_width(follow_size), follow_size);
            lv_obj_set_pos(mn_follow_arrow, follow_x, distance_base - follow_size);
            if (mn_follow_shape != follow || mn_follow_dir != d->man2_dir) {
                mn_follow_shape = follow;
                mn_follow_dir = d->man2_dir;
                lv_obj_invalidate(mn_follow_arrow);
            }
        }
        if (!full_speed && c->nav && c->calc) mn_digits(mn_calc, &hud_font_mdist, "...", MN_LZ_CX, 80, NULL);
        else vis(mn_calc, false);
    }

    /* ---- центр: скорость, «км/ч», долив, знак / камера ---- */
    {
        bool refill = (d->valid & (V_SPEED | V_BCFUEL)) == (V_SPEED | V_BCFUEL) && d->speed_kmh == 0;
        vis(mn_refill_icon, refill);
        vis(mn_refill_lbl, refill);
        if (d->valid & V_SPEED) {
            snprintf(buf, sizeof buf, "%u", spd(d->speed_kmh));
            const lv_font_t *font = full_speed ? &hud_font_fullspeed : &hud_font_mspeed;
            int base = full_speed ? 172 - 3 - font->base_line : MN_SPD_BASE;
            int space = 0;
            if (full_speed) {
                int a, b;
                mn_ink(font, buf, 0, &a, &b);
                int extra = b - a - (FULL_SPEED_W - 6);
                int gaps = (int)strlen(buf) - 1;
                if (extra > 0 && gaps > 0) space = -(extra + gaps - 1) / gaps;
            }
            int left;
            set_font(mn_spd, font);
            if (lv_obj_get_style_text_letter_space(mn_spd, LV_PART_MAIN) != space)
                lv_obj_set_style_text_letter_space(mn_spd, space, 0);
            int cx = full_speed ? MN_CZ_CX : MN_SPD_CX;
            int w = mn_digits(mn_spd, font, buf, cx, base, &left);
            /* превышение — красная обводка вокруг белых цифр */
            static const int8_t off[8][2] = { {-3,0},{3,0},{0,-3},{0,3},{-2,-2},{2,-2},{-2,2},{2,2} };
            for (int i = 0; i < 8; i++) {
                if (c->ov_opa > 0) {
                    mn_dx = off[i][0]; mn_dy = off[i][1];
                    set_font(mn_spd_ol[i], font);
                    if (lv_obj_get_style_text_letter_space(mn_spd_ol[i], LV_PART_MAIN) != space)
                        lv_obj_set_style_text_letter_space(mn_spd_ol[i], space, 0);
                    mn_digits(mn_spd_ol[i], font, buf, cx, base, NULL);
                    mn_dx = mn_dy = 0;
                    if (lv_obj_get_style_text_opa(mn_spd_ol[i], LV_PART_MAIN) != c->ov_opa) lv_obj_set_style_text_opa(mn_spd_ol[i], (lv_opa_t)c->ov_opa, 0);
                }
                vis(mn_spd_ol[i], c->ov_opa > 0);
            }
            const char *unit = g_units == HUD_UNITS_MI ? "mph" : tx->kmh;
            int unit_base = base - mn_ink_ascent(font, buf) + mn_ink_ascent(&hud_font_munit22, unit);
            if (full_speed) vis(mn_spd_unit, false);
            else mn_text_at(mn_spd_unit, &hud_font_munit22, unit, left + w + 10, unit_base);

            if (refill) {
                unsigned liters = (HUD_TANK_L * (100u - d->bc_fuel_pct) + 50u) / 100u;
                snprintf(buf, sizeof buf, "%u %s", liters, g_lang == HUD_LANG_EN ? "L" : "л");
                int x = left - 18 - mn_text_w(&hud_font_munit22, buf);
                mn_text_at(mn_refill_lbl, &hud_font_munit22, buf, x, unit_base);
                lv_obj_set_pos(mn_refill_icon, x - 5 - img_fuel_icon.header.w, unit_base - img_fuel_icon.header.h);
            }
        } else {
            vis(mn_spd, false);
            for (int i = 0; i < 8; i++) vis(mn_spd_ol[i], false);
            vis(mn_spd_unit, false);
        }

        bool cam = !full_speed && g_cam_hit;
        vis(mn_cam_sq, cam);
        vis(mn_cam_eye, cam);
        vis(mn_cam_dist, cam);
        if (cam) {
            snprintf(buf, sizeof buf, "%u", g_cam_lim);
            const lv_font_t *cf = g_cam_lim >= 100 ? &hud_font_mcdisc3 : &hud_font_mcdisc2;
            set_font(mn_cam_lbl, cf);
            set_text(mn_cam_lbl, g_cam_lim ? buf : "");
            mn_center_ink(mn_cam_lbl, cf, buf, 17, 17);          /* поле круга 34 px */
            bool ph = g_cam_over && (now % 400) < 200;
            set_bg_color(mn_cam_disc, ph ? C_SIGN_WARN : 0xffffff);
            set_img_color(mn_cam_eye, g_cam_over ? 0xff3030 : MN_YELLOW);
            /* Значок камеры справа от квадрата, расстояние под ним, блок до нижнего края. */
            int tw = mn_text_w(&hud_font_mcam, g_cam_txt);
            int bw = tw > 46 ? tw : 46;
            int bx = MN_CZ_CX + MN_SIGN_D / 2 + 14, by = 172 - (40 + 4 + 22);
            lv_obj_set_pos(mn_cam_eye, bx + (bw - 38) / 2, by + 40 - 29);   /* низ значка там же, где был низ прежнего (40 px) */
            set_text(mn_cam_dist, g_cam_txt);
            lv_obj_set_pos(mn_cam_dist, bx + (bw - tw) / 2, by + 40 + 4 + 20 - (hud_font_mcam.line_height - hud_font_mcam.base_line));
            set_text_color(mn_cam_dist, g_cam_over ? 0xff3030 : MN_YELLOW);
        }

        bool sg = !full_speed && !cam && c->smode != SIGN_HIDE && c->smode != SIGN_RAW;
        vis(mn_sign, sg);
        if (sg) {
            bool wr = HUD_SIGN_WARN_FLASH && c->sign_warn && (now % 500) < 250;
            set_bg_color(mn_sign, wr ? C_SIGN_WARN : 0xffffff);
            set_border_color(mn_sign, (c->smode == SIGN_LIMIT || c->smode == SIGN_NOOVT) ? C_SIGN_RED : C_GRAY);
            vis(mn_sign_end, c->smode == SIGN_END);
            vis(mn_sign_car_l, c->smode == SIGN_NOOVT);
            vis(mn_sign_car_r, c->smode == SIGN_NOOVT);
            if (c->smode == SIGN_LIMIT) {
                snprintf(buf, sizeof buf, "%u", c->sval);
                const lv_font_t *sf = c->sval >= 100 ? &hud_font_msign3 : &hud_font_msign2;
                set_font(mn_sign_lbl, sf);
                set_text(mn_sign_lbl, buf);
                mn_center_ink(mn_sign_lbl, sf, buf, 22, 22);     /* поле знака 44 px */
            } else {
                set_text(mn_sign_lbl, "");
            }
        }
    }

    /* ---- правая зона: иконка ACC, Side Assist, заданная скорость ---- */
    {
        bool swa_any = (c->swa_i | c->swa_w) != 0;
        bool icon = c->lka_on || c->aca_on || swa_any ||
                    (!c->lim_on && (c->acc_on || c->obj_warn));
        vis(mn_acc_box, icon);
        if (icon) {
            uint32_t car = c->acc_on ? (c->acc_status == 3 ? MN_GREEN : c->acc_status == 4 ? 0xffffff : MN_CAR_GREY) : MN_CAR_GREY;
            uint32_t lane_idle = ((c->acc_on && c->acc_status >= 3) || swa_any) ? MN_LANE_GREY : MN_LANE_DARK;   /* Side Assist — серые полосы */
            for (int side = 0; side < 2; side++) {
                uint8_t lv  = side ? d->lka_line_r : d->lka_line_l;
                bool    wr  = d->lka_warn & (side ? 2 : 1);
                uint32_t col;
                if (c->lka_on) {
                    if (wr || lv == 3)  col = ((now % 500) < 250) ? C_ORANGE : MN_LANE_DARK;
                    else if (lv == 2)   col = MN_GREEN;
                    else                col = MN_YELLOW;
                } else if (c->aca_on)   col = MN_GREEN;
                else                    col = lane_idle;
                set_img_color(side ? mn_lane_r : mn_lane_l, col);
            }
            bool veh = !c->lim_on;                       /* при лимитере машин и радара нет — только полосы */
            vis(mn_own, veh);
            if (veh) set_img_color(mn_own, car);
            vis(mn_lead, veh && c->obj);
            if (veh && c->obj) set_img_color(mn_lead, c->obj_warn ? C_OBJ_WARN : car);
            vis(mn_arcs, veh && c->arcs);
            if (veh && c->arcs) set_img_color(mn_arcs, car);
        }
        uint8_t sides = c->swa_i | c->swa_w;
        bool flash_on = (now % 400) < 200;
        uint8_t glow_sides = flash_on ? sides : c->swa_i & ~c->swa_w;
        uint8_t triangle_sides = flash_on || !c->swa_w ? sides : 0;
        vis(mn_swa_glow_l, swa_gradient && (glow_sides & 1));
        vis(mn_swa_glow_r, swa_gradient && (glow_sides & 2));
        vis(mn_swa_l, !swa_gradient && (triangle_sides & 1));
        vis(mn_swa_r, !swa_gradient && (triangle_sides & 2));

        /* заданная скорость ACC / лимитера под иконкой */
        bool lim_num = c->lim_on && c->lim_set;
        bool acc_num = !c->lim_on && c->acc_on && c->acc_set;
        vis(mn_lim, c->lim_on);
        if (c->lim_on) set_img_color(mn_lim, c->lim_set ? 0xffffff : C_GRAY);
        if (lim_num || acc_num) {
            unsigned raw = lim_num ? d->limiter_raw : d->acc_set_raw;
            snprintf(buf, sizeof buf, "%u", spd((raw * 32u + 50u) / 100u));
            bool dim = acc_num && d->acc_status == 2;
            mn_readout(mn_set_num, mn_set_unit, buf, g_units == HUD_UNITS_MI ? "mph" : tx->kmh,
                       full_speed ? FULL_ACC_CX : MN_RZ_CX, 640 - MN_ACC_RIGHT_MARGIN, MN_DIST_BASE, NULL);
            set_text_color(mn_set_num, dim ? 0x828282 : 0xffffff);
            set_text_color(mn_set_unit, dim ? 0x6e6e6e : MN_UNIT_SMALL);
        } else {
            vis(mn_set_num, false);
            vis(mn_set_unit, false);
        }
    }

    /* ---- нет связи ---- */
    {
        bool pf = !d->link_up && hud_src_pair_failed();
        if (pf) set_text(mn_pair, g_lang == HUD_LANG_EN
            ? "Pairing rejected. Check the passkey or reset pairings on the device: hold BOOT for 5 s."
            : "Сопряжение не принято. Проверьте код доступа или сбросьте сопряжения на устройстве: удерживайте BOOT 5 с.");
        vis(mn_pair, pf);
        bool ls = false;   /* без связи — заставка */
        if (ls) {
            set_text(mn_link, LV_SYMBOL_BLUETOOTH " ...");
            lv_obj_set_pos(mn_link, MN_CZ_CX - mn_text_w(LV_FONT_DEFAULT, LV_SYMBOL_BLUETOOTH " ...") / 2, 4);
        }
        vis(mn_link, ls);
    }
}


#if HUD_LOG_MEM
/* раз в 10 с: память LVGL и кучи, запас стека задачи LVGL — чтобы по журналу отличить утечку/фрагментацию от других причин перезагрузки */
static void mem_timer_cb(lv_timer_t *t)
{
    (void)t;
    lv_mem_monitor_t m;
    lv_mem_monitor(&m);
    unsigned stk = 0;
#ifdef ESP_PLATFORM
    TaskHandle_t th = xTaskGetHandle("LVGL");
    if (th) stk = (unsigned)uxTaskGetStackHighWaterMark(th) * sizeof(StackType_t);
#endif
    arduino_printf("[mem] LVGL занято %u из %u Б, пик %u Б, фрагментация %u%%, крупнейший свободный %u Б; куча свободно %u Б (мин. %u Б); стек LVGL свободно (мин.) %u Б\n",
                   (unsigned)(m.total_size - m.free_size), (unsigned)m.total_size, (unsigned)m.max_used, (unsigned)m.frag_pct,
                   (unsigned)m.free_biggest_size, (unsigned)esp_get_free_heap_size(), (unsigned)esp_get_minimum_free_heap_size(), stk);
}
#endif

/* ---------- заставка, пока нет связи ---------- */
/* Весь экран: «HUD VAG» крупно, тонкая линия с градиентом, подпись платформы (MLB EVO / MQB — по HUD_PLATFORM), внизу мелкий
   серый значок Bluetooth. Появляется, только если связи (BLE / свой CAN) нет дольше SPLASH_DELAY_MS — короткие пропадания
   не мигают, плавно (0,7 с); как только связь есть (link_up) — пропадает сразу. Если сопряжение отклонено — вместо подписи
   и значка показывается подсказка про код доступа. Меню настроек и экран обновления лежат поверх заставки. */
#if HUD_PLATFORM == HUD_PLATFORM_MQB
#define SPLASH_PLAT_DEFAULT "MQB"
#else
#define SPLASH_PLAT_DEFAULT "MLB EVO"
#endif
#define SPLASH_W          640
#define SPLASH_H          172
#define SPLASH_DELAY_MS   1500    /* столько связи не должно быть, чтобы заставка появилась */
#define SPLASH_TITLE_CY   58      /* центр заглавных «HUD VAG» по вертикали */
#define SPLASH_LINE_Y     100
#define SPLASH_SUB_CY     122
#define SPLASH_BT_Y       148
#define SPLASH_TITLE_LS   9       /* разрядка, px */
#define SPLASH_SUB_LS     8
#define C_SPLASH_TITLE    0xf2f5f8
#define C_SPLASH_SUB      0x9db0c4
static char      g_splash_plat[24] = SPLASH_PLAT_DEFAULT;
static lv_obj_t *splash, *splash_in, *splash_sub, *splash_bt, *splash_msg;

void hud_set_splash_plat(const char *s)
{
    if (s && *s) { strncpy(g_splash_plat, s, sizeof g_splash_plat - 1); g_splash_plat[sizeof g_splash_plat - 1] = 0; }
}

static lv_obj_t *splash_label(lv_obj_t *par, const lv_font_t *f, const char *s, int ls, uint32_t col, int cap_cy)
{
    lv_obj_t *l = lv_label_create(par);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_text_letter_space(l, ls, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, SPLASH_W);
    lv_label_set_text(l, s);
    lv_font_glyph_dsc_t g; int top = 0, h = 0;
    if (lv_font_get_glyph_dsc(f, &g, 'H', 0)) { h = g.box_h; top = (f->line_height - f->base_line) - g.ofs_y - g.box_h; }
    lv_obj_set_pos(l, 0, cap_cy - (top + h / 2));
    return l;
}

static void splash_rule(lv_obj_t *par, int x, int w, bool rise)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o, w, 2);
    lv_obj_set_pos(o, x, SPLASH_LINE_Y);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(rise ? 0x000000 : C_NAV_ARROW), 0);
    lv_obj_set_style_bg_grad_color(o, lv_color_hex(rise ? C_NAV_ARROW : 0x000000), 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_HOR, 0);
}

static void splash_build(lv_obj_t *scr)
{
    splash = lv_obj_create(scr);
    lv_obj_remove_style_all(splash);
    lv_obj_set_size(splash, SPLASH_W, SPLASH_H);
    lv_obj_set_pos(splash, 0, 0);
    lv_obj_set_style_bg_color(splash, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(splash, LV_OPA_COVER, 0);
    lv_obj_clear_flag(splash, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    splash_in = lv_obj_create(splash);              /* содержимое — отдельным слоем, чтобы плавно проявлять его на чёрном */
    lv_obj_remove_style_all(splash_in);
    lv_obj_set_size(splash_in, SPLASH_W, SPLASH_H);
    lv_obj_clear_flag(splash_in, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    splash_label(splash_in, &hud_font_splash, "HUD VAG", SPLASH_TITLE_LS, C_SPLASH_TITLE, SPLASH_TITLE_CY);
    splash_rule(splash_in, SPLASH_W / 2 - 180, 180, true);
    splash_rule(splash_in, SPLASH_W / 2, 180, false);
    splash_sub = splash_label(splash_in, &hud_font_splash_sub, g_splash_plat, SPLASH_SUB_LS, C_SPLASH_SUB, SPLASH_SUB_CY);
    splash_bt = lv_label_create(splash_in);          /* мелкий значок связи внизу */
    lv_obj_set_style_text_font(splash_bt, LV_FONT_DEFAULT, 0);
    lv_obj_set_style_text_color(splash_bt, lv_color_hex(0x666666), 0);
    lv_obj_set_style_text_align(splash_bt, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(splash_bt, SPLASH_W);
    lv_label_set_text(splash_bt, LV_SYMBOL_BLUETOOTH " ...");
    lv_obj_set_pos(splash_bt, 0, SPLASH_BT_Y);
    splash_msg = lv_label_create(splash_in);         /* сопряжение отклонено — подсказка вместо подписи */
    lv_label_set_long_mode(splash_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(splash_msg, &hud_font_menu, 0);
    lv_obj_set_style_text_color(splash_msg, lv_color_hex(C_ORANGE), 0);
    lv_obj_set_style_text_align(splash_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(splash_msg, 580);
    lv_obj_set_pos(splash_msg, (SPLASH_W - 580) / 2, SPLASH_LINE_Y + 12);
    lv_obj_add_flag(splash_msg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(splash, LV_OBJ_FLAG_HIDDEN);
}

static void splash_fade_cb(void *o, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)o, (lv_opa_t)v, 0); }

static void splash_show(bool on)
{
    bool was = !lv_obj_has_flag(splash, LV_OBJ_FLAG_HIDDEN);
    if (on && !was) {
        lv_obj_clear_flag(splash, LV_OBJ_FLAG_HIDDEN);
        lv_anim_t a; lv_anim_init(&a);
        lv_anim_set_var(&a, splash_in); lv_anim_set_exec_cb(&a, splash_fade_cb);
        lv_anim_set_values(&a, 0, 255); lv_anim_set_time(&a, 700);
        lv_anim_start(&a);
    } else if (!on && was) {
        lv_anim_del(splash_in, splash_fade_cb);
        lv_obj_add_flag(splash, LV_OBJ_FLAG_HIDDEN);   /* связь есть — убираем сразу */
    }
}

static void hud_update_cb(lv_timer_t *t)
{
    (void)t;
    HudData d;
    hud_data_snapshot(&d);
    uint32_t now = hud_now_ms();
    uint16_t lim_kmh_for_speed = 0;
    int ov_opa = 0;

    {   /* заставка: связи нет дольше SPLASH_DELAY_MS (в режиме обновления её нет — там свой экран) */
        static bool nl_run; static uint32_t nl_since;
        bool nl = !d.link_up && !hud_ota_mode();
        if (!nl) nl_run = false; else if (!nl_run) { nl_run = true; nl_since = now; }
        bool sp = nl && (uint32_t)(now - nl_since) >= SPLASH_DELAY_MS;
        splash_show(sp);
        if (sp) {
            bool spf = hud_src_pair_failed();
            if (spf) set_text(splash_msg, g_lang == HUD_LANG_EN
                ? "Pairing rejected. Check the passkey or reset pairings on the device: hold BOOT for 5 s."
                : "Сопряжение не принято. Проверьте код доступа или сбросьте сопряжения на устройстве: удерживайте BOOT 5 с.");
            vis(splash_msg, spf);
            vis(splash_sub, !spf);
            vis(splash_bt, !spf);
            set_text(splash_sub, g_splash_plat);
            update_brightness(&d, now);
            return;
        }
    }

    update_brightness(&d, now);

#if HUD_LOG_HUD
    static bool speed_visible;
    bool speed_fresh = (d.valid & V_SPEED) != 0;
    if (speed_visible && !speed_fresh)
        arduino_printf("[hud] скорость погасла: нет свежего кадра 0x30B (link=%d, потерь=%lu)\n",
                       d.link_up, (unsigned long)d.batches_lost);
    speed_visible = speed_fresh;
#endif

    /* --- ACC / лимитер: значок + заданная скорость ---
       Режимы не пересекаются: при лимитере ACC_Status_Anzeige = 0. */
    bool acc_v   = d.valid & V_ACC;
    bool acc_set = d.acc_set_raw != 0 && d.acc_set_raw < 0x3FF;      /* скорость ACC задана */
    /* ACC показываем, когда он регулирует (3) или водитель превышает (4),
       а в пассиве (2) — только если скорость уже задана. Пассив без скорости —
       ни значка, ни числа, ни машин на значке ACC/LKA. */
    bool acc_on  = acc_v && (d.acc_status == 3 || d.acc_status == 4 ||
                             (d.acc_status == 2 && acc_set));
    bool lim_on  = (d.valid & V_LIM) && d.limiter_raw != 1022;   /* 1022 = выкл, 1023 = вкл без скорости */
    bool lim_set = lim_on && d.limiter_raw < 1022;

    bool lka_on = (d.valid & V_LKA) && d.lka_state != LKA_OFF;
    bool aca_on = acc_on && d.aca_lane == 2;          /* удержание в полосе в составе ACC */
    /* машина впереди (ACC_Relevantes_Objekt_02):
       1 — цель при регулировании или временном превышении, белым;
       2 — предупреждение (опасная дистанция): ВСЕГДА, даже при выключенном ACC, красным */
    bool obj_warn = (d.valid & V_ACC) && d.acc_object == 2;
    bool obj = obj_warn || (acc_on && d.acc_status != 2 && d.acc_object == 1);
    /* Радар: при регулировании всегда, при временном превышении — когда есть цель. */
    bool arcs = (acc_on && d.acc_status == 3) || (obj && d.acc_status == 4);
    /* Side Assist: машина сбоку — полоска этой стороны красная (поверх цвета LKA),
       попытка перестроения — мигает красным + звук. Работает и без LKA / ACC. */
    uint8_t swa_i = 0, swa_w = 0;
#if HUD_SWA
    if (d.valid & V_SWA) { swa_i = d.swa_info; swa_w = d.swa_warn; }
#endif
#if HUD_SWA && HUD_SWA_BEEP
    {   /* звук: на появлении предупреждения и дальше раз в HUD_SWA_BEEP_REPEAT_MS */
        static uint32_t last_beep = 0;
        static uint8_t  prev_w = 0;
        if (swa_w && (!prev_w || now - last_beep >= HUD_SWA_BEEP_REPEAT_MS)) {
            hud_sound_play(hud_snd_swa_beep, hud_snd_swa_beep_len);
            last_beep = now;
        }
        prev_w = swa_w;
    }
#endif

    /* --- знаки ---
       Основной знак, по приоритету: PSD явный знак -> VZE_01 -> PSD по правилам.
       Смена PSD явный -> по правилам — с задержкой HUD_PSD_LEGAL_DELAY_MS (мерцание
       при перестройке дерева сегментов). Дополнительные знаки (VZE 2/3, запрет
       обгона) показываются по очереди с основным, каждый HUD_SIGN_CYCLE_MS. */
    SignItem items[4]; int n_items = 0;
    {
        static uint32_t pe_t = 0; static uint16_t pe_kmh = 0; static bool pe_novt = false;
        psd_limit_t P = { 0, PSD_LIM_NONE, false };
        if (g_psd) {
            P = psd_get(now, 3000);
            if (P.src == PSD_LIM_EXPLICIT) { pe_t = now ? now : 1; pe_kmh = P.kmh; pe_novt = P.no_overtake; }
        } else {
            pe_t = 0;
        }
        bool psd_expl = pe_t && (now - pe_t) < HUD_PSD_LEGAL_DELAY_MS;
        uint8_t tl = (d.valid & V_ACC) ? d.acc_tempolimit : 0;
        bool sv = g_vze && (d.valid & V_SIGN);              /* знаки VZE выключены в меню — не смотрим */

        SignItem main = { SIGN_HIDE, 0 };
        if (psd_expl)                                        { main.mode = SIGN_LIMIT; main.val = pe_kmh; }
        if (main.mode == SIGN_HIDE && sv)                    main = vze_eval(d.sign_raw, d.sign_suppress, tl, true);
        if (main.mode == SIGN_HIDE && (P.src == PSD_LIM_LEGAL || P.src == PSD_LIM_ENDED))
                                                             { main.mode = SIGN_LIMIT; main.val = P.kmh; }
        if (main.mode != SIGN_HIDE) items[n_items++] = main;

        if (sv) {
            SignItem x2 = vze_eval(d.sign_raw2, d.sign_sup2, 0, false);
            SignItem x3 = vze_eval(d.sign_raw3, d.sign_sup3, 0, false);
            if (x2.mode == SIGN_LIMIT && x2.val != main.val) items[n_items++] = x2;
            if (x3.mode == SIGN_LIMIT && x3.val != main.val && x3.val != x2.val) items[n_items++] = x3;
        }
        if ((psd_expl && pe_novt) || (sv && (vze_eval(d.sign_raw2, d.sign_sup2, 0, false).mode == SIGN_NOOVT ||
                                             vze_eval(d.sign_raw3, d.sign_sup3, 0, false).mode == SIGN_NOOVT)))
            if (n_items < 4) items[n_items++] = (SignItem){ SIGN_NOOVT, 0 };

        /* ограничение для контроля превышения — всегда основной знак */
        lim_kmh_for_speed = (main.mode == SIGN_LIMIT) ? main.val : 0;
    }

    int smode = SIGN_HIDE; uint16_t sval = 0;
    if (n_items) {
        SignItem it = items[(now / HUD_SIGN_CYCLE_MS) % n_items];
        smode = it.mode; sval = it.val;
    }
#if HUD_CAMS
    cams_update(now, &d, &lim_kmh_for_speed);
#endif
    /* --- превышение: красная обводка цифр скорости ---
       превышение = скорость - ограничение; от HUD_OVERSPEED_START % допуска обводка
       проявляется, к 100 % допуска — полностью красная */
    {
        int opa = 0;
        if (lim_kmh_for_speed && (d.valid & V_SPEED)) {
            float ex = (float)d.speed_kmh - (float)lim_kmh_for_speed;
            float tol = g_tol > 0 ? (float)g_tol : 0.001f;                /* допуск 0 — красная при любом превышении */
            float r  = ex / tol;                                          /* доля допуска */
            float st = HUD_OVERSPEED_START / 100.0f;
            float k  = (r - st) / (1.0f - st);
            if (k > 1) k = 1;
            if (k > 0) opa = (int)(k * 255);
        }
        ov_opa = opa;
    }

    /* --- мигалки --- */
    bool bv  = d.valid & V_BLINK;
    bool haz = bv && (d.blink & BLINK_HAZARD);
#if HUD_BLINK_FROM_TAKT
    bool show_l = bv && (d.blink & BLINK_L_TAKT);
    bool show_r = bv && (d.blink & BLINK_R_TAKT);
#else
    static uint32_t seen_l, seen_r;
    if (bv && (d.blink & BLINK_L_TAKT)) seen_l = now ? now : 1;
    if (bv && (d.blink & BLINK_R_TAKT)) seen_r = now ? now : 1;
    bool act_l = haz || (bv && seen_l && now - seen_l < 800);
    bool act_r = haz || (bv && seen_r && now - seen_r < 800);
    bool phase = (now % 1000) < 500;
    bool show_l = act_l && phase;
    bool show_r = act_r && phase;
#endif
    uint32_t bcol = haz ? C_BLINK_RED : C_BLINK_GRN;
    set_img_color(turn_left_sym, bcol);
    set_img_color(turn_right_sym, bcol);
    vis(turn_left_container, show_l);
    vis(turn_right_container, show_r);

    /* --- pre sense: главный приоритет в области стрелки ---
       AWV_Warnung: 2 предупреждение — горит; 3 острое, 4 торможение,
       5 перехватите управление, 6 при повороте — мигает 4 раза в секунду */
    bool ps = (d.valid & V_AWV) && d.awv_warn >= 2 && d.awv_warn <= 6;
    if (ps) {
        bool hot = d.awv_warn >= 3 && (now % 250) < 125;
        set_img_color(ps_tri, hot ? 0x5a0000 : 0xe01414);
    }
    vis(ps_box, ps);

    /* --- двери: машинка на месте стрелки, приоритет над навигацией --- */
    uint8_t doors = 0;
    if (d.valid & V_DOORS) doors |= d.doors & (DOOR_FL | DOOR_FR | DOOR_RL | DOOR_RR | DOOR_TRUNK);
    if (d.valid & V_HOOD)  doors |= d.doors & DOOR_HOOD;
    for (int i = 0; i < 6; i++) vis(car_part[i], doors & (1u << i));
    vis(car_box, doors != 0 && !ps);

    /* --- навигация --- */
    bool nav = (d.valid & V_MAN) && d.rg_active == 1 && doors == 0 && !ps;

#if HUD_LOG_BAP
    if (nav) {
        /* журнал манёвров: каждая смена описания — строка в Serial (для таблицы кодов) */
        /* сравниваем всё сообщение 0x17 целиком: манёвров в нём до трёх */
        static uint8_t lg_raw[32], lg_len = 0xFF;
        if (d.man_raw_len != lg_len || memcmp(d.man_raw, lg_raw, sizeof lg_raw) != 0) {
            lg_len = d.man_raw_len;
            memcpy(lg_raw, d.man_raw, sizeof lg_raw);
            char hex[3 * 32 + 1] = ""; int o = 0;
            for (int k = 0; k < d.man_raw_len && k < 32; k++)
                o += snprintf(hex + o, sizeof hex - o, "%02X ", d.man_raw[k]);
            char dist[16] = "-";
            if (d.valid & V_MDIST) fmt_dist(dist, sizeof dist, d.man_dist_x10, d.man_unit);
            arduino_printf("[nav] манёвр main 0x%02X dir 0x%02X (%u°) z 0x%02X  дист %s  0x17[%u]: %s\n",
                           d.man_main, d.man_dir, (unsigned)(d.man_dir * 360u / 256u), d.man_z,
                           dist, d.man_raw_len, hex);
        }
    }
#endif

    MinCtx mc = {
        .nav = nav, .calc = (d.man_main == 0x09 || d.man_main == 0x0A),
        .acc_on = acc_on, .acc_set = acc_set, .acc_status = d.acc_status,
        .lim_on = lim_on, .lim_set = lim_set, .lka_on = lka_on, .aca_on = aca_on,
        .obj = obj, .obj_warn = obj_warn, .arcs = arcs, .swa_i = swa_i, .swa_w = swa_w,
        .smode = smode, .sval = sval, .sign_warn = d.sign_warn, .ov_opa = ov_opa,
    };
    mn_update(&d, now, &mc);
}

/* ============================================================================
   Построение экрана (координаты — v6)
   ========================================================================== */
/* Мигалки: внизу, поверх остальных элементов (создаются последними),
   на 5 px выше исходных y=124. Картинка — две маски: чёрная обводка + заливка,
   цвет заливки (зелёный / красный) задаётся img_recolor. */
#define BLINK_L_X  2
#define BLINK_R_X  (640 - 46 - 2)
#define BLINK_Y    119

static lv_obj_t *make_blinker(lv_obj_t *scr, int x, int y,
                              const lv_img_dsc_t *outline, const lv_img_dsc_t *fill,
                              lv_obj_t **fill_out)
{
    lv_obj_t *c = lv_obj_create(scr);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, outline->header.w, outline->header.h);
    lv_obj_set_pos(c, x, y);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *o = lv_img_create(c);
    lv_img_set_src(o, outline);
    lv_obj_set_style_img_recolor(o, lv_color_black(), 0);
    lv_obj_set_style_img_recolor_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_pos(o, 0, 0);

    lv_obj_t *f = lv_img_create(c);
    lv_img_set_src(f, fill);
    lv_obj_set_style_img_recolor(f, lv_color_hex(C_BLINK_GRN), 0);
    lv_obj_set_style_img_recolor_opa(f, LV_OPA_COVER, 0);
    lv_obj_set_pos(f, 0, 0);

    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    *fill_out = f;
    return c;
}

static lv_obj_t *car_img(lv_obj_t *parent, const lv_img_dsc_t *src, int x, int y, uint32_t col)
{
    lv_obj_t *i = lv_img_create(parent);
    lv_img_set_src(i, src);
    lv_obj_set_style_img_recolor(i, lv_color_hex(col), 0);
    lv_obj_set_style_img_recolor_opa(i, LV_OPA_COVER, 0);
    lv_obj_set_pos(i, x, y);
    return i;
}

static lv_obj_t *sprite_img(lv_obj_t *parent, const lv_img_dsc_t *src, int x, int y)
{
    lv_obj_t *i = lv_img_create(parent);
    lv_img_set_src(i, src);
    lv_obj_set_pos(i, x, y);
    return i;
}


/* ============================================================================
   Меню настроек (касание экрана)
   Выбор из вариантов: показаны все варианты, активный — зелёный, остальные серые;
   нажатие на серый переключает. Переключатели (VZE, PSD): зелёный — вкл,
   красный — выкл. Звук и допуск превышения — кнопки с текущим значением, по нажатию
   поверх меню открывается панель с ползунком и кнопками - / +.
   Меняется сразу, сохраняется в NVS. Закрывается кнопкой ✕ или само через
   HUD_MENU_TIMEOUT_MS без касаний.
   ========================================================================== */
#if HUD_TOUCH_ENABLE
#define C_MENU_BG     0x101010
#define C_MENU_ON     0x2a8a2a
#define C_MENU_OFFR   0x9a2222
#define C_MENU_BTN    0x3a3a3a
#define C_MENU_DIM    0x9a9a9a

/* кнопки: основной экран (B_SND..B_MORE) и дополнительное меню «Ещё» (B_LANG_RU..B_BACK) */
enum { B_LANG_RU, B_LANG_EN, B_UNIT_KM, B_UNIT_MI, B_LDR, B_BACK,
       B_SND, B_TOL, B_VZE, B_PSD, B_CAM, B_CBEEP, B_SWA, B_MORE, B_COUNT };
enum { G_LANG, G_UNIT, G_LDR, G_VERSION, G_COUNT };           /* заголовки колонок доп. меню */
static lv_obj_t *menu_box, *menu_pg[2], *menu_title[G_COUNT], *menu_btn[B_COUNT], *menu_btn_lbl[B_COUNT];
static uint32_t  menu_last_touch;

/* панель ползунка: 0 — громкость, 1 — допуск превышения, 2 — объём бака */
static lv_obj_t *ov_box, *ov_title, *ov_val, *ov_slider, *ov_ok_lbl;
static int       ov_kind;

/* панель калибровки датчика света: «темно» (закрыт) и «светло» (фонарик) */
static lv_obj_t *cal_box, *cal_title, *cal_live, *cal_msg, *cal_lbl_dark, *cal_lbl_bright,
                *cal_lbl_save, *cal_lbl_en, *cal_lbl_cancel;
static int       cal_dark, cal_bright;           /* захваченные, мВ; -1 — ещё нет */

static void menu_close(void);

static void menu_sel(int b, bool active)
{
    lv_obj_set_style_bg_color(menu_btn[b], lv_color_hex(active ? C_MENU_ON : C_MENU_BTN), 0);
    lv_obj_set_style_text_color(menu_btn_lbl[b], lv_color_hex(active ? 0xffffff : C_MENU_DIM), 0);
}

static void menu_sw(int b, bool on)
{
    lv_obj_set_style_bg_color(menu_btn[b], lv_color_hex(on ? C_MENU_ON : C_MENU_OFFR), 0);
    lv_obj_set_style_text_color(menu_btn_lbl[b], lv_color_white(), 0);
}

static void menu_page(int p)
{
    for (int i = 0; i < 2; i++) { if (i == p) lv_obj_clear_flag(menu_pg[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(menu_pg[i], LV_OBJ_FLAG_HIDDEN); }
}

static void menu_refresh(void)
{
    bool en = g_lang == HUD_LANG_EN, mi = g_units == HUD_UNITS_MI;
    static const char *t_ru[G_COUNT] = { "Язык", "Единицы", "Яркость", "v" HUD_FW_VERSION };
    static const char *t_en[G_COUNT] = { "Language", "Units", "Brightness", "v" HUD_FW_VERSION };
    for (int g = 0; g < G_COUNT; g++) lv_label_set_text(menu_title[g], en ? t_en[g] : t_ru[g]);
    char buf[40];

    /* основной экран */
    snprintf(buf, sizeof buf, "%s\n%u", en ? "Sound" : "Звук", (unsigned)hud_sound_get_volume());
    lv_label_set_text(menu_btn_lbl[B_SND], buf);
    snprintf(buf, sizeof buf, "%s\n%u %s", en ? "Margin" : "Допуск", (unsigned)g_tol, en ? "km/h" : "км/ч");
    lv_label_set_text(menu_btn_lbl[B_TOL], buf);
    lv_label_set_text(menu_btn_lbl[B_VZE], en ? "Road\nsigns" : "Знаки на\nдороге");
    lv_label_set_text(menu_btn_lbl[B_PSD], en ? "Speed limit\non the road" : "Ограничение\nна дороге");
    lv_label_set_text(menu_btn_lbl[B_CAM],   en ? "Cameras" : "Камеры");
    lv_label_set_text(menu_btn_lbl[B_CBEEP], en ? "Camera\nalert" : "Сигнал\nкамер");
    lv_label_set_text(menu_btn_lbl[B_SWA], swa_gradient ? (en ? "Side Assist\nGradient" : "Side Assist\nГрадиент")
                                                       : (en ? "Side Assist\nTriangles" : "Side Assist\nТреугольники"));
    lv_label_set_text(menu_btn_lbl[B_MORE], en ? "More >" : "Ещё >");
    menu_sel(B_SND, false);  menu_sel(B_TOL, false);  menu_sel(B_MORE, false);
    menu_sw(B_VZE, g_vze);   menu_sw(B_PSD, g_psd);
    menu_sw(B_CAM, g_cams_on);  menu_sw(B_CBEEP, g_cam_beep);

    /* дополнительное меню */
    lv_label_set_text(menu_btn_lbl[B_LANG_RU], "Русский");
    lv_label_set_text(menu_btn_lbl[B_LANG_EN], "English");
    lv_label_set_text(menu_btn_lbl[B_UNIT_KM], en ? "km" : "км");
    lv_label_set_text(menu_btn_lbl[B_UNIT_MI], en ? "miles" : "мили");
    lv_label_set_text(menu_btn_lbl[B_LDR],  en ? "Calibrate\nsensor" : "Калибровка\nдатчика");
    lv_label_set_text(menu_btn_lbl[B_BACK], en ? "< Back" : "< Назад");
    menu_sel(B_LANG_RU, !en);        menu_sel(B_LANG_EN, en);
    menu_sel(B_UNIT_KM, !mi);        menu_sel(B_UNIT_MI, mi);
    menu_sel(B_BACK, false);
    menu_sel(B_LDR, hud_light_enabled());
    {   /* кнопки-действия и кнопки со значением: текст всегда белый (серым показывается только неактивный вариант) */
        static const int act[] = { B_SND, B_TOL, B_SWA, B_MORE, B_LDR, B_BACK };
        for (unsigned i = 0; i < sizeof act / sizeof act[0]; i++)
            lv_obj_set_style_text_color(menu_btn_lbl[act[i]], lv_color_white(), 0);
    }
}

/* ---- панель ползунка ---- */
static int ov_lo(void)  { return 0; }
static int ov_hi(void)  { return ov_kind == 0 ? 100 : 20; }
static int ov_cur(void) { return ov_kind == 0 ? hud_sound_get_volume() : g_tol; }

static void ov_labels(void)
{
    bool en = g_lang == HUD_LANG_EN;
    int  v  = ov_cur();
    char buf[48];
    lv_label_set_text(ov_title, ov_kind == 0 ? (en ? "Sound volume" : "Громкость звука")
                              : (en ? "Overspeed margin, km/h" : "Допуск превышения, км/ч"));
    snprintf(buf, sizeof buf, "%d", v);
    lv_label_set_text(ov_val, buf);
    lv_label_set_text(ov_ok_lbl, en ? "OK" : "Готово");
#if LV_USE_SLIDER
    lv_slider_set_value(ov_slider, v, LV_ANIM_OFF);
#endif
}

static void ov_set(int v)
{
    if (v < ov_lo()) v = ov_lo();
    if (v > ov_hi()) v = ov_hi();
    if (ov_kind == 0)      hud_sound_set_volume((uint8_t)v);
    else                   hud_set_overspeed_tol((uint8_t)v);
    ov_labels();
    menu_refresh();
}

static void ov_beep(void)
{
    if (ov_kind == 0) hud_sound_play(hud_snd_swa_beep, hud_snd_swa_beep_len);   /* на слух выбрать громкость */
}

static void ov_open(int kind)
{
    ov_kind = kind;
    ov_labels();
#if LV_USE_SLIDER
    lv_slider_set_range(ov_slider, ov_lo(), ov_hi());
    lv_slider_set_value(ov_slider, ov_cur(), LV_ANIM_OFF);
#endif
    lv_obj_clear_flag(ov_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(ov_box);
}

static void ov_close(void)
{
    if (lv_obj_has_flag(ov_box, LV_OBJ_FLAG_HIDDEN)) return;
    lv_obj_add_flag(ov_box, LV_OBJ_FLAG_HIDDEN);
    hud_settings_save();
}

static void menu_any_touch_cb(lv_event_t *e) { (void)e; menu_last_touch = hud_now_ms(); }

/* ---- панель калибровки датчика света ---- */
static void cal_text(void)
{
    bool en = g_lang == HUD_LANG_EN;
    char buf[96], a[16], b[16];
    int mv = hud_light_mv();
    if (cal_dark   >= 0) snprintf(a, sizeof a, "%d", cal_dark);   else snprintf(a, sizeof a, "-");
    if (cal_bright >= 0) snprintf(b, sizeof b, "%d", cal_bright); else snprintf(b, sizeof b, "-");
    snprintf(buf, sizeof buf, en ? "Now: %d mV   Dark: %s   Bright: %s" : "Сейчас: %d мВ   Темно: %s   Светло: %s",
             mv < 0 ? 0 : mv, a, b);
    lv_label_set_text(cal_live, buf);
}

static void cal_labels(void)
{
    bool en = g_lang == HUD_LANG_EN;
    lv_label_set_text(cal_title, en ? "Light sensor calibration" : "Калибровка датчика света");
    lv_label_set_text(cal_lbl_dark,   en ? "1. Cover the sensor\nand tap" : "1. Закройте датчик\nи нажмите");
    lv_label_set_text(cal_lbl_bright, en ? "2. Shine a torch\nand tap"    : "2. Посветите фонариком\nи нажмите");
    lv_label_set_text(cal_lbl_save,   en ? "Save" : "Сохранить");
    lv_label_set_text(cal_lbl_en,     hud_light_enabled() ? (en ? "Sensor: ON" : "Датчик: ВКЛ")
                                                          : (en ? "Sensor: OFF" : "Датчик: ВЫКЛ"));
    lv_label_set_text(cal_lbl_cancel, en ? "Cancel" : "Отмена");
    cal_text();
}

static void cal_open(void)
{
    cal_dark = cal_bright = -1;
    lv_label_set_text(cal_msg, "");
    hud_light_force(true);
    cal_labels();
    lv_obj_clear_flag(cal_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(cal_box);
}

static void cal_close(void)
{
    if (lv_obj_has_flag(cal_box, LV_OBJ_FLAG_HIDDEN)) return;
    lv_obj_add_flag(cal_box, LV_OBJ_FLAG_HIDDEN);
    hud_light_force(false);
}

static void cal_btn_cb(lv_event_t *e)
{
    bool en = g_lang == HUD_LANG_EN;
    int  k  = (int)(intptr_t)lv_event_get_user_data(e);
    int  mv = hud_light_mv();
    menu_last_touch = hud_now_ms();
    switch (k) {
    case 0: case 1:                                   /* захватить «темно» / «светло» */
        if (mv < 0) { lv_label_set_text(cal_msg, en ? "No reading yet" : "Нет измерения"); break; }
        if (k == 0) cal_dark = mv; else cal_bright = mv;
        lv_label_set_text(cal_msg, "");
        break;
    case 2:                                           /* сохранить */
        if (cal_dark < 0 || cal_bright < 0) {
            lv_label_set_text(cal_msg, en ? "Do both steps first" : "Сначала оба шага");
        } else if (!hud_light_cal_valid(cal_dark, cal_bright)) {
            lv_label_set_text(cal_msg, en ? "Too little difference - repeat" : "Слишком мала разница - повторите");
        } else {
            hud_light_set_cal(cal_dark, cal_bright);
            hud_light_set_enabled(true);
            hud_settings_save();
            cal_close();
            menu_refresh();
            return;
        }
        break;
    case 3:                                           /* датчик вкл / выкл */
        hud_light_set_enabled(!hud_light_enabled());
        hud_settings_save();
        menu_refresh();
        break;
    case 4:                                           /* отмена */
        cal_close();
        return;
    }
    cal_labels();
}

#if LV_USE_SLIDER
static void ov_slider_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_VALUE_CHANGED) ov_set(lv_slider_get_value(ov_slider));
    else if (c == LV_EVENT_RELEASED) ov_beep();
    menu_last_touch = hud_now_ms();
}
#endif
static void ov_step_cb(lv_event_t *e)
{
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    int step = ov_kind == 0 ? 5 : 1;
    ov_set(ov_cur() + dir * step);
    ov_beep();
    menu_last_touch = hud_now_ms();
}
static void ov_ok_cb(lv_event_t *e) { (void)e; ov_close(); menu_last_touch = hud_now_ms(); }

static void menu_btn_cb(lv_event_t *e)
{
    switch ((int)(intptr_t)lv_event_get_user_data(e)) {
    case B_LANG_RU: hud_set_lang(HUD_LANG_RU); break;
    case B_LANG_EN: hud_set_lang(HUD_LANG_EN); break;
    case B_UNIT_KM: hud_set_units(HUD_UNITS_KM); break;
    case B_UNIT_MI: hud_set_units(HUD_UNITS_MI); break;
    case B_VZE:     hud_set_vze(!g_vze); break;
    case B_PSD:     hud_set_psd(!g_psd); break;
    case B_CAM:     hud_set_cams(!g_cams_on); break;
    case B_CBEEP:   hud_set_cam_beep(!g_cam_beep); break;
    case B_SWA:     hud_set_swa_gradient(!swa_gradient); break;
    case B_SND:     menu_last_touch = hud_now_ms(); ov_open(0); return;
    case B_TOL:     menu_last_touch = hud_now_ms(); ov_open(1); return;
    case B_LDR:     menu_last_touch = hud_now_ms(); cal_open(); return;
    case B_MORE:    menu_last_touch = hud_now_ms(); menu_page(1); return;
    case B_BACK:    menu_last_touch = hud_now_ms(); menu_page(0); return;
    }
    menu_last_touch = hud_now_ms();
    menu_refresh();
    hud_settings_save();
}

static void menu_close(void) { ov_close(); cal_close(); lv_obj_add_flag(menu_box, LV_OBJ_FLAG_HIDDEN); }

extern unsigned hud_touch_take_taps(void);
#ifndef ESP_PLATFORM
extern bool hud_touch_take_menu_request(void);
#endif

static void menu_open_cb(lv_event_t *e)
{
    (void)e;
    menu_refresh();
    menu_page(0);
    menu_last_touch = hud_now_ms();
    lv_obj_add_flag(ov_box, LV_OBJ_FLAG_HIDDEN);
    cal_close();
    lv_obj_clear_flag(menu_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(menu_box);
}

static void toggle_display_mode(void)
{
    full_speed = !full_speed;
    hud_settings_save_display_mode(full_speed);
}

static void menu_timer_cb(lv_timer_t *t)
{
    (void)t;
    unsigned taps = hud_touch_take_taps();
    if (hud_ota_mode()) return;
    bool req = false;
#ifndef ESP_PLATFORM
    req = hud_touch_take_menu_request();                  /* кнопка меню симулятора */
#endif
    /* безопасность: меню только на стоящей машине (скорость по CAN <= HUD_MENU_MAX_KMH);
       нет скорости вовсе (стенд, нет связи) — тоже можно */
    bool allowed = true;
#if HUD_MENU_ONLY_STOPPED
    HudData d;
    hud_data_snapshot(&d);
    if ((d.valid & V_SPEED) && d.speed_kmh > HUD_MENU_MAX_KMH) allowed = false;
#endif
    static bool tap_pending;
    static uint32_t first_tap;
    uint32_t tick = lv_tick_get();
    bool menu_open = !lv_obj_has_flag(menu_box, LV_OBJ_FLAG_HIDDEN);
    if (!allowed) {
        if (menu_open) menu_close();
        if ((taps + tap_pending) & 1u) toggle_display_mode();
        tap_pending = false;
        return;
    }
    if (req) tap_pending = false;
    if (tap_pending && tick - first_tap > HUD_DOUBLE_TAP_MS) {
        if (!menu_open) toggle_display_mode();
        tap_pending = false;
    }
    if (taps) {
        if (tap_pending || taps >= 2) {
            req = true;
            tap_pending = false;
        } else {
            tap_pending = true;
            first_tap = tick;
        }
    }
    if (lv_obj_has_flag(menu_box, LV_OBJ_FLAG_HIDDEN)) {
        if (req && allowed) menu_open_cb(NULL);            /* открыть по касанию */
    } else if (req && lv_obj_has_flag(ov_box, LV_OBJ_FLAG_HIDDEN) && lv_obj_has_flag(cal_box, LV_OBJ_FLAG_HIDDEN)) {
        menu_close();                                      /* двойное касание где угодно — закрыть */
    } else if (!allowed || hud_now_ms() - menu_last_touch >
               (lv_obj_has_flag(cal_box, LV_OBJ_FLAG_HIDDEN) ? HUD_MENU_TIMEOUT_MS : 60000)) {
        menu_close();                                      /* тронулись или нет касаний HUD_MENU_TIMEOUT_MS */
    }
    if (!lv_obj_has_flag(cal_box, LV_OBJ_FLAG_HIDDEN)) cal_text();      /* живое значение датчика */
}

static lv_obj_t *menu_mk_btn(lv_obj_t *parent, int x, int y, int w, int h, lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_MENU_BTN), 0);
    lv_obj_add_event_cb(b, menu_any_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &hud_font_menu, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, "");
    lv_obj_center(l);
    *lbl_out = l;
    return b;
}

static void build_ov(lv_obj_t *scr)
{
    ov_box = lv_obj_create(scr);
    lv_obj_remove_style_all(ov_box);
    lv_obj_set_size(ov_box, 640, 172);
    lv_obj_set_pos(ov_box, 0, 0);
    lv_obj_set_style_bg_color(ov_box, lv_color_hex(C_MENU_BG), 0);
    lv_obj_set_style_bg_opa(ov_box, LV_OPA_COVER, 0);
    lv_obj_add_flag(ov_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ov_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(ov_box, menu_any_touch_cb, LV_EVENT_PRESSED, NULL);

    ov_title = lv_label_create(ov_box);
    lv_obj_set_style_text_font(ov_title, &hud_font_menu, 0);
    lv_obj_set_style_text_color(ov_title, lv_color_hex(C_MENU_DIM), 0);
    lv_obj_set_width(ov_title, 640);
    lv_obj_set_style_text_align(ov_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(ov_title, 0, 8);
    ov_val = lv_label_create(ov_box);
    lv_obj_set_style_text_font(ov_val, &hud_font_menu, 0);
    lv_obj_set_style_text_color(ov_val, lv_color_white(), 0);
    lv_obj_set_width(ov_val, 640);
    lv_obj_set_style_text_align(ov_val, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(ov_val, 0, 36);

    lv_obj_t *l;
    lv_obj_t *bm = menu_mk_btn(ov_box, 14, 68, 80, 56, &l);
    lv_label_set_text(l, "-");
    lv_obj_add_event_cb(bm, ov_step_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_t *bp = menu_mk_btn(ov_box, 546, 68, 80, 56, &l);
    lv_label_set_text(l, "+");
    lv_obj_add_event_cb(bp, ov_step_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
#if LV_USE_SLIDER
    ov_slider = lv_slider_create(ov_box);
    lv_obj_set_size(ov_slider, 410, 16);
    lv_obj_set_pos(ov_slider, 115, 88);
    lv_slider_set_range(ov_slider, 0, 100);
    lv_obj_set_style_bg_color(ov_slider, lv_color_hex(0x3a3a3a), LV_PART_MAIN);
    lv_obj_set_style_bg_color(ov_slider, lv_color_hex(C_MENU_ON), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(ov_slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(ov_slider, 10, LV_PART_KNOB);                 /* ручка покрупнее под палец */
    lv_obj_add_event_cb(ov_slider, ov_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(ov_slider, ov_slider_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(ov_slider, menu_any_touch_cb, LV_EVENT_PRESSING, NULL);
#endif
    lv_obj_t *ok = menu_mk_btn(ov_box, 220, 130, 200, 36, &ov_ok_lbl);
    lv_obj_set_style_bg_color(ok, lv_color_hex(C_MENU_ON), 0);
    lv_obj_add_event_cb(ok, ov_ok_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(ov_box, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *cal_mk_label(lv_obj_t *parent, int y, bool dim)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, &hud_font_menu, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(dim ? C_MENU_DIM : 0xffffff), 0);
    lv_obj_set_width(l, 640);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, 0, y);
    return l;
}

static void build_cal(lv_obj_t *scr)
{
    cal_box = lv_obj_create(scr);
    lv_obj_remove_style_all(cal_box);
    lv_obj_set_size(cal_box, 640, 172);
    lv_obj_set_pos(cal_box, 0, 0);
    lv_obj_set_style_bg_color(cal_box, lv_color_hex(C_MENU_BG), 0);
    lv_obj_set_style_bg_opa(cal_box, LV_OPA_COVER, 0);
    lv_obj_add_flag(cal_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cal_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(cal_box, menu_any_touch_cb, LV_EVENT_PRESSED, NULL);

    cal_title = cal_mk_label(cal_box, 4, true);
    cal_live  = cal_mk_label(cal_box, 28, false);
    cal_msg   = cal_mk_label(cal_box, 108, false);
    lv_obj_set_style_text_color(cal_msg, lv_color_hex(0xe0a020), 0);

    lv_obj_t *b;
    b = menu_mk_btn(cal_box, 14, 54, 300, 52, &cal_lbl_dark);
    lv_obj_add_event_cb(b, cal_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)0);
    b = menu_mk_btn(cal_box, 326, 54, 300, 52, &cal_lbl_bright);
    lv_obj_add_event_cb(b, cal_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
    b = menu_mk_btn(cal_box, 14, 132, 190, 34, &cal_lbl_save);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_MENU_ON), 0);
    lv_obj_add_event_cb(b, cal_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)2);
    b = menu_mk_btn(cal_box, 225, 132, 190, 34, &cal_lbl_en);
    lv_obj_add_event_cb(b, cal_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)3);
    b = menu_mk_btn(cal_box, 436, 132, 190, 34, &cal_lbl_cancel);
    lv_obj_add_event_cb(b, cal_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)4);
    lv_obj_add_flag(cal_box, LV_OBJ_FLAG_HIDDEN);
}

static void build_menu(lv_obj_t *scr)
{
    /* ловушка касаний поверх экрана HUD: короткое касание -> меню */
    lv_obj_t *catcher = lv_obj_create(scr);
    lv_obj_remove_style_all(catcher);
    lv_obj_set_size(catcher, 640, 172);
    lv_obj_set_pos(catcher, 0, 0);
    lv_obj_add_flag(catcher, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(catcher, LV_OBJ_FLAG_SCROLLABLE);
    /* касания для меню распознаются в задаче тача (lvgl_port.c), см. menu_timer_cb */

    menu_box = lv_obj_create(scr);
    lv_obj_remove_style_all(menu_box);
    lv_obj_set_size(menu_box, 640, 172);
    lv_obj_set_pos(menu_box, 0, 0);
    lv_obj_set_style_bg_color(menu_box, lv_color_hex(C_MENU_BG), 0);
    lv_obj_set_style_bg_opa(menu_box, LV_OPA_COVER, 0);
    lv_obj_add_flag(menu_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(menu_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(menu_box, menu_any_touch_cb, LV_EVENT_PRESSED, NULL);

    for (int pg = 0; pg < 2; pg++) {                       /* страницы: 0 — основной экран, 1 — «Ещё» */
        menu_pg[pg] = lv_obj_create(menu_box);
        lv_obj_remove_style_all(menu_pg[pg]);
        lv_obj_set_size(menu_pg[pg], 640, 172);
        lv_obj_set_pos(menu_pg[pg], 0, 0);
        lv_obj_clear_flag(menu_pg[pg], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(menu_pg[pg], menu_any_touch_cb, LV_EVENT_PRESSED, NULL);
    }
    #define MKB(id, pg, x, y, w, h) menu_btn[id] = menu_mk_btn(menu_pg[pg], x, y, w, h, &menu_btn_lbl[id])

    /* Основное меню: настройки индикации, камеры и переход на вторую страницу. */
    {
        const int x[4] = { 3, 150, 302, 457 };
        const int w1[4] = { 144, 149, 152, 180 };
        const int y1 = 4, y2 = 88, h = 80;
        MKB(B_SND,   0, x[0], y1, w1[0], h);  MKB(B_TOL,  0, x[1], y1, w1[1], h);
        MKB(B_VZE,   0, x[2], y1, w1[2], h);  MKB(B_PSD,  0, x[3], y1, w1[3], h);
        MKB(B_CAM,   0, x[0], y2, w1[0], h);
        MKB(B_CBEEP, 0, x[1], y2, w1[1], h);
        MKB(B_SWA,   0, x[2], y2, 207, h);
        MKB(B_MORE,  0, 512,  y2, 125, h);
#if !HUD_CAMS
        lv_obj_add_flag(menu_btn[B_CAM], LV_OBJ_FLAG_HIDDEN);          /* камеры не скомпилированы */
        lv_obj_add_flag(menu_btn[B_CBEEP], LV_OBJ_FLAG_HIDDEN);
#endif
    }

    /* дополнительное меню «Ещё»: колонки заголовок + кнопки; редко меняемое */
    {
        const int ytop = 36, hhalf = 61, hfull = 128;
        const int cx[4] = { 3, 156, 309, 489 };
        const int cw[4] = { 150, 150, 177, 148 };
        for (int k = 0; k < G_COUNT; k++) {
            menu_title[k] = lv_label_create(menu_pg[1]);
            lv_obj_set_style_text_font(menu_title[k], &hud_font_menu, 0);
            lv_obj_set_style_text_color(menu_title[k], lv_color_hex(C_MENU_DIM), 0);
            lv_obj_set_width(menu_title[k], cw[k] + 24);               /* шире колонки: «Единицы» не помещается в 98 px */
            lv_obj_set_style_text_align(menu_title[k], LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(menu_title[k], cx[k] - 12, 7);
        }
        MKB(B_LANG_RU, 1, cx[0], ytop, cw[0], hhalf);  MKB(B_LANG_EN, 1, cx[0], ytop + hhalf + 6, cw[0], hhalf);
        MKB(B_UNIT_KM, 1, cx[1], ytop, cw[1], hhalf);  MKB(B_UNIT_MI, 1, cx[1], ytop + hhalf + 6, cw[1], hhalf);
        MKB(B_LDR,     1, cx[2], ytop, cw[2], hfull);
        MKB(B_BACK,    1, cx[3], ytop, cw[3], hfull);
    }
    #undef MKB
    for (int b = 0; b < B_COUNT; b++)
        lv_obj_add_event_cb(menu_btn[b], menu_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)b);
    menu_page(0);

    build_ov(scr);                         /* панель ползунка — поверх меню */
    build_cal(scr);                        /* панель калибровки датчика света */
    menu_refresh();
    lv_obj_add_flag(menu_box, LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(menu_timer_cb, 50, NULL);
}
#endif

/* ---------- экран режима обновления (OTA) ---------- */
static lv_obj_t *ota_box, *ota_l[5], *ota_fg;

static lv_obj_t *ota_label(lv_obj_t *p, int y, uint32_t col)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, &hud_font_menu, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_width(l, 640);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, 0, y);
    return l;
}

static void ota_timer_cb(lv_timer_t *t)
{
    (void)t;
    HudOtaInfo i;
    hud_ota_get(&i);
    bool en = g_lang == HUD_LANG_EN;
    char buf[96];
    lv_label_set_text(ota_l[0], en ? "Firmware update" : "Обновление прошивки");
    snprintf(buf, sizeof buf, en ? "Wi-Fi: %s    Password: %s" : "Wi-Fi: %s    Пароль: %s", i.ssid, i.pass);
    lv_label_set_text(ota_l[1], buf);
    snprintf(buf, sizeof buf, en ? "Open in a browser: http://%s" : "Откройте в браузере: http://%s", i.ip);
    lv_label_set_text(ota_l[2], buf);
    int pct = i.state == HUD_OTA_DONE ? 100 : (i.state == HUD_OTA_UPLOAD ? i.percent : 0);
    lv_obj_set_width(ota_fg, pct * 560 / 100);
    switch (i.state) {
    case HUD_OTA_UPLOAD: snprintf(buf, sizeof buf, en ? "Uploading: %d%%" : "Загрузка: %d%%", i.percent); break;
    case HUD_OTA_DONE:   snprintf(buf, sizeof buf, "%s", en ? "Done, rebooting..." : "Готово, перезагрузка..."); break;
    case HUD_OTA_ERROR:  snprintf(buf, sizeof buf, en ? "Error: %s" : "Ошибка: %s", i.msg); break;
    default:             snprintf(buf, sizeof buf, en ? "BOOT - exit, %d:%02d left" : "BOOT - выход, осталось %d:%02d",
                                  i.left_s / 60, i.left_s % 60);
    }
    lv_label_set_text(ota_l[3], buf);
    lv_obj_set_style_text_color(ota_l[3], lv_color_hex(i.state == HUD_OTA_ERROR ? 0xff5050 : 0xc0c0c0), 0);
}

static void build_ota(lv_obj_t *scr)
{
    ota_box = lv_obj_create(scr);
    lv_obj_remove_style_all(ota_box);
    lv_obj_set_size(ota_box, 640, 172);
    lv_obj_set_pos(ota_box, 0, 0);
    lv_obj_set_style_bg_color(ota_box, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ota_box, LV_OPA_COVER, 0);
    lv_obj_add_flag(ota_box, LV_OBJ_FLAG_CLICKABLE);               /* глотает касания */
    lv_obj_clear_flag(ota_box, LV_OBJ_FLAG_SCROLLABLE);
    ota_l[0] = ota_label(ota_box, 8, 0xffffff);
    ota_l[1] = ota_label(ota_box, 44, 0x60c0ff);
    ota_l[2] = ota_label(ota_box, 74, 0xffffff);
    lv_obj_t *bg = lv_obj_create(ota_box);
    lv_obj_remove_style_all(bg);
    lv_obj_set_size(bg, 560, 14);
    lv_obj_set_pos(bg, 40, 108);
    lv_obj_set_style_bg_color(bg, lv_color_hex(0x3a3a3a), 0);
    lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);
    ota_fg = lv_obj_create(ota_box);
    lv_obj_remove_style_all(ota_fg);
    lv_obj_set_size(ota_fg, 0, 14);
    lv_obj_set_pos(ota_fg, 40, 108);
    lv_obj_set_style_bg_color(ota_fg, lv_color_hex(0x2a8a2a), 0);
    lv_obj_set_style_bg_opa(ota_fg, LV_OPA_COVER, 0);
    ota_l[3] = ota_label(ota_box, 136, 0xc0c0c0);
    lv_timer_create(ota_timer_cb, 100, NULL);
    ota_timer_cb(NULL);
}

void build_hud_mockup(void)
{
    if (HUD_LOG_HUD) arduino_printf("[hud] build_hud_mockup(), free heap=%u\n", (unsigned)esp_get_free_heap_size());

    lv_obj_t *scr0 = lv_scr_act();
    lv_obj_set_style_bg_color(scr0, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr0, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr0, LV_OBJ_FLAG_SCROLLABLE);

    mn_build(scr0);

    /* Машинка с открытыми элементами — в области стрелки */
    car_box = lv_obj_create(scr0);
    lv_obj_remove_style_all(car_box);
    lv_obj_set_size(car_box, 192, 140);
    lv_obj_set_pos(car_box, MN_ARROW_X, 5);
    lv_obj_clear_flag(car_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    int car_x = (192 - img_doors_body.header.w) / 2;
    sprite_img(car_box, &img_doors_body, car_x, 0);
    static const struct {
        const lv_img_dsc_t *image;
        int x, y;
    } parts[] = {
        {&img_doors_fl, DOORS_FL_X, DOORS_FL_Y},
        {&img_doors_fr, DOORS_FR_X, DOORS_FR_Y},
        {&img_doors_rl, DOORS_RL_X, DOORS_RL_Y},
        {&img_doors_rr, DOORS_RR_X, DOORS_RR_Y},
        {&img_doors_hood, DOORS_HOOD_X, DOORS_HOOD_Y},
        {&img_doors_trunk, DOORS_TRUNK_X, DOORS_TRUNK_Y},
    };
    for (int i = 0; i < 6; i++) {
        car_part[i] = sprite_img(car_box, parts[i].image, car_x + parts[i].x, parts[i].y);
        lv_obj_add_flag(car_part[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(car_box, LV_OBJ_FLAG_HIDDEN);

    /* Pre sense: красный треугольник + надпись, поверх стрелки и машинки */
    ps_box = lv_obj_create(scr0);
    lv_obj_remove_style_all(ps_box);
    lv_obj_set_size(ps_box, 192, 140);
    lv_obj_set_pos(ps_box, MN_ARROW_X, 5);
    lv_obj_clear_flag(ps_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    ps_tri = car_img(ps_box, &img_presense_tri, (192 - 92) / 2, 6, 0xe01414);
    car_img(ps_box, &img_presense_txt, (192 - img_presense_txt.header.w) / 2, 98, 0xffffff);
    lv_obj_add_flag(ps_box, LV_OBJ_FLAG_HIDDEN);

    /* Мигалки */
    turn_left_container  = make_blinker(scr0, BLINK_L_X, BLINK_Y,
                                        &img_blink_l_outline, &img_blink_l_fill, &turn_left_sym);
    turn_right_container = make_blinker(scr0, BLINK_R_X, BLINK_Y,
                                        &img_blink_r_outline, &img_blink_r_fill, &turn_right_sym);

    splash_build(scr0);                    /* заставка без связи: поверх экрана, под меню и экраном обновления */
#if HUD_TOUCH_ENABLE
    build_menu(scr0);                      /* ловушка касаний и меню поверх всего */
#endif
    if (hud_ota_mode()) build_ota(scr0);    /* режим обновления: свой экран поверх всего */
    lv_timer_create(hud_update_cb, 50, NULL);
#if HUD_LOG_MEM
    lv_timer_create(mem_timer_cb, 10000, NULL);
#endif
    if (HUD_LOG_HUD) arduino_printf("[hud] экран построен, lv_timer 50 мс запущен\n");
}
