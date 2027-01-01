/*
 * CHDK integration loop for Canon IXUS 30 (ixus30_sd200), PowerShot S95 (s95),
 * and PowerShot S90 (s90).
 *
 * Dedicated Pixel Camera workflow (in CHDK ALT mode):
 *   Record mode:
 *     - Default:        Clean 30fps viewfinder + top-left Pixeled HUD (160x120)
 *     - MENU:           Open visual Palette Picker (swatches + names; UP/DN ±1, L/R ±6, SET pick)
 *     - SET:            Toggle on-demand pixelated preview ([PREV] <-> [LIVE])
 *     - LEFT / RIGHT:   Quick-cycle palette (re-renders if in [PREV])
 *     - UP:             Toggle resolution (160x120 <-> 80x60)
 *     - DOWN:           Cycle quantization (KMEAN -> BAYER -> ATKIN)
 *     - SHUTTER:        Capture & save crisp 640x528 8-bit indexed .BMP to A/DCIM/100PIXEL/
 *   Play mode:
 *     - Automatically shows Pixeled Gallery Viewer for saved PIX_XXXX.BMP photos (LEFT/RIGHT browse)
 */

#include "../src/pixeled.h"
#include "../src/palettes.h"
#include "pixeled_hal.h"

static pix_workspace_t g_ws;
static pix_config_t g_cfg = {
    .palette_idx = 0,
    .low_res = 0,      /* 160x120 default; UP toggles chunky 80x60 */
    .dither = PIX_MODE_KMEANS,
    .palette_strip = 1,
};

/* Preview modes cycled by SET: 0 = 1fps live, 1 = frozen preview, 2 = raw 30fps viewfinder */
enum {
    PIX_VIEW_1FPS   = 0,
    PIX_VIEW_FROZEN = 1,
    PIX_VIEW_RAW    = 2,
    PIX_VIEW_COUNT  = 3
};

#if defined(CAMERA_s90) || defined(CAMERA_s95)
/* DIGIC 4 (~200+ MHz): ~3 FPS matching Tesseŀla on iPhone */
#define PIXELED_LIVE_INTERVAL_MS 330u
static uint8_t  g_view_mode = PIX_VIEW_1FPS;
#else
/* DIGIC II (IXUS 30): on-demand RAW <-> FROZEN (re-rendered) toggle via SET */
#define PIXELED_LIVE_INTERVAL_MS 900u
static uint8_t  g_view_mode = PIX_VIEW_RAW;
#endif
static uint8_t  g_preview_dirty = 1;
static uint32_t g_last_preview_ms = 0;
static int16_t  g_ev96 = 0;
static uint8_t  g_picker_on = 0;
static uint8_t  g_picker_dirty = 0;
static uint8_t  g_was_active = 0;
static uint8_t  g_was_play = 0;
static uint8_t  g_cfg_loaded = 0;
static uint8_t  g_cfg_dirty = 0;
static uint32_t g_cfg_dirty_ms = 0;
static uint8_t  g_saved_flash = 0;
static uint16_t g_gal_cur = 0;
static uint16_t g_gal_max = 0;
static uint8_t  g_gal_dirty = 0;
static volatile uint8_t g_pending_key = PIX_KEY_NONE;

static int hal_bmp_write_cb(void *ctx, const uint8_t *data, size_t len) {
    return pix_hal_file_write(ctx, data, len);
}

static int capture_and_quantize(void) {
    pix_viewport_t vp;
    if (!pix_hal_get_viewport(&vp)) return 0;
    pix_process_viewport(&vp, NULL, &g_cfg, &g_ws);
    return 1;
}

static void save_current_frame(void) {
    static char path[64];
    pix_hal_set_led(1);

    if (g_view_mode != PIX_VIEW_FROZEN) {
        if (!capture_and_quantize()) {
            pix_hal_set_led(0);
            return;
        }
    }

    void *fh = pix_hal_file_open_next_bmp(path, sizeof(path));
    if (!fh) {
        pix_hal_set_led(0);
        return;
    }

    const pix_palette_t *pal = pix_get_palette(g_cfg.palette_idx);
    uint8_t scale = g_cfg.low_res ? 6u : 3u; /* 720x540 + 48px strip = 720x588 */
    if (pix_write_bmp(&g_ws, pal, g_cfg.palette_strip, scale, hal_bmp_write_cb, fh) == 0) {
        g_saved_flash = 15;
    }
    pix_hal_file_close(fh);
    pix_hal_set_led(0);
}

