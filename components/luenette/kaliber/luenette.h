/* SPDX-License-Identifier: GPL-2.0-only */
/**
 * Lünette — the KaliberOS watch UI (docs/concept/unification.md).
 *
 * The interface itself (ui/, apps/, owf/, sys/ow_sys.h) comes from
 * openWatchOS (github.com/UniqueDroid/openWatchOS, fw/, GPL-2.0) and
 * keeps its names; this folder binds it to KaliberOS: werk/ is the single
 * source for time, settings, alarms, chrono, notifications, activity and
 * weather, the launcher opens JS Complications, the HAL drives the panel.
 *
 * Threading: like Werk and the engine, js_task only.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "werk/werk.h"
#include "../owf/owf.h"

#define LU_VERSION "0.3.0-beta.2"
#ifndef LU_BOARD
#define LU_BOARD "ESP32-C6 AMOLED"
#endif

/* ---------------------------------------------------- entry points */

/* Builds the interface on the active LVGL screen (lv_init(), display and
 * input are the caller's: lu_port_esp.c on the device, tools/sim on the PC). */
void lu_start(void);
/* Once a second: Werk -> UI state -> redraw what changed. */
void lu_refresh(void);
/* Every 100 ms: the open app's tick (stopwatch digits, timer ring). */
void lu_tick(void);
/* A Werk event (alarm rings, countdown done, goal reached): the matching
 * page comes up on top, whatever is showing. */
void lu_werk_event(const werk_event_t *ev);
/* Back to the watch face, every app closed (e.g. idle timeout). */
void lu_home(void);
void lu_back(void);          /* close the open page; on none: home */

/* --------------------------------- provided by the platform (hooks) */

typedef struct {
    char     id[64];
    char     name[24];
    uint32_t colour;
    bool     pinned;
} lu_js_app_t;
#define LU_JS_APPS_MAX 16

/* Installed Complications (apps, not watch faces). */
int  lu_js_apps(lu_js_app_t *out, int max);
/* Start one: the launcher takes the display over until the app ends. */
void lu_open_js(const char *id);
void lu_platform_vibrate(unsigned ms);
void lu_platform_brightness(unsigned percent);
unsigned lu_platform_battery(void);          /* percent, 0 = unknown */
/* Root folder for ow_sys files (faces/, sys/). */
const char *lu_platform_root(void);

/* Phone link (Brücke, launcher side). States as bruecke_state_t:
 * 0 off, 1 waiting for the phone, 2 connected, 3 paired + secure,
 * 4 pairing - show lu_platform_passkey(). */
enum { LU_LINK_OFF, LU_LINK_ADV, LU_LINK_UP, LU_LINK_SECURE, LU_LINK_PASSKEY };
int      lu_platform_send(const char *channel, const char *text, unsigned len);  /* 1 = sent */
int      lu_platform_link(void);
uint32_t lu_platform_passkey(void);
void     lu_platform_forget(void);   /* drop the pairing */
/* 1 if the board has a heart-rate sensor: without one there is no pulse
 * app, no pulse ring and no pulse tile - nothing that can only say "--". */
int      lu_platform_has_heart(void);

/* ------------------------------------------ the launcher tells the UI */

void lu_link_changed(void);        /* link state moved: passkey overlay, status icon */
void lu_set_music(const char *title, const char *artist, int playing, int volume);
void lu_find(int on);              /* the phone is looking for the watch */

/* ------------------------------------------------- native watch face */

void lu_face_create(lv_obj_t *parent);
void lu_face_update(const owf_values *v);
void lu_gfx_text_install(void);   /* jw.ui text on the Inter fonts (lu_gfx_text.c) */
void lu_show_menu(void);   /* the app list tile */
