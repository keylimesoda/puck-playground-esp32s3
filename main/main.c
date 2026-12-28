#include <stdio.h>
#include <string.h>
#include "apps.h"
#include "audio.h"
#include "board.h"
#include "gfx.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

static const char *TAG = "playground";

static const playground_app_t *kApps[] = {
    &app_marbles,
    &app_liquid,
    &app_sand,
    &app_labyrinth,
    &app_madness,
    &app_visualizer,
    &app_pinball,
};
#define NUM_APPS ((int)(sizeof(kApps) / sizeof(kApps[0])))

static int   s_cur = 0;
static float s_toast_t = 2.4f;
static char  s_toast_title[32] = "";
static char  s_toast_sub[48] = "";
static bool  s_toast_show_dots = true;

// Pending second click for crisp double-click flat-calibration SFX
static float s_dbl_click_t = 0.0f;

// Visual Radial App Launcher state
static bool s_launcher_open = false;
static bool s_slot_hex_ok = false;
static bool s_slot_gemini_ok = false;
static bool s_slot_muse_ok = false;
static bool s_slot_watch_ok = false;
static int  s_launcher_pressed = -1;

typedef enum {
    LACT_HEX = 0,
    LACT_GEMINI,
    LACT_MUSE,
    LACT_WATCH,
    LACT_MODE_0,
    LACT_MODE_1,
    LACT_MODE_2,
    LACT_MODE_3,
    LACT_MODE_4,
    LACT_MODE_5,
    LACT_MODE_6,
    LACT_CALIB,
    LACT_COUNT,
} launcher_act_t;

typedef struct {
    int x, y, w, h, r;
    const char *label;
    const char *sub;
    uint8_t ar, ag, ab;
} pill_t;

static const pill_t kPills[LACT_COUNT] = {
    // Top row: OTA firmware slots (ota_0=HEX, ota_2=GEMINI, ota_3=MUSE, ota_4=WATCH)
    [LACT_HEX]    = { 76,  52,  74, 44, 15, "HEX",         "PET",            64, 210, 255},
    [LACT_GEMINI] = {156,  52,  74, 44, 15, "GEM",         "LIVE AI",       176, 118, 255},
    [LACT_MUSE]   = {236,  52,  74, 44, 15, "MUSE",        "AGENT",         255, 112,  52},
    [LACT_WATCH]  = {316,  52,  74, 44, 15, "WATCH",       "MOVADO",        232, 192,  84},
    // Middle grid: 7 Playground modes (3x2 + centered hero pill for Pinball)
    [LACT_MODE_0] = { 58, 110, 170, 46, 16, "MARBLES",     NULL,            255,  90, 118},
    [LACT_MODE_1] = {238, 110, 170, 46, 16, "LIQUID",      NULL,             56, 204, 255},
    [LACT_MODE_2] = { 46, 164, 182, 46, 16, "SAND",        NULL,            255, 186,  64},
    [LACT_MODE_3] = {238, 164, 182, 46, 16, "WOODEN MAZE", NULL,            222, 168,  98},
    [LACT_MODE_4] = { 46, 218, 182, 46, 16, "MADNESS",     NULL,            240, 108, 232},
    [LACT_MODE_5] = {238, 218, 182, 46, 16, "MUSIC VIS",   NULL,             68, 238, 162},
    [LACT_MODE_6] = { 98, 272, 270, 46, 18, "PINBALL",     NULL,            255, 194,  72},
    // Bottom pill: Flat calibration
    [LACT_CALIB]  = {123, 338, 220, 46, 22, "ZERO LEVEL",  "CALIBRATE FLAT", 90, 232, 188},
};

static void show_toast(const char *title, const char *sub, float dur, bool dots) {
    snprintf(s_toast_title, sizeof(s_toast_title), "%s", title);
    snprintf(s_toast_sub, sizeof(s_toast_sub), "%s", sub);
    s_toast_t = dur;
    s_toast_show_dots = dots;
}

static void trigger_flat_calibration(void) {
    board_imu_calibrate_flat();
    audio_play_sfx(SFX_CLICK, 1.32f, 0.65f);
    s_dbl_click_t = 0.085f;
    show_toast("LEVEL ZEROED", "FLAT CALIBRATION SAVED", 1.8f, false);
}