/*
 * Called from CHDK's gui_chdk_kbd_process() in kbd_task.
 * Returns 1 if Pixeled is active and handled/swallowed ALT-mode keys.
 */
int pixeled_chdk_kbd_process(void) {
    if (!pix_hal_is_active()) return 0;

    pix_key_t key = pix_hal_poll_key();
    if (key != PIX_KEY_NONE) {
        g_pending_key = (uint8_t)key;
    }
    return 1;
}

/*
 * Called from CHDK's gui_chdk_kbd_process_menu_btn() when MENU is pressed in ALT mode.
 * Returns 1 to open Pixeled's visual Palette Picker instead of CHDK's menu.
 */
int pixeled_chdk_menu_btn(void) {
    if (!pix_hal_is_active()) return 0;
    g_pending_key = PIX_KEY_MENU;
    return 1;
}

static void step_play_gallery(pix_key_t key) {
    if (!g_was_play) {
        g_was_play = 1;
        g_picker_on = 0;
        pix_hal_clear_overlay();
        g_gal_max = pix_hal_gallery_find_last();
        g_gal_cur = g_gal_max;
        g_gal_dirty = 1;
    }

    if (g_gal_max > 0) {
        if (key == PIX_KEY_LEFT) {
            g_gal_cur = (g_gal_cur <= 1) ? g_gal_max : (uint16_t)(g_gal_cur - 1);
            g_gal_dirty = 1;
        } else if (key == PIX_KEY_RIGHT) {
            g_gal_cur = (g_gal_cur >= g_gal_max) ? 1 : (uint16_t)(g_gal_cur + 1);
            g_gal_dirty = 1;
        }
    }

    if (g_gal_dirty || !pix_hal_overlay_intact()) {
        pix_hal_gallery_show_bmp(g_gal_cur, g_gal_max);
        g_gal_dirty = 0;
    }
}

