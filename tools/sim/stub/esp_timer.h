/* Host stand-in: the simulator's scripted monotonic clock (sim_port.c). */
#pragma once
#include <stdint.h>
int64_t esp_timer_get_time(void);
