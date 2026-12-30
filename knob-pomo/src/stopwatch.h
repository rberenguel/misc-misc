#pragma once

#include <cstdint>
#include <cstdio>
#include "ui.h"

struct Stopwatch {
    bool running = false;
    int64_t elapsed_ms = 0;
    int64_t start_anchor_ms = 0;

    // Optional gentle milestone nudge in minutes: 0 (Off), 15, 30, 60
    static constexpr int NUDGE_OPTIONS[4] = {0, 15, 30, 60};
    int nudge_idx = 0;
    int last_nudge_mark = 0;

    int nudge_minutes() const { return NUDGE_OPTIONS[nudge_idx]; }

    int64_t total_ms(int64_t now_ms) const {
        return running ? (elapsed_ms + (now_ms - start_anchor_ms)) : elapsed_ms;
    }

    void toggle(int64_t now_ms) {
        if (running) {
            elapsed_ms += (now_ms - start_anchor_ms);
            running = false;
        } else {
            start_anchor_ms = now_ms;
            running = true;
        }
    }

    void reset() {
        running = false;
        elapsed_ms = 0;
        last_nudge_mark = 0;
    }

    bool rotate_nudge(int delta) {
        if (delta == 0) return false;
        int next = (nudge_idx + (delta > 0 ? 1 : -1) + 4) % 4;
        if (next == nudge_idx) return false;
        nudge_idx = next;
        // Re-sync mark so changing nudge doesn't immediately fire past marks
        int mins = nudge_minutes();
        last_nudge_mark = mins > 0 ? (int)(elapsed_ms / ((int64_t)mins * 60000LL)) : 0;
        return true;
    }

    // Returns true when crossing a milestone mark
    bool tick(int64_t now_ms) {
        int mins = nudge_minutes();
        if (!running || mins <= 0) return false;
        int mark = (int)(total_ms(now_ms) / ((int64_t)mins * 60000LL));
        if (mark > last_nudge_mark) {
            last_nudge_mark = mark;
            return true;
        }
        return false;
    }

    void draw(Ui &u, int64_t now_ms, int bat_pct, bool bat_ext) const {
        u.clear();
        const int64_t ms = total_ms(now_ms);
        const int64_t total_s = ms / 1000;
        const int tenths = (int)((ms % 1000) / 100);
        const int hours = (int)(total_s / 3600);
        const int mins = (int)((total_s % 3600) / 60);
        const int secs = (int)(total_s % 60);

        const uint16_t accent = running ? MINT : (ms > 0 ? rgb(255, 209, 102) : GREY);

        // Sweeping 60-second outer ring
        u.arc(180, 180, 170, 7, 0, 360, TRACK);
        const float sweep = (float)(ms % 60000) * 360.0f / 60000.0f;
        if (sweep > 0.5f) {
            u.arc(180, 180, 170, 7, 0, sweep, accent);
        }

        // Subtle top pull-down handle
        u.box(167, 26, 26, 3, 1, rgb(70, 74, 84));

        // Header + nudge indicator
        char hdr[28];
        if (nudge_minutes() > 0) {
            snprintf(hdr, sizeof(hdr), "Stopwatch  %dm nudge", nudge_minutes());
        } else {
            snprintf(hdr, sizeof(hdr), "Stopwatch");
        }
        u.centered(kTiny, 88, hdr, GREY);

        // Main time display
        char time_buf[20];
        if (hours > 0) {
            snprintf(time_buf, sizeof(time_buf), "%d:%02d:%02d", hours, mins, secs);
            u.centered(kMedium, 176, time_buf, running ? WHITE : (ms > 0 ? GREY : WHITE));
        } else {
            snprintf(time_buf, sizeof(time_buf), "%02d:%02d", mins, secs);
            u.centered(kNumber, 176, time_buf, running ? WHITE : (ms > 0 ? GREY : WHITE));
        }

        char sub_buf[12];
        snprintf(sub_buf, sizeof(sub_buf), ".%d", tenths);
        u.centered(kSmall, 208, sub_buf, GREY);

        // Controls
        if (ms > 0 || running) {
            const int cancel_cx = 132, btn_cy = 256;
            u.roundButton(cancel_cx, btn_cy, 31, rgb(48, 46, 54));
            u.stroke(cancel_cx - 8, btn_cy - 8, cancel_cx + 8, btn_cy + 8, 2.0f, WHITE);
            u.stroke(cancel_cx - 8, btn_cy + 8, cancel_cx + 8, btn_cy - 8, 2.0f, WHITE);

            const int play_cx = 216;
            u.roundButton(play_cx, btn_cy, 36, accent);
            if (running) {
                u.stroke(play_cx - 7, btn_cy - 10, play_cx - 7, btn_cy + 10, 3.4f, INK);
                u.stroke(play_cx + 7, btn_cy - 10, play_cx + 7, btn_cy + 10, 3.4f, INK);
            } else {
                for (int i = 0; i <= 18; i++) {
                    u.stroke(play_cx - 6 + i, btn_cy - (18 - i) * 0.6f, play_cx - 6 + i, btn_cy + (18 - i) * 0.6f, 1.0f, INK);
                }
            }
        } else {
            u.centered(kSmall, 256, "Tap to start", GREY);
        }

        char bat_buf[16];
        if (bat_ext) snprintf(bat_buf, sizeof(bat_buf), "USB");
        else if (bat_pct >= 0) snprintf(bat_buf, sizeof(bat_buf), "%d%%", bat_pct);
        else bat_buf[0] = '\0';
        if (bat_buf[0]) u.centered(kTiny, 326, bat_buf, rgb(120, 128, 140));
    }
};
