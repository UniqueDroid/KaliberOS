/**
 * Kaliber launcher — owns the js_task, the engine instance and the app
 * lifecycle. This is the only place that calls into Unruh.
 *
 * Wake flow (deep model):
 *   wake -> resolve launcher state (docs/design/launcher-states.md) ->
 *   engine up (WATCHFACE/APP) or native menu draw (MENU, no engine) ->
 *   dispatch wake event -> onRender -> blit -> idle loop ->
 *   EV_IDLE_TIMEOUT -> onSuspend -> persist state -> deep sleep.
 *
 * Three top-level states, persisted in NVS (core/launcher_state.h)
 * across deep sleep - WATCHFACE (base state, always exactly one active),
 * MENU (native C, no engine - must work even with an empty/unhealthy
 * store, same reasoning as the NO-APPS screen), APP (a booted
 * Complication, foreground). APP never survives a sleep as itself: the
 * idle timeout reverts it to WATCHFACE before persisting/sleeping (see
 * app_suspend_and_sleep()) - a plain minute tick doesn't interrupt an
 * app in use, but true inactivity does the same thing idle timeout
 * always did. MENU does survive a sleep, with one rule: a tick-wake
 * found sitting in MENU falls back to WATCHFACE before rendering
 * anything (an open menu is an easy-to-forget browsing state); a
 * button-wake stays in MENU, the user is actively there.
 *
 * The real menu (docs/design/launcher-states.md §3: scrollable list, own
 * roadmap step) doesn't exist yet - SELECT/BACK wire the full 3-state
 * cycle end to end against a placeholder screen instead, so the state
 * machine (the risky part: wake-cause interaction, NVS persistence,
 * engine lifecycle) is hardware-verified before the real UI (comparably
 * low-risk once this holds) gets built on top of it.
 */
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "board_hal/board.h"
#include "core/event_bus.h"
#include "core/power_mgr.h"
#include "core/app_store.h"
#include "core/launcher_state.h"
#include "unruh/engine.h"
#include "launcher/launcher.h"
#include "gfx/text.h"
#include "gfx/native_screens.h"
#include "net_svc/net_svc.h"
#include "cadran/cadran.h"
#include "werk/werk.h"
#include "werk_port/werk_port.h"
#include "werk/settings.h"
#include "werk/port.h"
#include "luenette.h"
#include "lu_port.h"
#include "bruecke/bruecke.h"
#include "bruecke/msg.h"
#include "bruecke/kjson.h"
#include <sys/time.h>
#include <unistd.h>

static const char *TAG = "launcher";

extern const js_module_def_t jw_ui_module;
extern void jw_ui_bind_fb(const gfx_ctx_t *ctx);
extern bool jw_ui_take_dirty(void);

extern const js_module_def_t jw_watchface_module;
extern bool js_watchface_has_face(void);
extern void js_watchface_reset(void);
extern esp_err_t js_watchface_build(const board_desc_t *board, uint8_t **out_buf, size_t *out_len);

extern const js_module_def_t jw_sensors_module;
extern const js_module_def_t jw_device_module;
/* Werk facades (unruh/modules/js_werk.c, docs/concept/unification.md §5) */
extern const js_module_def_t jw_alarm_module, jw_chrono_module, jw_notify_module,
    jw_health_module, jw_settings_module, jw_weather_module, jw_i18n_module;
extern void jw_werk_bind_app(const char *id);
extern const js_module_def_t jw_phone_module;   /* unruh/modules/js_phone.c */
/* Force-stops the vibration motor + cancels its auto-stop timer
 * (unruh/modules/js_device.c) - called on every engine teardown below,
 * not just a clean JS stop() call, per js-api.md §4's Vibrator safety
 * ceiling. Safe to call even if jw_device was never registered for this
 * app (s_active starts false). */
extern void jw_device_force_stop(void);

/* Same budget js_call_hook() (unruh/engine_quickjs.c) gives a single
 * onRender() - shared here so the launcher's per-stripe render pass
 * (below) enforces the *same* half-second across all stripes combined,
 * not half a second *per stripe* (16 stripes x 500 ms would be an 8 s
 * worst case, see docs/design/display-regions.md §6). Kept as its own
 * constant, not read out of js_engine_t (opaque to the launcher) - the
 * two budgets are conceptually the same number by design, not coupled
 * by a shared variable. */
#define KB_RENDER_PASS_BUDGET_MS 500

typedef struct {
    js_engine_t         *eng;
    kb_manifest_t        mf;
    uint8_t              *fb;
    char                  app_id[KB_APP_ID_MAX];
    bool                  app_ok;
    kb_launcher_state_t   state;
    /* Lünette (LVGL) owns the panel in WATCHFACE/MENU; the JS stripe
     * renderer only while a Complication runs (APP). false = the UI
     * didn't come up, the native fallback screens below stay in use. */
    bool                  ui;
    char                  pending_js[KB_APP_ID_MAX];
} launcher_t;

static launcher_t L;

/* --------------------------------------------------------- app handling */

static void app_fail(const char *why) {
    ESP_LOGE(TAG, "app '%s' failed: %s (%s)", L.app_id, why,
             L.eng ? js_last_error(L.eng) : "-");
    L.app_ok = false;
    /* TODO: draw error screen into fb + update, fall back to launcher menu */
}

