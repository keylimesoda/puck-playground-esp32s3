#include "board.h"

#include <math.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch_cst9217.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "qmi8658.h"

static const char *TAG = "board";

// ------------------------------------------------------------------ Shared GPIO ISR
static bool gpio_isr_ready(void) {
    static bool ready = false;
    if (!ready) {
        const esp_err_t e = gpio_install_isr_service(0);
        ready = (e == ESP_OK || e == ESP_ERR_INVALID_STATE);
    }
    return ready;
}

// ------------------------------------------------------------------ Tearing Effect (TE)
static portMUX_TYPE s_te_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int64_t s_te_at = 0;
static volatile int s_te_period = 16667;
static volatile uint32_t s_te_n = 0;
static SemaphoreHandle_t s_te_sem = NULL;
static bool s_te_ok = false;

static void IRAM_ATTR te_isr(void *arg) {
    (void)arg;
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL_ISR(&s_te_mux);
    const int64_t gap = now - s_te_at;
    if (gap > 8000 && gap < 40000) {
        s_te_period = (s_te_period * 7 + (int)gap) / 8;
    }
    s_te_at = now;
    s_te_n++;
    portEXIT_CRITICAL_ISR(&s_te_mux);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_te_sem, &woken);
    if (woken) {
        portYIELD_FROM_ISR();
    }
}

bool board_te_ok(void) { return s_te_ok; }
int board_te_period_us(void) { return s_te_period; }

// ------------------------------------------------------------------ Display
typedef struct {
    int idx;
    int x;
    int y;
    int w;
    int h;
    bool te_sync;
} present_req_t;

static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_spi_done;

static uint16_t *s_fb[2];
static uint16_t *s_dma[2];
static volatile int s_write_idx = 0;
static SemaphoreHandle_t s_fb_free[2];
static QueueHandle_t s_present_q;
static volatile uint32_t s_last_present_us = 23000;

#define CHUNK_ROWS 16
#define CHUNK_BYTES (LCD_W * CHUNK_ROWS * 2)

static const co5300_lcd_init_cmd_t s_init_cmds[] = {
    {0xFE, (uint8_t[]){0x20}, 1, 0},
    {0x19, (uint8_t[]){0x10}, 1, 0},
    {0x1C, (uint8_t[]){0xA0}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0xC4, (uint8_t[]){0x80}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},
    {0x35, (uint8_t[]){0x00}, 1, 0},  // TE line on (PIN_LCD_TE)
    {0x53, (uint8_t[]){0x20}, 1, 0},
    {0x51, (uint8_t[]){0xE8}, 1, 0},
    {0x63, (uint8_t[]){0xFF}, 1, 0},
    {0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0},
    {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xD1}, 4, 600},
    {0x11, NULL, 0, 600},
    {0x29, NULL, 0, 0},
};

static bool on_spi_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *ed, void *ctx) {
    (void)io;
    (void)ed;
    (void)ctx;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_spi_done, &woken);
    return woken == pdTRUE;
}

static void wait_until_us(int64_t target_us) {
    int64_t wait = target_us - esp_timer_get_time();
    if (wait <= 0) return;
    if (wait >= 1500) {
        vTaskDelay((TickType_t)(wait / 1000));
    }
    while (esp_timer_get_time() < target_us) {
        // Sub-millisecond precision spin
    }
}

