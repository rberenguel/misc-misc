#!/usr/bin/env bash
set -euo pipefail

# Build a stripped CHDK DISKBOOT.BIN for Canon IXUS 30 (ixus30_sd200), PowerShot S95 (s95),
# or PowerShot S90 (s90) with the Pixeled C99 engine integrated into core/.
#
# Usage:
#   ./chdk/build_chdk.sh [PLATFORM] [PLATFORMSUB]
#   e.g.: ./chdk/build_chdk.sh ixus30_sd200 100k
#         ./chdk/build_chdk.sh s95 100k
#
# Prerequisites:
#   - arm-none-eabi-gcc in PATH (already installed via Homebrew)
#   - curl + tar (built into macOS) OR an existing CHDK source tree at CHDK_DIR

PLATFORM="${1:-ixus30_sd200}"
PLATFORMSUB="${2:-100k}"
CHDK_TARBALL_URL="${CHDK_TARBALL_URL:-https://github.com/ioma8/chdk/archive/refs/heads/master.tar.gz}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PIXELED_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
CHDK_DIR="${CHDK_DIR:-${PIXELED_DIR}/build/chdk_src}"
OUT_DIR="${PIXELED_DIR}/build"

echo "==> 1. Checking CHDK source at ${CHDK_DIR}"
if [ ! -d "${CHDK_DIR}/platform/${PLATFORM}" ]; then
    rm -rf "${CHDK_DIR}"
    mkdir -p "${CHDK_DIR}"
    echo "Downloading CHDK mirror tarball from ${CHDK_TARBALL_URL}..."
    curl -fL "${CHDK_TARBALL_URL}" | tar -xz --strip-components=1 -C "${CHDK_DIR}"
fi

echo "==> 2. Applying stripped localbuildconf.inc"
cp "${SCRIPT_DIR}/localbuildconf.inc" "${CHDK_DIR}/localbuildconf.inc"

echo "==> 3. Syncing Pixeled C99 sources into CHDK core/"
rm -rf "${CHDK_DIR}/core/pixeled" "${CHDK_DIR}/core/Makefile"
cp "${PIXELED_DIR}/src/pixeled.h"        "${CHDK_DIR}/core/pixeled.h"
cp "${PIXELED_DIR}/src/palettes.h"       "${CHDK_DIR}/core/palettes.h"
cp "${PIXELED_DIR}/src/palettes.c"       "${CHDK_DIR}/core/pixeled_palettes.c"
cp "${PIXELED_DIR}/src/quantizer.c"      "${CHDK_DIR}/core/pixeled_quantizer.c"
cp "${PIXELED_DIR}/src/bmp_writer.c"     "${CHDK_DIR}/core/pixeled_bmp_writer.c"
cp "${SCRIPT_DIR}/pixeled_hal.h"         "${CHDK_DIR}/core/pixeled_hal.h"
cp "${SCRIPT_DIR}/pixeled_chdk.c"        "${CHDK_DIR}/core/pixeled_chdk.c"
cp "${SCRIPT_DIR}/pixeled_hal_chdk.c"    "${CHDK_DIR}/core/pixeled_hal_chdk.c"

# Fix relative includes inside CHDK core/
sed -i '' 's|#include "../src/|#include "|g' \
    "${CHDK_DIR}/core/pixeled_chdk.c" \
    "${CHDK_DIR}/core/pixeled_hal.h"

echo "==> 4. Patching CHDK platform/makefile_sub.inc & core/main.c (idempotent)"
python3 - "${CHDK_DIR}/platform/makefile_sub.inc" <<'PYEOF'
import sys
path = sys.argv[1]
with open(path, "r", encoding="utf-8") as f:
    src = f.read()
target = "firmware_crc_data.thm.o"
add = ("firmware_crc_data.thm.o \\\n"
       "     pixeled_palettes.thm.o pixeled_quantizer.thm.o pixeled_bmp_writer.thm.o \\\n"
       "     pixeled_chdk.thm.o pixeled_hal_chdk.thm.o")
src = src.replace("pixeled_quantizer.o", "pixeled_quantizer.thm.o")
src = src.replace("pixeled_hal_chdk.o", "pixeled_hal_chdk.thm.o")
if target in src and "pixeled_quantizer.thm.o" not in src:
    src = src.replace(target, add, 1)
