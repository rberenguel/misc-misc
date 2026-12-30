#pragma once

#include <algorithm>
#include <cstdint>
#include "pomodoro.h"
#include "ui.h"

struct StackedTimers {
    static constexpr int MAX_SLOTS = 3;

    PomodoroTimer slots[MAX_SLOTS];
    int active_slot = 0;

    StackedTimers() {
        slots[0].set_initial_duration_seconds(25 * 60);
        slots[1].set_initial_duration_seconds(10 * 60);
        slots[2].set_initial_duration_seconds(5 * 60);
    }

    PomodoroTimer &current() { return slots[active_slot]; }
    const PomodoroTimer &current() const { return slots[active_slot]; }

    // Count how many slots are running, paused, or completed (non-IDLE)
    int busy_count() const {
        int n = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (slots[i].state() != PomoState::IDLE) n++;
        }
        return n;
    }

    bool any_running() const {
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (slots[i].state() == PomoState::RUNNING) return true;
        }
        return false;
    }

    bool any_completed() const {
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (slots[i].state() == PomoState::COMPLETED) return true;
        }
        return false;
    }

    // Earliest remaining ms across all RUNNING slots (0 if none running)
    int64_t earliest_remaining_ms(int64_t now_ms) const {
        int64_t best = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (slots[i].state() == PomoState::RUNNING) {
                int64_t r = slots[i].remaining_ms(now_ms);
                if (best == 0 || r < best) best = r;
            }
        }
        return best;
    }

    // Tick all slots; returns index of first slot that transitioned to COMPLETED, or -1
    int tick_all(int64_t now_ms) {
        int done_idx = -1;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (slots[i].tick(now_ms) && done_idx < 0) {
                done_idx = i;
            }
        }
        return done_idx;
    }

    // Sync all slots after sleep; returns index of first completed slot, or -1
    int sync_after_sleep(int64_t now_ms) {
        return tick_all(now_ms);
    }

    static uint16_t slot_accent(int slot, PomoState st) {
        if (st == PomoState::COMPLETED) return rgb(76, 175, 80);   // Green
        if (st == PomoState::PAUSED)    return rgb(255, 209, 102); // Amber
        if (slot == 0) {
            return st == PomoState::RUNNING ? rgb(255, 107, 53) : rgb(46, 196, 182); // Coral / Teal
        }
        if (slot == 1) {
            return st == PomoState::RUNNING ? rgb(92, 184, 255) : rgb(78, 150, 220); // Sky blue
        }
        return st == PomoState::RUNNING ? rgb(196, 140, 255) : rgb(158, 118, 215);   // Lavender
    }
};