static void display_task(void *arg) {
    (void)arg;
    present_req_t req;
    uint32_t last_sync_te = 0;
    int64_t last_fallback_us = 0;

    for (;;) {
        if (xQueueReceive(s_present_q, &req, portMAX_DELAY) != pdTRUE) continue;

        if (req.w <= 0 || req.h <= 0) {
            xSemaphoreGive(s_fb_free[req.idx]);
            continue;
        }

        if (req.te_sync) {
            if (s_te_ok && s_te_sem) {
                // Pace to 1 dirty-rect push per TE cycle (locked 60.0 FPS)
                if (s_te_n == last_sync_te) {
                    xSemaphoreTake(s_te_sem, 0);
                    if (s_te_n == last_sync_te) {
                        xSemaphoreTake(s_te_sem, pdMS_TO_TICKS(25));
                    }
                }
                uint32_t frame_te;
                int64_t te;
                int64_t P;
                taskENTER_CRITICAL(&s_te_mux);
                frame_te = s_te_n;
                te = s_te_at;
                P = s_te_period;
                taskEXIT_CRITICAL(&s_te_mux);
                const int64_t now = esp_timer_get_time();

                // Estimate transfer time and beam-crossing window [t_enter, t_exit]
                const double bytes = (double)req.w * (double)req.h * 2.0;
                const int64_t fast_us = (int64_t)(bytes / (LCD_PCLK_HZ / 2.0) * 1e6);
                const int64_t slow_us = (int64_t)(bytes / 15e6 * 1e6) + 250;
                const int64_t ty0 = (int64_t)req.y * P / LCD_H;
                const int64_t ty1 = (int64_t)(req.y + req.h) * P / LCD_H;
                const int64_t margin = 600;
                const int64_t t_enter = te + ty0;
                const int64_t t_exit = te + ty1;

                // Forbidden start interval: push would intersect the active refresh beam
                const int64_t forbid_start = t_enter - slow_us - margin;
                const int64_t chase_start = te + (ty0 > ty1 - fast_us ? ty0 : ty1 - fast_us) + margin;
                const int64_t forbid_end = (req.h <= LCD_H / 2) ? (t_exit + margin) : chase_start;

                if (now >= forbid_start && now < forbid_end) {
                    int64_t wait_us = forbid_end - now;
                    if (wait_us > 0 && wait_us < P) {
                        wait_until_us(forbid_end);
                    }
                }
                last_sync_te = frame_te;
            } else {
                // Fallback 60 Hz pacer when TE line is absent
                const int64_t now = esp_timer_get_time();
                const int64_t target = last_fallback_us + 16667;
                if (now < target) {
                    const int64_t wait_ms = (target - now) / 1000;
                    if (wait_ms > 0) vTaskDelay((TickType_t)wait_ms);
                }
                last_fallback_us = esp_timer_get_time();
            }
        }

        const int64_t t0 = esp_timer_get_time();
        const uint16_t *src = s_fb[req.idx];
        int max_rows = (CHUNK_BYTES / (req.w * 2)) & ~1;
        if (max_rows < 2) max_rows = 2;

        int k = 0, pending = 0;
        const bool full_width = (req.x == 0 && req.w == LCD_W);

        for (int ry = 0; ry < req.h; ry += max_rows, k ^= 1) {
            int rows = (req.h - ry < max_rows) ? (req.h - ry) : max_rows;
            if (rows & 1) rows &= ~1;
            if (rows <= 0) break;

            if (pending == 2) {
                xSemaphoreTake(s_spi_done, portMAX_DELAY);
                pending--;
            }

            if (full_width) {
                memcpy(s_dma[k], src + (size_t)(req.y + ry) * LCD_W, (size_t)rows * LCD_W * 2);
            } else {
                uint16_t *dst = s_dma[k];
                const uint16_t *row_src = src + (size_t)(req.y + ry) * LCD_W + req.x;
                const size_t row_bytes = (size_t)req.w * 2;
                for (int r = 0; r < rows; r++) {
                    memcpy(dst, row_src, row_bytes);
                    dst += req.w;
                    row_src += LCD_W;
                }
            }

            esp_lcd_panel_draw_bitmap(s_panel, req.x, req.y + ry, req.x + req.w, req.y + ry + rows, s_dma[k]);
            pending++;
        }

        while (pending-- > 0) {
            xSemaphoreTake(s_spi_done, portMAX_DELAY);
        }
        s_last_present_us = (uint32_t)(esp_timer_get_time() - t0);
        xSemaphoreGive(s_fb_free[req.idx]);
    }
}

void board_display_brightness(uint8_t level) {
    esp_lcd_panel_io_tx_param(s_io, (int)((0x02u << 24) | (0x51u << 8)), &level, 1);
}

uint16_t *board_fb_acquire(void) {
    xSemaphoreTake(s_fb_free[s_write_idx], portMAX_DELAY);
    return s_fb[s_write_idx];
}

