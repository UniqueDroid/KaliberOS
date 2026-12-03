# Lünette - the KaliberOS watch UI on LVGL (kaliber/luenette.h). ui/,
# apps/, owf/ and sys/ come from openWatchOS fw/ (GPL-2.0); kaliber/
# binds them to Werk, the HAL and the launcher. Panel size from the
# board's display (one reference board: 410 x 502).
file(GLOB LU_SRCS
    "ui/*.c" "ui/fonts/*.c" "apps/*.c" "apps/builtin/*.c"
    "owf/owf.c" "sys/ow_time.c" "kaliber/*.c" "kaliber/fonts/*.c" "kaliber/esp/*.c")
idf_component_register(
    SRCS ${LU_SRCS}
    INCLUDE_DIRS "kaliber" "kaliber/esp"
    PRIV_INCLUDE_DIRS "." "ui" "apps"
    REQUIRES lvgl__lvgl werk gfx board_hal
    PRIV_REQUIRES werk_port esp_timer
)
target_compile_definitions(${COMPONENT_LIB} PUBLIC OW_W=410 OW_H=502 LV_LVGL_H_INCLUDE_SIMPLE)
# openWatchOS code builds warning-free with gcc -Wall; ESP-IDF adds -Wextra.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-parameter -Wno-missing-field-initializers
                       -Wno-error=format-truncation)
