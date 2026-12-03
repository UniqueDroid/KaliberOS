# ESP-IDF glue for components/werk: clocks, NVS persistence, pedometer
# feed. Werk itself stays ESP-IDF-free; everything platform-specific is here.
idf_component_register(
    SRCS "werk_port.c"
    INCLUDE_DIRS "include"
    REQUIRES werk board_hal
    PRIV_REQUIRES nvs_flash esp_timer
)