static bool app_boot(const char *id) {
    const board_desc_t *b = board_get();

    if (kb_store_read_manifest(id, &L.mf) != ESP_OK) return false;
    if (L.mf.abi != KB_APP_ABI_VERSION) {
        ESP_LOGE(TAG, "ABI mismatch: app %lu, fw %d",
                 (unsigned long)L.mf.abi, KB_APP_ABI_VERSION);
        return false;
    }

    js_limits_t lim = {
        .heap_limit     = b->caps.js_heap_budget,
        /* Must stay well below caps.js_task_stack (the real FreeRTOS
         * task stack, e.g. 32k on watchy_v3): QuickJS's own guard trips
         * a JS RangeError, but if it's set higher than the actual task
         * stack, the FreeRTOS stack guard trips first instead - a hard
         * crash, not a catchable JS error. Was hardcoded to 64k here
         * while js_task_stack was 32k - always past the real limit. */
        .stack_limit    = b->caps.js_task_stack - 12 * 1024,
        .hook_budget_ms = 500,
    };
    L.eng = js_create(&lim);
    if (!L.eng) return false;
    /* Success criterion 1 (README): free heap after engine init, critical
     * on v2/RAM-constrained boards - log it every boot, not just once.
     * Also the number that answers "does WATCHFACE -> MENU/APP actually
     * cost what it should" (project chat 2026-09-04) - compare against
     * teardown_engine_if_running()'s matching log on the way back. */
    ESP_LOGI(TAG, "post-init: free heap %u B, engine using %u B",
             (unsigned)esp_get_free_heap_size(), (unsigned)js_mem_used(L.eng));

    /* Capability + permission gated module registration: a module the app
     * may not use simply does not exist in its context. jw_watchface is
     * always registered alongside jw_ui, not gated - WatchFace({...})
     * carries no permission implications of its own (unlike net/storage
     * below), same reasoning as registering it unconditionally in
     * js_watchface_selftest(). */
    js_register_module(L.eng, &jw_ui_module);
    js_register_module(L.eng, &jw_watchface_module);
    if (L.mf.perm_sensors) js_register_module(L.eng, &jw_sensors_module);
    if (L.mf.perm_device)  js_register_module(L.eng, &jw_device_module);
    /* Werk facades: bind the id first - js_werk.c decides from it whether
     * the system-only functions (kaliber.system.*) exist in this context. */
    jw_werk_bind_app(L.mf.id);
    js_register_module(L.eng, &jw_i18n_module);   /* jw.i18n + jw.clock, no permission */
    if (L.mf.perm_alarm)    js_register_module(L.eng, &jw_alarm_module);
    if (L.mf.perm_chrono)   js_register_module(L.eng, &jw_chrono_module);
    if (L.mf.perm_notify)   js_register_module(L.eng, &jw_notify_module);
    if (L.mf.perm_health)   js_register_module(L.eng, &jw_health_module);
    if (L.mf.perm_settings) js_register_module(L.eng, &jw_settings_module);
    if (L.mf.perm_weather)  js_register_module(L.eng, &jw_weather_module);
    if (L.mf.perm_phone)    js_register_module(L.eng, &jw_phone_module);
    /* if (L.mf.perm_net)     js_register_module(L.eng, &jw_net_module);   */
    /* if (L.mf.perm_storage) js_register_module(L.eng, &jw_storage_module); */

    uint8_t *bc; size_t bclen;
    if (kb_store_read_bytecode(id, &bc, &bclen) != ESP_OK) return false;
    js_status_t st = js_load_app(L.eng, bc, bclen);
    free(bc);
    if (st != JS_OK) { app_fail("load"); return false; }

    /* js_load_app() itself no longer requires App({...}) - it's shared
     * with WatchFace() bytecode (js_watchface.c). Which lifecycle global
     * the bytecode actually called decides the path from here: an App()
     * gets the usual resident-engine lifecycle below; a WatchFace() gets
     * design doc §8's declarative path instead (added 2026-09-05, design
     * doc roadmap step 6) - build() runs once, right now, the result
     * renders immediately, and the engine is gone again before this
     * function returns. Neither ever coexist in one package (atelier
     * doesn't have a shape for it, and nothing needs it yet). */
    if (js_has_app(L.eng)) {
        strlcpy(L.app_id, id, sizeof L.app_id);

        char *state = kb_store_read_state(id);
        st = state ? js_call_hook(L.eng, JS_HOOK_ON_RESUME, state, NULL)
                   : js_call_hook(L.eng, JS_HOOK_ON_INIT, NULL, NULL);
        free(state);
        if (st != JS_OK) { app_fail("init/resume"); return false; }

        L.app_ok = true;
        return true;
    }

    if (js_watchface_has_face()) {
        uint8_t *face_buf = NULL;
        size_t face_len = 0;
        esp_err_t err = js_watchface_build(b, &face_buf, &face_len);
        /* Same ordering js_watchface_selftest() proved out: drop the JS
         * reference and destroy the engine before touching Cadran at
         * all - the whole point of the declarative path is that
         * rendering never needs the engine, not just that it happens to
         * still work while it's around. */
        js_watchface_reset();
        jw_device_force_stop();
        js_destroy(L.eng);
        L.eng = NULL;
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "watchface '%s': build/serialize failed: %s", id, esp_err_to_name(err));
            return false;
        }

        cadran_face_t *face = NULL;
        err = cadran_face_load(face_buf, face_len, &face);
        free(face_buf);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "watchface '%s': face.bin invalid: %s", id, esp_err_to_name(err));
            return false;
        }

        strlcpy(L.app_id, id, sizeof L.app_id);
        /* Same per-stripe blit loop as draw_no_apps_screen()/draw_menu_
         * placeholder() - a declarative face has no onRender/jw.ui dirty
         * flag of its own, this *is* its render. L.app_ok stays false:
         * there's no ongoing engine instance for app_render_if_dirty()
         * or dispatch()'s forward-to-app path to touch, correctly. */
        uint16_t stripe = b->caps.stripe_lines ? b->caps.stripe_lines : b->caps.disp_h;
        if (b->display->begin_frame) b->display->begin_frame();
        for (int y = 0; y < b->caps.disp_h; y += stripe) {
            int h = stripe;
            if (y + h > b->caps.disp_h) h = b->caps.disp_h - y;
            gfx_ctx_t ctx = { .fb = L.fb, .board = b, .origin_y = y, .height = h };
            memset(L.fb, 0xFF, board_fb_size());
            cadran_render(face, &ctx);
            b->display->blit_region(0, y, b->caps.disp_w, h, L.fb);
        }
        b->display->end_frame(true);
        cadran_face_free(face);
        return true;
    }

    ESP_LOGE(TAG, "app '%s' never called App({...}) or WatchFace({...})", id);
    return false;
}

/* Tears down whatever engine is currently loaded (if any) - shared by
 * app_suspend_and_sleep() (idle timeout, about to sleep) and
 * enter_watchface() (explicit BACK from MENU/APP, does NOT sleep).
 * js_destroy(NULL) is safe (unruh/engine_quickjs.c) - a no-op call from
 * MENU state, where no engine was ever booted, costs nothing extra. */
static void teardown_engine_if_running(void) {
    if (L.app_ok) {
        char *state = NULL;
        if (js_call_hook(L.eng, JS_HOOK_ON_SUSPEND, NULL, &state) == JS_OK
            && state) {
            kb_store_write_state(L.app_id, state);
        }
        free(state);
    }
    jw_device_force_stop();
    if (L.eng) {
        js_destroy(L.eng);
        L.eng = NULL;
    }
    L.app_ok = false;
    ESP_LOGI(TAG, "engine torn down, free heap %u B", (unsigned)esp_get_free_heap_size());
}

