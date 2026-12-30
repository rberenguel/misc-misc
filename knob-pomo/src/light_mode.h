#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "ui.h"
#include "color_disks.h"

struct LightMode {
    enum class SubMode : uint8_t {
        PICKER,     // Full-circle HSV color wheel + tap top pill for H/S/V rotary tuning
        PATH_DRAW,  // Full-circle CIELAB/HSV disk for finger-drawn path over N minutes
        GLOW,       // Pure glowing light (static or animating along drawn path); encoder = brightness
    };

    enum class Channel : uint8_t { H = 0, S = 1, V = 2 };

    struct PathPt {
        float nx;  // normalized disk coord [-1, 1]
        float ny;  // normalized disk coord [-1, 1]
    };

    static constexpr int MAX_PATH_PTS = 96;

    // Full-bleed round canvas (fills almost the entire 360x360 round IPS)
    static constexpr int WHEEL_CX = 180;
    static constexpr int WHEEL_CY = 180;
    static constexpr int WHEEL_R  = 172;
    static constexpr int DISK_CX  = 180;
    static constexpr int DISK_CY  = 180;
    static constexpr int DISK_R   = 172;

    // Round-screen-safe floating pill geometry (verified >24px inside bezel at all corners)
    static constexpr int TOP_X = 102, TOP_Y = 36, TOP_W = 156, TOP_H = 34;
    static constexpr int BOT_Y = 286, BOT_H = 36;
    static constexpr int BOT_L_X = 96,  BOT_L_W = 80;
    static constexpr int BOT_R_X = 184, BOT_R_W = 80;

    SubMode sub = SubMode::PICKER;
    Channel ch  = Channel::H;

    // Static HSV color (warm amber-coral default)
    float hue = 28.0f;    // 0..360
    float sat = 0.85f;    // 0..1
    float val = 1.0f;     // 0.1..1.0

    // Path playback state
    bool use_lab = true;          // true = CIELAB (a*, b*), false = HSV disk
    PathPt path[MAX_PATH_PTS];
    int path_len = 0;
    int path_minutes = 15;        // 1..90 min
    bool path_playing = false;
    bool path_completed = false;
    int64_t path_start_ms = 0;

    // HUD auto-hide in GLOW mode + minute-wheel overlay when dialing path duration
    bool hud_visible = true;
    int64_t hud_until_ms = 0;
    bool dur_overlay = false;
    int64_t dur_overlay_until_ms = 0;

    static void blit_disk(uint16_t *fb, const uint16_t *disk) {
        for (int y = 0; y < COLOR_DISK_SIZE; y++) {
            memcpy(fb + (y + COLOR_DISK_OFF) * SCREEN + COLOR_DISK_OFF,
                   disk + y * COLOR_DISK_SIZE,
                   COLOR_DISK_SIZE * sizeof(uint16_t));
        }
    }

    // Hit-test helpers so floating pills never clash with wheel/path touches
    static bool hit_top_pill(int x, int y) {
        return x >= TOP_X - 8 && x <= TOP_X + TOP_W + 8 &&
               y >= TOP_Y - 10 && y <= TOP_Y + TOP_H + 8;
    }
    static bool hit_bot_left(int x, int y) {
        return x >= BOT_L_X - 8 && x <= BOT_L_X + BOT_L_W + 4 &&
               y >= BOT_Y - 8 && y <= BOT_Y + BOT_H + 10;
    }
    static bool hit_bot_right(int x, int y) {
        return x >= BOT_R_X - 4 && x <= BOT_R_X + BOT_R_W + 8 &&
               y >= BOT_Y - 8 && y <= BOT_Y + BOT_H + 10;
    }
    static bool hit_any_pill(int x, int y) {
        return hit_top_pill(x, y) || hit_bot_left(x, y) || hit_bot_right(x, y);
    }