static void switch_mode(int idx) {
    s_cur = (idx + NUM_APPS) % NUM_APPS;
    audio_set_music(0, false);
    audio_set_sfx_enabled(!kApps[s_cur]->mute_sfx);
    kApps[s_cur]->enter();
    show_toast(kApps[s_cur]->name, kApps[s_cur]->subtitle, 2.1f, true);
    if (!kApps[s_cur]->mute_sfx) {
        audio_play_sfx(SFX_CLICK, 1.0f, 0.55f);
    }
    ESP_LOGI(TAG, "Mode -> %s", kApps[s_cur]->name);
}

static void show_switching_splash(const char *msg) {
    uint16_t *fb = board_fb_acquire();
    gfx_clear(fb, 0);
    gfx_draw_ring(fb, LCD_CX, LCD_CY, 224, 228, gfx_rgb(40, 110, 165));
    gfx_text_centered(fb, LCD_CX, LCD_CY - 10, msg, 2, gfx_rgb(90, 225, 255));
    board_fb_present();
    vTaskDelay(pdMS_TO_TICKS(120));
}

static void open_launcher(void) {
    s_slot_hex_ok = board_slot_is_valid(0);
    s_slot_gemini_ok = board_slot_is_valid(2);
    s_slot_muse_ok = board_slot_is_valid(3);
    s_slot_watch_ok = board_slot_is_valid(4);
    s_launcher_open = true;
    s_launcher_pressed = -1;
    s_toast_t = 0.0f;
    audio_play_sfx(SFX_CLICK, 1.15f, 0.50f);
}

static int launcher_hit_test(int x, int y) {
    for (int i = 0; i < LACT_COUNT; i++) {
        const pill_t *p = &kPills[i];
        if (x >= p->x && x < p->x + p->w && y >= p->y && y < p->y + p->h) {
            return i;
        }
    }
    return -1;
}

static void draw_pill(uint16_t *fb, const pill_t *p, const char *sub_override,
                      bool active, bool pressed, bool dimmed) {
    uint16_t border_c, fill_c, text_c, sub_c;
    if (dimmed) {
        border_c = gfx_rgb(38, 42, 52);
        fill_c   = gfx_rgb(14, 16, 22);
        text_c   = gfx_rgb(86, 92, 108);
        sub_c    = gfx_rgb(68, 72, 86);
    } else if (pressed) {
        border_c = gfx_rgb(p->ar, p->ag, p->ab);
        fill_c   = gfx_rgb((uint8_t)(p->ar / 2), (uint8_t)(p->ag / 2), (uint8_t)(p->ab / 2));
        text_c   = gfx_rgb(255, 255, 255);
        sub_c    = gfx_rgb(235, 244, 255);
    } else if (active) {
        border_c = gfx_rgb(p->ar, p->ag, p->ab);
        fill_c   = gfx_rgb((uint8_t)(p->ar / 4 + 12), (uint8_t)(p->ag / 4 + 12), (uint8_t)(p->ab / 4 + 14));
        text_c   = gfx_rgb(255, 255, 255);
        sub_c    = gfx_rgb(p->ar, p->ag, p->ab);
    } else {
        border_c = gfx_rgb((uint8_t)(p->ar / 3 + 22), (uint8_t)(p->ag / 3 + 22), (uint8_t)(p->ab / 3 + 26));
        fill_c   = gfx_rgb(16, 20, 28);
        text_c   = gfx_rgb(236, 242, 252);
        sub_c    = gfx_rgb((uint8_t)(p->ar * 3 / 4 + 30), (uint8_t)(p->ag * 3 / 4 + 30), (uint8_t)(p->ab * 3 / 4 + 30));
    }

    gfx_fill_round_rect(fb, p->x, p->y, p->w, p->h, p->r, border_c);
    gfx_fill_round_rect(fb, p->x + 2, p->y + 2, p->w - 4, p->h - 4, p->r - 2, fill_c);

    const char *sub = sub_override ? sub_override : p->sub;
    const int cx = p->x + p->w / 2;
    if (sub) {
        gfx_text_centered(fb, cx, p->y + 9, p->label, 2, text_c);
        gfx_text_centered(fb, cx, p->y + 29, sub, 1, sub_c);
    } else {
        gfx_text_centered(fb, cx, p->y + (p->h - 14) / 2, p->label, 2, text_c);
        if (active) {
            gfx_fill_circle(fb, p->x + 14, p->y + p->h / 2, 4, gfx_rgb(p->ar, p->ag, p->ab));
        }
    }
}

