/**
 * werk/port — the two clocks Werk's JS facades and the launcher need.
 *
 * Implemented once per platform: components/werk_port/werk_port.c on the
 * device (time()+UTC offset, esp_timer), tools/sim/sim_port.c on the
 * host (a scripted fake clock). Werk's services themselves never call
 * these - they take time as parameters (werk.h) - only the glue does.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Local wall-clock time as Unix-style seconds (UTC offset applied). */
int64_t  werk_port_now(void);
/* Monotonic milliseconds since boot. */
uint64_t werk_port_now_ms(void);

#ifdef __cplusplus
}
#endif