/* ------------------------------------------------------- native screens */

/* Both MENU (§3: native C, must work even with an empty/unhealthy
 * store) and the empty-store fallback draw directly, no engine - same
 * "C path" cadran_selftest()/net_svc's sync screen already use. Kept as
 * their own small stripe loops rather than a shared helper, matching
 * how net_svc.c's draw_sync_screen() already does its own - the content
 * differs enough (and the loop is short enough) that sharing would cost
 * more in indirection than it saves. */
/* Native-screen layout/content lives in gfx/native_screens.c now (2026-
 * 10-02) - shared with net_svc.c and host-testable (tools/host_render),
 * see that file's own header comment. This function keeps the parts that
 * stay launcher-owned: fb lifetime, the stripe loop, and the hardware
 * blit/begin_frame/end_frame calls. */
static void draw_no_apps_screen(void) {
    const board_desc_t *b = board_get();
    ESP_LOGW(TAG, "no complications installed");
    uint16_t stripe = b->caps.stripe_lines ? b->caps.stripe_lines : b->caps.disp_h;
    if (b->display->begin_frame) b->display->begin_frame();
    for (int y = 0; y < b->caps.disp_h; y += stripe) {
        int h = stripe;
        if (y + h > b->caps.disp_h) h = b->caps.disp_h - y;
        gfx_ctx_t ctx = { .fb = L.fb, .board = b, .origin_y = y, .height = h };
        memset(L.fb, 0xFF, board_fb_size());
        gfx_screens_draw_no_apps(&ctx);
        b->display->blit_region(0, y, b->caps.disp_w, h, L.fb);
    }
    b->display->end_frame(true);
}

/* Placeholder for docs/design/launcher-states.md §3's real scrollable
 * menu (own roadmap step, after this state machine is trusted) - shows
 * which state the watch is in, the only way to tell from the display
 * until the real menu exists (project chat 2026-09-04). SELECT enters
 * the single available Complication as APP; a real menu replaces this
 * wholesale, it doesn't grow into one. */
static void draw_menu_placeholder(void) {
    const board_desc_t *b = board_get();
    uint16_t stripe = b->caps.stripe_lines ? b->caps.stripe_lines : b->caps.disp_h;
    if (b->display->begin_frame) b->display->begin_frame();
    for (int y = 0; y < b->caps.disp_h; y += stripe) {
        int h = stripe;
        if (y + h > b->caps.disp_h) h = b->caps.disp_h - y;
        gfx_ctx_t ctx = { .fb = L.fb, .board = b, .origin_y = y, .height = h };
        memset(L.fb, 0xFF, board_fb_size());
        gfx_screens_draw_menu(&ctx);
        b->display->blit_region(0, y, b->caps.disp_w, h, L.fb);
    }
    b->display->end_frame(true);
}

/* Bring-up self-check display (project chat 2026-09-05) - same category
 * and same eventual removal as the other *_selftest() functions in this
 * tree, but for the three wake-cause/state invariants this design doc
 * added (docs/design/launcher-states.md §1: tick-wake reverts MENU,
 * button-wake keeps MENU, idle-timeout reverts APP) that need a real
 * device and a human pressing buttons - a serial log can't be watched
 * live against a button press, but a screen can just be read. Shown as
 * its own full-screen flash, not overlaid on whatever renders next
 * (MENU/watchface/no-apps), so it doesn't touch app-drawn content or
 * need per-screen integration; same stripe-loop shape as
 * draw_no_apps_screen()/draw_menu_placeholder(), same reason those don't
 * share a helper either - the content and caller differ enough that
 * sharing would add indirection, not remove it. Blocking here for
 * KB_WAKE_CHECK_DISPLAY_MS is a one-time-per-check delay, not a steady-
 * state cost - acceptable for a bring-up aid, not something a real menu
 * would keep. */
#define KB_WAKE_CHECK_DISPLAY_MS 1500
static void draw_wake_check_screen(const char *msg) {
    const board_desc_t *b = board_get();
    ESP_LOGI(TAG, "wake-check: %s", msg);
    uint16_t stripe = b->caps.stripe_lines ? b->caps.stripe_lines : b->caps.disp_h;
    if (b->display->begin_frame) b->display->begin_frame();
    for (int y = 0; y < b->caps.disp_h; y += stripe) {
        int h = stripe;
        if (y + h > b->caps.disp_h) h = b->caps.disp_h - y;
        gfx_ctx_t ctx = { .fb = L.fb, .board = b, .origin_y = y, .height = h };
        memset(L.fb, 0xFF, board_fb_size());
        gfx_screens_draw_wake_check(&ctx, msg);
        b->display->blit_region(0, y, b->caps.disp_w, h, L.fb);
    }
    b->display->end_frame(true);
    vTaskDelay(pdMS_TO_TICKS(KB_WAKE_CHECK_DISPLAY_MS));
}

/* ------------------------------------------------------- state helpers */

static bool find_first_watchface(char out_id[KB_APP_ID_MAX]) {
    char ids[4][KB_APP_ID_MAX];
    int n = kb_store_list(ids, 4);
    for (int i = 0; i < n; i++) {
        kb_manifest_t mf;
        if (kb_store_read_manifest(ids[i], &mf) == ESP_OK && mf.type == KB_APP_WATCHFACE) {
            strlcpy(out_id, ids[i], KB_APP_ID_MAX);
            return true;
        }
    }
    return false;
}

/* Boots the active watchface (design doc §2): the persisted selection if
 * it still resolves, else the first type==watchface package (persisting
 * that as the new selection), else the NO-APPS screen. Does not itself
 * render - caller calls app_render_if_dirty() same as any other boot. */
static void render_current_face(void) {
    char id[KB_APP_ID_MAX];
    if (kb_launcher_active_face_get(id) == ESP_OK && app_boot(id)) return;
    if (find_first_watchface(id) && app_boot(id)) {
        kb_launcher_active_face_set(id);
        return;
    }
    draw_no_apps_screen();
}

static void enter_watchface(void) {
    bool was_app = L.state == KB_LSTATE_APP;
    teardown_engine_if_running();
    L.state = KB_LSTATE_WATCHFACE;
    kb_launcher_state_set(L.state);
    if (L.ui) {
        if (was_app) lu_port_resume();   /* the panel was the JS renderer's */
        lu_home();
        return;
    }
    render_current_face();
}

