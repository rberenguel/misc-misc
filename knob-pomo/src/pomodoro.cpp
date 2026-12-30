#include "pomodoro.h"
#include <algorithm>

PomodoroTimer::PomodoroTimer() = default;

void PomodoroTimer::set_initial_duration_seconds(int32_t seconds) {
    selected_s_ = std::clamp<int32_t>(seconds, MIN_MINUTES * 60, MAX_MINUTES * 60);
    // Round to nearest whole minute
    selected_s_ = ((selected_s_ + 30) / 60) * 60;
    selected_s_ = std::clamp<int32_t>(selected_s_, MIN_MINUTES * 60, MAX_MINUTES * 60);
    state_ = PomoState::IDLE;
    remaining_ms_ = static_cast<int64_t>(selected_s_) * 1000LL;
}

void PomodoroTimer::restore_from_rtc(const PomoRtcState &rtc, int64_t now_epoch_sec) {
    set_initial_duration_seconds(rtc.selected_seconds);

    if (rtc.state == static_cast<uint8_t>(PomoState::RUNNING) && rtc.remaining_seconds > 0) {
        int64_t elapsed = (rtc.sleep_epoch_sec > 0 && now_epoch_sec >= rtc.sleep_epoch_sec)
                              ? (now_epoch_sec - rtc.sleep_epoch_sec)
                              : 0;
        int64_t rem = static_cast<int64_t>(rtc.remaining_seconds) - elapsed;
        if (rem <= 0) {
            state_ = PomoState::COMPLETED;
            remaining_ms_ = 0;
        } else {
            state_ = PomoState::PAUSED;
            remaining_ms_ = rem * 1000LL;
        }
    }
}

PomoRtcState PomodoroTimer::snapshot_for_rtc() const {
    PomoRtcState rtc = {};
    rtc.state = static_cast<uint8_t>(state_);
    rtc.selected_seconds = selected_s_;
    rtc.remaining_seconds = remaining_seconds();
    return rtc;
}

bool PomodoroTimer::on_rotate(int delta) {
    if (delta == 0) return false;

    if (state_ == PomoState::IDLE || state_ == PomoState::COMPLETED) {
        state_ = PomoState::IDLE;
        int32_t cur_min = selected_s_ / 60;
        int32_t next_min = std::clamp<int32_t>(cur_min + delta, MIN_MINUTES, MAX_MINUTES);
        int32_t next_s = next_min * 60;
        if (next_s == selected_s_) return false;
        selected_s_ = next_s;
        remaining_ms_ = static_cast<int64_t>(selected_s_) * 1000LL;
        return true;
    }

    if (state_ == PomoState::PAUSED) {
        int64_t next_ms = std::clamp<int64_t>(
            remaining_ms_ + static_cast<int64_t>(delta) * 60 * 1000LL,
            MIN_MINUTES * 60 * 1000LL,
            MAX_MINUTES * 60 * 1000LL
        );
        if (next_ms == remaining_ms_) return false;
        remaining_ms_ = next_ms;
        if (remaining_ms_ > static_cast<int64_t>(selected_s_) * 1000LL) {
            selected_s_ = static_cast<int32_t>((remaining_ms_ + 999) / 1000);
        }
        return true;
    }

    return false;
}

bool PomodoroTimer::on_tap(int64_t now_ms) {
    switch (state_) {
        case PomoState::IDLE:
            remaining_ms_ = static_cast<int64_t>(selected_s_) * 1000LL;
            target_end_ms_ = now_ms + remaining_ms_;
            state_ = PomoState::RUNNING;
            return true;

        case PomoState::RUNNING:
            remaining_ms_ = std::max<int64_t>(0, target_end_ms_ - now_ms);
            state_ = PomoState::PAUSED;
            return true;

        case PomoState::PAUSED:
            target_end_ms_ = now_ms + remaining_ms_;
            state_ = PomoState::RUNNING;
            return true;

        case PomoState::COMPLETED:
            state_ = PomoState::IDLE;
            remaining_ms_ = static_cast<int64_t>(selected_s_) * 1000LL;
            return true;
    }
    return false;
}

bool PomodoroTimer::on_long_press() {
    if (state_ == PomoState::RUNNING || state_ == PomoState::PAUSED ||
        state_ == PomoState::COMPLETED) {
        state_ = PomoState::IDLE;
        remaining_ms_ = static_cast<int64_t>(selected_s_) * 1000LL;
        return true;
    }
    return false;
}

bool PomodoroTimer::tick(int64_t now_ms) {
    if (state_ != PomoState::RUNNING) return false;

    int64_t rem = target_end_ms_ - now_ms;
    if (rem <= 0) {
        remaining_ms_ = 0;
        state_ = PomoState::COMPLETED;
        return true;
    }
    remaining_ms_ = rem;
    return false;
}

bool PomodoroTimer::sync_after_sleep(int64_t now_ms) {
    return tick(now_ms);
}

int32_t PomodoroTimer::remaining_seconds() const {
    if (remaining_ms_ <= 0) return 0;
    return static_cast<int32_t>((remaining_ms_ + 999) / 1000);
}

int64_t PomodoroTimer::remaining_ms(int64_t now_ms) const {
    if (state_ == PomoState::RUNNING) {
        return std::max<int64_t>(0, target_end_ms_ - now_ms);
    }
    return remaining_ms_;
}

int PomodoroTimer::progress_permille(int64_t now_ms) const {
    if (selected_s_ <= 0) return 0;
    if (state_ == PomoState::IDLE) {
        // Fill ring proportionally up to 60 min (clamped 100% for 60..90 min)
        int p = static_cast<int>((static_cast<int64_t>(selected_s_) * 1000) / (60 * 60));
        return std::clamp(p, 16, 1000);
    }
    if (state_ == PomoState::COMPLETED) {
        return 0;
    }
    int64_t rem = remaining_ms(now_ms);
    int64_t total_ms = static_cast<int64_t>(selected_s_) * 1000LL;
    int p = static_cast<int>((rem * 1000) / total_ms);
    return std::clamp(p, 0, 1000);
}
