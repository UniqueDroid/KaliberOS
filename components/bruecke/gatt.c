/* Brücke GATT server on NimBLE (docs/concept/bruecke-protocol.md §3-§6).
 * Runs on the NimBLE host task; talks to js_task only through the event
 * bus. Written against ESP-IDF 6.0's NimBLE - NOT YET HARDWARE-VERIFIED. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_log.h"
#include "esp_random.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "core/event_bus.h"
#include "bruecke/bruecke.h"
#include "bruecke/proto.h"
#include "bruecke/kjson.h"
#include "bruecke/crc32.h"

static const char *TAG = "bruecke";

void ble_store_config_init(void);

/* 4b414c49-4245-5200-0000-00000000000X ("KALIBER"), little endian */
#define KB_UUID(x) BLE_UUID128_INIT(x, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, \
                                    0x00, 0x52, 0x45, 0x42, 0x49, 0x4c, 0x41, 0x4b)
static const ble_uuid128_t SVC_UUID = KB_UUID(0x00);
static const ble_uuid128_t RX_UUID  = KB_UUID(0x01);
static const ble_uuid128_t TX_UUID  = KB_UUID(0x02);
static const ble_uuid128_t INFO_UUID = KB_UUID(0x03);

static uint16_t s_tx_handle;
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_mtu = 23;
static uint8_t  s_addr_type;
static volatile bruecke_state_t s_state = BR_STATE_OFF;
static volatile uint32_t s_passkey;
static uint16_t s_tx_seq;
static SemaphoreHandle_t s_tx_lock;
static br_rx_t *s_rx;

/* ------------------------------------------------------- bulk sinks */

static const esp_partition_t *s_ota_done;   /* image verified, not yet active */

static struct {
    int kind;                  /* 0 none, 1 install, 2 ota */
    uint32_t size, crc, got, crc_now;
    FILE *f;
    esp_ota_handle_t ota;
    const esp_partition_t *part;
} B;

static void post_state(bruecke_state_t st) {
    s_state = st;
    event_t ev = { .type = EV_BRIDGE_STATE, .arg = st };
    kb_bus_post(&ev);
}

static void bulk_close(bool ok) {
    if (B.f) { fclose(B.f); B.f = NULL; }
    if (B.kind == 2 && B.part) {
        if (esp_ota_end(B.ota) != ESP_OK) ok = false;
        if (!ok) B.part = NULL;
    }
    ok = ok && B.got == B.size && B.crc_now == B.crc;
    s_ota_done = (ok && B.kind == 2) ? B.part : NULL;
    if (B.kind) {
        ESP_LOGI(TAG, "bulk %s: %lu/%lu B, crc %s", B.kind == 1 ? "install" : "ota",
                 (unsigned long)B.got, (unsigned long)B.size, B.crc_now == B.crc ? "ok" : "BAD");
        event_t ev = { .type = EV_BRIDGE_BULK, .arg = (uint32_t)(B.kind << 1 | (ok ? 1 : 0)) };
        kb_bus_post(&ev);
    }
    B.kind = 0;
}

/* The start message ("install {...}" / "ota {...}") is peeked at here, on
 * the BLE task, because the data frames follow right behind it - the
 * sink must be open before js_task has even seen the message. */
static void bulk_prepare(const char *msg, size_t len) {
    bool ota = len > 4 && !memcmp(msg, "ota ", 4);
    if (!ota && !(len > 8 && !memcmp(msg, "install ", 8))) return;
    const char *p = msg + (ota ? 4 : 8);
    size_t pl = len - (size_t)(p - msg);
    double size, crc;
    if (!kj_num(p, pl, "size", &size) || !kj_num(p, pl, "crc", &crc) || size <= 0) return;
    if (B.kind) bulk_close(false);
    memset(&B, 0, sizeof B);
    B.size = (uint32_t)size;
    B.crc = (uint32_t)crc;
    if (ota) {
        B.part = esp_ota_get_next_update_partition(NULL);
        if (!B.part || B.size > B.part->size || esp_ota_begin(B.part, B.size, &B.ota) != ESP_OK) {
            ESP_LOGE(TAG, "ota: no partition for %lu B", (unsigned long)B.size);
            B.part = NULL;
            return;
        }
        B.kind = 2;
    } else {
        if (B.size > 1024 * 1024) return;
        mkdir("/apps/.staging", 0755);
        B.f = fopen(BR_STAGING_PATH, "wb");
        if (!B.f) { ESP_LOGE(TAG, "install: can't open staging file"); return; }
        B.kind = 1;
    }
}

