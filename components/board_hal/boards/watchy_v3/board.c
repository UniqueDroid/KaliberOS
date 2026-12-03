/**
 * Watchy v3 reference board.
 *
 * Display driver: SSD1681 controller, GDEH0154D67 200x200 1bpp panel.
 * Command sequence and timings ported from PicoWatch's Display.cpp
 * (GxEPD2-derived, real/working on this exact panel+controller) - not
 * guessed from the datasheet. Kept intentionally simpler than GxEPD2's
 * partial-rect windowing: our HAL only has a whole-framebuffer
 * blit()/update(bool full), no sub-rectangle API, so every blit sets the
 * full RAM window.
 */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "board_hal/board.h"
#include "core/event_bus.h"
#include "pins.h"

static const char *TAG = "board.watchy_v3";
static spi_device_handle_t s_spi;

/* ---------------------------------------------------------------- display */

/* BUSY reads HIGH while the panel is busy (PicoWatch's GxEPD2_EPD ctor
 * passes busy_level=HIGH for this exact panel). */
#define SSD1681_BUSY_TIMEOUT_MS 2000

static bool s_wrote_prev_buf; /* mirrors GxEPD2's "_initial_write" */

static void ssd1681_cmd(uint8_t cmd) {
    gpio_set_level(PIN_DISP_DC, 0);
    spi_transaction_t t = { .length = 8, .tx_buffer = &cmd };
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
    gpio_set_level(PIN_DISP_DC, 1);
}

static void ssd1681_data(const uint8_t *data, size_t len) {
    if (!len) return;
    spi_transaction_t t = { .length = len * 8, .tx_buffer = data };
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
}

static void ssd1681_data1(uint8_t byte) { ssd1681_data(&byte, 1); }

static void ssd1681_wait_busy(const char *why) {
    int waited = 0;
    while (gpio_get_level(PIN_DISP_BUSY) && waited < SSD1681_BUSY_TIMEOUT_MS) {
        vTaskDelay(pdMS_TO_TICKS(10));
        waited += 10;
    }
    if (waited >= SSD1681_BUSY_TIMEOUT_MS)
        ESP_LOGW(TAG, "%s: BUSY timeout after %dms", why, waited);
}

static void ssd1681_reset(void) {
    gpio_set_level(PIN_DISP_RES, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_DISP_RES, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
}

/* RAM window [y, y+h-1] rows, full X range - see PicoWatch's
 * _setPartialRamArea(). Region API (docs/design/display-regions.md):
 * a real bug, not a proxy for one, found via the stripe_lines=50 smoke
 * test on this exact board (project chat 2026-09-04) - this used to
 * hardcode the Y range/counter to 0 unconditionally, so every
 * blit_region() call after the first one (whatever its real y) wrote
 * to the SAME physical rows 0..h-1, overwriting each other instead of
 * landing at their intended offset. y/h now flow through from the
 * caller for real. stripe_lines=0 (every board today) always calls
 * this with y=0, h=DISP_H - unchanged from before this bug existed. */
static void ssd1681_set_ram_window(int y, int h) {
    ssd1681_cmd(0x11); /* data entry mode */
    ssd1681_data1(0x03); /* x increase, y increase */
    ssd1681_cmd(0x44); /* set RAM X address range */
    ssd1681_data1(0);
    ssd1681_data1((DISP_W - 1) / 8);
    ssd1681_cmd(0x45); /* set RAM Y address range */
    ssd1681_data1(y & 0xff);
    ssd1681_data1((y >> 8) & 0xff);
    ssd1681_data1((y + h - 1) & 0xff);
    ssd1681_data1(((y + h - 1) >> 8) & 0xff);
    ssd1681_cmd(0x4e); /* set RAM X address counter */
    ssd1681_data1(0);
    ssd1681_cmd(0x4f); /* set RAM Y address counter */
    ssd1681_data1(y & 0xff);
    ssd1681_data1((y >> 8) & 0xff);
}

static esp_err_t disp_init(void) {
    spi_bus_config_t bus = {
        .sclk_io_num = PIN_DISP_SCK,
        .mosi_io_num = PIN_DISP_MOSI,
        .miso_io_num = -1,
        /* Unused quad-SPI lines must be -1, not left at the struct's
         * zero-init default: 0 is a real GPIO (our PIN_BTN_UP!), so the
         * driver tried to claim it too - confirmed on real hardware
         * ("GPIO 0 is conflict with others and be overwritten"). */
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = DISP_W * DISP_H / 8 + 8,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t dev = {
        .clock_speed_hz = 20 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_DISP_CS,
        .queue_size = 2,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &s_spi));

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << PIN_DISP_DC) | (1ULL << PIN_DISP_RES),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io);
    io.pin_bit_mask = 1ULL << PIN_DISP_BUSY;
    io.mode = GPIO_MODE_INPUT;
    gpio_config(&io);
    gpio_set_level(PIN_DISP_DC, 1);

    ssd1681_reset();

    ssd1681_cmd(0x01); /* driver output control: MUX = DISP_H-1 lines */
    ssd1681_data1((DISP_H - 1) & 0xff);
    ssd1681_data1(((DISP_H - 1) >> 8) & 0xff);
    ssd1681_data1(0x00);

    ssd1681_cmd(0x18); /* use built-in temperature sensor */
    ssd1681_data1(0x80);

    ssd1681_cmd(0x3c); /* border waveform: normal (non-dark) border */
    ssd1681_data1(0x05);

    ssd1681_set_ram_window(0, DISP_H);
    s_wrote_prev_buf = false;

    ESP_LOGI(TAG, "SSD1681 init done");
    return ESP_OK;
}