    // --- Color space conversions ---
    static uint16_t hsv_to_rgb565(float h, float s, float v) {
        h = fmodf(h, 360.0f);
        if (h < 0) h += 360.0f;
        s = std::clamp(s, 0.0f, 1.0f);
        v = std::clamp(v, 0.0f, 1.0f);
        float c = v * s;
        float x = c * (1.0f - fabsf(fmodf(h / 60.0f, 2.0f) - 1.0f));
        float m = v - c;
        float r = 0, g = 0, b = 0;
        if (h < 60)       { r = c; g = x; b = 0; }
        else if (h < 120) { r = x; g = c; b = 0; }
        else if (h < 180) { r = 0; g = c; b = x; }
        else if (h < 240) { r = 0; g = x; b = c; }
        else if (h < 300) { r = x; g = 0; b = c; }
        else              { r = c; g = 0; b = x; }
        int R = (int)lroundf((r + m) * 255.0f);
        int G = (int)lroundf((g + m) * 255.0f);
        int B = (int)lroundf((b + m) * 255.0f);
        return rgb(std::clamp(R, 0, 255), std::clamp(G, 0, 255), std::clamp(B, 0, 255));
    }

    static float lab_f_inv(float t) {
        return (t > 0.206893f) ? (t * t * t) : ((t - 16.0f / 116.0f) / 7.787f);
    }

    static float srgb_gamma(float u) {
        u = std::clamp(u, 0.0f, 1.0f);
        return (u <= 0.0031308f) ? (12.92f * u) : (1.055f * powf(u, 1.0f / 2.4f) - 0.055f);
    }

    static uint16_t lab_to_rgb565(float L, float a, float b) {
        float fy = (L + 16.0f) / 116.0f;
        float fx = a / 500.0f + fy;
        float fz = fy - b / 200.0f;
        float X = 0.95047f * lab_f_inv(fx);
        float Y = 1.00000f * lab_f_inv(fy);
        float Z = 1.08883f * lab_f_inv(fz);
        float rl =  3.2406f * X - 1.5372f * Y - 0.4986f * Z;
        float gl = -0.9689f * X + 1.8758f * Y + 0.0415f * Z;
        float bl =  0.0557f * X - 0.2040f * Y + 1.0570f * Z;
        int R = (int)lroundf(srgb_gamma(rl) * 255.0f);
        int G = (int)lroundf(srgb_gamma(gl) * 255.0f);
        int B = (int)lroundf(srgb_gamma(bl) * 255.0f);
        return rgb(std::clamp(R, 0, 255), std::clamp(G, 0, 255), std::clamp(B, 0, 255));
    }

    uint16_t disk_color(float nx, float ny, bool lab_mode) const {
        float r = sqrtf(nx * nx + ny * ny);
        if (r > 1.0f) {
            nx /= r;
            ny /= r;
            r = 1.0f;
        }
        if (lab_mode) {
            return lab_to_rgb565(74.0f, nx * 105.0f, -ny * 105.0f);
        }
        float ang = atan2f(ny, nx) * 57.29578f;
        if (ang < 0) ang += 360.0f;
        return hsv_to_rgb565(ang, r, val);
    }

    // Returns true once when a playing color path finishes its N-minute duration
    bool tick_path(int64_t now_ms) {
        if (!path_playing || path_completed || path_len < 2) return false;
        const int64_t dur_ms = (int64_t)path_minutes * 60000LL;
        if (now_ms - path_start_ms >= dur_ms) {
            path_completed = true;
            hud_visible = true;
            hud_until_ms = now_ms + 15000;
            return true;
        }
        return false;
    }

    uint16_t current_color(int64_t now_ms, float *out_progress = nullptr) const {
        if (out_progress) *out_progress = 0.0f;
        if (!path_playing || path_len < 2) {
            return hsv_to_rgb565(hue, sat, val);
        }
        const float dur_ms = (float)path_minutes * 60000.0f;
        float prog = (float)(now_ms - path_start_ms) / dur_ms;
        if (prog < 0.0f) prog = 0.0f;
        if (prog > 1.0f) prog = 1.0f;
        if (out_progress) *out_progress = prog;

        float fidx = prog * (float)(path_len - 1);
        int i0 = std::clamp((int)floorf(fidx), 0, path_len - 1);
        int i1 = std::min(i0 + 1, path_len - 1);
        float t = fidx - (float)i0;
        float nx = path[i0].nx + (path[i1].nx - path[i0].nx) * t;
        float ny = path[i0].ny + (path[i1].ny - path[i0].ny) * t;
        return disk_color(nx, ny, use_lab);
    }

    void touch_picker_wheel(int x, int y) {
        float dx = (float)(x - WHEEL_CX) / (float)WHEEL_R;
        float dy = (float)(y - WHEEL_CY) / (float)WHEEL_R;
        float r = sqrtf(dx * dx + dy * dy);
        if (r > 1.1f) return;
        sat = std::clamp(r, 0.0f, 1.0f);
        float ang = atan2f(dy, dx) * 57.29578f;
        if (ang < 0) ang += 360.0f;
        hue = ang;
        path_playing = false;
    }

