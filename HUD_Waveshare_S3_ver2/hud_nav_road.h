#ifndef HUD_NAV_ROAD_H
#define HUD_NAV_ROAD_H

#include "hud_data.h"
#include "hud_nav_images.h"

/* Вызывать из задачи LVGL. С arrow_bounds строится только белый символ и возвращаются его границы.
   changed сообщает об изменении пикселей того же изображения. */
const lv_img_dsc_t *hud_nav_road(const HudData *data, lv_area_t *arrow_bounds, bool transparent, bool *changed);
const lv_img_dsc_t *hud_nav_compact_icon(const NavImg *icon, bool transparent, bool *changed);

#endif