static void draw_launcher(uint16_t *fb) {
    gfx_clear(fb, 0);
    gfx_draw_ring(fb, LCD_CX, LCD_CY, 227, 230, gfx_rgb(32, 40, 56));
    gfx_text_centered(fb, LCD_CX, 22, "LAUNCHER", 2, gfx_rgb(185, 205, 235));

    // Top row: HEX (ota_0), GEMINI (ota_2), MUSE (ota_3), WATCH (ota_4)
    draw_pill(fb, &kPills[LACT_HEX],
              s_slot_hex_ok ? "PET" : "EMPTY",
              false, s_launcher_pressed == LACT_HEX, !s_slot_hex_ok);
    draw_pill(fb, &kPills[LACT_GEMINI],
              s_slot_gemini_ok ? "LIVE AI" : "EMPTY",
              false, s_launcher_pressed == LACT_GEMINI, !s_slot_gemini_ok);
    draw_pill(fb, &kPills[LACT_MUSE],
              s_slot_muse_ok ? "AGENT" : "EMPTY",
              false, s_launcher_pressed == LACT_MUSE, !s_slot_muse_ok);
    draw_pill(fb, &kPills[LACT_WATCH],
              s_slot_watch_ok ? "MOVADO" : "EMPTY",
              false, s_launcher_pressed == LACT_WATCH, !s_slot_watch_ok);

    // Subtle divider between OTA slots and Playground modes
    gfx_fill_rect(fb, 96, 102, 274, 1, gfx_rgb(34, 42, 58));

    // Middle grid: 7 Playground modes
    for (int i = 0; i < NUM_APPS; i++) {
        int idx = LACT_MODE_0 + i;
        draw_pill(fb, &kPills[idx], NULL, (i == s_cur), s_launcher_pressed == idx, false);
    }

    // Subtle divider above Zero Level
    gfx_fill_rect(fb, 104, 328, 258, 1, gfx_rgb(34, 42, 58));

    // Bottom pill: Zero Level flat calibration
    draw_pill(fb, &kPills[LACT_CALIB], NULL, false, s_launcher_pressed == LACT_CALIB, false);

    gfx_text_centered(fb, LCD_CX, 402, "TAP OUTSIDE TO CLOSE", 1, gfx_rgb(86, 100, 122));
}

static void draw_toast(uint16_t *fb) {
    if (s_toast_t <= 0.0f) return;
    int w = 276, h = 52;
    int x = LCD_CX - w / 2, y = LCD_H - 96;
    gfx_fill_round_rect(fb, x - 1, y - 1, w + 2, h + 2, 23, gfx_rgb(48, 66, 94));
    gfx_fill_round_rect(fb, x, y, w, h, 22, gfx_rgb(14, 20, 32));
    gfx_text_centered(fb, LCD_CX, y + 10, s_toast_title, 2, gfx_rgb(245, 250, 255));
    gfx_text_centered(fb, LCD_CX, y + 32, s_toast_sub, 1, gfx_rgb(135, 180, 225));
    if (s_toast_show_dots) {
        int dot_span = (NUM_APPS - 1) * 14;
        for (int i = 0; i < NUM_APPS; i++) {
            int dx = LCD_CX - dot_span / 2 + i * 14;
            gfx_fill_circle(fb, dx, y + h + 10, (i == s_cur) ? 4 : 2,
                            (i == s_cur) ? gfx_rgb(90, 220, 255) : gfx_rgb(55, 68, 90));
        }
    }
}