static bool bulk_data(void *u, const uint8_t *d, size_t n) {
    (void)u;
    if (!B.kind || B.got + n > B.size) return false;
    if (B.kind == 1 && fwrite(d, 1, n, B.f) != n) return false;
    if (B.kind == 2 && esp_ota_write(B.ota, d, n) != ESP_OK) return false;
    B.crc_now = br_crc32(B.crc_now, d, n);
    B.got += (uint32_t)n;
    return true;
}

static void bulk_end(void *u, bool ok) { (void)u; bulk_close(ok); }

/* ------------------------------------------------------------- frames */

static void on_message(void *u, const char *msg, size_t len) {
    (void)u;
    bulk_prepare(msg, len);
    char *copy = malloc(len + 1);
    if (!copy) return;
    memcpy(copy, msg, len + 1);
    event_t ev = { .type = EV_BRIDGE, .payload = copy };
    if (kb_bus_post(&ev) != ESP_OK) free(copy);
}

static void notify_frame(void *u, const uint8_t *f, size_t n) {
    (void)u;
    if (s_conn == BLE_HS_CONN_HANDLE_NONE) return;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(f, (uint16_t)n);
    if (!om) return;
    /* the controller's buffers can fill up on a long message: retry briefly */
    for (int i = 0; i < 20; i++) {
        int rc = ble_gatts_notify_custom(s_conn, s_tx_handle, om);
        if (rc == 0) return;
        if (rc != BLE_HS_ENOMEM) return;
        vTaskDelay(pdMS_TO_TICKS(10));
        om = ble_hs_mbuf_from_flat(f, (uint16_t)n);
        if (!om) return;
    }
}

static const br_rx_cb_t RX_CB = { on_message, bulk_data, bulk_end, notify_frame };

/* --------------------------------------------------------------- GATT */

static int chr_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)conn; (void)attr;
    int which = (int)(intptr_t)arg;
    if (which == 1 && ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t f[BR_HDR + 512];
        uint16_t n = 0;
        if (OS_MBUF_PKTLEN(ctxt->om) > sizeof f) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        if (ble_hs_mbuf_to_flat(ctxt->om, f, sizeof f, &n) != 0) return BLE_ATT_ERR_UNLIKELY;
        br_rx_frame(s_rx, f, n);
        return 0;
    }
    if (which == 3 && ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        char info[128];
        int n = snprintf(info, sizeof info, "{\"proto\":1,\"name\":\"%s\",\"board\":\"waveshare_c6_amoled\"}",
                         ble_svc_gap_device_name());
        return os_mbuf_append(ctxt->om, info, (uint16_t)n) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def SVCS[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SVC_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            /* RX: only from a bonded, encrypted phone - the first write
             * from a new phone starts pairing (passkey on the watch). */
            { .uuid = &RX_UUID.u, .access_cb = chr_access, .arg = (void *)1,
              .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC },
            { .uuid = &TX_UUID.u, .access_cb = chr_access, .arg = (void *)2,
              .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_tx_handle },
            { .uuid = &INFO_UUID.u, .access_cb = chr_access, .arg = (void *)3,
              .flags = BLE_GATT_CHR_F_READ },
            { 0 },
        },
    },
    { 0 },
};

/* ---------------------------------------------------------------- GAP */

static int gap_event(struct ble_gap_event *e, void *arg);

