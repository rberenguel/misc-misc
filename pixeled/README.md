# Pixeled — Canon IXUS 30 & PowerShot S90 Pixel-Art Firmware Mod

Stripped CHDK C port / dedicated pixel-art camera firmware mod for legacy Canon compacts (**Canon Digital IXUS 30 / PowerShot SD200** and **Canon PowerShot S90**, with `s95` support), inspired by [Tesseŀla](https://github.com/rberenguel/tessella).

## Verified Hardware Targets

| Camera | Platform / Sub | CPU / OS | Notes |
|---|---|---|---|
| **Canon IXUS 30 (SD200)** | `ixus30_sd200` / `100k` | DIGIC II / VxWorks | Pocketable; `DISKBOOT.BIN` must stay `< 136 KB`; FAT16 ≤2 GB card |
| **Canon PowerShot S90** | `s90` / `100c` | DIGIC 4 / DryOS R39 | 3" `720px` overlay, `240×180` high-res grid, ~3 FPS preview, **front lens ring** (`0xC0240306`) switches palettes, **rear jog dial** adjusts EV; FAT16 ≤4 GB bootable card |

## Features

- **Zero floats, zero `malloc`:** Pure integer/fixed-point C99 core (~75 KB static workspace).
- **3 Quantization Modes (`DOWN`):**
  - `KMEAN`: Tesseŀla integer K-means + Rec. 601 luminance-rank mapping
  - `BAYER`: 8×8 Bayer ordered dithering
  - `ATKIN`: Atkinson error-diffusion dithering (crisp on faces & multi-hue palettes)
- **Resolutions (`UP`, exact 4:3 square pixels):** `240×180` ↔ `120×90` (`720×588` output on both S90 and IXUS 30).
- **Auto-boot into Pixel Mode:** Boots straight into Pixeled on power-on (no need to press `PRINT`/`S`; tap `PRINT`/`S` only if you want to temporarily exit to native Canon UI).
- **Live / On-Demand Preview (`SET`):** On S90 cycles `[3FPS]` → `[FRZ]` → `[RAW]`; on IXUS 30 toggles `[RAW]` (30fps viewfinder) ↔ `[FRZ]` (freshly re-rendered preview).
- **Visual Palette Picker (`MENU`):** Scrollable list with names + color swatches (`UP`/`DOWN` ±1, `LEFT`/`RIGHT`/ring ±6, `SET` confirm).
- **Built-in Play Gallery:** Slide physical mode switch to **Play** in ALT mode to browse saved `A/DCIM/100PIXEL/PIX_XXXX.BMP` photos (`LEFT`/`RIGHT`/ring).
- **Fast Lossless Output:** 8-bit indexed `.BMP` with exact 24-bit Lospec palette & 48px bottom swatch strip written via Canon's DMA-safe `fopen`/`fwrite`.

## Controls (Auto-boots into Pixel Mode; `PRINT` / `S` toggles native Canon UI)

| Control | Action |
|---|---|
| `LEFT` / `RIGHT` / S90 front ring | Previous / Next palette (or browse in Play Gallery) |
| S90 rear jog dial | Adjust exposure compensation (`±1/3 EV`, `-2.0` to `+2.0 EV`) |
| `MENU` | Open visual Palette Picker |
| `UP` | Toggle resolution (`240×180` ↔ `120×90`) |
| `DOWN` | Cycle quantization (`KMEAN` → `BAYER` → `ATKIN`) |
| `SET` | S90: `[3FPS]` → `[FRZ]` → `[RAW]`; IXUS 30: `[RAW]` ↔ `[FRZ]` (re-rendered) |
| `SHUTTER` | Save `.BMP` to `A/DCIM/100PIXEL/` (blue LED blinks while writing) |

## Building

CHDK itself is **not** vendored in this repo — `chdk/build_chdk.sh` fetches the `ioma8/chdk` mirror tarball into `build/chdk_src/` (gitignored) on demand, or uses `CHDK_DIR=/path/to/chdk` if set.

```sh
# Regenerate all 31 palettes from Tesseŀla
python3 tools/gen_palettes.py ~/code/tessella/palettes src/palettes.c

# Build stripped DISKBOOT.BIN
./chdk/build_chdk.sh ixus30_sd200 100k   # -> build/DISKBOOT_ixus30_sd200_100k.BIN
./chdk/build_chdk.sh s90 100c            # -> build/DISKBOOT_s90_100c.BIN

# Offline host simulator & ARM946E-S compile check
make test
make arm-check
```

## Layout

```
pixeled/
├── Makefile                 # Host simulator, tests, and ARM946E-S compile check
├── src/                     # Platform-independent C99 integer-only core
│   ├── pixeled.h            # Public API & fixed-size workspace
│   ├── palettes.h/.c        # 31 Tesseŀla Lospec palettes
│   ├── quantizer.c          # UYVYYY→RGB, downsampler, K-means, Bayer, Atkinson
│   └── bmp_writer.c         # Zero-malloc 8-bit indexed BMP writer + palette strip
├── chdk/                    # CHDK integration layer (IXUS 30 / S90 / S95)
│   ├── pixeled_hal.h        # Hardware abstraction (viewport, overlay, keys, FS)
│   ├── pixeled_hal_chdk.c   # CHDK HAL (480p video, 720px DIGIC 4, S90 front ring, Play gallery)
│   ├── pixeled_chdk.c       # Main loop, 1-FPS preview, Palette Picker, Play gallery
│   ├── localbuildconf.inc   # Stripped CHDK config
│   └── build_chdk.sh        # Automated CHDK tarball fetch, patch & DISKBOOT.BIN build
├── tools/
│   └── gen_palettes.py      # Pure-stdlib PNG → C palette table generator
└── sim/
    └── sim_main.c           # Offline macOS/Linux simulator (fake UYVYYY viewport)
```

## SD Card Setup (macOS)

Both IXUS 30 (VxWorks) and PowerShot S90 (DryOS R39) autoboot `DISKBOOT.BIN` from a **locked FAT16 SD card** (≤2 GB for IXUS 30, ≤4 GB for S90) with `BOOTDISK` at byte offset `64`:

```sh
# Replace diskN with your SD card from `diskutil list external`
diskutil eraseDisk "MS-DOS FAT16" PIXELED MBRFormat /dev/diskN
diskutil unmount /dev/diskNs1
sudo dd if=/dev/rdiskNs1 of=/tmp/bootsec.bin bs=512 count=1
printf "BOOTDISK" | sudo dd of=/tmp/bootsec.bin bs=1 seek=64 conv=notrunc
sudo dd if=/tmp/bootsec.bin of=/dev/rdiskNs1 bs=512 count=1
sudo rm /tmp/bootsec.bin
diskutil mount /dev/diskNs1
cp build/DISKBOOT_s90_100c.BIN /Volumes/PIXELED/DISKBOOT.BIN   # or DISKBOOT_ixus30_sd200_100k.BIN
diskutil eject /dev/diskN
# Flip the SD card's physical write-protect switch to LOCKED before inserting!
```

## Sample Photos

![Canon PowerShot S90 desk shot with NA16 palette](samples/s90-na16-desk.png)

*Canon PowerShot S90 (`240×180`, `KMEAN`, `NA16` palette, 3× upscaled to `720×588` with palette strip).*

### Quantization / Dithering Comparison (`Golden Flame`, Canon PowerShot S90)

| `KMEAN` (K-means) | `BAYER` (8×8 Ordered) | `ATKIN` (Atkinson) |
|---|---|---|
| ![Golden Flame K-means](samples/s90-golden-flame-kmeans.png) | ![Golden Flame Bayer](samples/s90-golden-flame-bayer.png) | ![Golden Flame Atkinson](samples/s90-golden-flame-atkinson.png) |

## License & Credits

- **Pixeled source code:** [MIT License](LICENSE). Note that compiled `DISKBOOT.BIN` binaries linked against [CHDK](https://chdk.fandom.com/) are governed by CHDK's **GPL-2.0** license.
- **Palettes:** Sourced from the fantastic collection at [LOSPEC](https://lospec.com/palette-list) (via [Tesseŀla](https://github.com/rberenguel/tessella)). You can see the full list with links to each in Lospec [here](https://www.mostlymaths.net/tessella/palettes.html).
