// knob-pomo: Standalone Pomodoro, Stacked Timers, Stopwatch & Zen Path Light
// Horizontal carousel: [Light] <-> [Stopwatch] <-> [Pomodoro (default)] <-> [Timer 2] <-> [Timer 3]
// Top pull-down: Quick Settings (Brightness, Haptics, Flip 180, Sleep Now, Battery details)
// Built directly on the proven hardware/display/UI/power stack from TimeLincoln/desk-knob.
#include <Arduino.h>
#include <Preferences.h>
#include <Wire.h>
#include <Arduino_GFX_Library.h>
#include <atomic>
#include <sys/time.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_timer.h>

#include "display.h"
#include "power.h"
#include "ui.h"
#include "pomodoro.h"
#include "stacked_timers.h"
#include "stopwatch.h"
#include "light_mode.h"

// ============================================================================
// Board pins (Waveshare ESP32-S3-Knob-Touch-LCD-1.8, verified from desk-knob)
// ============================================================================
constexpr int PIN_KNOB_CW   = 8;
constexpr int PIN_KNOB_CCW  = 7;
constexpr int PIN_TOUCH_RST = 10;
constexpr int PIN_TOUCH_INT = 9;
constexpr int PIN_SDA       = 11;
constexpr int PIN_SCL       = 12;
constexpr int PIN_LCD_CS    = 14;
constexpr int PIN_LCD_SCK   = 13;
constexpr int PIN_LCD_RST   = 21;
constexpr int PIN_BACKLIGHT = 47;
constexpr int PIN_LCD_D0    = 15;
constexpr int PIN_LCD_D1    = 16;
constexpr int PIN_LCD_D2    = 17;
constexpr int PIN_LCD_D3    = 18;
constexpr int PIN_BATTERY   = 1;

constexpr uint8_t TOUCH_ADDR  = 0x15;  // CST816S
constexpr uint8_t HAPTIC_ADDR = 0x5A;  // TI DRV2605 (LRA)

// Backlight PWM (exact desk-knob config: 11-bit @ 19.5 kHz)
constexpr int LIGHT_BITS = 11;
constexpr int LIGHT_MOST = (1 << LIGHT_BITS) - 1;
constexpr int LIGHT_HZ   = 19500;
static_assert((LIGHT_HZ << LIGHT_BITS) < 40000000, "backlight clock out of range");

// DRV2605 LRA ROM waveforms
constexpr uint8_t EFFECT_CLICK = 1;
constexpr uint8_t EFFECT_TICK  = 24;
constexpr uint8_t EFFECT_NOTE  = 10;
constexpr uint8_t EFFECT_ALARM = 15;

// Power & gesture timings
constexpr uint32_t SCREEN_DIM_MS      = 8000;    // Dim backlight after 8 s idle
constexpr uint32_t SCREEN_OFF_MS      = 18000;   // Light sleep while running after 18 s
constexpr uint32_t DEEP_SLEEP_IDLE_MS = 120000;  // Deep sleep after 2 min in IDLE/PAUSED/DONE
constexpr uint32_t LONG_PRESS_MS      = 650;
constexpr int      SWIPE_MIN_PX       = 44;
constexpr uint8_t  BL_DIM_PCT         = 15;

// ============================================================================
// Persistent RTC state across deep sleep
// ============================================================================
static constexpr uint32_t RTC_MAGIC = 0x504F4D4F;  // "POMO"
RTC_DATA_ATTR static PomoRtcState g_rtc_state = {};

// ============================================================================
// Hardware globals (exact desk-knob initialization)
// ============================================================================
static Arduino_DataBus *g_bus =
    new Arduino_ESP32QSPI(PIN_LCD_CS, PIN_LCD_SCK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3, true);
static Arduino_TFT *g_lcd =
    new Arduino_ST77916(g_bus, PIN_LCD_RST, 0, true, SCREEN, SCREEN, 0, 0, 0, 0,
                        st77916_150_init_operations, sizeof(st77916_150_init_operations));
static Display g_screen;
static uint16_t *g_frame = nullptr;
static Recorder g_recorder;
static Tiles g_on_screen;

static Preferences   g_prefs;
static Power         g_power;
static StackedTimers g_timers;
static Stopwatch     g_stopwatch;
static LightMode     g_light;

static SemaphoreHandle_t g_i2c_lock = nullptr;
static std::atomic<int>  g_knob_steps{0};
static bool    g_screen_sleeping = false;
static uint8_t g_bl_pct = 0;

// User-configurable settings (persisted in NVS)
static int  g_brightness = 85;
static bool g_vibrate    = true;
static bool g_usb_on_top = true;

// ============================================================================
// Views & navigation
// ============================================================================
enum class View : uint8_t {
    LIGHT,
    STOPWATCH,
    TIMER,
    QUICK,
    BRIGHTNESS,
    BATTERY,
};

static View g_view = View::TIMER;
static View g_prev_view = View::TIMER;

// Battery details list state
static int   g_bat_sel = 0;
static float g_bat_scroll = 0;
static Glide g_bat_glide;

// Completion repeat-buzz + white screen flash state
static int     g_done_buzzes_left = 0;
static int64_t g_next_done_buzz_ms = 0;
static int64_t g_flash_until_ms = 0;
static bool    g_flash_active = false;

// Wake-tap swallow guard: ensures tapping a dimmed/sleeping screen ONLY wakes it
static bool    g_swallow_touch = false;
static int64_t g_swallow_until_ms = 0;

// Touch state updated by dedicated touch_task
struct TouchState {
    volatile bool valid = false;
    volatile bool down = false;
    volatile bool sawDown = false;
    volatile int x = 0;
    volatile int y = 0;
    volatile int sawX = 0;
    volatile int sawY = 0;
};
static TouchState   g_touch;
static TaskHandle_t g_touch_handle = nullptr;

// ============================================================================
// Time & backlight helpers
// ============================================================================
static int64_t now_ms() {
    return esp_timer_get_time() / 1000LL;
}

static void set_backlight(uint8_t pct) {
    if (pct > 100) pct = 100;
    g_bl_pct = pct;
    uint32_t duty = (pct == 0) ? 0 : (uint32_t)((float)LIGHT_MOST * (pct / 100.0f) * (pct / 100.0f));
    if (pct > 0 && duty < 8) duty = 8;
    ledcWrite(PIN_BACKLIGHT, duty);
}

// ============================================================================
// Haptics (TI DRV2605 @ 0x5A, LRA library 6)
// ============================================================================
static bool g_haptic_standby = true;

static void haptic_write(uint8_t reg, uint8_t val) {
    xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
    Wire.beginTransmission(HAPTIC_ADDR);
    Wire.write(reg);
    Wire.write(val);
    Wire.endTransmission();
    xSemaphoreGive(g_i2c_lock);
}