with open(path, "w", encoding="utf-8") as f:
    f.write(src)
print("Configured compact Thumb Pixeled objects in platform/makefile_sub.inc")
PYEOF

python3 - "${CHDK_DIR}/core/main.c" <<'PYEOF'
import sys
path = sys.argv[1]
with open(path, "r", encoding="utf-8") as f:
    src = f.read()
decl = "extern int pix_hal_is_active(void);\nextern void pixeled_chdk_step(void);\n"
if "pix_hal_is_active" not in src:
    src = decl + src
# Replace bare gui_redraw() + pixeled_chdk_step() so CHDK doesn't draw/flicker over Pixeled
old_block = "                gui_redraw();\n        pixeled_chdk_step();"
new_block = ("                if (!pix_hal_is_active()) gui_redraw();\n"
             "                pixeled_chdk_step();")
if old_block in src:
    src = src.replace(old_block, new_block, 1)
    print("Gated gui_redraw() behind !pix_hal_is_active() in core/main.c")
elif "pixeled_chdk_step();" not in src and "gui_redraw();" in src:
    src = src.replace("gui_redraw();", new_block, 1)
    print("Hooked gated gui_redraw() + pixeled_chdk_step() into core/main.c")
# Silence "missing modules" banner for standalone stripped DISKBOOT.BIN
old_mod = 'int no_modules_flag = stat("A/CHDK/MODULES/FSELECT.FLT",0) ? 1 : 0 ;'
if old_mod in src:
    src = src.replace(old_mod, "int no_modules_flag = 0;", 1)
    print("Silenced missing-modules warning in core/main.c")
with open(path, "w", encoding="utf-8") as f:
    f.write(src)
PYEOF

python3 - "${CHDK_DIR}/core/gui.c" <<'PYEOF'
import sys
path = sys.argv[1]
with open(path, "r", encoding="utf-8") as f:
    src = f.read()
if "pixeled_chdk_kbd_process" not in src:
    target = "int gui_chdk_kbd_process()\n{\n"
    repl = ("extern int pixeled_chdk_kbd_process(void);\n"
            "int gui_chdk_kbd_process()\n{\n"
            "    if (pixeled_chdk_kbd_process()) return 0;\n")
    if target not in src:
        raise SystemExit("ERROR: Could not find gui_chdk_kbd_process() in core/gui.c")
    src = src.replace(target, repl, 1)
    print("Hooked pixeled_chdk_kbd_process() into core/gui.c")
if "pixeled_chdk_menu_btn" not in src:
    target = "void gui_chdk_kbd_process_menu_btn()\n{\n"
    repl = ("extern int pixeled_chdk_menu_btn(void);\n"
            "void gui_chdk_kbd_process_menu_btn()\n{\n"
            "    if (pixeled_chdk_menu_btn()) return;\n")
    if target not in src:
        raise SystemExit("ERROR: Could not find gui_chdk_kbd_process_menu_btn() in core/gui.c")
    src = src.replace(target, repl, 1)
    print("Hooked pixeled_chdk_menu_btn() into core/gui.c")
with open(path, "w", encoding="utf-8") as f:
    f.write(src)
PYEOF

echo "==> 5. Compiling stripped DISKBOOT.BIN for ${PLATFORM} / ${PLATFORMSUB}"
mkdir -p "${CHDK_DIR}/bin" "${CHDK_DIR}/CHDK/MODULES"
MAKE_BIN="$(command -v gmake || command -v make)"
EXTRA_MAKE_ARGS=""
if [ -x "${CHDK_DIR}/tools/pakwif" ]; then
    EXTRA_MAKE_ARGS="SKIP_TOOLS=1"
fi
"${MAKE_BIN}" -C "${CHDK_DIR}" ${EXTRA_MAKE_ARGS} PLATFORM="${PLATFORM}" PLATFORMSUB="${PLATFORMSUB}" fir

mkdir -p "${OUT_DIR}"
OUT_BIN="${OUT_DIR}/DISKBOOT_${PLATFORM}_${PLATFORMSUB}.BIN"
cp "${CHDK_DIR}/bin/DISKBOOT.BIN" "${OUT_BIN}"
ls -lh "${OUT_BIN}"
echo "Done! Copy ${OUT_BIN} as DISKBOOT.BIN to a bootable SD card (lock switch ON)."
