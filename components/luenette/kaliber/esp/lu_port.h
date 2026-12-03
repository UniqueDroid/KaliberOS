/* SPDX-License-Identifier: GPL-2.0-only */
/* Device side of Lünette, called by the launcher (js_task only). */
#pragma once
#include <stdint.h>
#include "esp_err.h"

/* lv_init, display + touch on the HAL, build the UI. */
esp_err_t lu_port_start(void);
/* One loop step while the UI owns the panel; returns ms until the next. */
uint32_t  lu_port_step(void);
/* The panel comes back from a JS Complication: redraw everything. */
void      lu_port_resume(void);