static void haptic_begin() {
    haptic_write(0x01, 0x00);
    haptic_write(0x03, 6);
    haptic_write(0x1A, 0xB6);
    g_haptic_standby = false;
}

static void haptic_wake() {
    if (g_haptic_standby) {
        haptic_write(0x01, 0x00);
        delay(2);
        g_haptic_standby = false;
    }
}

static void haptic_standby() {
    if (!g_haptic_standby) {
        haptic_write(0x01, 0x40);
        g_haptic_standby = true;
    }
}

static void haptic_effect(uint8_t effect, bool force = false) {
    if (!g_vibrate && !force) return;
    haptic_wake();
    haptic_write(0x04, effect);
    haptic_write(0x05, 0x00);
    haptic_write(0x0C, 0x01);
}

static void haptic_done_cue() {
    haptic_wake();
    haptic_write(0x04, EFFECT_NOTE);
    haptic_write(0x05, 0x80 | 20);
    haptic_write(0x06, EFFECT_NOTE);
    haptic_write(0x07, 0x80 | 20);
    haptic_write(0x08, EFFECT_ALARM);
    haptic_write(0x09, 0x00);
    haptic_write(0x0C, 0x01);
}

static void start_done_buzz(int64_t t_ms) {
    haptic_done_cue();
    g_done_buzzes_left = 3;            // 1 immediate + 3 repeats = 4 total bursts
    g_next_done_buzz_ms = t_ms + 2000;
    g_flash_until_ms = t_ms + 320;     // Synced 320 ms white flash at current brightness
}

static void stop_done_buzz() {
    g_done_buzzes_left = 0;
    g_flash_until_ms = 0;
    g_flash_active = false;
}

static void save_duration_nvs(int32_t dur_s) {
    int32_t prev = g_prefs.getInt("dur_s", -1);
    if (prev != dur_s) g_prefs.putInt("dur_s", dur_s);
}

// ============================================================================
// Knob task (dedicated CW GPIO8 / CCW GPIO7 active-LOW pulse reader)
// ============================================================================
struct KnobLine {
    int pin;
    int direction;
    uint8_t low_samples;

    void sample() {
        if (digitalRead(pin) == LOW) {
            if (low_samples < 255) low_samples++;
        } else {
            if (low_samples >= 2) g_knob_steps.fetch_add(direction, std::memory_order_relaxed);
            low_samples = 0;
        }
    }
};

static void knob_task(void *) {
    KnobLine cw{PIN_KNOB_CW, +1, 0};
    KnobLine ccw{PIN_KNOB_CCW, -1, 0};
    for (;;) {
        cw.sample();
        ccw.sample();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

// ============================================================================
// Touch task (CST816S @ 0x15, exact desk-knob polling + INT wake)
// ============================================================================
static void IRAM_ATTR touch_isr() {
    BaseType_t woken = pdFALSE;
    if (g_touch_handle) vTaskNotifyGiveFromISR(g_touch_handle, &woken);
    if (woken) portYIELD_FROM_ISR();
}

static bool read_touch_chip(bool &down, int &x, int &y) {
    xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
    uint8_t d[6];
    bool ok = false;
    Wire.beginTransmission(TOUCH_ADDR);
    Wire.write(0x01);
    if (Wire.endTransmission() == 0 && Wire.requestFrom(TOUCH_ADDR, (uint8_t)6) == 6) {
        for (uint8_t &b : d) b = Wire.read();
        ok = true;
    }
    xSemaphoreGive(g_i2c_lock);
    if (!ok) return false;
    down = (d[1] & 0x0F) != 0;
    x = ((d[2] & 0x0F) << 8) | d[3];
    y = ((d[4] & 0x0F) << 8) | d[5];
    if (g_usb_on_top) {
        x = SCREEN - 1 - x;
        y = SCREEN - 1 - y;
    }
    return true;
}

static void touch_task(void *) {
    g_touch_handle = xTaskGetCurrentTaskHandle();
    pinMode(PIN_TOUCH_INT, INPUT_PULLUP);
    attachInterrupt(PIN_TOUCH_INT, touch_isr, FALLING);
    uint32_t read_at = millis();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(g_touch.down ? 15 : 30));
        bool down = false;
        int x = 0, y = 0;
        if (read_touch_chip(down, x, y)) {
            read_at = millis();
            if (down) {
                if (!g_touch.down) {
                    g_touch.sawX = x;
                    g_touch.sawY = y;
                    g_touch.sawDown = true;
                }
                g_touch.x = x;
                g_touch.y = y;
            }
            g_touch.down = down;
            g_touch.valid = true;
        } else if (g_touch.down && millis() - read_at > 150) {
            g_touch.down = false;
        }
    }
}

// ============================================================================
// Battery ADC
// ============================================================================
static int read_battery_mv() {
    int sum = 0;
    for (int i = 0; i < 32; i++) sum += analogReadMilliVolts(PIN_BATTERY);
    return sum / 16;
}

// ============================================================================
// Display sleep / wake
// ============================================================================
static void screen_off() {
    if (g_screen_sleeping) return;
    set_backlight(0);
    g_screen.command(0x28);  // DISPOFF
    g_screen.command(0x10);  // SLPIN
    g_screen.wait();
    g_screen_sleeping = true;
}

static void screen_on(uint8_t pct) {
    if (g_screen_sleeping) {
        g_screen.command(0x11);  // SLPOUT
        g_screen.wait();
        delay(120);
        g_screen.command(0x29);  // DISPON
        g_screen.wait();
        g_screen_sleeping = false;
        g_on_screen.forget();
    }
    set_backlight(pct);
}

static void arm_wake_swallow(int64_t t_ms) {
    g_swallow_touch = true;
    g_swallow_until_ms = t_ms + 350;
    g_touch.sawDown = false;
}

// ============================================================================
// Helpers for Quick Settings & color blend
// ============================================================================
static constexpr int QS_BTNS = 4;
static constexpr int QS_X[QS_BTNS] = {74, 145, 215, 286};
static constexpr int QS_Y = 186;

static uint16_t blend565(uint16_t bg, uint16_t fg, int a) {
    if (a <= 0) return bg;
    if (a >= 255) return fg;
    const uint32_t b = (bg | (uint32_t)bg << 16) & 0x07E0F81Fu;
    const uint32_t f = (fg | (uint32_t)fg << 16) & 0x07E0F81Fu;
    const uint32_t c = (b + (((f - b) * (uint32_t)a) >> 8)) & 0x07E0F81Fu;
    return (uint16_t)(c | (c >> 16));
}

static int qs_hit(int x, int y) {
    for (int i = 0; i < QS_BTNS; i++) {
        if (abs(x - QS_X[i]) < 34 && abs(y - QS_Y) < 40) return i;
    }
    return -1;
}