/* Region API (docs/design/display-regions.md): stripe_lines=0 means the
 * launcher only ever calls this once, with (x,y)=(0,0) and (w,h) the
 * whole panel - x unused below (this panel only ever gets the full row
 * width, no horizontal regions). */
static esp_err_t disp_blit_region(int x, int y, int w, int h, const uint8_t *buf) {
    (void)x; (void)w;
    size_t len = (size_t)DISP_W * (size_t)h / 8;
    ssd1681_set_ram_window(y, h);
    /* GxEPD2 also writes the "previous" buffer (0x26) once before the
     * first real update, so the differential update the controller does
     * internally doesn't ghost against undefined RAM content - needed
     * once per *frame* (every region of it), not once ever: s_wrote_
     * prev_buf only flips true in end_frame(), after the whole first
     * frame's regions are done, so on a striped board every stripe
     * still gets its 0x26 write during that first frame, not just the
     * first one - otherwise stripes 2..N would establish no baseline of
     * their own and the panel's own differential logic would have
     * nothing defined to diff a later partial update against for those
     * rows specifically. */
    if (!s_wrote_prev_buf) {
        ssd1681_cmd(0x26);
        ssd1681_data(buf, len);
    }
    ssd1681_cmd(0x24);
    ssd1681_data(buf, len);
    return ESP_OK;
}

/* Partial-LUT refreshes accumulate visible ghosting (the panel only
 * redraws changed pixels via a lighter waveform) - force a full refresh
 * every N partials to clear it. Board-level concern (SSD1681-specific),
 * not something a Complication should have to think about. */
#define SSD1681_FORCE_FULL_EVERY_N_PARTIALS 10

/* Was update(bool full) - same body, same ghosting-mitigation state,
 * renamed to pair with begin_frame() (NULL below, nothing to set up). */
static esp_err_t disp_end_frame(bool full) {
    /* Partial LUT assumes a full update already established a baseline
     * image (GxEPD2's _initial_refresh forces this the same way) - the
     * caller (launcher.c) doesn't track that, so enforce it here. */
    static bool s_did_first_update;
    static int  s_partials_since_full;
    if (!s_did_first_update) full = true;
    if (!full && ++s_partials_since_full >= SSD1681_FORCE_FULL_EVERY_N_PARTIALS) {
        full = true;
    }
    if (full) s_partials_since_full = 0;

    ssd1681_cmd(0x22); /* display update control 2 */
    ssd1681_data1(full ? 0xf4 : 0xfc); /* full vs partial LUT, see PicoWatch */
    ssd1681_cmd(0x20); /* activate display update sequence */
    ssd1681_wait_busy(full ? "update(full)" : "update(partial)");
    s_did_first_update = true;
    /* See disp_blit_region()'s comment - flips only here, once the whole
     * first frame's regions (however many stripes that was) are done,
     * not after the first individual blit_region() call. */
    s_wrote_prev_buf = true;
    return ESP_OK;
}

static esp_err_t disp_sleep(void) {
    ssd1681_cmd(0x10); /* deep sleep mode */
    ssd1681_data1(0x01);
    return ESP_OK;
}

