/* LVGL configuration for the host simulator. The device takes the same
 * values from Kconfig (components/board_hal/boards/waveshare_c6_amoled/
 * sdkconfig.defaults, CONFIG_LV_*) - keep the two in step. Only values
 * that differ from LVGL 9.6's defaults are listed. */
#ifndef LV_CONF_H
#define LV_CONF_H

/* 64 KB on the C6; doubled here because every pointer in an lv_obj is
 * twice as wide on a 64-bit host (same reasoning as SIM_HEAP_FACTOR). */
#define LV_MEM_SIZE (128 * 1024)
#define LV_USE_OS LV_OS_NONE
#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 1
#define LV_USE_LOG 0
#define LV_USE_SYSMON 0
#define LV_FONT_MONTSERRAT_14 1
#define LV_USE_FLOAT 0

#endif
