/**
 * Brücke - the watch side of the phone link (docs/concept/bruecke-protocol.md).
 *
 * BLE GATT server on NimBLE. Frames are reassembled on the BLE host task;
 * finished messages go to js_task as EV_BRIDGE (event_bus.h). Bulk
 * transfers (install, ota) are written straight to their sink on the BLE
 * task (staging file / OTA partition) and reported as EV_BRIDGE_BULK.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum {
    BR_STATE_OFF = 0,
    BR_STATE_ADVERTISING,
    BR_STATE_CONNECTED,       /* link up, not yet encrypted */
    BR_STATE_SECURE,          /* bonded + encrypted: messages flow */
    BR_STATE_PASSKEY,         /* pairing: bruecke_passkey() is on screen */
} bruecke_state_t;

#define BR_STAGING_PATH "/apps/.staging/bruecke.comp"

esp_err_t       bruecke_start(void);
bruecke_state_t bruecke_state(void);
bool            bruecke_connected(void);       /* BR_STATE_SECURE */
uint32_t        bruecke_passkey(void);         /* 6 digits while BR_STATE_PASSKEY */
/* "<channel> <payload>" to the phone; false if not connected. Any task. */
bool            bruecke_send(const char *channel, const char *payload, size_t len);
/* After a good "ota" transfer: boot the new image next time. */
esp_err_t       bruecke_ota_activate(void);
/* Drop all bonds and disconnect (Lünette "Vergessen"). */
void            bruecke_forget(void);
