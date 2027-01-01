#ifndef PIXELED_HAL_H
#define PIXELED_HAL_H

#include "../src/pixeled.h"

/*
 * Thin hardware abstraction layer between Pixeled core and CHDK
 * (Canon IXUS 30 / PowerShot SD200, PowerShot S95, PowerShot S90).
 */

typedef enum {
    PIX_KEY_NONE = 0,
    PIX_KEY_LEFT,
    PIX_KEY_RIGHT,
    PIX_KEY_UP,
    PIX_KEY_DOWN,
    PIX_KEY_SET,
    PIX_KEY_SHUTTER,
    PIX_KEY_MENU,
    PIX_KEY_EV_DOWN,
    PIX_KEY_EV_UP,
} pix_key_t;

/* Non-zero when camera is in CHDK ALT mode (both Record and Play modes) */
int pix_hal_is_active(void);

/* Non-zero when camera is in Playback mode */
int pix_hal_is_play_mode(void);

/* Live view UYVYYY framebuffer + dynamic geometry (supports DIGIC II & DIGIC 4 stride) */
int pix_hal_get_viewport(pix_viewport_t *out);

/* Present quantized pixel-art frame onto CHDK's 8-bit bitmap overlay (flicker-free) */
void pix_hal_present_overlay(const pix_workspace_t *ws, const pix_palette_t *pal);

/* Returns 0 if Canon's UI erased/overwrote the bitmap overlay since our last blit */
int pix_hal_overlay_intact(void);

/* Draw visual Palette Picker list with color swatches on CHDK bitmap overlay */
void pix_hal_draw_picker(uint8_t selected_idx);

/* Play-mode BMP Gallery Viewer: find highest PIX_XXXX.BMP and render any PIX_XXXX.BMP */
uint16_t pix_hal_gallery_find_last(void);
int      pix_hal_gallery_show_bmp(uint16_t seq, uint16_t total);

/* Clear CHDK bitmap overlay back to transparent when exiting Pixeled mode */
void pix_hal_clear_overlay(void);

/* Non-blocking key poll (called from CHDK's gui_chdk_kbd_process) */
pix_key_t pix_hal_poll_key(void);

/* Sleep in milliseconds (CHDK msleep) */
void pix_hal_msleep(uint32_t ms);

/* Monotonic tick count in milliseconds (CHDK get_tick_count) */
uint32_t pix_hal_ticks_ms(void);

/* Save file helpers (CHDK fopen/fwrite/fclose on A/DCIM/, DMA-safe uncached buffer) */
void *pix_hal_file_open_next_bmp(char *path_out, size_t path_cap);
int   pix_hal_file_write(void *fh, const uint8_t *buf, size_t len);
void  pix_hal_file_close(void *fh);

/* Minimal OSD status line via CHDK draw_string() */
void pix_hal_draw_hud(const char *palette_name, uint8_t low_res, uint8_t dither,
                      uint8_t view_mode, int16_t ev96, uint8_t saved_flash);

/* Adjust exposure compensation by step * (1/3 EV) in all modes; returns new EV96 */
int16_t pix_hal_adjust_ev(int8_t step_third_ev);

/* Persist last-used palette / resolution / dither mode to A/DCIM/100PIXEL/PIXELED.CFG */
void pix_hal_load_cfg(pix_config_t *cfg);
void pix_hal_save_cfg(const pix_config_t *cfg);

/* Physical LED feedback while saving */
void pix_hal_set_led(int on);

#endif /* PIXELED_HAL_H */