static const display_ops_t disp_ops = {
    .init = disp_init, .begin_frame = NULL, .blit_region = disp_blit_region,
    .end_frame = disp_end_frame, .sleep = disp_sleep,
};

/* ------------------------------------------------------------------ input */

/* Timestamp debounce: a real press can't produce two edges closer than
 * this, so anything faster is bounce (mechanical) or noise (GPIO 0's
 * dual role as PIN_BTN_UP and the auto-program strap the USB-serial
 * chip's DTR/RTS drive - confirmed spurious-triggering during repeated
 * host-side reconnects, 01.09.2026). esp_timer_get_time() is ISR-safe. */
#define BTN_DEBOUNCE_US (30 * 1000)
static int64_t s_btn_last_us[KB_BTN_MAX];

static void IRAM_ATTR btn_isr(void *arg) {
    kb_button_t id = (kb_button_t)(uintptr_t)arg;
    int64_t now = esp_timer_get_time();
    if (now - s_btn_last_us[id] < BTN_DEBOUNCE_US) return;
    s_btn_last_us[id] = now;

    event_t ev = { .type = EV_BUTTON, .arg = (uint32_t)(uintptr_t)arg };
    bool hpw = false;
    kb_bus_post_from_isr(&ev, &hpw);
    if (hpw) portYIELD_FROM_ISR();
}

static esp_err_t input_init(void) {
    const struct { int pin; kb_button_t id; } map[] = {
        { PIN_BTN_UP, KB_BTN_UP },     { PIN_BTN_DOWN, KB_BTN_DOWN },
        { PIN_BTN_MENU, KB_BTN_SELECT }, { PIN_BTN_BACK, KB_BTN_BACK },
    };
    gpio_install_isr_service(0);
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
        gpio_config_t io = {
            .pin_bit_mask = 1ULL << map[i].pin,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,   /* active-low, verified - see pins.h */
            .intr_type = GPIO_INTR_NEGEDGE,
        };
        gpio_config(&io);
        gpio_isr_handler_add(map[i].pin, btn_isr,
                             (void *)(uintptr_t)map[i].id);
    }
    return ESP_OK;
}

static esp_err_t input_arm_wake(void) {
    /* PIN_BTN_UP (GPIO0) deliberately excluded from ext1 wake - it's
     * also the USB auto-program strap pin, and confirmed on real
     * hardware (02.09.2026, tested with USB connected) to fire the
     * ext1 wake (level-triggered, in the RTC domain, evaluated before
     * any firmware runs - btn_isr()'s software debounce can't help
     * here, wrong layer entirely) spuriously and repeatedly: the 60s
     * RTC timer wake never got a chance to fire, kb_power_wake_cause()
     * reported KB_WAKE_BUTTON on every cycle, and the synthetic wake
     * dispatch (launcher.c) kept incrementing hello's counter with no
     * button ever pressed (explains the ~2440 phantom counts from an
     * earlier overnight test, 01.09.2026 - not debounce-able noise,
     * a wake loop).
     *
     * This is a USB-bring-up workaround, NOT a confirmed hardware
     * limit - only tested with USB connected, which is exactly what
     * drives the strap pin. On battery alone GPIO0 may well sit clean
     * and UP could wake fine; untested. Upstream Watchy wakes on all
     * four buttons including this one, using rtc_gpio_pullup_en() on
     * GPIO0 before sleep to hold it against exactly this kind of
     * external noise - that's the lever if UP-as-wake is wanted back
     * later. Still fine as a normal button once the device is already
     * awake either way (input_init()'s NEGEDGE handler, unaffected). */
    uint64_t mask = (1ULL << PIN_BTN_DOWN) |
                    (1ULL << PIN_BTN_MENU) | (1ULL << PIN_BTN_BACK);
    return esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW);
}

static const input_ops_t input_ops = {
    .init = input_init, .arm_wake = input_arm_wake,
};

/* ------------------------------------------------------------------ power */

static esp_err_t power_init(void) {
    /* TODO: ADC oneshot unit for PIN_BATT_ADC, calibration */
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_USB_DET,
        .mode = GPIO_MODE_INPUT,
    };
    gpio_config(&io);
    return ESP_OK;
}

static kb_wake_cause_t power_wake_cause(void) {
    switch (esp_sleep_get_wakeup_cause()) {
    case ESP_SLEEP_WAKEUP_TIMER: return KB_WAKE_RTC_TIMER;
    case ESP_SLEEP_WAKEUP_EXT1:  return KB_WAKE_BUTTON;
    case ESP_SLEEP_WAKEUP_UNDEFINED: return KB_WAKE_COLD;
    default: return KB_WAKE_OTHER;
    }
}

