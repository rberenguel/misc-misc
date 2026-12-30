#pragma once

#include <cstdint>

enum class PomoState : uint8_t {
    IDLE,
    RUNNING,
    PAUSED,
    COMPLETED,
};

struct PomoRtcState {
    uint32_t magic;
    uint8_t state;
    int32_t selected_seconds;
    int32_t remaining_seconds;
    int64_t sleep_epoch_sec;
};

class PomodoroTimer {
public:
    static constexpr int32_t MIN_MINUTES     = 1;
    static constexpr int32_t MAX_MINUTES     = 90;
    static constexpr int32_t DEFAULT_MINUTES = 25;

    PomodoroTimer();

    void set_initial_duration_seconds(int32_t seconds);
    void restore_from_rtc(const PomoRtcState &rtc, int64_t now_epoch_sec);
    PomoRtcState snapshot_for_rtc() const;

    bool on_rotate(int delta);
    bool on_tap(int64_t now_ms);
    bool on_long_press();

    bool tick(int64_t now_ms);
    bool sync_after_sleep(int64_t now_ms);

    PomoState state() const { return state_; }
    int32_t total_seconds() const { return selected_s_; }
    int32_t remaining_seconds() const;
    int64_t remaining_ms(int64_t now_ms) const;
    int progress_permille(int64_t now_ms) const;

private:
    PomoState state_ = PomoState::IDLE;
    int32_t selected_s_ = DEFAULT_MINUTES * 60;
    int64_t remaining_ms_ = DEFAULT_MINUTES * 60 * 1000LL;
    int64_t target_end_ms_ = 0;
};