static void enter_menu(void) {
    teardown_engine_if_running();
    L.state = KB_LSTATE_MENU;
    kb_launcher_state_set(L.state);
    if (L.ui) { lu_show_menu(); return; }
    draw_menu_placeholder();
}

/* ------------------------------------------- Lünette platform hooks */

/* Installed Complications of type app, for "Meine Apps" and the pinned
 * rows of the app list. The manifest has no display name yet - the last
 * segment of the id stands in, capitalized. */
int lu_js_apps(lu_js_app_t *out, int max) {
    static const uint32_t PALETTE[] = { 0xFF375F, 0xFF9F0A, 0x30D158, 0x0A84FF, 0xBF5AF2, 0x64D2FF };
    char (*ids)[KB_APP_ID_MAX] = malloc(sizeof(*ids) * LU_JS_APPS_MAX);   /* 1 KB: heap, not stack */
    if (!ids) return 0;
    int n = kb_store_list(ids, LU_JS_APPS_MAX), k = 0;
    for (int i = 0; i < n && k < max; i++) {
        kb_manifest_t mf;
        if (kb_store_read_manifest(ids[i], &mf) != ESP_OK || mf.type != KB_APP_APP) continue;
        if (ids[i][0] == '.') continue;   /* reserved (selftest) packages */
        lu_js_app_t *a = &out[k];
        strlcpy(a->id, ids[i], sizeof a->id);
        const char *dot = strrchr(ids[i], '.');
        strlcpy(a->name, dot ? dot + 1 : ids[i], sizeof a->name);
        if (a->name[0] >= 'a' && a->name[0] <= 'z') a->name[0] = (char)(a->name[0] - 32);
        a->colour = PALETTE[k % (sizeof PALETTE / sizeof PALETTE[0])];
        a->pinned = werk_settings_pin_slot(ids[i]) >= 0;
        k++;
    }
    free(ids);
    return k;
}

/* Called from inside an LVGL event: only noted here, started by the
 * loop once lv_timer_handler() has returned. */
void lu_open_js(const char *id) { strlcpy(L.pending_js, id, sizeof L.pending_js); }

static void start_pending_js(void) {
    char id[KB_APP_ID_MAX];
    strlcpy(id, L.pending_js, sizeof id);
    L.pending_js[0] = '\0';
    L.state = KB_LSTATE_APP;
    kb_launcher_state_set(L.state);
    if (!app_boot(id)) {
        ESP_LOGW(TAG, "'%s' did not start", id);
        enter_watchface();
        return;
    }
    /* first frame of the app replaces the UI's last frame completely */
    jw_ui_take_dirty();
}

/* Placeholder for real menu navigation (§3) - "the single available
 * Complication" stands in for "whichever the user picked". */
static void enter_app_placeholder(void) {
    char ids[4][KB_APP_ID_MAX];
    int n = kb_store_list(ids, 4);
    if (n == 0) { draw_no_apps_screen(); return; }
    L.state = KB_LSTATE_APP;
    kb_launcher_state_set(L.state);
    if (!app_boot(ids[0])) draw_no_apps_screen();
}

/* Calls JS_HOOK_ON_RENDER once per stripe (docs/design/display-regions.md
 * §6) - once total on a non-striped board (caps.stripe_lines == 0),
 * identical to what this function did before stripes existed. jw.ui is
 * rebound to each stripe's gfx_ctx_t before every call, invisibly to app
 * code (still panel-absolute x/y - see js_ui.c). onRender() must be
 * idempotent under this model: it's the same call, run N times, not N
 * different calls - §6's whole argument for why that's an acceptable
 * (in fact already-satisfied, for this project's own examples)
 * constraint rather than a silent trap.
 *
 * The budget ceiling is tracked here, across the whole pass, not inside
 * js_call_hook() (which still gives every individual call its own
 * hook_budget_ms - a real backstop if one single stripe's call hangs
 * forever) - a hung app gets KB_RENDER_PASS_BUDGET_MS total, not that
 * much again per stripe. Kept in the launcher rather than the engine
 * layer on purpose: this is launcher/rendering-model logic, the engine
 * shouldn't need to know stripes exist at all (same reasoning as moving
 * the App()-only check out of js_load_app() and into app_boot()). */
static void app_render_if_dirty(void) {
    if (!L.app_ok) return;
    const board_desc_t *b = board_get();
    uint16_t stripe = b->caps.stripe_lines ? b->caps.stripe_lines : b->caps.disp_h;
    int64_t pass_deadline_us = 0;
    bool any_dirty = false;

    if (b->display->begin_frame) b->display->begin_frame();
    for (int y = 0; y < b->caps.disp_h; y += stripe) {
        int h = stripe;
        if (y + h > b->caps.disp_h) h = b->caps.disp_h - y;
        gfx_ctx_t ctx = { .fb = L.fb, .board = b, .origin_y = y, .height = h };
        jw_ui_bind_fb(&ctx);

        if (pass_deadline_us == 0) {
            pass_deadline_us = esp_timer_get_time() + (int64_t)KB_RENDER_PASS_BUDGET_MS * 1000;
        } else if (esp_timer_get_time() >= pass_deadline_us) {
            ESP_LOGE(TAG, "app '%s' render pass exceeded %d ms across stripes, aborting frame",
                     L.app_id, KB_RENDER_PASS_BUDGET_MS);
            app_fail("render");
            return;
        }

        if (js_call_hook(L.eng, JS_HOOK_ON_RENDER, NULL, NULL) != JS_OK) {
            app_fail("render");
            return;
        }
        js_pump_jobs(L.eng);
        /* State-label overlay (project chat 2026-09-04): the only way to
         * read "which state is the watch in" off the display until the
         * real menu (§3) exists - drawn into the same frame as the
         * app's own content, after its onRender() but before the blit,
         * so it costs no extra refresh. WATCHFACE state doesn't get one
         * - once a real watchface is installed this is meant to look
         * like a normal watchface, not a debug build. */
        /* Bring-up label - not over the system Complications, which
         * carry their own title and an action bar exactly where this
         * label would land. */
        if (L.state == KB_LSTATE_APP && strncmp(L.app_id, "kaliber.system.", 15) != 0) {
            gfx_screens_draw_app_label(&ctx, L.app_id);
        }
        if (jw_ui_take_dirty()) {
            any_dirty = true;
            b->display->blit_region(0, y, b->caps.disp_w, h, L.fb);
        }
    }
    if (any_dirty) b->display->end_frame(false);
}