void board_fb_present(void) {
    present_req_t req = {
        .idx = s_write_idx,
        .x = 0,
        .y = 0,
        .w = LCD_W,
        .h = LCD_H,
        .te_sync = false,
    };
    s_write_idx ^= 1;
    xQueueSend(s_present_q, &req, portMAX_DELAY);
}

void board_fb_present_rect(int x, int y, int w, int h) {
    int x0 = x & ~1;
    int y0 = y & ~1;
    int x1 = (x + w + 1) & ~1;
    int y1 = (y + h + 1) & ~1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > LCD_W) x1 = LCD_W;
    if (y1 > LCD_H) y1 = LCD_H;
    int rw = x1 - x0;
    int rh = y1 - y0;
    if (rw < 0) rw = 0;
    if (rh < 0) rh = 0;

    present_req_t req = {
        .idx = s_write_idx,
        .x = x0,
        .y = y0,
        .w = rw,
        .h = rh,
        .te_sync = true,
    };
    s_write_idx ^= 1;
    xQueueSend(s_present_q, &req, portMAX_DELAY);
}

uint32_t board_get_present_us(void) { return s_last_present_us; }

// ------------------------------------------------------------------ Touch (CST9217 2-Finger Multi-Touch)
static esp_lcd_touch_handle_t s_touch;
static volatile bool s_touch_irq = true;
static bool s_touch_down = false;
static int64_t s_touch_last_poll = 0;
static int64_t s_touch_valid_us = 0;
static int s_last_tc = 0;
static int s_last_tx[2] = {0, 0};
static int s_last_ty[2] = {0, 0};

static void IRAM_ATTR touch_isr(void *arg) {
    (void)arg;
    s_touch_irq = true;
}

