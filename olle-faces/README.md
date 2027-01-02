# olle-faces

Custom watchfaces for the [Ollee Watch](https://www.olleewatch.com) built with **Ollee Watch Forge**.

## Faces

- [**`pomodoro.js`**](pomodoro.js) ([minified](pomodoro.min.js)) — Custom Pomodoro timer cycling between `1, 3, 5, 25, 50` minutes (defaults to `25` on open). **L** cycles presets (or flashes backlight while running), **A** starts/pauses/resumes, hold **A** when idle starts in **silent mode** (`SL`, no beep, 4× backlight flash), hold **A** while running/paused resets, **A + L** toggles silent mode mid-session. Normal mode finishes with a single `beep()` and a brief backlight flash.
- [**`mark.js`**](mark.js) ([minified](mark.min.js)) — Silent timestamp logger and non-intrusive elapsed-time watch face (keeps up to 12 marks in RAM, with `d1`–`99` day display in the small digits and optional 2-char labels). **A** stamps a new mark, hold **A** clears all marks, **L** steps through marks, hold **L** toggles elapsed (`LAP`) vs. wall-clock time, **A + L** edits the 2-char label (A/L cycles chars, hold A or L accepts).
- [**`events.js`**](events.js) ([minified](events.min.js)) — Persistent event countdown / count-up backed by `Ollee.databank()` (and optional hardcoded `EXTRA` entries). Format entries as `YYYYMMDD LABEL` (day precision) or `YYYYMMDDHHMM LABEL` (minute precision); future dates count down (`LAP` off) and past dates count up (`LAP` on). **L** cycles events (briefly showing/scrolling the label), **A** cycles time / label / date (`YYMMDD`), hold **A** or **L** reloads the databank.

## Resources

- [Ollee Watch Forge Emulator](https://github.com/olleewatch/forge_emulator) ([Quickstart](https://github.com/olleewatch/forge_emulator#quickstart))
- [Forge Documentation](https://github.com/olleewatch/forge_emulator/blob/main/docs/index.md) · [API Reference](https://github.com/olleewatch/forge_emulator/blob/main/docs/api/README.md) · [Deploying to your watch](https://github.com/olleewatch/forge_emulator/blob/main/docs/guides/deploying-to-watch.md)

## Other Pomodoro Projects

- [Pomo](https://github.com/rberenguel/pomo) — M5Stack Core2 Pomodoro timer with rotation control.
- [BLE Blinker](https://github.com/rberenguel/blinker-v2) — Rhythmic visual Pomodoro timer on an ESP32-C3 circular TFT with Web Bluetooth control.
- [knob-pomo](https://github.com/rberenguel/misc-misc/tree/main/knob-pomo) — Rotary Pomodoro, stacked timers, stopwatch, and zen light firmware for the Waveshare ESP32-S3-Knob-Touch-LCD-1.8.