// ============================================================================
// Scene drawing
// ============================================================================
static void draw_timer_scene(Ui &u, int64_t t_ms) {
    u.clear();
    const int cur = g_timers.active_slot;
    const PomodoroTimer &tm = g_timers.current();
    const PomoState st = tm.state();
    const int32_t rem_s = tm.remaining_seconds();
    const int32_t mins = rem_s / 60;
    const int32_t secs = rem_s % 60;
    const uint16_t accent = StackedTimers::slot_accent(cur, st);

    // Outer primary progress ring (focused slot)
    u.arc(180, 180, 170, 7, 0, 360, TRACK);
    const int cur_permille = tm.progress_permille(t_ms);
    if (cur_permille > 0) {
        u.arc(180, 180, 170, 7, 0, 360.0f * cur_permille / 1000.0f, accent);
    }

    // Concentric inner rings for any OTHER active stacked timers
    int inner_ring = 0;
    for (int i = 0; i < StackedTimers::MAX_SLOTS; i++) {
        if (i == cur) continue;
        const PomoState ost = g_timers.slots[i].state();
        if (ost == PomoState::IDLE) continue;
        const float radius = 158.0f - inner_ring * 10.0f;
        inner_ring++;
        const uint16_t ocol = StackedTimers::slot_accent(i, ost);
        u.arc(180, 180, radius, 4.5f, 0, 360, blend565(0, TRACK, 150));
        int op = g_timers.slots[i].progress_permille(t_ms);
        if (op > 0) {
            u.arc(180, 180, radius, 4.5f, 0, 360.0f * op / 1000.0f, ocol);
        }
    }

    // Subtle top pull-down handle for Quick Settings
    u.box(167, 26, 26, 3, 1, rgb(70, 74, 84));

    // Show subtle 3-dot stacked timer indicator only when using slot > 0 or multiple active timers
    const bool show_dots = (cur > 0 || g_timers.busy_count() > 1);
    if (show_dots) {
        for (int i = 0; i < StackedTimers::MAX_SLOTS; i++) {
            const int dx = 180 + (i - 1) * 18;
            const PomoState ist = g_timers.slots[i].state();
            const uint16_t dc = (i == cur) ? StackedTimers::slot_accent(i, ist)
                              : (ist != PomoState::IDLE) ? blend565(0, StackedTimers::slot_accent(i, ist), 150)
                              : TRACK;
            u.disc(dx, 58, (i == cur) ? 4.5f : 3.2f, dc);
        }
    }

    // Subtle state header
    char hdr[28];
    if (st == PomoState::RUNNING) {
        if (show_dots) snprintf(hdr, sizeof(hdr), "Timer %d", cur + 1);
        else snprintf(hdr, sizeof(hdr), "Focus");
    } else if (st == PomoState::PAUSED) {
        if (show_dots) snprintf(hdr, sizeof(hdr), "Timer %d  Paused", cur + 1);
        else snprintf(hdr, sizeof(hdr), "Paused");
    } else if (st == PomoState::COMPLETED) {
        if (show_dots) snprintf(hdr, sizeof(hdr), "Timer %d  Done", cur + 1);
        else snprintf(hdr, sizeof(hdr), "Done");
    } else {
        if (show_dots) snprintf(hdr, sizeof(hdr), "Timer %d  +/- 1m", cur + 1);
        else snprintf(hdr, sizeof(hdr), "Turn +/- 1 min");
    }
    u.centered(kSmall, 96, hdr, GREY);

    // Primary MM:SS readout
    char time_buf[16];
    snprintf(time_buf, sizeof(time_buf), "%02ld:%02ld", (long)mins, (long)secs);
    u.centered(kNumber, 182, time_buf, (st == PomoState::PAUSED) ? GREY : WHITE);

    // Action controls
    if (st == PomoState::RUNNING || st == PomoState::PAUSED) {
        const int cancel_cx = 132, btn_cy = 252;
        u.roundButton(cancel_cx, btn_cy, 31, rgb(48, 46, 54));
        u.stroke(cancel_cx - 8, btn_cy - 8, cancel_cx + 8, btn_cy + 8, 2.0f, WHITE);
        u.stroke(cancel_cx - 8, btn_cy + 8, cancel_cx + 8, btn_cy - 8, 2.0f, WHITE);

        const int play_cx = 216;
        u.roundButton(play_cx, btn_cy, 36, accent);
        if (st == PomoState::RUNNING) {
            u.stroke(play_cx - 7, btn_cy - 10, play_cx - 7, btn_cy + 10, 3.4f, INK);
            u.stroke(play_cx + 7, btn_cy - 10, play_cx + 7, btn_cy + 10, 3.4f, INK);
        } else {
            for (int i = 0; i <= 18; i++) {
                u.stroke(play_cx - 6 + i, btn_cy - (18 - i) * 0.6f, play_cx - 6 + i, btn_cy + (18 - i) * 0.6f, 1.0f, INK);
            }
        }
    } else if (st == PomoState::COMPLETED) {
        u.button(96, 224, 168, 52, 26, accent);
        u.centered(kSmall, 257, "Dismiss", INK);
    } else {
        u.centered(kSmall, 248, "Tap to start", GREY);
    }

    // Subtle bottom battery/USB readout
    char bat_buf[16];
    if (g_power.external) snprintf(bat_buf, sizeof(bat_buf), "USB");
    else if (g_power.percent >= 0) snprintf(bat_buf, sizeof(bat_buf), "%d%%", g_power.percent);
    else bat_buf[0] = '\0';
    if (bat_buf[0]) {
        u.centered(kTiny, 326, bat_buf, rgb(120, 128, 140));
    }
}

