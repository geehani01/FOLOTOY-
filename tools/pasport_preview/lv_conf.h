/* tools/pasport_preview/lv_conf.h -- host build of LVGL for screen previews.
 * Mirrors the firmware's relevant settings (16-bit colour, software renderer). */
#ifndef LV_CONF_H
#define LV_CONF_H
#define LV_COLOR_DEPTH 16
#define LV_USE_OS LV_OS_NONE
#define LV_MEM_SIZE (256 * 1024)
#define LV_USE_DRAW_SW 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_USE_LOG 0
#define LV_USE_ASSERT_NULL 1
#define LV_USE_FLEX 1
#endif
