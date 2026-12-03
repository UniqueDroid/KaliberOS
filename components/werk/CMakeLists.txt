# Werk - system services (docs/concept/unification.md §4). Deliberately
# no ESP-IDF dependency at all: every source here also builds with plain
# gcc in tests/host/, which is the whole point of the layer.
idf_component_register(
    SRCS "werk.c" "settings.c" "alarm.c" "chrono.c" "notify.c"
         "health.c" "weather.c" "i18n.c"
    INCLUDE_DIRS "include"
)
