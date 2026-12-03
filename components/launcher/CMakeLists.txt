idf_component_register(
    SRCS "launcher.c"
    INCLUDE_DIRS "include"
    REQUIRES board_hal core unruh gfx net_svc cadran werk werk_port luenette bruecke
)
