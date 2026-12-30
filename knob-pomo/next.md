# knob-pomo — Next / Maybe

## Maybe
- **Wi-Fi Clock (NTP, no weather):** Lightweight Wi-Fi + NTP time sync so the RTC stays accurate across reboots (useful for daily hard-stop reminders / alarms).
- **Calendar:** Standalone month calendar view (reusing `calendar.h` + `Ui::calendar(...)` already in `src/`), scroll months with the knob.

## Way Later (maybe)
- **Voice memos:** Hold-to-record 16 kHz mono WAV to SD card `/memos` (mic + PCM5100A playback / USB mass storage export).