static void advertise(void) {
    struct ble_hs_adv_fields f = { 0 };
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.uuids128 = &SVC_UUID;
    f.num_uuids128 = 1;
    f.uuids128_is_complete = 1;
    if (ble_gap_adv_set_fields(&f) != 0) return;
    struct ble_hs_adv_fields rsp = { 0 };
    const char *name = ble_svc_gap_device_name();
    rsp.name = (const uint8_t *)name;
    rsp.name_len = (uint8_t)strlen(name);
    rsp.name_is_complete = 1;
    ble_gap_adv_rsp_set_fields(&rsp);
    struct ble_gap_adv_params p = { .conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN };
    if (ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &p, gap_event, NULL) == 0)
        post_state(BR_STATE_ADVERTISING);
}

static int gap_event(struct ble_gap_event *e, void *arg) {
    (void)arg;
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status != 0) { advertise(); break; }
        s_conn = e->connect.conn_handle;
        s_mtu = 23;
        br_rx_init(s_rx, &RX_CB, NULL);
        post_state(BR_STATE_CONNECTED);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        if (B.kind) bulk_close(false);
        post_state(BR_STATE_OFF);
        advertise();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (e->enc_change.status == 0) post_state(BR_STATE_SECURE);
        break;
    case BLE_GAP_EVENT_MTU:
        s_mtu = e->mtu.value;
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (e->passkey.params.action == BLE_SM_IOACT_DISP) {
            struct ble_sm_io io = { .action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000 };
            s_passkey = io.passkey;
            post_state(BR_STATE_PASSKEY);
            ble_sm_inject_io(e->passkey.conn_handle, &io);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* the phone lost its bond (reinstalled app): forget ours, pair again */
        struct ble_gap_conn_desc d;
        if (ble_gap_conn_find(e->repeat_pairing.conn_handle, &d) == 0) ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s_conn == BLE_HS_CONN_HANDLE_NONE) advertise();
        break;
    default:
        break;
    }
    return 0;
}

static void on_sync(void) {
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_addr_type);
    advertise();
}

static void on_reset(int reason) { ESP_LOGW(TAG, "host reset, reason %d", reason); }

static void host_task(void *arg) {
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* ---------------------------------------------------------------- API */

esp_err_t bruecke_start(void) {
    s_rx = calloc(1, sizeof *s_rx);           /* 4 KB reassembly buffer: heap */
    s_tx_lock = xSemaphoreCreateMutex();
    if (!s_rx || !s_tx_lock) return ESP_ERR_NO_MEM;
    br_rx_init(s_rx, &RX_CB, NULL);
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) { ESP_LOGE(TAG, "nimble init: %s", esp_err_to_name(err)); return err; }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;   /* passkey shown on the watch */
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(SVCS) || ble_gatts_add_svcs(SVCS)) return ESP_FAIL;
    ble_svc_gap_device_name_set("KaliberOS");
    ble_att_set_preferred_mtu(247);
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "started");
    return ESP_OK;
}

bruecke_state_t bruecke_state(void) { return s_state; }
bool bruecke_connected(void) { return s_state == BR_STATE_SECURE; }
uint32_t bruecke_passkey(void) { return s_passkey; }

bool bruecke_send(const char *channel, const char *payload, size_t len) {
    if (!bruecke_connected() || !channel) return false;
    size_t cl = strlen(channel), total = cl + (payload ? 1 + len : 0);
    if (total > BR_MSG_MAX) return false;
    char *m = malloc(total + 1);
    if (!m) return false;
    memcpy(m, channel, cl);
    if (payload) { m[cl] = ' '; memcpy(m + cl + 1, payload, len); }
    m[total] = 0;
    xSemaphoreTake(s_tx_lock, portMAX_DELAY);
    int frames = br_tx_message(s_tx_seq++, m, total, s_mtu - 3, notify_frame, NULL);
    xSemaphoreGive(s_tx_lock);
    free(m);
    return frames > 0;
}

esp_err_t bruecke_ota_activate(void) {
    if (!s_ota_done) return ESP_ERR_INVALID_STATE;
    esp_err_t err = esp_ota_set_boot_partition(s_ota_done);
    s_ota_done = NULL;
    return err;
}

void bruecke_forget(void) {
    ble_store_clear();
    if (s_conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
}