static esp_err_t power_sleep_prepare(void) {
    disp_sleep();
    input_arm_wake();
    /* v3 uses the internal RTC; minute tick via timer wake is armed by the
     * power manager (esp_sleep_enable_timer_wakeup). */
    return ESP_OK;
}

static uint32_t power_battery_mv(void) {
    /* TODO: read + calibrate PIN_BATT_ADC, apply divider factor */
    return 0;
}

/* UNVERIFIED polarity (2026-09-04) - active-HIGH is the common convention
 * for a VBUS-sense divider (5V present -> pin driven high), but unlike
 * every other pin in this file this one hasn't been cross-checked against
 * PicoWatch's real firmware yet. Getting this backwards is exactly the
 * button-polarity mistake this project already made once - confirm on
 * real hardware (or against PicoWatch's USB-detect code, if it has any)
 * before relying on this for anything more than net_svc's sync-mode
 * trigger, where a wrong read just means sync mode doesn't start/stop
 * when expected, not silent data loss. */
static bool power_usb_connected(void) {
    return gpio_get_level(PIN_USB_DET) != 0;
}

/* No charge-detect pin in pins.h - watchy_v3 has no PMIC (unlike
 * waveshare_c6_amoled's AXP2101), so this would need its own GPIO+
 * circuit beyond the existing PIN_USB_DET (which only says "plugged
 * in," not "charging" - see js-api.md §4's Battery section on why
 * those are different facts). Left out of power_ops entirely (no
 * .charging field set = NULL = capability-unavailable, docs/design/
 * js-api.md's rule), not stubbed to a function that always returns
 * false - false would read as a real, confirmed answer. */
static const power_ops_t power_ops = {
    .init = power_init, .wake_cause = power_wake_cause,
    .sleep_prepare = power_sleep_prepare, .battery_mv = power_battery_mv,
    .usb_connected = power_usb_connected,
};

/* --------------------------------------------------------------- sensors */

/* No IMU wired up (no BMA423 driver in this tree yet, a real gap - see
 * docs/design/js-api.md §4's Step section) - every field NULL, same
 * "not a placeholder, a real TODO" honesty as power_ops's missing
 * .charging above. */
static const sensor_ops_t sensor_ops = { 0 };

/* No vibration motor driver GPIO in pins.h. */
static const vibrator_ops_t vibrator_ops = { 0 };

/* ------------------------------------------------------------ descriptor */

/* No RTC chip - see board.h's rtc_ops_t comment. */
static const rtc_ops_t rtc_ops = { 0 };

static const board_desc_t desc = {
    .name     = "watchy_v3",
    .display  = &disp_ops,
    .input    = &input_ops,
    .sensors  = &sensor_ops,
    .vibrator = &vibrator_ops,
    .rtc      = &rtc_ops,
    .power    = &power_ops,
    .caps = {
        /* ESP32-S3FN8 (per watchy.sqfmi.com/docs/hardware's revision
         * table): 8 MB embedded flash, NO PSRAM. JS world lives in
         * internal SRAM - keep the budget honest and let apps fail with
         * a JS OOM instead of starving the system heap. Unverified
         * against the actual populated module though (see chat with
         * Jan, 01.09.2026) - confirm the exact part number before
         * trusting this over a schematic. */
        .has_psram        = false,
        .js_heap_budget   = 96 * 1024,
        .js_task_stack    = 32 * 1024,
        .engine           = KB_ENGINE_QUICKJS,
        .disp_w           = DISP_W,
        .disp_h           = DISP_H,
        .disp_kind        = DISP_EINK_1BIT,
        .sleep_model_deep = true,
        /* One stripe covers the whole panel - see board.h. A temporary
         * stripe_lines=50 smoke test (project chat 2026-09-04, Simon's
         * request) on this exact board caught a real bug in
         * ssd1681_set_ram_window() before it ever reached the C6 (see
         * its comment) - back to the real value now that it's fixed. */
        .stripe_lines     = 0,
    },
};

const board_desc_t *board_get(void) { return &desc; }

size_t board_fb_size(void) {
    uint16_t lines = desc.caps.stripe_lines ? desc.caps.stripe_lines : DISP_H;
    return (size_t)DISP_W * lines / 8;   /* 1 bpp */
}