// CST9217 hardware supports up to 2 simultaneous touch points (15-byte packet at 0xD000).
// The managed Waveshare driver caps CST9217_MAX_TOUCH_POINTS to 1, so we override read_data
// here to decode both simultaneous fingers cleanly without mutating managed_components.
static esp_err_t cst9217_read_data_2pt(esp_lcd_touch_handle_t tp) {
    uint8_t data[15] = {0};
    uint8_t reg_lo = 0x00;
    esp_err_t ret = ESP_FAIL;

    for (int retry = 0; retry < 3; retry++) {
        ret = esp_lcd_panel_io_tx_param(tp->io, 0xD0, &reg_lo, 1);
        if (ret != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
        ret = esp_lcd_panel_io_rx_param(tp->io, -1, data, sizeof(data));
        if (ret == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    if (ret != ESP_OK) {
        return ESP_FAIL;
    }

    if (data[6] != 0xAB) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint8_t raw_pts = data[5] & 0x7F;
    if (raw_pts > 2) raw_pts = 2;

    portENTER_CRITICAL(&tp->data.lock);
    tp->data.points = 0;
    for (int i = 0; i < raw_pts; i++) {
        const uint8_t *p = &data[i * 5 + (i ? 2 : 0)];
        uint8_t status = p[0] & 0x0F;
        if (status == 0x06) {
            uint8_t dst = tp->data.points;
            tp->data.coords[dst].x = (uint16_t)(((uint16_t)p[1] << 4) | (p[3] >> 4));
            tp->data.coords[dst].y = (uint16_t)(((uint16_t)p[2] << 4) | (p[3] & 0x0F));
            tp->data.points++;
        }
    }
    portEXIT_CRITICAL(&tp->data.lock);
    return ESP_OK;
}

// ------------------------------------------------------------------ IMU & Flat Calibration
static qmi8658_dev_t s_imu;
static bool s_imu_ok = false;
static float s_bias_x = 0.0f;
static float s_bias_y = 0.0f;
static float s_filt_ax = 0.0f;
static float s_filt_ay = 0.0f;
static bool s_filt_init = false;

static float clampf_sym(float v, float lim) {
    if (v > lim) return lim;
    if (v < -lim) return -lim;
    return v;
}

static void imu_load_calibration(void) {
    nvs_handle_t h;
    if (nvs_open("pg", NVS_READONLY, &h) != ESP_OK) return;
    float bx = 0.0f, by = 0.0f;
    size_t sz_x = sizeof(bx), sz_y = sizeof(by);
    if (nvs_get_blob(h, "bx", &bx, &sz_x) == ESP_OK && sz_x == sizeof(bx) &&
        nvs_get_blob(h, "by", &by, &sz_y) == ESP_OK && sz_y == sizeof(by)) {
        if (!isnan(bx) && !isnan(by)) {
            s_bias_x = clampf_sym(bx, 0.65f);
            s_bias_y = clampf_sym(by, 0.65f);
            ESP_LOGI(TAG, "Loaded IMU flat calibration: bx=%+.3fg by=%+.3fg", s_bias_x, s_bias_y);
        }
    }
    nvs_close(h);
}

static void imu_save_calibration(void) {
    nvs_handle_t h;
    if (nvs_open("pg", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "bx", &s_bias_x, sizeof(s_bias_x));
    nvs_set_blob(h, "by", &s_bias_y, sizeof(s_bias_y));
    nvs_commit(h);
    nvs_close(h);
}

void board_imu_calibrate_flat(void) {
    if (!s_imu_ok) return;
    if (!s_filt_init) {
        uint8_t b[6];
        if (qmi8658_read_register(&s_imu, QMI8658_AX_L, b, sizeof(b)) == ESP_OK) {
            const float ka = 1.f / (float)s_imu.accel_lsb_div;
            float rx = (float)(int16_t)((b[1] << 8) | b[0]) * ka;
            float ry = (float)(int16_t)((b[3] << 8) | b[2]) * ka;
            s_filt_ax = ry;
            s_filt_ay = rx;
            s_filt_init = true;
        }
    }
    if (!s_filt_init) return;
    s_bias_x = clampf_sym(s_filt_ax, 0.65f);
    s_bias_y = clampf_sym(s_filt_ay, 0.65f);
    imu_save_calibration();
    ESP_LOGI(TAG, "IMU flat calibrated: bx=%+.3fg by=%+.3fg", s_bias_x, s_bias_y);
}

void board_imu_reset_calibration(void) {
    s_bias_x = 0.0f;
    s_bias_y = 0.0f;
    imu_save_calibration();
    ESP_LOGI(TAG, "IMU flat calibration reset");
}

// ------------------------------------------------------------------ PMIC
static i2c_master_dev_handle_t s_pmu;

static int pmu_read(uint8_t reg) {
    uint8_t v = 0;
    if (!s_pmu || i2c_master_transmit_receive(s_pmu, &reg, 1, &v, 1, 20) != ESP_OK) return -1;
    return v;
}

static void pmu_write(uint8_t reg, uint8_t v) {
    uint8_t b[2] = {reg, v};
    if (s_pmu) i2c_master_transmit(s_pmu, b, 2, 20);
}

static void pmu_update(uint8_t reg, uint8_t keep, uint8_t set) {
    int v = pmu_read(reg);
    if (v >= 0) pmu_write(reg, (uint8_t)((v & keep) | set));
}

bool board_pwr_short_pressed(void) {
    if (!s_pmu) return false;
    int st = pmu_read(0x49); // AXP_INTSTS2
    if (st < 0 || !(st & 0x08)) return false;
    pmu_write(0x49, 0x08);
    return true;
}

bool board_battery_read(float *percent, bool *usb_in) {
    int s1 = pmu_read(0x00), s2 = pmu_read(0x01);
    if (s1 < 0 || s2 < 0) {
        *percent = -1.f;
        *usb_in = true;
        return false;
    }
    *usb_in = (s1 & 0x20) && !(s2 & 0x08);
    if (!(s1 & 0x08)) {
        *percent = -1.f;
        return false;
    }
    int p = pmu_read(0xA4);
    *percent = (p < 0) ? -1.f : (float)(p > 100 ? 100 : p);
    return p >= 0;
}

bool board_boot_pressed(void) { return gpio_get_level(PIN_BOOT_BTN) == 0; }

// ------------------------------------------------------------------ Sensors poll
void board_poll_input(board_input_t *out) {
    out->touching = false;
    out->touch_count = 0;
    if (s_touch) {
        int64_t now = esp_timer_get_time();
        if (s_touch_irq || s_touch_down || (now - s_touch_last_poll) > 60000) {
            s_touch_irq = false;
            s_touch_last_poll = now;
            esp_err_t rd = esp_lcd_touch_read_data(s_touch);
            if (rd == ESP_OK) {
                esp_lcd_touch_point_data_t pts[2];
                uint8_t n = 0;
                if (esp_lcd_touch_get_data(s_touch, pts, &n, 2) == ESP_OK && n > 0) {
                    if (n > 2) n = 2;
                    s_last_tc = (int)n;
                    for (int i = 0; i < s_last_tc; i++) {
                        s_last_tx[i] = pts[i].x;
                        s_last_ty[i] = pts[i].y;
                    }
                    s_touch_down = true;
                    s_touch_valid_us = now;
                } else {
                    s_last_tc = 0;
                    s_touch_down = false;
                }
            } else if (s_touch_down && (now - s_touch_valid_us) > 90000) {
                s_last_tc = 0;
                s_touch_down = false;
            }
        }
        if (s_touch_down && s_last_tc > 0) {
            out->touching = true;
            out->touch_count = s_last_tc;
            out->x = s_last_tx[0];
            out->y = s_last_ty[0];
            for (int i = 0; i < s_last_tc; i++) {
                out->tx[i] = s_last_tx[i];
                out->ty[i] = s_last_ty[i];
            }
        }
    }

    out->imu_ok = false;
    if (s_imu_ok) {
        uint8_t b[12];
        if (qmi8658_read_register(&s_imu, QMI8658_AX_L, b, sizeof(b)) == ESP_OK) {
            const float ka = 1.f / (float)s_imu.accel_lsb_div;
            const float kg = 1.f / (float)s_imu.gyro_lsb_div;
            float rx = (float)(int16_t)((b[1] << 8) | b[0]) * ka;
            float ry = (float)(int16_t)((b[3] << 8) | b[2]) * ka;
            float rz = (float)(int16_t)((b[5] << 8) | b[4]) * ka;
            float grx = (float)(int16_t)((b[7] << 8) | b[6]) * kg;
            float gry = (float)(int16_t)((b[9] << 8) | b[8]) * kg;
            float grz = (float)(int16_t)((b[11] << 8) | b[10]) * kg;

            // Verified on 1.75C (Waveshare 04_Immersive_block):
            // Screen +X (right) = +accelY, Screen +Y (down) = +accelX
            if (!s_filt_init) {
                s_filt_ax = ry;
                s_filt_ay = rx;
                s_filt_init = true;
            } else {
                s_filt_ax = s_filt_ax * 0.80f + ry * 0.20f;
                s_filt_ay = s_filt_ay * 0.80f + rx * 0.20f;
            }

            out->ax = ry - s_bias_x;
            out->ay = rx - s_bias_y;
            out->az = rz;
            out->gx = gry;
            out->gy = grx;
            out->gz = grz;
            float mag = sqrtf(rx * rx + ry * ry + rz * rz);
            out->shake = fabsf(mag - 1.0f);
            out->imu_ok = true;
        }
    }
}

// ------------------------------------------------------------------ OTA Switcher
static const esp_partition_subtype_t kOtaSlots[] = {
    ESP_PARTITION_SUBTYPE_APP_OTA_0,
    ESP_PARTITION_SUBTYPE_APP_OTA_1,
    ESP_PARTITION_SUBTYPE_APP_OTA_2,
    ESP_PARTITION_SUBTYPE_APP_OTA_3,
    ESP_PARTITION_SUBTYPE_APP_OTA_4,
};
#define NUM_OTA_SLOTS ((int)(sizeof(kOtaSlots) / sizeof(kOtaSlots[0])))

static const esp_partition_t *find_valid_slot(int ota_idx) {
    if (ota_idx < 0 || ota_idx >= NUM_OTA_SLOTS) return NULL;
    const esp_partition_t *cand =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, kOtaSlots[ota_idx], NULL);
    if (!cand) return NULL;
    uint8_t magic = 0;
    if (esp_partition_read(cand, 0, &magic, 1) != ESP_OK || magic != 0xE9) {
        return NULL;
    }
    return cand;
}

bool board_slot_is_valid(int ota_idx) {
    return find_valid_slot(ota_idx) != NULL;
}

bool board_switch_to_slot(int ota_idx) {
    const esp_partition_t *cand = find_valid_slot(ota_idx);
    if (!cand) {
        ESP_LOGW(TAG, "OTA slot %d is empty or invalid", ota_idx);
        return false;
    }
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running && cand->address == running->address) {
        ESP_LOGI(TAG, "Already running OTA slot %d (%s)", ota_idx, cand->label);
        return false;
    }
    ESP_LOGI(TAG, "Switching boot slot: %s -> %s", running ? running->label : "?", cand->label);
    if (esp_ota_set_boot_partition(cand) == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(60));
        esp_restart();
        return true;
    }
    return false;
}

bool board_switch_next_app(void) {
    const esp_partition_t *running = esp_ota_get_running_partition();
    int start = 0;
    if (running) {
        for (int i = 0; i < NUM_OTA_SLOTS; i++) {
            if (running->subtype == kOtaSlots[i]) {
                start = i;
                break;
            }
        }
    }
    for (int step = 1; step < NUM_OTA_SLOTS; step++) {
        int next_idx = (start + step) % NUM_OTA_SLOTS;
        if (find_valid_slot(next_idx) != NULL) {
            return board_switch_to_slot(next_idx);
        }
    }
    ESP_LOGW(TAG, "No other populated OTA slot found");
    return false;
}

// ------------------------------------------------------------------ Init
esp_err_t board_init(i2c_master_bus_handle_t *out_bus) {
    // I2C0 shared bus
    i2c_master_bus_handle_t bus = NULL;
    const i2c_master_bus_config_t i2c_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_cfg, &bus), TAG, "i2c");
    if (out_bus) *out_bus = bus;

    // BOOT button
    const gpio_config_t btn_cfg = {
        .pin_bit_mask = 1ULL << PIN_BOOT_BTN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&btn_cfg);

    // Display QSPI + CO5300
    s_spi_done = xSemaphoreCreateCounting(8, 0);
    const spi_bus_config_t spi_cfg = CO5300_PANEL_BUS_QSPI_CONFIG(
        PIN_LCD_PCLK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3, CHUNK_BYTES);
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &spi_cfg, SPI_DMA_CH_AUTO), TAG, "spi");

    esp_lcd_panel_io_spi_config_t io_cfg = CO5300_PANEL_IO_QSPI_CONFIG(PIN_LCD_CS, on_spi_done, NULL);
    io_cfg.pclk_hz = LCD_PCLK_HZ;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &s_io), TAG, "io");

    co5300_vendor_config_t vendor = {
        .init_cmds = s_init_cmds,
        .init_cmds_size = sizeof(s_init_cmds) / sizeof(s_init_cmds[0]),
        .flags = {.use_qspi_interface = 1},
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_co5300(s_io, &panel_cfg, &s_panel), TAG, "co5300");
    esp_lcd_panel_set_gap(s_panel, LCD_X_GAP, 0);
    esp_lcd_panel_reset(s_panel);
    esp_lcd_panel_init(s_panel);
    esp_lcd_panel_disp_on_off(s_panel, true);

    // CO5300 Tearing-Effect (TE) rising-edge sync on PIN_LCD_TE (GPIO13)
    s_te_sem = xSemaphoreCreateBinary();
    if (s_te_sem) {
        const gpio_config_t te_cfg = {
            .pin_bit_mask = 1ULL << PIN_LCD_TE,
            .mode = GPIO_MODE_INPUT,
            .intr_type = GPIO_INTR_POSEDGE,
        };
        if (gpio_config(&te_cfg) == ESP_OK && gpio_isr_ready() &&
            gpio_isr_handler_add(PIN_LCD_TE, te_isr, NULL) == ESP_OK) {
            const uint32_t n0 = s_te_n;
            vTaskDelay(pdMS_TO_TICKS(60));
            s_te_ok = (s_te_n - n0) >= 2;
            ESP_LOGI(TAG, "CO5300 TE on GPIO%d: %s (%d us)",
                     PIN_LCD_TE, s_te_ok ? "active" : "no pulse", s_te_period);
        }
    }

    // Framebuffers in PSRAM + DMA chunk buffers in internal SRAM
    for (int i = 0; i < 2; i++) {
        s_fb[i] = heap_caps_calloc(LCD_W * LCD_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        s_dma[i] = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        s_fb_free[i] = xSemaphoreCreateBinary();
        xSemaphoreGive(s_fb_free[i]);
        if (!s_fb[i] || !s_dma[i]) return ESP_ERR_NO_MEM;
    }
    s_present_q = xQueueCreate(2, sizeof(present_req_t));
    xTaskCreatePinnedToCore(display_task, "disp", 4096, NULL, 6, NULL, 0);

    // Touch CST9217
    esp_lcd_panel_io_handle_t tp_io = NULL;
    esp_lcd_panel_io_i2c_config_t tp_io_cfg = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
    tp_io_cfg.scl_speed_hz = 400000;
    if (esp_lcd_new_panel_io_i2c(bus, &tp_io_cfg, &tp_io) == ESP_OK) {
        const esp_lcd_touch_config_t tp_cfg = {
            .x_max = LCD_W,
            .y_max = LCD_H,
            .rst_gpio_num = PIN_TP_RST,
            .int_gpio_num = PIN_TP_INT,
            .levels = {.reset = 0, .interrupt = 0},
            .flags = {.swap_xy = 0, .mirror_x = 1, .mirror_y = 1},
        };
        if (esp_lcd_touch_new_i2c_cst9217(tp_io, &tp_cfg, &s_touch) == ESP_OK) {
            s_touch->read_data = cst9217_read_data_2pt;
            if (gpio_isr_ready()) {
                gpio_set_intr_type(PIN_TP_INT, GPIO_INTR_NEGEDGE);
                gpio_isr_handler_add(PIN_TP_INT, touch_isr, NULL);
                gpio_intr_enable(PIN_TP_INT);
            }
            ESP_LOGI(TAG, "CST9217 2-finger touch ready");
        }
    }

    // IMU QMI8658 + persistent flat calibration
    if (qmi8658_init(&s_imu, bus, QMI8658_ADDRESS_HIGH) == ESP_OK) {
        qmi8658_set_accel_range(&s_imu, QMI8658_ACCEL_RANGE_4G);
        qmi8658_set_accel_odr(&s_imu, QMI8658_ACCEL_ODR_250HZ);
        qmi8658_set_gyro_range(&s_imu, QMI8658_GYRO_RANGE_1024DPS);
        qmi8658_set_gyro_odr(&s_imu, QMI8658_GYRO_ODR_250HZ);
        qmi8658_enable_sensors(&s_imu, QMI8658_ENABLE_ACCEL | QMI8658_ENABLE_GYRO);
        s_imu_ok = true;
        imu_load_calibration();
        ESP_LOGI(TAG, "QMI8658 IMU ready");
    }

    // PMIC AXP2101
    if (i2c_master_probe(bus, 0x34, 50) == ESP_OK) {
        const i2c_device_config_t dev = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = 0x34,
            .scl_speed_hz = 400000,
        };
        if (i2c_master_bus_add_device(bus, &dev, &s_pmu) == ESP_OK) {
            pmu_update(0x50, 0xF0, 0x10);
            pmu_update(0x30, (uint8_t)~0x02, 0x0D);
            pmu_update(0x68, 0xFF, 0x01);
            pmu_update(0x41, (uint8_t)~0x08, 0x08); // short press PWR IRQ
            pmu_write(0x49, 0xFF);
            float pct = -1;
            bool usb = true;
            board_battery_read(&pct, &usb);
            ESP_LOGI(TAG, "AXP2101 ready: bat %.0f%% USB %s", pct, usb ? "in" : "out");
        }
    }

    return ESP_OK;
}
