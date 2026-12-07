#ifndef HUD_NAV_ICONS_H
#define HUD_NAV_ICONS_H

#include "lvgl.h"
#include "hud_data.h"

/* Готовый символ, его видимые границы и флаг обновления пикселей. */
const lv_img_dsc_t *hud_nav_icon(const HudData *data, lv_area_t *bounds, bool *changed);
/* Текст вместо недоступной иконки. NULL, если активного манёвра нет. */
const char *hud_nav_instruction(const HudData *data, bool english);
bool hud_nav_rect_clear(const lv_area_t *area);

#endif