static void draw_recorded_scene(Ui &u, int64_t t_ms) {
    switch (g_view) {
        case View::TIMER:
            draw_timer_scene(u, t_ms);
            break;

        case View::STOPWATCH:
            g_stopwatch.draw(u, t_ms, g_power.percent, g_power.external);
            break;

        case View::QUICK: {
            u.clear();
            u.centered(kTiny, 48, "Quick settings", GREY);

            char bat_pill[32];
            if (g_power.external) snprintf(bat_pill, sizeof(bat_pill), "Battery: USB");
            else if (g_power.percent >= 0) snprintf(bat_pill, sizeof(bat_pill), "Battery: %d%%", g_power.percent);
            else snprintf(bat_pill, sizeof(bat_pill), "Battery details");
            u.button(92, 82, 176, 44, 22, CARD);
            u.centered(kTiny, 110, bat_pill, WHITE);

            const float on[QS_BTNS] = {
                0.0f,
                switches.where(hashOf("qs_vib"), g_vibrate),
                switches.where(hashOf("qs_rot"), !g_usb_on_top),
                0.0f
            };
            const char *labels[QS_BTNS] = {"Bright", "Haptic", "Flip", "Sleep"};

            for (int i = 0; i < QS_BTNS; i++) {
                const int cx = QS_X[i], cy = QS_Y;
                const uint16_t ink = blend565(WHITE, INK, (int)(255 * on[i]));
                const uint16_t fill = blend565(TRACK, LAVENDER, (int)(255 * on[i]));
                u.roundButton(cx, cy, 29, fill);

                if (i == 0) {
                    u.disc(cx, cy, 7, ink);
                    for (int k = 0; k < 8; k++) {
                        const float a = k * 0.785398f, s = sinf(a), c = cosf(a);
                        u.stroke(cx + 12 * s, cy - 12 * c, cx + 16 * s, cy - 16 * c, 1.5f, ink);
                    }
                } else if (i == 1) {
                    u.box(cx - 7, cy - 12, 14, 24, 4, ink);
                    for (int side = -1; side <= 1; side += 2) {
                        u.stroke(cx + side * 14, cy - 7, cx + side * 14, cy + 7, 1.5f, ink);
                    }
                } else if (i == 2) {
                    u.arc(cx, cy, 11.0f, 2.5f, 25, 130, ink);
                    u.arc(cx, cy, 11.0f, 2.5f, 205, 130, ink);
                    u.stroke(cx + 9, cy - 11, cx + 13, cy - 5, 1.8f, ink);
                    u.stroke(cx - 9, cy + 11, cx - 13, cy + 5, 1.8f, ink);
                } else {
                    u.arc(cx, cy + 1, 11.5f, 3, 38, 284, ink);
                    u.stroke(cx, cy - 13, cx, cy - 2, 1.5f, ink);
                }
                u.centeredAt(kTiny, cx, cy + 48, labels[i], GREY);
            }

            u.batteryRing(g_power.percent, g_power.external);
            break;
        }

        case View::BRIGHTNESS:
            u.adjust("Brightness", g_brightness, true, CREAM);
            break;

        case View::BATTERY: {
            MenuRow rows[Power::ROWS];
            char vals[Power::ROWS][40];
            for (int i = 0; i < Power::ROWS; i++) {
                g_power.value(i, vals[i], sizeof(vals[i]));
                rows[i] = {Power::name(i), vals[i], MI_NONE, MK_PLAIN, false, false, 0, 0, false};
            }
            u.menu(g_bat_scroll, "Battery", rows, Power::ROWS, 0, false, true);
            break;
        }

        default:
            break;
    }
}

static void render_frame(int64_t t_ms) {
    if (!g_frame || g_screen_sleeping) return;

    if (g_flash_active) {
        memset(g_frame, 0xFF, SCREEN * SCREEN * sizeof(uint16_t));
        g_screen.picture(g_frame, 0, 0, SCREEN, SCREEN);
        g_screen.wait();
        g_on_screen.forget();
        return;
    }

    if (g_view == View::LIGHT) {
        g_light.render_direct(g_frame, t_ms, g_brightness);
        g_screen.picture(g_frame, 0, 0, SCREEN, SCREEN);
        g_screen.wait();
        g_on_screen.forget();
        return;
    }

    switches.now = (uint32_t)t_ms;
    switches.moving = false;

    Ui rec_ui(g_recorder);
    draw_recorded_scene(rec_ui, t_ms);

    if (g_recorder.full) {
        Ui full_ui(g_frame);
        draw_recorded_scene(full_ui, t_ms);
        g_screen.picture(g_frame, 0, 0, SCREEN, SCREEN);
        g_screen.wait();
        g_on_screen.forget();
        return;
    }

    Area areas[AREAS_MAX];
    const int n = changedAreas(g_recorder.tiles, g_on_screen, areas);
    if (n == 0) return;

    Ui play_ui(g_frame);
    for (int i = 0; i < n; i++) {
        play_ui.play(g_recorder, areas[i]);
        g_screen.picture(g_frame, areas[i].x, areas[i].y, areas[i].w, areas[i].h);
    }
    g_screen.wait();
    g_on_screen = g_recorder.tiles;
}

