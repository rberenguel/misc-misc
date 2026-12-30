# knob-pomo

Standalone Pomodoro timer, stacked timers, stopwatch, and zen color-path desk light firmware for the **Waveshare ESP32-S3-Knob-Touch-LCD-1.8** (`ESP32-S3R8` + `ST77916` 360×360 round QSPI IPS + `CST816S` touch + `TI DRV2605` LRA haptics).

Built with PlatformIO (`framework = arduino`) directly on the proven display, anti-aliased canvas UI, battery curve, and hardware stack from **[TimeLincoln/desk-knob](https://github.com/TimeLincoln/desk-knob)**.

---

## Navigation

One clean horizontal strip — zero launchers, zero clutter:

```text
[Light / Zen Path]  <->  [Stopwatch]  <->  [Pomodoro (default)]  <->  [Timer 2]  <->  [Timer 3]
```

- **Swipe down from top** (or tap the top handle) → **Quick Settings** (`Bright`, `Haptic`, `Flip 180°`, `Sleep`, `Battery` details).
- **Tap bottom `USB` / `XX%`** → **Battery Details** directly.

---

## Features

- **Pomodoro & Stacked Timers (`src/pomodoro.*`, `src/stacked_timers.h`)**
  - Clean round dial (`1–90 min` in 1-minute rotary steps; remembers your previous duration across reboots and deep sleep; manual start/stop with no automated break chaining).
  - Run up to **3 concurrent countdown timers** (`Pomodoro`, `Timer 2`, `Timer 3`) — active timers render as concentric colored arcs and wake on the earliest deadline.
  - Distinct **4× repeating LRA haptic completion burst** (stops immediately when dismissed or rotated).
- **Stopwatch (`src/stopwatch.h`)**
  - Elapsed time (`MM:SS.d` / `H:MM:SS`) with sweeping 60-second arc and optional rotary-selectable gentle haptic milestone nudges (`Off`, `15m`, `30m`, `60m`).
- **Zen Path Light Mode (`src/light_mode.h`, `src/color_disks.h`)**
  - **HSV Color Wheel:** Full-bleed pre-rendered `344×344` anti-aliased HSV wheel; touch/drag to pick color, tap the top pill to cycle `H / S / V` for the rotary encoder, tap **Glow** for a pure full-screen lamp (encoder = live brightness; HUD auto-hides; screen stays awake).
  - **Drawn Color Path (CIELAB / HSV):** Drag your finger across a full-circle CIELAB or HSV disk (tap top pill to toggle `LAB` / `HSV`), turn the knob to open the front-style minute wheel (`1–90 min`), and tap **Play** — the lamp drifts smoothly along your drawn color trajectory over `N` minutes and fires the same **4× haptic completion bursts** when finished.
- **Quick Settings & Battery Details (`src/power.h`)**
  - Brightness dial (`5–100%`), Haptics toggle, 180° screen/touch Flip, Sleep Now, outer battery ring, and full Battery Details view (Status, %, Voltage, Time on battery, Drain %/hr, Time left).

---

## Controls & Gestures

| Gesture / Input | Action |
|---|---|
| **Turn knob** | Adjust minutes (`±1 min`), stopwatch nudge interval, Light `H/S/V`, Path duration wheel, or live lamp brightness |
| **Tap center** | Start / Pause / Resume / Dismiss (Timer & Stopwatch) or toggle Glow HUD |
| **Tap `X` / Long-press** | Cancel / Reset active timer or stopwatch |
| **Swipe left / right** | Slide across `Light` ←→ `Stopwatch` ←→ `Pomodoro` ←→ `Timer 2` ←→ `Timer 3` *(in Light Wheel/Path, swipe left from the right edge or top/bottom strip to return to Stopwatch)* |
| **Swipe down from top** (or tap top handle) | Open **Quick Settings** (`Bright`, `Haptic`, `Flip`, `Sleep`, `Battery`) |
| **Tap bottom `USB` / `XX%`** | Open **Battery Details** directly |

> **Wake-tap protection:** When the screen is dimmed (`15%`) or asleep, the first tap or knob turn strictly wakes the screen and is swallowed so it never accidentally pauses or dismisses a running timer.

---

## Power & Sleep Design

- **8 s idle:** Backlight dims to `15%`, DRV2605 enters standby.
- **18 s idle while running (on battery):** Backlight off, ST77916 `DISPOFF`/`SLPIN`, `gpio_sleep_sel_dis()` on peripheral pins, `esp_light_sleep_start()` waking on touch (`GPIO9`), knob (`GPIO7`/`8`), or earliest timer deadline. *(On USB cable, turns the screen off without dropping USB serial.)*
- **2 min idle (on battery):** Saves state in `RTC_DATA_ATTR` + NVS and enters `esp_deep_sleep_start()`, waking on touch or knob.
- **Light Mode:** Keeps the screen awake while acting as a desk lamp; only pushes QSPI frames when the RGB565 color or progress degree actually changes.

---

## Build & Flash

### 1. Primary MCU (`ESP32-S3`)

Plug in USB-C in the orientation that enumerates as Espressif USB JTAG/Serial (`VID:PID=303A:1001`, e.g. `/dev/cu.usbmodem*` on macOS):

```zsh
cd knob-pomo
pio run
pio run -t upload --upload-port /dev/cu.usbmodem11201
pio device monitor --port /dev/cu.usbmodem11201
```

### 2. Secondary MCU Deep-Sleep Stub (`u4wdh-sleep/` — Recommended for Battery Life)

The Waveshare board includes a second chip (**`ESP32-U4WDH`**) running factory Bluetooth-speaker firmware that continues drawing battery power even when the `ESP32-S3` is in deep sleep. Flip the USB-C plug **180° at the knob end** so it enumerates as the WCH UART bridge (`VID=1A86`, e.g. `/dev/cu.wchusbserial*` on macOS; use a USB-A-to-USB-C cable if a C-to-C cable doesn't toggle the board's CH445P mux):

```zsh
# Optional: back up the 4 MB factory firmware first (115200 baud avoids macOS WCH buffer drops)
esptool --port /dev/cu.wchusbserial1120 --baud 115200 read-flash 0 0x400000 ~/esp32-u4wdh-factory-4MB.bin

# Flash the minimal deep-sleep stub (~10 uA standby)
cd knob-pomo/u4wdh-sleep
pio run -t upload --upload-port /dev/cu.wchusbserial1120
```

Then flip the USB-C plug back to return to the `ESP32-S3`.

---

## Hardware Pinout (Waveshare ESP32-S3-Knob-Touch-LCD-1.8)

| Peripheral | Pins / Details |
|---|---|
| **Display (ST77916 QSPI, 360×360)** | `SCK=13`, `CS=14`, `D0=15`, `D1=16`, `D2=17`, `D3=18`, `RST=21`, `BL=47` (11-bit PWM @ 19.5 kHz) |
| **Touch (CST816S, I²C `0x15`)** | `SDA=11`, `SCL=12`, `INT=9` (RTC wake), `RST=10` |
| **Rotary Knob** | `CW=8`, `CCW=7` (active-LOW pulse lines per detent, both RTC wake-capable) |
| **Haptics (TI DRV2605, I²C `0x5A`)** | Shared `SDA=11`, `SCL=12`; LRA ROM library 6 |
| **Battery ADC** | `GPIO1` (2× resistor divider; `> 4350 mV` indicates USB power) |

---

## Credits & Acknowledgements

Huge thanks to **[TimeLincoln/desk-knob](https://github.com/TimeLincoln/desk-knob)**, which served as the direct hardware and UI foundation for this project:
- Verified Waveshare 1.8" pinout, `Arduino_ST77916` (`st77916_150_init_operations`) + triple-buffered QSPI DMA driver (`display.h`), anti-aliased framebuffer UI & tile-diff renderer (`ui.h`, `canvas.h`, `font*.h`), and calibrated battery curve (`power.h`).
- Crucial real-hardware discoveries: dedicated active-LOW CW/CCW knob pulse pins (`GPIO8`/`GPIO7`), `gpio_sleep_sel_dis()` light-sleep pin preservation, and the **secondary `ESP32-U4WDH` chip architecture & flipped-USB-C flashing method** that made multi-day standby battery life possible.

See [next.md](next.md) for future ideas (NTP Wi-Fi clock, calendar, and voice memos).