static void playground_task(void *arg) {
    (void)arg;
    for (int i = 0; i < NUM_APPS; i++) {
        kApps[i]->init();
    }
    switch_mode(0);

    bool prev_boot = false;
    bool boot_armed = false;
    bool boot_long_fired = false;
    int64_t boot_down_at = 0;

    int64_t last_pwr_at = 0;
    int64_t pwr_poll_us = 0;

    bool prev_touch = false;
    bool touch_moved = false;
    bool touch_long_fired = false;
    bool ignore_touch_until_up = false;
    int64_t touch_down_at = 0;
    int touch_start_x = 0, touch_start_y = 0;
    int last_tx = 0, last_ty = 0;
    int64_t last_tap_at = 0;
    bool pending_single = false;

    int64_t prev_us = esp_timer_get_time();
    int64_t stat_us = prev_us;
    int frames = 0;

    board_input_t in = {0};
    audio_analysis_t aud = {0};

    for (;;) {
        int64_t now = esp_timer_get_time();
        float dt = (float)(now - prev_us) * 1e-6f;
        prev_us = now;
        if (dt < 0.001f) dt = 0.001f;
        if (dt > 0.06f) dt = 0.06f;

        if (s_dbl_click_t > 0.0f) {
            s_dbl_click_t -= dt;
            if (s_dbl_click_t <= 0.0f) {
                audio_play_sfx(SFX_CLICK, 1.65f, 0.70f);
            }
        }

        board_poll_input(&in);
        audio_get_analysis(&aud);

        // --- BOOT button: short press cycles mode (or closes launcher); hold ~0.8s opens/toggles launcher
        bool boot = board_boot_pressed();
        if (!boot) boot_armed = true;
        if (boot_armed) {
            if (boot && !prev_boot) {
                boot_down_at = now;
                boot_long_fired = false;
            } else if (boot && prev_boot && !boot_long_fired && (now - boot_down_at) >= 780000) {
                boot_long_fired = true;
                if (s_launcher_open) {
                    s_launcher_open = false;
                    audio_play_sfx(SFX_CLICK, 0.90f, 0.45f);
                } else {
                    open_launcher();
                }
            } else if (!boot && prev_boot) {
                if (!boot_long_fired && (now - boot_down_at) < 750000) {
                    if (s_launcher_open) {
                        s_launcher_open = false;
                        audio_play_sfx(SFX_CLICK, 0.90f, 0.45f);
                    } else {
                        switch_mode(s_cur + 1);
                    }
                }
            }
            prev_boot = boot;
        }

        // --- PWR button: short press opens/toggles launcher; 2x PWR (<0.75s) or BOOT+PWR switches next OTA slot
        if (now - pwr_poll_us > 80000) {
            pwr_poll_us = now;
            if (board_pwr_short_pressed()) {
                if (boot || (last_pwr_at > 0 && (now - last_pwr_at) < 750000)) {
                    show_switching_splash("SWITCHING APP");
                    board_switch_next_app();
                } else {
                    last_pwr_at = now;
                    if (s_launcher_open) {
                        s_launcher_open = false;
                        audio_play_sfx(SFX_CLICK, 0.90f, 0.45f);
                    } else {
                        open_launcher();
                    }
                }
            }
        }

        // --- Launcher active: route all touch events exclusively to the Visual App Launcher
        if (s_launcher_open) {
            if (in.touching) {
                last_tx = in.x;
                last_ty = in.y;
                s_launcher_pressed = launcher_hit_test(in.x, in.y);
            } else if (prev_touch) {
                int hit = launcher_hit_test(last_tx, last_ty);
                s_launcher_pressed = -1;
                if (hit < 0) {
                    s_launcher_open = false;
                    audio_play_sfx(SFX_CLICK, 0.88f, 0.40f);
                } else if (hit == LACT_HEX) {
                    if (s_slot_hex_ok) {
                        show_switching_splash("LOADING HEX");
                        board_switch_to_slot(0);
                    } else {
                        audio_play_sfx(SFX_WALL, 0.7f, 0.45f);
                    }
                } else if (hit == LACT_GEMINI) {
                    if (s_slot_gemini_ok) {
                        show_switching_splash("LOADING GEMINI");
                        board_switch_to_slot(2);
                    } else {
                        audio_play_sfx(SFX_WALL, 0.7f, 0.45f);
                    }
                } else if (hit == LACT_MUSE) {
                    if (s_slot_muse_ok) {
                        show_switching_splash("LOADING MUSE");
                        board_switch_to_slot(3);
                    } else {
                        audio_play_sfx(SFX_WALL, 0.7f, 0.45f);
                    }
                } else if (hit == LACT_WATCH) {
                    if (s_slot_watch_ok) {
                        show_switching_splash("LOADING WATCH");
                        board_switch_to_slot(4);
                    } else {
                        audio_play_sfx(SFX_WALL, 0.7f, 0.45f);
                    }
                } else if (hit >= LACT_MODE_0 && hit < LACT_MODE_0 + NUM_APPS) {
                    s_launcher_open = false;
                    switch_mode(hit - LACT_MODE_0);
                } else if (hit == LACT_CALIB) {
                    s_launcher_open = false;
                    trigger_flat_calibration();
                }
            }
            prev_touch = in.touching;
            pending_single = false;
            ignore_touch_until_up = in.touching;

            uint16_t *fb = board_fb_acquire();
            draw_launcher(fb);
            board_fb_present();
            continue;
        }

        // Absorb lingering touch release right after launcher closes
        if (ignore_touch_until_up) {
            if (!in.touching) {
                ignore_touch_until_up = false;
            }
            prev_touch = in.touching;
            in.touching = false;
            in.touch_count = 0;
        }

        // --- Touch single / double tap + 0.9s stationary long-press flat calibration
        bool single_tap = false, double_tap = false;
        if (in.touching && !prev_touch) {
            touch_down_at = now;
            touch_start_x = in.x;
            touch_start_y = in.y;
            last_tx = in.x;
            last_ty = in.y;
            touch_moved = false;
            touch_long_fired = false;
        } else if (in.touching && prev_touch) {
            last_tx = in.x;
            last_ty = in.y;
            int dx = in.x - touch_start_x;
            int dy = in.y - touch_start_y;
            if (dx * dx + dy * dy >= 20 * 20) {
                touch_moved = true;
            }
            if (!kApps[s_cur]->no_long_press_calib && !touch_moved && !touch_long_fired &&
                (now - touch_down_at) >= 900000) {
                touch_long_fired = true;
                pending_single = false;
                trigger_flat_calibration();
            }
        } else if (!in.touching && prev_touch) {
            int dx = last_tx - touch_start_x;
            int dy = last_ty - touch_start_y;
            if (!touch_long_fired && (now - touch_down_at) < 300000 && (dx * dx + dy * dy) < 28 * 28) {
                if (pending_single && (now - last_tap_at) < 360000) {
                    double_tap = true;
                    pending_single = false;
                } else {
                    pending_single = true;
                    last_tap_at = now;
                }
            }
        }
        if (pending_single && (now - last_tap_at) >= 360000) {
            single_tap = true;
            pending_single = false;
        }
        prev_touch = in.touching;

        if (s_toast_t > 0.0f) s_toast_t -= dt;

        // Update active mode
        kApps[s_cur]->update(&in, &aud, dt, double_tap, single_tap);

        // Render into back buffer & present via TE-synced dirty rect (if available & no overlay) or full frame
        uint16_t *fb = board_fb_acquire();
        kApps[s_cur]->render(fb);

        if (s_toast_t > 0.0f) {
            draw_toast(fb);
            board_fb_present();
        } else if (kApps[s_cur]->get_dirty_rect != NULL) {
            int dx = 0, dy = 0, dw = 0, dh = 0;
            if (kApps[s_cur]->get_dirty_rect(&dx, &dy, &dw, &dh)) {
                board_fb_present_rect(dx, dy, dw, dh);
            } else {
                board_fb_present();
            }
        } else {
            board_fb_present();
        }

        frames++;
        if (now - stat_us >= 3000000) {
            float fps = frames * 1e6f / (float)(now - stat_us);
            ESP_LOGI(TAG, "[%s] %.1f fps | dma %.2f ms | imu (%+.2f,%+.2f,%+.2f) | audio %.0f dB",
                     kApps[s_cur]->name, fps, board_get_present_us() / 1000.0f,
                     in.ax, in.ay, in.az, aud.db);
            frames = 0;
            stat_us = now;
        }
    }
}

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(board_init(&bus));
    if (audio_init(bus) != ESP_OK) {
        ESP_LOGW(TAG, "Audio init partial/failed");
    }

    ESP_LOGI(TAG, "Puck Playground ready! BOOT short=next mode | BOOT hold 0.8s or PWR=launcher | 2x PWR or BOOT+PWR=next OTA | Hold screen 0.9s=zero level");
    xTaskCreatePinnedToCore(playground_task, "playground", 16384, NULL, 5, NULL, 1);
}