static void app_suspend_and_sleep(void) {
    /* APP never survives a sleep as itself (design doc §1) - idle
     * timeout reverts it to WATCHFACE before persisting, same as a
     * user-initiated BACK would, just triggered by inactivity instead
     * of a button. MENU does survive (see the wake-cause rule in
     * js_task()), persisted as-is. */
    bool was_app = (L.state == KB_LSTATE_APP); /* for the wake-check screen below */
    if (was_app) L.state = KB_LSTATE_WATCHFACE;
    kb_launcher_state_set(L.state);
    if (was_app) draw_wake_check_screen("IDLE: APP->FACE OK");
    teardown_engine_if_running();
    werk_port_flush();     /* alarms/settings/steps survive the sleep */
    kb_power_deep_sleep(); /* no return */
}

/* Werk events (alarm rang, countdown finished, day rollover, goal) go to
 * the running app as onEvent JSON, and an alarm or timer always buzzes,
 * whatever is on screen. The full-screen system overlay that also shows
 * them outside their own app is wave B (unification.md §8). */
static int werk_dispatch(void) {
    werk_event_t ev[8];
    int n = werk_port_poll(ev, 8);
    for (int i = 0; i < n; i++) {
        ESP_LOGI(TAG, "werk: %s %d", werk_event_name(ev[i].type), ev[i].id);
        if (ev[i].type == WERK_EV_ALARM || ev[i].type == WERK_EV_TIMER_DONE) {
            const board_desc_t *b = board_get();
            if (b->vibrator->start) b->vibrator->start();   /* stopped below */
        }
        if (L.app_ok) {
            char json[64];
            snprintf(json, sizeof json, "{\"type\":\"%s\",\"id\":%d}",
                     werk_event_name(ev[i].type), ev[i].id);
            if (js_call_hook(L.eng, JS_HOOK_ON_EVENT, json, NULL) != JS_OK) app_fail("werk event");
        }
        if (L.ui) {
            /* A ringing alarm always comes to the front - out of a JS
             * Complication too. Everything else reaches the UI when it
             * is showing. */
            if (ev[i].type == WERK_EV_ALARM && L.state == KB_LSTATE_APP) enter_watchface();
            if (L.state != KB_LSTATE_APP) lu_werk_event(&ev[i]);
        }
    }
    if (n) {
        /* A fixed short buzz from the launcher itself - an app that wants
         * a pattern uses jw.device, under its own safety ceiling. */
        const board_desc_t *b = board_get();
        if (b->vibrator->stop) { vTaskDelay(pdMS_TO_TICKS(400)); b->vibrator->stop(); }
    }
    return n;
}

/* --------------------------------------------------------------- Brücke */

/* Lünette's phone hooks (luenette.h) */
int lu_platform_send(const char *channel, const char *text, unsigned len) {
    return bruecke_send(channel, text, len) ? 1 : 0;
}
int lu_platform_link(void) { return (int)bruecke_state(); }
uint32_t lu_platform_passkey(void) { return bruecke_passkey(); }
void lu_platform_forget(void) { bruecke_forget(); }

