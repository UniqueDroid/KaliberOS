/**
 * Kaliber core — complication store.
 *
 * Layout on the LittleFS partition mounted at /apps:
 *
 *   /apps/<id>/manifest.json
 *   /apps/<id>/app.qjb          (QuickJS bytecode)
 *   /apps/<id>/app.mqb          (MQuickJS bytecode)
 *   /apps/.staging/...          (atomic install: write here, then rename)
 *   /apps/<id>/state.json       (last onSuspend() snapshot)
 *
 * Install is atomic: unpack .comp into .staging/<id>, validate manifest +
 * ABI + HMAC, then rename over the target directory.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"
#include "board_hal/board.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KB_APP_ID_MAX      64
#define KB_APP_ABI_VERSION 1   /* bump when engine bytecode format changes  */

typedef enum { KB_APP_WATCHFACE, KB_APP_APP } kb_app_type_t;

typedef struct {
    char          id[KB_APP_ID_MAX];
    char          version[16];
    kb_app_type_t type;
    uint32_t      abi;
    bool          perm_net;
    bool          perm_storage;
    bool          perm_sensors;
    /* jw.device (docs/design/js-api.md §2) - separate from perm_sensors
     * on purpose: the one write/actuator category (Vibrator) in the
     * first wave, kept out of "sensors" so a read-only face doesn't need
     * to declare a permission it never uses, and vice versa. */
    bool          perm_device;
    /* Werk facades - one permission per jw.* module (docs/concept/
     * unification.md §5). Functions inside a module that touch other
     * apps' data or system state additionally require the reserved
     * kaliber.system.* id namespace (unruh/modules/js_werk.c). */
    bool          perm_alarm;
    bool          perm_chrono;
    bool          perm_notify;
    bool          perm_health;
    bool          perm_settings;
    bool          perm_weather;
    bool          perm_phone;      /* jw.phone: messages with its own companion */
    /* entry file for the engine this board runs, resolved at load time */
    char          entry[32];
} kb_manifest_t;

esp_err_t kb_store_init(void);

/* This device's own app-store HMAC key, as 64 lowercase hex chars +
 * NUL (out must be char[65]) - reads the existing NVS key or generates
 * one, same as every internal caller of get_hmac_key(), just exposed
 * publicly. docs/design/package-signing.md's pairing flow: net_svc.c's
 * sync screen shows this alongside SSID/pass/IP so `atelier push --key`
 * can be typed in directly, no serial console needed - "the regular
 * way atelier learns a new device," not a debug-only escape hatch. */
esp_err_t kb_store_get_hmac_key_hex(char out[65]);

/* Install a .comp package already staged as a file (e.g. net_svc.c
 * streams an HTTP upload straight to one). Path, not a memory buffer -
 * a package can run to hundreds of KB once it carries real bytecode plus
 * resources, more than comfortably fits in RAM alongside WiFi's own
 * 50-70 kB stack; every step inside works off file offsets and small
 * fixed-size chunks instead. */
esp_err_t kb_store_install(const char *pkg_path, char out_id[KB_APP_ID_MAX]);

esp_err_t kb_store_remove(const char *id);

/* Iterate installed complications. Returns count, fills ids up to max. */
int kb_store_list(char ids[][KB_APP_ID_MAX], int max);

esp_err_t kb_store_read_manifest(const char *id, kb_manifest_t *out);

/* Load engine bytecode for app <id>. Caller frees *out with free(). */
esp_err_t kb_store_read_bytecode(const char *id, uint8_t **out, size_t *len);

/* Persisted app state (JSON string), NULL if none. Caller frees. */
char     *kb_store_read_state(const char *id);
esp_err_t kb_store_write_state(const char *id, const char *json);

#ifdef __cplusplus
}
#endif