    void begin_path_stroke(int x, int y) {
        float dx = (float)(x - DISK_CX) / (float)DISK_R;
        float dy = (float)(y - DISK_CY) / (float)DISK_R;
        float r = sqrtf(dx * dx + dy * dy);
        if (r > 1.05f) { dx /= r; dy /= r; }
        path_len = 0;
        path[path_len++] = {std::clamp(dx, -1.0f, 1.0f), std::clamp(dy, -1.0f, 1.0f)};
    }

    bool extend_path_stroke(int x, int y) {
        if (path_len == 0 || path_len >= MAX_PATH_PTS) return false;
        float dx = (float)(x - DISK_CX) / (float)DISK_R;
        float dy = (float)(y - DISK_CY) / (float)DISK_R;
        float r = sqrtf(dx * dx + dy * dy);
        if (r > 1.0f) { dx /= r; dy /= r; }
        float dist = hypotf(dx - path[path_len - 1].nx, dy - path[path_len - 1].ny);
        if (dist < 0.045f) return false;
        path[path_len++] = {dx, dy};
        return true;
    }

    void render_direct(uint16_t *fb, int64_t now_ms, int brightness_pct) const {
        Ui u(fb);

        if (sub == SubMode::GLOW) {
            float prog = 0.0f;
            uint16_t col = current_color(now_ms, &prog);
            for (int i = 0; i < SCREEN * SCREEN; i++) fb[i] = col;

            if (path_playing) {
                u.arc(180, 180, 174, 3, 0, 360.0f * prog, WHITE);
            }

            if (hud_visible) {
                u.box(167, 22, 26, 3, 1, INK);

                char info[32];
                if (path_playing && path_completed) {
                    snprintf(info, sizeof(info), "Path done  %d%%", brightness_pct);
                } else if (path_playing) {
                    int rem_s = (int)std::max(0.0f, (1.0f - prog) * path_minutes * 60.0f);
                    snprintf(info, sizeof(info), "%s  %d:%02d  %d%%",
                             use_lab ? "LAB" : "HSV", rem_s / 60, rem_s % 60, brightness_pct);
                } else {
                    snprintf(info, sizeof(info), "Glow  %d%%", brightness_pct);
                }
                u.button(92, 240, 176, 36, 18, CARD);
                u.centered(kTiny, 264, info, WHITE);

                // Round-safe 2-pill dock (x = 96..264)
                u.button(BOT_L_X, BOT_Y, BOT_L_W, BOT_H, BOT_H / 2, CARD);
                u.centeredAt(kTiny, BOT_L_X + BOT_L_W / 2, BOT_Y + 24, "Wheel", WHITE);
                u.button(BOT_R_X, BOT_Y, BOT_R_W, BOT_H, BOT_H / 2, CARD);
                u.centeredAt(kTiny, BOT_R_X + BOT_R_W / 2, BOT_Y + 24, "Path", WHITE);
            }
            return;
        }

        u.clear();

        if (sub == SubMode::PICKER) {
            // Instant 1x1 anti-aliased pre-rendered HSV color wheel blit (<1ms)
            blit_disk(fb, kHsvDisk);

            // Selected color crosshair
            float rad = hue * 0.01745329f;
            int px = WHEEL_CX + (int)lroundf(cosf(rad) * sat * WHEEL_R);
            int py = WHEEL_CY + (int)lroundf(sinf(rad) * sat * WHEEL_R);
            u.disc(px, py, 12, INK);
            u.disc(px, py, 10, WHITE);
            u.disc(px, py, 7, hsv_to_rgb565(hue, sat, val));

            // Floating top pill: tap to cycle H / S / V for rotary encoder
            char hdr[28];
            if (ch == Channel::H)      snprintf(hdr, sizeof(hdr), "H %d deg", (int)lroundf(hue));
            else if (ch == Channel::S) snprintf(hdr, sizeof(hdr), "S %d%%", (int)lroundf(sat * 100));
            else                       snprintf(hdr, sizeof(hdr), "V %d%%", brightness_pct);
            u.button(TOP_X, TOP_Y, TOP_W, TOP_H, TOP_H / 2, CARD);
            u.centered(kTiny, TOP_Y + 23, hdr, WHITE);

            // Round-safe 2-pill bottom dock: [Path] [Glow]
            u.button(BOT_L_X, BOT_Y, BOT_L_W, BOT_H, BOT_H / 2, CARD);
            u.centeredAt(kTiny, BOT_L_X + BOT_L_W / 2, BOT_Y + 24, "Path", WHITE);

            u.button(BOT_R_X, BOT_Y, BOT_R_W, BOT_H, BOT_H / 2, WHITE);
            u.centeredAt(kTiny, BOT_R_X + BOT_R_W / 2, BOT_Y + 24, "Glow", INK);
            return;
        }

        // SubMode::PATH_DRAW — if knob was just turned, show front-style minute picker wheel!
        if (dur_overlay) {
            const uint16_t accent = path_len >= 1
                                        ? disk_color(path[path_len - 1].nx, path[path_len - 1].ny, use_lab)
                                        : rgb(46, 196, 182);
            u.arc(180, 180, 170, 7, 0, 360, TRACK);
            int p = std::clamp((path_minutes * 1000) / 60, 16, 1000);
            u.arc(180, 180, 170, 7, 0, 360.0f * p / 1000.0f, accent);

            u.centered(kSmall, 96, "Path duration", GREY);

            char tbuf[16];
            snprintf(tbuf, sizeof(tbuf), "%02d:00", path_minutes);
            u.centered(kNumber, 182, tbuf, WHITE);

            u.button(124, 244, 112, 44, 22, accent);
            u.centered(kSmall, 273, "OK", INK);
            return;
        }

        // SubMode::PATH_DRAW — instant 1x1 anti-aliased pre-rendered CIELAB / HSV disk blit (<1ms)
        blit_disk(fb, use_lab ? kLabDisk : kHsvDisk);

        // Draw recorded path with dark outline + crisp white core so it pops over any color
        for (int i = 1; i < path_len; i++) {
            float x0 = DISK_CX + path[i - 1].nx * DISK_R;
            float y0 = DISK_CY + path[i - 1].ny * DISK_R;
            float x1 = DISK_CX + path[i].nx * DISK_R;
            float y1 = DISK_CY + path[i].ny * DISK_R;
            u.stroke(x0, y0, x1, y1, 5.2f, INK);
        }
        for (int i = 1; i < path_len; i++) {
            float x0 = DISK_CX + path[i - 1].nx * DISK_R;
            float y0 = DISK_CY + path[i - 1].ny * DISK_R;
            float x1 = DISK_CX + path[i].nx * DISK_R;
            float y1 = DISK_CY + path[i].ny * DISK_R;
            u.stroke(x0, y0, x1, y1, 2.8f, WHITE);
        }
        if (path_len > 0) {
            u.disc(DISK_CX + path[0].nx * DISK_R, DISK_CY + path[0].ny * DISK_R, 7, INK);
            u.disc(DISK_CX + path[0].nx * DISK_R, DISK_CY + path[0].ny * DISK_R, 5, MINT);
            u.disc(DISK_CX + path[path_len - 1].nx * DISK_R, DISK_CY + path[path_len - 1].ny * DISK_R, 7, INK);
            u.disc(DISK_CX + path[path_len - 1].nx * DISK_R, DISK_CY + path[path_len - 1].ny * DISK_R, 5, WHITE);
        }

        // Floating top pill: tap to toggle LAB / HSV, turn knob for N minutes
        char hdr[28];
        snprintf(hdr, sizeof(hdr), "%s  %d min", use_lab ? "LAB" : "HSV", path_minutes);
        u.button(TOP_X, TOP_Y, TOP_W, TOP_H, TOP_H / 2, CARD);
        u.centered(kTiny, TOP_Y + 23, hdr, WHITE);

        // Round-safe 2-pill bottom dock: [Wheel] [Play]
        u.button(BOT_L_X, BOT_Y, BOT_L_W, BOT_H, BOT_H / 2, CARD);
        u.centeredAt(kTiny, BOT_L_X + BOT_L_W / 2, BOT_Y + 24, "Wheel", WHITE);

        u.button(BOT_R_X, BOT_Y, BOT_R_W, BOT_H, BOT_H / 2, path_len >= 2 ? MINT : CARD);
        u.centeredAt(kTiny, BOT_R_X + BOT_R_W / 2, BOT_Y + 24, "Play", path_len >= 2 ? INK : GREY);
    }
};