static void json_escape(char *out, size_t cap, const char *s, size_t n) {
    size_t o = 0;
    for (size_t i = 0; i < n && o + 7 < cap; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    out[o] = 0;
}

static void find_buzz(int pulses) {
    const board_desc_t *b = board_get();
    if (!b->vibrator->start) return;
    for (int i = 0; i < pulses; i++) {
        b->vibrator->start(); vTaskDelay(pdMS_TO_TICKS(300));
        b->vibrator->stop();  vTaskDelay(pdMS_TO_TICKS(200));
    }
}

/* EV_BRIDGE: one reassembled message from the phone, applied here on
 * js_task (Werk's only thread). msg.c does the Werk part; the rest -
 * clock, apps, UI, installs - is the launcher's. */
static void bridge_message(char *msg) {
    br_action_t act;
    char reply[256];
    size_t len = strlen(msg);
    /* "key": the phone signs packages for this watch with its HMAC key
     * (package-signing.md). Only ever asked over the bonded, encrypted
     * link - RX can't be written without it (gatt.c). */
    if (!strcmp(msg, "key") || !strncmp(msg, "key ", 4)) {
        char hex[65], k[96];
        if (kb_store_get_hmac_key_hex(hex) == ESP_OK) {
            snprintf(k, sizeof k, "{\"hmac\":\"%s\"}", hex);
            bruecke_send("key", k, strlen(k));
        }
        return;
    }
    size_t rl = br_msg_apply(msg, len, werk_port_now(), &act, reply, sizeof reply);
    if (rl) {
        char *sp = memchr(reply, ' ', rl);
        if (sp) { *sp = 0; bruecke_send(reply, sp + 1, rl - (size_t)(sp + 1 - reply)); }
        else bruecke_send(reply, NULL, 0);
    }
    /* After the phone's hello: today's activity for its history. */
    if (rl && !strncmp(msg, "hello", 5)) {
        rl = br_msg_health(reply, sizeof reply, werk_port_now());
        char *sp = rl ? memchr(reply, ' ', rl) : NULL;
        if (sp) { *sp = 0; bruecke_send(reply, sp + 1, rl - (size_t)(sp + 1 - reply)); }
    }
    switch (act.type) {
    case BR_ACT_SET_TIME: {
        struct timeval tv = { .tv_sec = (time_t)act.utc };
        settimeofday(&tv, NULL);
        const board_desc_t *b = board_get();
        if (b->rtc->write) b->rtc->write(act.utc);
        werk_port_flush();          /* offset is a setting: keep it */
        if (L.ui) lu_refresh();
        break;
    }
    case BR_ACT_UPDATED:
        if (L.ui) lu_refresh();
        if (L.app_ok) {
            char json[32];
            snprintf(json, sizeof json, "{\"type\":\"%s\"}", strncmp(msg, "weather", 7) ? "notify" : "weather");
            if (js_call_hook(L.eng, JS_HOOK_ON_EVENT, json, NULL) != JS_OK) app_fail("bridge event");
        }
        break;
    case BR_ACT_APP:
        /* app:<id> goes to that app only, and only while it runs. */
        if (L.app_ok && !strcmp(act.id, L.mf.id) && L.mf.perm_phone) {
            char body[420], json[460];
            json_escape(body, sizeof body, act.text, act.text_len);
            snprintf(json, sizeof json, "{\"type\":\"message\",\"body\":\"%s\"}", body);
            if (js_call_hook(L.eng, JS_HOOK_ON_EVENT, json, NULL) != JS_OK) app_fail("phone message");
        }
        break;
    case BR_ACT_FIND:
        if (act.text_len >= 5 && !strncmp(act.text, "start", 5)) {
            if (L.ui && L.state != KB_LSTATE_APP) lu_find(1);
            find_buzz(3);
        } else if (L.ui) {
            lu_find(0);
        }
        break;
    case BR_ACT_MUSIC:
        if (L.ui) {
            char title[48] = "", artist[40] = "";
            double vol = 0;
            bool playing = false;
            kj_str(act.text, act.text_len, "title", title, sizeof title);
            kj_str(act.text, act.text_len, "artist", artist, sizeof artist);
            kj_bool(act.text, act.text_len, "playing", &playing);
            kj_num(act.text, act.text_len, "vol", &vol);
            lu_set_music(title, artist, playing, (int)vol);
        }
        break;
    case BR_ACT_INSTALL:
    case BR_ACT_OTA:
        /* the sink was opened on the BLE task (gatt.c bulk_prepare);
         * the outcome comes as EV_BRIDGE_BULK */
        ESP_LOGI(TAG, "bridge: %s, %lu B incoming", act.type == BR_ACT_OTA ? "ota" : "install",
                 (unsigned long)act.size);
        break;
    default:
        break;
    }
}

/* EV_BRIDGE_BULK: a transfer ended. An install goes through exactly the
 * check net_svc's /install does (HMAC for this watch); an OTA image is
 * already in the other slot and only needs to be made the boot one. */
static void bridge_bulk(uint32_t arg) {
    int kind = (int)(arg >> 1);
    bool ok = arg & 1;
    char r[96];
    if (kind == 1) {
        char id[KB_APP_ID_MAX] = "";
        esp_err_t err = ok ? kb_store_install(BR_STAGING_PATH, id) : ESP_FAIL;
        unlink(BR_STAGING_PATH);
        if (err == ESP_OK) snprintf(r, sizeof r, "{\"ok\":true,\"id\":\"%s\"}", id);
        else snprintf(r, sizeof r, "{\"ok\":false,\"error\":\"%s\"}", ok ? esp_err_to_name(err) : "transfer");
        bruecke_send("install.result", r, strlen(r));
        if (err == ESP_OK && L.ui) lu_refresh();
    } else if (kind == 2) {
        esp_err_t err = ok ? bruecke_ota_activate() : ESP_FAIL;
        snprintf(r, sizeof r, "{\"ok\":%s}", err == ESP_OK ? "true" : "false");
        bruecke_send("ota.result", r, strlen(r));
        if (err == ESP_OK) {
            werk_port_flush();
            vTaskDelay(pdMS_TO_TICKS(1500));   /* let the answer leave */
            esp_restart();
        }
    }
}

/* -------------------------------------------------------------- js_task */

/* src distinguishes the synthetic post-wake event (js_task's own call,
 * reflecting kb_power_wake_cause()) from real bus events (button ISR,
 * RTC timer, ...) - added to debug a suspected spurious-button-press
 * source (GPIO 0's dual role as PIN_BTN_UP and the auto-program strap,
 * see board.c's btn_isr comment). If a count only ever moves via
 * "bus-event" entries, it's real button presses (or noise on that
 * line, now debounced); if it moves via "synthetic-wake", something in
 * the wake-cause detection itself is wrong - a real bug hiding behind
 * what first looked like just noise. */
static void dispatch(const event_t *ev, const char *src) {
    ESP_LOGI(TAG, "dispatch: type=%d arg=%lu src=%s state=%d",
             ev->type, (unsigned long)ev->arg, src, L.state);
    char json[128];
    /* The phone link is independent of what's on screen. */
    if (ev->type == EV_BRIDGE) { bridge_message(ev->payload); free(ev->payload); return; }
    if (ev->type == EV_BRIDGE_STATE) {
        /* the phone opens with "hello" (bruecke-protocol.md §5), not us */
        if (ev->arg == BR_STATE_PASSKEY || ev->arg == BR_STATE_SECURE) kb_power_touch();
        if (L.ui) lu_link_changed();
        return;
    }
    if (ev->type == EV_BRIDGE_BULK) { bridge_bulk(ev->arg); return; }
    /* Lünette mode: LVGL reads the touch panel itself (touch_read), the
     * classified gestures are only for the JS stripe path. The two
     * buttons: PWR = back to the watch face, BOOT = sync mode
     * (atelier push needs a way in without the old native menu). */
    if (L.ui && L.state != KB_LSTATE_APP) {
        if (ev->type == EV_TOUCH_TAP || ev->type == EV_TOUCH_SWIPE) { kb_power_touch(); return; }
        if (ev->type == EV_BUTTON) {
            kb_power_touch();
            if (ev->arg == KB_BTN_BACK) { lu_home(); return; }
            if (ev->arg == KB_BTN_DOWN) {
                kb_power_pause();
                kb_net_svc_run_sync_mode();
                kb_power_touch();
                lu_port_resume();
                return;
            }
            return;
        }
        if (ev->type == EV_IDLE_TIMEOUT) { if (L.state != KB_LSTATE_WATCHFACE) enter_watchface(); else lu_home(); return; }
        if (ev->type != EV_NET_RESULT) return;
    }
    switch (ev->type) {
    /* Touch bring-up, revised (project chat 2026-09-07): the original
     * tap-anywhere-on-the-screen interaction (any first pass, tap
     * synthesizes SELECT/DOWN) is gone - explicit user feedback: "da
     * liegt ein Zifferblatt, kein Knopf" (that's a watchface, not a
     * button). EV_TOUCH_TAP is still classified and posted by the HAL
     * (board.c) - a real gesture, kept for whenever per-widget hit-
     * testing exists (wave 2, js-api.md §6) - just not consumed for
     * navigation here anymore. Falls through to the default case below
     * (logged by the ESP_LOGI above, otherwise a no-op) like any other
     * event type nothing currently handles.
     *
     * Swipe right is the real interaction (design template, project
     * chat 2026-09-07 - Android back-gesture conventions explicitly
     * don't apply, the mockup does): the SAME gesture both opens and
     * closes the menu - a toggle, not two opposite directions. Reuses
     * the identical synth-then-redispatch pattern the old tap code did,
     * for the same reason (one state machine, not a second copy for
     * touch): SELECT in WATCHFACE opens it, BACK anywhere else closes
     * it - both already exactly what a physical-button board's SELECT/
     * BACK already do. UP/DOWN/LEFT are classified and logged but
     * deliberately not wired to anything yet - Phase 2's real menu
     * (scrolling, etc.) decides their meaning, not guessed at here. */
    case EV_TOUCH_TAP:
        /* Not consumed for navigation (see the comment above), but still
         * real user activity - resets the idle timer same as a button
         * press would (project chat 2026-09-30), so a tap that doesn't
         * do anything visible still counts as "someone's there."
         *
         * In APP state the tap goes to the app (unification wave A - the
         * system Complications are touch UIs), in panel pixels: the bus
         * carries permille so no board resolution crosses the HAL, this
         * is the one place it's turned back into what jw.ui draws in. */
        kb_power_touch();
        if (L.state != KB_LSTATE_APP) return;
        {
            const board_desc_t *bd = board_get();
            unsigned px = (ev->arg >> 16) * bd->caps.disp_w / 1000;
            unsigned py = (ev->arg & 0xFFFF) * bd->caps.disp_h / 1000;
            snprintf(json, sizeof json, "{\"type\":\"tap\",\"x\":%u,\"y\":%u}", px, py);
        }
        break;
    case EV_TOUCH_SWIPE: {
        kb_power_touch();
        if ((kb_swipe_dir_t)ev->arg == KB_SWIPE_RIGHT) {
            kb_button_t synth = (L.state == KB_LSTATE_WATCHFACE) ? KB_BTN_SELECT : KB_BTN_BACK;
            event_t synth_ev = { .type = EV_BUTTON, .arg = synth };
            dispatch(&synth_ev, "touch-swipe");
            return;
        }
        /* Right stays the system back/menu gesture; the other three
         * belong to the app (list scrolling, pages). */
        if (L.state != KB_LSTATE_APP) return;
        static const char *const DIRS[] = { "up", "down", "left", "right" };
        snprintf(json, sizeof json, "{\"type\":\"swipe\",\"dir\":\"%s\"}",
                 ev->arg < 4 ? DIRS[ev->arg] : "?");
        break;
    }
    case EV_BUTTON:
        kb_power_touch();
        /* State transitions (docs/design/launcher-states.md §1) -
         * SELECT/BACK are consumed here, never forwarded to an app's
         * own onEvent when they trigger one. Any other button (or
         * SELECT/BACK when they *don't* apply - e.g. BACK in WATCHFACE,
         * a no-op per §1) falls through to the normal forward-to-app
         * path below, unchanged from before this state machine existed. */
        if (ev->arg == KB_BTN_SELECT && L.state == KB_LSTATE_WATCHFACE) {
            enter_menu();
            return;
        }
        if (ev->arg == KB_BTN_SELECT && L.state == KB_LSTATE_MENU) {
            enter_app_placeholder();
            return;
        }
        if (ev->arg == KB_BTN_BACK && L.state != KB_LSTATE_WATCHFACE) {
            enter_watchface();
            return;
        }
        /* Sync mode, on demand (project chat 2026-09-05) - replaces the
         * old "every wake with USB attached" auto-trigger (main.c used
         * to do this; retired, see that file's comment). Blocking here
         * is fine, same as it was blocking in main.c before js_task even
         * started: kb_net_svc_run_sync_mode() only returns once its own
         * timeout or an install happens, and MENU has nothing else to do
         * meanwhile. DOWN, not UP - UP is PIN_BTN_UP/GPIO0, the pin with
         * its own documented USB-noise history (board.c), not a button
         * worth pairing with "now go turn WiFi on". */
        if (ev->arg == KB_BTN_DOWN && L.state == KB_LSTATE_MENU) {
            /* Pause the idle timer for the duration - sync mode has its
             * own 120s timeout already, a second independent one racing
             * alongside could revert to WATCHFACE mid-transfer (project
             * chat 2026-09-30, Simon's review). Resume with a fresh
             * window right after, not a stale partially-elapsed one. */
            kb_power_pause();
            kb_net_svc_run_sync_mode();
            kb_power_touch();
            draw_menu_placeholder();
            return;
        }
        snprintf(json, sizeof json, "{\"type\":\"button\",\"id\":%lu}",
                 (unsigned long)ev->arg);
        break;
    case EV_TICK_MINUTE:
        snprintf(json, sizeof json, "{\"type\":\"tick\"}");
        break;
    case EV_NET_RESULT:
        /* payload: net_result_t* -> serialize tag/status, hand body over.
         * TODO once jw.net exists. Free payload here in all cases. */
        free(ev->payload);
        return;
    case EV_IDLE_TIMEOUT:
        /* Deep model: suspend + sleep, unchanged. Light model (project
         * chat 2026-09-30, base-system.md §3a's open point, resolved):
         * no sleep to fall into, but the same "always get back out"
         * promise still applies - a menu/app left open and forgotten
         * resolves back to the watchface on its own, same as BACK would,
         * just triggered by inactivity instead of a button/gesture. Not
         * power-motivated here (nothing to save, the panel's on either
         * way) - purely so the device doesn't sit indefinitely showing
         * something other than the time because someone walked away. */
        if (board_get()->caps.sleep_model_deep) {
            app_suspend_and_sleep();
        } else if (L.state != KB_LSTATE_WATCHFACE) {
            enter_watchface();
        }
        return;
    default:
        return;
    }
    /* No-op in MENU state (L.app_ok is always false there - no engine
     * ever boots for the native menu) and for a WATCHFACE-state BACK
     * (§1: "BACK: no-op"), both already covered by app_ok being false
     * or this simply not being reached. */
    if (L.app_ok &&
        js_call_hook(L.eng, JS_HOOK_ON_EVENT, json, NULL) != JS_OK)
        app_fail("event");
}

static void js_task(void *arg) {
    (void)arg;
    const board_desc_t *b = board_get();

    /* Success criterion 2 (README): wake-to-render for the engine path,
     * counterpart to js_watchface_selftest()'s "C-path (no engine)" log -
     * same t0-to-render-ready shape, so the two numbers are comparable. */
    int64_t t0 = esp_timer_get_time();

    L.fb = heap_caps_malloc(board_fb_size(),
        b->caps.has_psram ? MALLOC_CAP_SPIRAM : MALLOC_CAP_DEFAULT);
    /* Framebuffer-stripe heap cost, generic across boards (project chat
     * 2026-09-05, part of the C6 go/no-go gate - display-regions.md §9
     * step 3): board_fb_size() is the one allocation every board's
     * caps.stripe_lines choice directly controls, so this is the number
     * that answers "does a bigger stripe on a bigger panel actually cost
     * what the design doc's arithmetic predicted." */
    ESP_LOGI(TAG, "framebuffer stripe: %u B, free heap %u B",
             (unsigned)board_fb_size(), (unsigned)esp_get_free_heap_size());
    /* Default/safe binding before app_boot() runs onInit/onResume (in
     * case either draws, unusual but not disallowed) - app_render_if_
     * dirty()'s own per-stripe loop rebinds for real once rendering
     * actually starts. height must match what L.fb was actually sized
     * for (board_fb_size(): one stripe, or the whole panel if
     * stripe_lines is 0) - not b->caps.disp_h directly, which would
     * overrun a stripe-sized buffer. */
    uint16_t boot_h = b->caps.stripe_lines ? b->caps.stripe_lines : b->caps.disp_h;
    gfx_ctx_t boot_ctx = { .fb = L.fb, .board = b, .origin_y = 0, .height = boot_h };
    jw_ui_bind_fb(&boot_ctx);

    /* Werk before the first frame: the face may show steps/weather and
     * the stored UTC offset decides what localtime() says. */
    werk_port_init();

    /* Launcher state (docs/design/launcher-states.md §1): resolved once
     * per wake, before anything renders. The only rule applied here -
     * everything else is a live-session transition, handled in
     * dispatch() above. APP is never actually the persisted value in
     * practice (app_suspend_and_sleep() always reverts it first) but
     * degrade safely if it somehow were, same as an unrecognized value
     * (kb_launcher_state_get() already clamps that case). */
    /* Lünette: the watch UI (LVGL). On success it owns the panel from
     * here on; the native screens below are the fallback if it can't
     * start (no RAM for its draw buffer, say). */
    L.ui = lu_port_start() == ESP_OK;

    /* Brücke: the phone link. After the UI so a pairing request that
     * arrives at once has a screen to show its passkey on. */
    br_msg_set_identity(LU_VERSION, "waveshare_c6_amoled", "KaliberOS");
    if (bruecke_start() != ESP_OK) ESP_LOGW(TAG, "bruecke: not started");

    L.state = kb_launcher_state_get();
    kb_wake_cause_t wc = kb_power_wake_cause();
    kb_launcher_state_t persisted = L.state; /* pre-revert, for the wake-check screen below */
    if (L.state == KB_LSTATE_MENU && wc == KB_WAKE_RTC_TIMER) L.state = KB_LSTATE_WATCHFACE;
    if (L.state == KB_LSTATE_APP) L.state = KB_LSTATE_WATCHFACE;

    /* Wake-check screen (see draw_wake_check_screen()'s comment) - only
     * the two invariants a MENU wake actually exercises; a WATCHFACE or
     * APP wake has nothing to confirm here (APP's own check is in
     * app_suspend_and_sleep(), the only place it's ever exited from). */
    if (L.ui) {
        L.state = KB_LSTATE_WATCHFACE;   /* the UI always starts on its watch face */
    } else {
        if (persisted == KB_LSTATE_MENU) {
            if (wc == KB_WAKE_RTC_TIMER) draw_wake_check_screen("TICK: MENU->FACE OK");
            else if (wc == KB_WAKE_BUTTON) draw_wake_check_screen("BTN-WAKE: MENU OK");
        }
        if (L.state == KB_LSTATE_MENU) draw_menu_placeholder();
        else render_current_face();
    }

    /* synthesize wake event so the app can react to the wake cause */
    event_t wake = { .type = (wc == KB_WAKE_BUTTON) ? EV_BUTTON : EV_TICK_MINUTE };
    ESP_LOGI(TAG, "wake_cause=%d state=%d", wc, L.state);
    dispatch(&wake, "synthetic-wake");
    app_render_if_dirty();
    ESP_LOGI(TAG, "engine path: wake-to-render %lld us, free heap %u B",
             (long long)(esp_timer_get_time() - t0), (unsigned)esp_get_free_heap_size());

    /* Deep-sleep boards run the gear train once per wake (the tick wake
     * is minute-aligned, which is all an alarm needs); always-on boards
     * wake the loop at least once a second for it. */
    werk_dispatch();
    app_render_if_dirty();

    event_t ev;
    for (;;) {
        bool ui_mode = L.ui && L.state != KB_LSTATE_APP;
        uint32_t to;
        if (ui_mode) {
            to = lu_port_step();   /* LVGL timers, touch, 100 ms / 1 s UI ticks */
            if (L.pending_js[0]) { start_pending_js(); app_render_if_dirty(); continue; }
        } else {
            to = L.app_ok ? js_next_timer_ms(L.eng) : UINT32_MAX;
        }
        if (!b->caps.sleep_model_deep && to > 1000) to = 1000;
        bool got = kb_bus_receive(&ev, to);
        /* The 1 s cap above is for Werk's sake only - a wake-up that
         * found no event, no due JS timer and no Werk event renders
         * nothing (app_render_if_dirty() runs every onRender stripe). */
        bool timer_due = !got && L.app_ok && js_next_timer_ms(L.eng) == 0;
        if (got) {
            dispatch(&ev, "bus-event");
        } else if (timer_due) {
            js_dispatch_timers(L.eng);
        }
        int werk_n = werk_dispatch();
        if (!(L.ui && L.state != KB_LSTATE_APP) && (got || timer_due || werk_n)) app_render_if_dirty();
        if (!b->caps.sleep_model_deep) kb_power_idle();
    }
}

esp_err_t kb_launcher_start(void) {
    const board_desc_t *b = board_get();
    BaseType_t ok = xTaskCreatePinnedToCore(
        js_task, "kb_js", b->caps.js_task_stack / sizeof(StackType_t),
        NULL, 5, NULL, /* core */ portNUM_PROCESSORS > 1 ? 1 : 0);
    return ok == pdPASS ? ESP_OK : ESP_FAIL;
}