void pixeled_chdk_step(void) {
    if (!pix_hal_is_active()) {
        if (g_was_active) {
            pix_hal_clear_overlay();
            g_was_active = 0;
            g_was_play = 0;
            g_preview_dirty = 1;
            g_picker_on = 0;
        }
        return;
    }
    if (!g_was_active) {
        if (!g_cfg_loaded) {
            pix_hal_load_cfg(&g_cfg);
            g_cfg_loaded = 1;
        }
        pix_hal_clear_overlay();
        g_was_active = 1;
        g_was_play = 0;
        g_preview_dirty = 1;
    }

    pix_key_t key = (pix_key_t)g_pending_key;
    g_pending_key = PIX_KEY_NONE;

    if (pix_hal_is_play_mode()) {
        step_play_gallery(key);
        return;
    }
    if (g_was_play) {
        g_was_play = 0;
        pix_hal_clear_overlay();
    }

    /* Visual Palette Picker modal */
    if (g_picker_on) {
        uint8_t n = PIXELED_PALETTE_COUNT;
        if (n > 0) {
            if (key == PIX_KEY_UP) {
                g_cfg.palette_idx = (g_cfg.palette_idx == 0) ? (uint8_t)(n - 1) : (uint8_t)(g_cfg.palette_idx - 1);
                g_picker_dirty = 1;
            } else if (key == PIX_KEY_DOWN) {
                g_cfg.palette_idx = (uint8_t)((g_cfg.palette_idx + 1) % n);
                g_picker_dirty = 1;
            } else if (key == PIX_KEY_LEFT) {
                g_cfg.palette_idx = (g_cfg.palette_idx >= 6) ? (uint8_t)(g_cfg.palette_idx - 6) : 0;
                g_picker_dirty = 1;
            } else if (key == PIX_KEY_RIGHT) {
                uint8_t next = (uint8_t)(g_cfg.palette_idx + 6);
                g_cfg.palette_idx = (next < n) ? next : (uint8_t)(n - 1);
                g_picker_dirty = 1;
            } else if (key == PIX_KEY_SET || key == PIX_KEY_MENU) {
                g_picker_on = 0;
                pix_hal_clear_overlay();
                pix_hal_save_cfg(&g_cfg);
                g_cfg_dirty = 0;
                if (g_view_mode != PIX_VIEW_RAW) g_preview_dirty = 1;
            }
        }
        if (g_picker_on && (g_picker_dirty || !pix_hal_overlay_intact())) {
            pix_hal_draw_picker(g_cfg.palette_idx);
            g_picker_dirty = 0;
        }
        return;
    }

    switch (key) {
        case PIX_KEY_MENU:
            g_picker_on = 1;
            g_picker_dirty = 1;
            pix_hal_draw_picker(g_cfg.palette_idx);
            g_picker_dirty = 0;
            return;
        case PIX_KEY_LEFT:
            g_cfg.palette_idx = (g_cfg.palette_idx == 0)
                                    ? (uint8_t)(PIXELED_PALETTE_COUNT - 1)
                                    : (uint8_t)(g_cfg.palette_idx - 1);
            g_cfg_dirty = 1;
            g_cfg_dirty_ms = pix_hal_ticks_ms();
            if (g_view_mode != PIX_VIEW_RAW) g_preview_dirty = 1;
            break;
        case PIX_KEY_RIGHT:
            g_cfg.palette_idx = (uint8_t)((g_cfg.palette_idx + 1) % PIXELED_PALETTE_COUNT);
            g_cfg_dirty = 1;
            g_cfg_dirty_ms = pix_hal_ticks_ms();
            if (g_view_mode != PIX_VIEW_RAW) g_preview_dirty = 1;
            break;
        case PIX_KEY_UP:
            g_cfg.low_res ^= 1u;
            g_cfg_dirty = 1;
            g_cfg_dirty_ms = pix_hal_ticks_ms();
            if (g_view_mode != PIX_VIEW_RAW) g_preview_dirty = 1;
            break;
        case PIX_KEY_DOWN:
            g_cfg.dither = (uint8_t)((g_cfg.dither + 1u) % PIX_MODE_COUNT);
            g_cfg_dirty = 1;
            g_cfg_dirty_ms = pix_hal_ticks_ms();
            if (g_view_mode != PIX_VIEW_RAW) g_preview_dirty = 1;
            break;
        case PIX_KEY_SET:
#if defined(CAMERA_s90) || defined(CAMERA_s95)
            g_view_mode = (uint8_t)((g_view_mode + 1u) % PIX_VIEW_COUNT);
#else
            /* IXUS 30: clean RAW <-> FROZEN (freshly re-rendered) toggle */
            g_view_mode = (g_view_mode == PIX_VIEW_RAW) ? PIX_VIEW_FROZEN : PIX_VIEW_RAW;
#endif
            if (g_view_mode == PIX_VIEW_RAW) {
                pix_hal_clear_overlay();
            } else {
                g_preview_dirty = 1;
            }
            break;
        case PIX_KEY_EV_DOWN:
            g_ev96 = pix_hal_adjust_ev(-1);
            if (g_view_mode != PIX_VIEW_RAW) g_preview_dirty = 1;
            break;
        case PIX_KEY_EV_UP:
            g_ev96 = pix_hal_adjust_ev(1);
            if (g_view_mode != PIX_VIEW_RAW) g_preview_dirty = 1;
            break;
        case PIX_KEY_SHUTTER:
            if (g_cfg_dirty) {
                pix_hal_save_cfg(&g_cfg);
                g_cfg_dirty = 0;
            }
            save_current_frame();
            if (g_view_mode != PIX_VIEW_RAW) {
                const pix_palette_t *spal = pix_get_palette(g_cfg.palette_idx);
                pix_hal_present_overlay(&g_ws, spal);
            }
            break;
        default:
            break;
    }

    const pix_palette_t *pal = pix_get_palette(g_cfg.palette_idx);
    uint32_t now = pix_hal_ticks_ms();
    if (g_cfg_dirty && (now - g_cfg_dirty_ms >= 1500u)) {
        pix_hal_save_cfg(&g_cfg);
        g_cfg_dirty = 0;
    }
    if (g_view_mode == PIX_VIEW_1FPS && (now - g_last_preview_ms >= PIXELED_LIVE_INTERVAL_MS)) {
        g_preview_dirty = 1;
    }

    if (g_view_mode != PIX_VIEW_RAW && g_preview_dirty) {
        if (capture_and_quantize()) {
            pix_hal_present_overlay(&g_ws, pal);
            g_last_preview_ms = pix_hal_ticks_ms();
        }
        g_preview_dirty = 0;
    } else if (g_view_mode != PIX_VIEW_RAW && g_ws.width > 0 && !pix_hal_overlay_intact()) {
        /* Canon's exposure/histogram/AF UI erased our overlay — repair immediately from g_ws */
        pix_hal_present_overlay(&g_ws, pal);
    }

    pix_hal_draw_hud(pal ? pal->name : "?", g_cfg.low_res, g_cfg.dither,
                     g_view_mode, g_ev96, g_saved_flash > 0);
    if (g_saved_flash > 0) g_saved_flash--;
}
