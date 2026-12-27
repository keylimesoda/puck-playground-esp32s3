#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

// Waveshare ESP32-S3-Touch-AMOLED-1.75C verified pinout
#define LCD_W 466
#define LCD_H 466
#define LCD_CX 233
#define LCD_CY 233
#define LCD_R  232

#define PIN_LCD_CS   12
#define PIN_LCD_PCLK 38
#define PIN_LCD_D0    4
#define PIN_LCD_D1    5
#define PIN_LCD_D2    6
#define PIN_LCD_D3    7
#define PIN_LCD_RST   1
#define PIN_LCD_TE   13
#define LCD_X_GAP     6
#define LCD_PCLK_HZ  (40 * 1000 * 1000)

#define PIN_I2C_SCL  14
#define PIN_I2C_SDA  15
#define PIN_TP_RST    2
#define PIN_TP_INT   11
#define PIN_BOOT_BTN  0

#define PIN_I2S_MCLK 16
#define PIN_I2S_BCLK  9
#define PIN_I2S_WS   45
#define PIN_I2S_DIN  10
#define PIN_I2S_DOUT  8
#define PIN_SPK_PA   46

typedef struct {
    bool touching;
    int x, y;
    int touch_count;
    int tx[2], ty[2];
    bool imu_ok;
    // Gravity / acceleration in screen coordinates (+x right, +y down, +z out) in g (bias-subtracted)
    float ax, ay, az;
    // Gyroscope in deg/s
    float gx, gy, gz;
    // Shake magnitude (linear accel above 1g)
    float shake;
} board_input_t;

esp_err_t board_init(i2c_master_bus_handle_t *out_bus);
void board_display_brightness(uint8_t level);

// Double-buffered framebuffer API (RGB565 big-endian / swapped)
uint16_t *board_fb_acquire(void);
void board_fb_present(void);
void board_fb_present_rect(int x, int y, int w, int h);
uint32_t board_get_present_us(void);

// Tearing-Effect (TE) sync status
bool board_te_ok(void);
int board_te_period_us(void);

// Sensor, IMU flat calibration & button reads
void board_poll_input(board_input_t *out);
void board_imu_calibrate_flat(void);
void board_imu_reset_calibration(void);
bool board_boot_pressed(void);
bool board_pwr_short_pressed(void);
bool board_battery_read(float *percent, bool *usb_in);

// Multi-slot OTA app switcher (0=Hex, 1=Playground, 2=Gemini Live, ...)
bool board_slot_is_valid(int ota_idx);
bool board_switch_to_slot(int ota_idx);
bool board_switch_next_app(void);