// ============================================================================
// Sleep helpers
// ============================================================================
static void enter_light_sleep(uint64_t max_wake_ms) {
    haptic_standby();
    screen_off();

    xSemaphoreTake(g_i2c_lock, portMAX_DELAY);
    for (const int pin : {PIN_TOUCH_INT, PIN_TOUCH_RST, PIN_KNOB_CW, PIN_KNOB_CCW,
                          PIN_SDA, PIN_SCL, PIN_LCD_CS, PIN_LCD_SCK, PIN_LCD_RST, PIN_BACKLIGHT}) {
        gpio_sleep_sel_dis((gpio_num_t)pin);
    }
    gpio_intr_disable((gpio_num_t)PIN_TOUCH_INT);
    gpio_wakeup_enable((gpio_num_t)PIN_TOUCH_INT, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable((gpio_num_t)PIN_KNOB_CW, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable((gpio_num_t)PIN_KNOB_CCW, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    if (max_wake_ms > 0) {
        esp_sleep_enable_timer_wakeup(max_wake_ms * 1000ULL);
    }

    esp_light_sleep_start();

    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    gpio_wakeup_disable((gpio_num_t)PIN_TOUCH_INT);
    gpio_wakeup_disable((gpio_num_t)PIN_KNOB_CW);
    gpio_wakeup_disable((gpio_num_t)PIN_KNOB_CCW);
    gpio_set_intr_type((gpio_num_t)PIN_TOUCH_INT, GPIO_INTR_NEGEDGE);
    gpio_intr_enable((gpio_num_t)PIN_TOUCH_INT);
    xSemaphoreGive(g_i2c_lock);
}

static void enter_deep_sleep() {
    g_rtc_state = g_timers.slots[0].snapshot_for_rtc();
    g_rtc_state.magic = RTC_MAGIC;
    struct timeval tv = {};
    gettimeofday(&tv, nullptr);
    g_rtc_state.sleep_epoch_sec = tv.tv_sec;
    save_duration_nvs(g_timers.slots[0].total_seconds());

    haptic_standby();
    screen_off();

    for (const int pin : {PIN_TOUCH_INT, PIN_KNOB_CW, PIN_KNOB_CCW}) {
        rtc_gpio_init((gpio_num_t)pin);
        rtc_gpio_set_direction((gpio_num_t)pin, RTC_GPIO_MODE_INPUT_ONLY);
        rtc_gpio_pullup_en((gpio_num_t)pin);
        rtc_gpio_pulldown_dis((gpio_num_t)pin);
    }
    const uint64_t ext1_mask =
        (1ULL << PIN_TOUCH_INT) | (1ULL << PIN_KNOB_CW) | (1ULL << PIN_KNOB_CCW);
    esp_sleep_enable_ext1_wakeup(ext1_mask, ESP_EXT1_WAKEUP_ANY_LOW);

    Serial.println("[knob-pomo] Entering deep sleep");
    Serial.flush();
    esp_deep_sleep_start();
}

// ============================================================================
// Runtime state
// ============================================================================
static int64_t   g_last_activity_ms = 0;
static int64_t   g_last_bat_ms = 0;
static int32_t   g_last_rendered_sec = -1;
static PomoState g_last_rendered_state = PomoState::IDLE;
static bool      g_dirty = true;
static bool      g_sleep_now_requested = false;

// Touch gesture tracking
static bool    g_finger_down = false;
static int64_t g_finger_down_ms = 0;
static int     g_down_x = 0, g_down_y = 0;
static int     g_cur_x = 0,  g_cur_y = 0;
static bool    g_long_press_fired = false;
static bool    g_light_dragging = false;

static bool is_carousel_view(View v) {
    return v == View::LIGHT || v == View::STOPWATCH || v == View::TIMER;
}

// ============================================================================
// Setup
// ============================================================================
void setup() {
    Serial.begin(115200);

    for (const int pin : {PIN_TOUCH_INT, PIN_KNOB_CW, PIN_KNOB_CCW}) {
        rtc_gpio_deinit((gpio_num_t)pin);
    }

    pinMode(PIN_KNOB_CW, INPUT_PULLUP);
    pinMode(PIN_KNOB_CCW, INPUT_PULLUP);

    pinMode(PIN_TOUCH_RST, OUTPUT);
    digitalWrite(PIN_TOUCH_RST, LOW);
    delay(10);
    digitalWrite(PIN_TOUCH_RST, HIGH);
    delay(60);

    g_i2c_lock = xSemaphoreCreateMutex();
    Wire.begin(PIN_SDA, PIN_SCL, 400000);
    Wire.beginTransmission(TOUCH_ADDR);
    Wire.write(0xFE);
    Wire.write(0x01);
    Wire.endTransmission();

    haptic_begin();

    g_prefs.begin("pomo", false);
    g_brightness = constrain(g_prefs.getInt("bright", 85), 5, 100);
    g_vibrate    = g_prefs.getBool("vibrate", true);
    g_usb_on_top = g_prefs.getBool("usbTop", true);

    struct timeval tv = {};
    gettimeofday(&tv, nullptr);
    if (g_rtc_state.magic == RTC_MAGIC) {
        g_timers.slots[0].restore_from_rtc(g_rtc_state, tv.tv_sec);
    } else {
        int32_t saved_dur = g_prefs.getInt("dur_s", PomodoroTimer::DEFAULT_MINUTES * 60);
        g_timers.slots[0].set_initial_duration_seconds(saved_dur);
    }

    g_lcd->begin(80000000);
    g_lcd->fillScreen(0);
    g_screen.begin(SPI2_HOST, PIN_LCD_CS, 80000000);
    g_screen.turn(g_usb_on_top);

    ledcAttach(PIN_BACKLIGHT, LIGHT_HZ, LIGHT_BITS);
    set_backlight(0);

    g_frame = (uint16_t *)ps_malloc(SCREEN * SCREEN * sizeof(uint16_t));
    g_recorder.begin(ps_malloc(Recorder::size()));
    g_on_screen.forget();

    g_power.read(read_battery_mv(), millis());
    g_last_bat_ms = now_ms();

    render_frame(now_ms());
    set_backlight(g_brightness);

    xTaskCreatePinnedToCore(touch_task, "touch", 4096, nullptr, 4, nullptr, 0);
    xTaskCreate(knob_task, "knob", 2048, nullptr, 5, nullptr);

    g_last_activity_ms = now_ms();
    g_last_rendered_sec = g_timers.current().remaining_seconds();
    g_last_rendered_state = g_timers.current().state();
    g_dirty = false;

    if (g_timers.slots[0].state() == PomoState::COMPLETED) {
        start_done_buzz(now_ms());
    }

    Serial.printf("[knob-pomo] Ready (dur=%lds, bright=%d, vib=%d, top=%d)\n",
                  (long)g_timers.slots[0].total_seconds(), g_brightness, g_vibrate ? 1 : 0,
                  g_usb_on_top ? 1 : 0);
}

// ============================================================================
// Input handlers
// ============================================================================
static void handle_knob(int delta, int64_t t_ms) {
    if (delta == 0) return;

    switch (g_view) {
        case View::TIMER:
            if (g_timers.current().on_rotate(delta)) {
                stop_done_buzz();
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
            }
            break;

        case View::STOPWATCH:
            if (g_stopwatch.rotate_nudge(delta)) {
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
            }
            break;

        case View::LIGHT:
            stop_done_buzz();
            if (g_light.sub == LightMode::SubMode::GLOW) {
                int next = constrain(g_brightness + delta * 5, 5, 100);
                if (next != g_brightness) {
                    g_brightness = next;
                    set_backlight(g_brightness);
                    g_light.hud_visible = true;
                    g_light.hud_until_ms = t_ms + 2500;
                    haptic_effect(EFFECT_TICK);
                    g_dirty = true;
                }
            } else if (g_light.sub == LightMode::SubMode::PATH_DRAW) {
                int next = constrain(g_light.path_minutes + delta, 1, 90);
                g_light.path_minutes = next;
                g_light.dur_overlay = true;
                g_light.dur_overlay_until_ms = t_ms + 1800;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
            } else {
                if (g_light.ch == LightMode::Channel::H) {
                    g_light.hue = fmodf(g_light.hue + delta * 6.0f + 360.0f, 360.0f);
                } else if (g_light.ch == LightMode::Channel::S) {
                    g_light.sat = std::clamp(g_light.sat + delta * 0.05f, 0.0f, 1.0f);
                } else {
                    g_brightness = constrain(g_brightness + delta * 5, 5, 100);
                    set_backlight(g_brightness);
                }
                g_light.path_playing = false;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
            }
            break;

        case View::BRIGHTNESS: {
            int next = constrain(g_brightness + delta * 5, 5, 100);
            if (next != g_brightness) {
                g_brightness = next;
                set_backlight(g_brightness);
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
            }
            break;
        }

        case View::BATTERY: {
            int next = constrain(g_bat_sel + delta, Ui::LIST_BACK, Power::ROWS - 1);
            if (next != g_bat_sel) {
                g_bat_sel = next;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
            }
            break;
        }

        case View::QUICK:
            break;
    }
}

static void handle_swipe(int dx, int dy) {
    const bool horiz = abs(dx) > abs(dy);

    // Swipe down from top half -> Quick Settings
    if (!horiz && dy > SWIPE_MIN_PX && g_down_y < 180 && is_carousel_view(g_view)) {
        g_prev_view = g_view;
        g_view = View::QUICK;
        haptic_effect(EFFECT_TICK);
        g_dirty = true;
        return;
    }

    // Swipe up closes Quick Settings
    if (!horiz && dy < -SWIPE_MIN_PX && g_view == View::QUICK) {
        g_view = g_prev_view;
        haptic_effect(EFFECT_TICK);
        g_dirty = true;
        return;
    }

    // Horizontal carousel: [Light] <-> [Stopwatch] <-> [Timer 1] <-> [Timer 2] <-> [Timer 3]
    if (horiz && g_view == View::TIMER) {
        if (dx < -SWIPE_MIN_PX && g_timers.active_slot < StackedTimers::MAX_SLOTS - 1) {
            g_timers.active_slot++;
            haptic_effect(EFFECT_TICK);
            g_dirty = true;
            return;
        }
        if (dx > SWIPE_MIN_PX) {
            if (g_timers.active_slot > 0) g_timers.active_slot--;
            else g_view = View::STOPWATCH;
            haptic_effect(EFFECT_TICK);
            g_dirty = true;
            return;
        }
    }

    if (horiz && g_view == View::STOPWATCH) {
        if (dx < -SWIPE_MIN_PX) {
            g_timers.active_slot = 0;
            g_view = View::TIMER;
            haptic_effect(EFFECT_TICK);
            g_dirty = true;
            return;
        }
        if (dx > SWIPE_MIN_PX) {
            g_view = View::LIGHT;
            g_light.hud_visible = true;
            g_light.hud_until_ms = now_ms() + 3500;
            haptic_effect(EFFECT_TICK);
            g_dirty = true;
            return;
        }
    }

    if (horiz && g_view == View::LIGHT && dx < -SWIPE_MIN_PX) {
        g_light.dur_overlay = false;
        g_view = View::STOPWATCH;
        haptic_effect(EFFECT_TICK);
        g_dirty = true;
        return;
    }

    // Swipe right -> Back from Quick Settings / Battery / Brightness
    if (horiz && dx > SWIPE_MIN_PX) {
        if (g_view == View::QUICK) {
            g_view = g_prev_view;
            haptic_effect(EFFECT_TICK);
            g_dirty = true;
        } else if (g_view == View::BATTERY) {
            g_view = g_prev_view;
            haptic_effect(EFFECT_TICK);
            g_dirty = true;
        } else if (g_view == View::BRIGHTNESS) {
            g_prefs.putInt("bright", g_brightness);
            g_view = View::QUICK;
            haptic_effect(EFFECT_TICK);
            g_dirty = true;
        }
    }
}

static void handle_tap(int x, int y, int64_t t_ms) {
    switch (g_view) {
        case View::TIMER: {
            if (y <= 52 && abs(x - 180) <= 70) {
                g_prev_view = View::TIMER;
                g_view = View::QUICK;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
                return;
            }
            if (y >= 302 && abs(x - 180) <= 70) {
                g_prev_view = View::TIMER;
                g_bat_sel = 0;
                g_bat_scroll = 0;
                g_view = View::BATTERY;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
                return;
            }
            PomodoroTimer &tm = g_timers.current();
            const PomoState prev = tm.state();
            const bool hit_cancel =
                (prev == PomoState::RUNNING || prev == PomoState::PAUSED) &&
                (x <= 174 && y >= 205 && y <= 305);
            if (hit_cancel) {
                if (tm.on_long_press()) {
                    stop_done_buzz();
                    haptic_effect(EFFECT_NOTE);
                    g_dirty = true;
                }
            } else if (tm.on_tap(t_ms)) {
                stop_done_buzz();
                if (g_timers.active_slot == 0 && prev == PomoState::IDLE && tm.state() == PomoState::RUNNING) {
                    save_duration_nvs(tm.total_seconds());
                }
                haptic_effect(EFFECT_CLICK);
                g_dirty = true;
            }
            return;
        }

        case View::STOPWATCH: {
            if (y <= 52 && abs(x - 180) <= 70) {
                g_prev_view = View::STOPWATCH;
                g_view = View::QUICK;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
                return;
            }
            if (y >= 302 && abs(x - 180) <= 70) {
                g_prev_view = View::STOPWATCH;
                g_bat_sel = 0;
                g_bat_scroll = 0;
                g_view = View::BATTERY;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
                return;
            }
            const bool has_time = g_stopwatch.elapsed_ms > 0 || g_stopwatch.running;
            const bool hit_reset = has_time && (x <= 174 && y >= 210 && y <= 305);
            if (hit_reset) {
                g_stopwatch.reset();
                haptic_effect(EFFECT_NOTE);
            } else {
                g_stopwatch.toggle(t_ms);
                haptic_effect(EFFECT_CLICK);
            }
            g_dirty = true;
            return;
        }

        case View::LIGHT: {
            stop_done_buzz();
            if (g_light.sub == LightMode::SubMode::GLOW) {
                if (g_light.hud_visible) {
                    if (LightMode::hit_bot_left(x, y)) {
                        g_light.sub = LightMode::SubMode::PICKER;
                        haptic_effect(EFFECT_CLICK);
                        g_dirty = true;
                        return;
                    }
                    if (LightMode::hit_bot_right(x, y)) {
                        g_light.sub = LightMode::SubMode::PATH_DRAW;
                        haptic_effect(EFFECT_CLICK);
                        g_dirty = true;
                        return;
                    }
                    if (y <= 48 && abs(x - 180) <= 64) {
                        g_prev_view = View::LIGHT;
                        g_view = View::QUICK;
                        haptic_effect(EFFECT_TICK);
                        g_dirty = true;
                        return;
                    }
                }
                g_light.hud_visible = !g_light.hud_visible;
                if (g_light.hud_visible) g_light.hud_until_ms = t_ms + 3500;
                g_dirty = true;
                return;
            }

            if (g_light.sub == LightMode::SubMode::PICKER) {
                if (LightMode::hit_top_pill(x, y)) {
                    g_light.ch = (LightMode::Channel)(((int)g_light.ch + 1) % 3);
                    haptic_effect(EFFECT_TICK);
                    g_dirty = true;
                    return;
                }
                if (LightMode::hit_bot_left(x, y)) {
                    g_light.sub = LightMode::SubMode::PATH_DRAW;
                    haptic_effect(EFFECT_CLICK);
                    g_dirty = true;
                    return;
                }
                if (LightMode::hit_bot_right(x, y)) {
                    g_light.path_playing = false;
                    g_light.path_completed = false;
                    g_light.sub = LightMode::SubMode::GLOW;
                    g_light.hud_visible = true;
                    g_light.hud_until_ms = t_ms + 2500;
                    haptic_effect(EFFECT_CLICK);
                    g_dirty = true;
                    return;
                }
                g_light.touch_picker_wheel(x, y);
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
                return;
            }

            // PATH_DRAW taps
            if (g_light.dur_overlay) {
                g_light.dur_overlay = false;
                haptic_effect(EFFECT_CLICK);
                g_dirty = true;
                return;
            }
            if (LightMode::hit_top_pill(x, y)) {
                g_light.use_lab = !g_light.use_lab;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
                return;
            }
            if (LightMode::hit_bot_left(x, y)) {
                g_light.sub = LightMode::SubMode::PICKER;
                haptic_effect(EFFECT_CLICK);
                g_dirty = true;
                return;
            }
            if (LightMode::hit_bot_right(x, y)) {
                if (g_light.path_len >= 2) {
                    g_light.path_playing = true;
                    g_light.path_completed = false;
                    g_light.path_start_ms = t_ms;
                    g_light.sub = LightMode::SubMode::GLOW;
                    g_light.hud_visible = true;
                    g_light.hud_until_ms = t_ms + 3000;
                    haptic_effect(EFFECT_CLICK);
                    g_dirty = true;
                }
                return;
            }
            return;
        }

        case View::QUICK: {
            if ((y >= 72 && y <= 136 && abs(x - 180) <= 100) || (y >= 285)) {
                g_prev_view = View::QUICK;
                g_bat_sel = 0;
                g_bat_scroll = 0;
                g_view = View::BATTERY;
                haptic_effect(EFFECT_CLICK);
                g_dirty = true;
                return;
            }
            int btn = qs_hit(x, y);
            if (btn == 0) {
                g_view = View::BRIGHTNESS;
                haptic_effect(EFFECT_CLICK);
                g_dirty = true;
            } else if (btn == 1) {
                g_vibrate = !g_vibrate;
                g_prefs.putBool("vibrate", g_vibrate);
                haptic_effect(EFFECT_CLICK);
                g_dirty = true;
            } else if (btn == 2) {
                g_usb_on_top = !g_usb_on_top;
                g_prefs.putBool("usbTop", g_usb_on_top);
                g_screen.turn(g_usb_on_top);
                g_on_screen.forget();
                haptic_effect(EFFECT_CLICK);
                g_dirty = true;
            } else if (btn == 3) {
                haptic_effect(EFFECT_TICK);
                g_view = g_prev_view;
                g_sleep_now_requested = true;
                g_dirty = true;
            } else {
                g_view = g_prev_view;
                g_dirty = true;
            }
            return;
        }

        case View::BRIGHTNESS:
            if (Ui::okHit(x, y)) {
                g_prefs.putInt("bright", g_brightness);
                g_view = View::QUICK;
                haptic_effect(EFFECT_CLICK);
                g_dirty = true;
            }
            return;

        case View::BATTERY: {
            if (Ui::backRowHit(y, g_bat_sel, Power::ROWS)) {
                g_view = g_prev_view;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
                return;
            }
            int hit = Ui::listHit(y, g_bat_sel, Power::ROWS);
            if (hit >= 0 && hit != g_bat_sel) {
                g_bat_sel = hit;
                haptic_effect(EFFECT_TICK);
                g_dirty = true;
            }
            return;
        }
    }
}

static void handle_long_press() {
    if (g_view == View::TIMER) {
        if (g_timers.current().on_long_press()) {
            stop_done_buzz();
            haptic_effect(EFFECT_NOTE);
            g_dirty = true;
        }
    } else if (g_view == View::STOPWATCH) {
        g_stopwatch.reset();
        haptic_effect(EFFECT_NOTE);
        g_dirty = true;
    }
}

// ============================================================================
// Main loop
// ============================================================================
void loop() {
    const int64_t t_ms = now_ms();

    // 1. Poll knob rotation (first turn while sleeping/dimmed ONLY wakes screen!)
    const int delta = g_knob_steps.exchange(0, std::memory_order_relaxed);
    if (delta != 0) {
        g_last_activity_ms = t_ms;
        if (g_screen_sleeping || g_bl_pct < g_brightness) {
            screen_on(g_brightness);
            g_dirty = true;
        } else {
            handle_knob(delta, t_ms);
        }
    }

    // 2. Process touch (with bulletproof wake-swallow for sleeping AND dimmed screen)
    const bool down = g_touch.down || g_touch.sawDown;
    int tx = g_touch.down ? g_touch.x : g_touch.sawX;
    int ty = g_touch.down ? g_touch.y : g_touch.sawY;
    if (down) g_touch.sawDown = false;

    if (g_swallow_touch) {
        if (!down && t_ms >= g_swallow_until_ms) {
            g_swallow_touch = false;
        }
        g_finger_down = false;
        g_light_dragging = false;
    } else if (down && !g_finger_down) {
        g_last_activity_ms = t_ms;
        if (g_screen_sleeping || g_bl_pct < g_brightness) {
            screen_on(g_brightness);
            arm_wake_swallow(t_ms);
            g_dirty = true;
        } else {
            g_finger_down = true;
            g_finger_down_ms = t_ms;
            g_down_x = g_cur_x = tx;
            g_down_y = g_cur_y = ty;
            g_long_press_fired = false;
            g_light_dragging = false;

            // Live finger-drawing on full-circle Light Mode color disk / wheel
            // Leave outer right edge (x > 300) and top/bottom strips free for swipe-left back to Stopwatch / swipe-down Quick Settings
            if (g_view == View::LIGHT && !g_light.dur_overlay &&
                !LightMode::hit_any_pill(tx, ty) && tx < 305 && ty > 50 && ty < 310) {
                if (g_light.sub == LightMode::SubMode::PATH_DRAW) {
                    g_light_dragging = true;
                    g_light.begin_path_stroke(tx, ty);
                    g_dirty = true;
                } else if (g_light.sub == LightMode::SubMode::PICKER) {
                    g_light_dragging = true;
                    g_light.touch_picker_wheel(tx, ty);
                    g_dirty = true;
                }
            }
        }
    } else if (down && g_finger_down) {
        g_cur_x = tx;
        g_cur_y = ty;
        if (g_light_dragging) {
            g_last_activity_ms = t_ms;
            if (g_light.sub == LightMode::SubMode::PATH_DRAW) {
                if (g_light.extend_path_stroke(tx, ty)) g_dirty = true;
            } else if (g_light.sub == LightMode::SubMode::PICKER) {
                g_light.touch_picker_wheel(tx, ty);
                g_dirty = true;
            }
        } else {
            const int moved = abs(g_cur_x - g_down_x) + abs(g_cur_y - g_down_y);
            if (!g_long_press_fired && moved < 28 && (t_ms - g_finger_down_ms >= LONG_PRESS_MS)) {
                g_long_press_fired = true;
                g_last_activity_ms = t_ms;
                handle_long_press();
            }
        }
    } else if (!down && g_finger_down) {
        g_finger_down = false;
        if (g_light_dragging) {
            g_light_dragging = false;
            haptic_effect(EFFECT_TICK);
            g_dirty = true;
        } else if (!g_long_press_fired) {
            g_last_activity_ms = t_ms;
            const int dx = g_cur_x - g_down_x;
            const int dy = g_cur_y - g_down_y;
            if (abs(dx) >= SWIPE_MIN_PX || abs(dy) >= SWIPE_MIN_PX) {
                handle_swipe(dx, dy);
            } else {
                handle_tap(g_down_x, g_down_y, t_ms);
            }
        }
    }

    // 3. Advance stacked timers, stopwatch, and zen light path
    const int done_slot = g_timers.tick_all(t_ms);
    if (done_slot >= 0) {
        g_timers.active_slot = done_slot;
        g_last_activity_ms = t_ms;
        g_view = View::TIMER;
        screen_on(g_brightness);
        start_done_buzz(t_ms);
        g_dirty = true;
    }

    if (g_light.tick_path(t_ms)) {
        g_last_activity_ms = t_ms;
        screen_on(g_brightness);
        start_done_buzz(t_ms);
        g_dirty = true;
    }

    if (g_done_buzzes_left > 0 && (g_timers.any_completed() || g_light.path_completed) && t_ms >= g_next_done_buzz_ms) {
        haptic_done_cue();
        g_done_buzzes_left--;
        g_next_done_buzz_ms = t_ms + 2000;
        g_flash_until_ms = t_ms + 320;
    }

    const bool flash_now = (g_flash_until_ms > 0 && t_ms < g_flash_until_ms);
    if (flash_now != g_flash_active) {
        g_flash_active = flash_now;
        g_dirty = true;
    }

    if (g_stopwatch.tick(t_ms)) {
        haptic_effect(EFFECT_NOTE, true);
        g_dirty = true;
    }

    if (g_view == View::LIGHT && g_light.sub == LightMode::SubMode::PATH_DRAW &&
        g_light.dur_overlay && t_ms >= g_light.dur_overlay_until_ms) {
        g_light.dur_overlay = false;
        g_dirty = true;
    }

    if (g_view == View::LIGHT && g_light.sub == LightMode::SubMode::GLOW) {
        if (g_light.hud_visible && t_ms >= g_light.hud_until_ms) {
            g_light.hud_visible = false;
            g_dirty = true;
        }
        static int64_t last_path_check_ms = 0;
        static uint16_t last_glow_col = 0xFFFF;
        static int last_glow_prog_deg = -1;
        if (g_light.path_playing && !g_light.path_completed && (t_ms - last_path_check_ms >= 250)) {
            last_path_check_ms = t_ms;
            float prog = 0.0f;
            uint16_t col = g_light.current_color(t_ms, &prog);
            int deg = (int)(prog * 360.0f);
            if (col != last_glow_col || deg != last_glow_prog_deg || g_light.hud_visible) {
                last_glow_col = col;
                last_glow_prog_deg = deg;
                g_dirty = true;
            }
        }
    }

    // 4. Smooth list scroll & switch animations
    if (g_view == View::BATTERY && g_bat_glide.step(g_bat_scroll, (float)g_bat_sel, (uint32_t)t_ms)) g_dirty = true;
    if (switches.moving) g_dirty = true;

    // 5. Refresh battery every 2 s
    if (t_ms - g_last_bat_ms >= 2000) {
        g_last_bat_ms = t_ms;
        if (g_power.read(read_battery_mv(), millis())) g_dirty = true;
    }

    // 6. Render frame
    static int64_t last_sw_draw_ms = 0;
    const int32_t cur_sec = g_timers.current().remaining_seconds();
    const bool timer_changed = (g_view == View::TIMER &&
                                (cur_sec != g_last_rendered_sec ||
                                 g_timers.current().state() != g_last_rendered_state));
    const bool sw_changed = (g_view == View::STOPWATCH && g_stopwatch.running && (t_ms - last_sw_draw_ms >= 100));

    if (!g_screen_sleeping && (g_dirty || timer_changed || sw_changed)) {
        render_frame(t_ms);
        g_last_rendered_sec = cur_sec;
        g_last_rendered_state = g_timers.current().state();
        if (sw_changed) last_sw_draw_ms = t_ms;
        g_dirty = false;
    }

    // 7. Power management
    const int64_t idle_ms = t_ms - g_last_activity_ms;
    const bool any_running = g_timers.any_running() || g_stopwatch.running;

    if (g_sleep_now_requested) {
        g_sleep_now_requested = false;
        if (g_power.external) {
            haptic_standby();
            screen_off();
        } else if (any_running) {
            uint64_t wake_ms = (uint64_t)g_timers.earliest_remaining_ms(t_ms);
            enter_light_sleep(wake_ms);
            int64_t wake_t = now_ms();
            g_last_activity_ms = wake_t;
            arm_wake_swallow(wake_t);
            int d = g_timers.sync_after_sleep(wake_t);
            if (d >= 0) {
                g_timers.active_slot = d;
                g_view = View::TIMER;
                screen_on(g_brightness);
                start_done_buzz(wake_t);
            } else {
                screen_on(g_brightness);
            }
            g_knob_steps.store(0, std::memory_order_relaxed);
            g_dirty = true;
        } else {
            enter_deep_sleep();
        }
        return;
    }

    // Never auto-dim or sleep while in Light mode
    if (g_view == View::LIGHT) {
        delay(15);
        return;
    }

    if (any_running) {
        if (idle_ms >= SCREEN_OFF_MS) {
            const int64_t rem_ms = g_timers.earliest_remaining_ms(t_ms);
            if (!g_power.external) {
                uint64_t wake_ms = (rem_ms > 500) ? (uint64_t)rem_ms : 0;
                if (rem_ms == 0 || rem_ms > 500) {
                    enter_light_sleep(wake_ms);
                    const int64_t wake_t = now_ms();
                    g_last_activity_ms = wake_t;
                    arm_wake_swallow(wake_t);
                    int d = g_timers.sync_after_sleep(wake_t);
                    if (d >= 0) {
                        g_timers.active_slot = d;
                        g_view = View::TIMER;
                        screen_on(g_brightness);
                        start_done_buzz(wake_t);
                    } else {
                        screen_on(g_brightness);
                    }
                    g_knob_steps.store(0, std::memory_order_relaxed);
                    g_dirty = true;
                    return;
                }
            } else if (!g_screen_sleeping) {
                haptic_standby();
                screen_off();
            }
        } else if (idle_ms >= SCREEN_DIM_MS && g_bl_pct > BL_DIM_PCT) {
            set_backlight(BL_DIM_PCT);
            haptic_standby();
        }
    } else {
        if (idle_ms >= DEEP_SLEEP_IDLE_MS && !g_power.external) {
            enter_deep_sleep();
        } else if (idle_ms >= SCREEN_DIM_MS && g_bl_pct > BL_DIM_PCT) {
            set_backlight(BL_DIM_PCT);
            haptic_standby();
        }
    }

    delay(15);
}
