/*
 * CHDK hardware abstraction implementation for Canon IXUS 30 (ixus30_sd200),
 * PowerShot S95 (s95), and PowerShot S90 (s90).
 *
 * Compiled inside CHDK's core/ directory when building the stripped DISKBOOT.BIN.
 */

#include "platform.h"
#include "camera_info.h"
#include "keyboard.h"
#include "viewport.h"
#include "gui_draw.h"
#include "properties.h"
#include "shooting.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "palettes.h"
#include "pixeled_hal.h"

static uint16_t g_file_seq = 1;

/*
 * Approximate RGB values of CHDK's guaranteed-opaque 8-bit overlay colors.
 * IDX_COLOR_GREY_DK (0x44) is OMITTED because on IXUS 30 Record mode 0x44 is
 * semi-transparent ("Transparent Dark Grey" in platform_palette.c)!
 * IDX_COLOR_BLACK (0xFF) is opaque black.
 */
typedef struct {
    uint8_t idx;
    uint8_t r, g, b;
} chdk_color_ref_t;

static const chdk_color_ref_t CHDK_REF_COLORS[] = {
    { IDX_COLOR_BLACK,      0x08, 0x08, 0x08 },
    { IDX_COLOR_WHITE,      0xFF, 0xFF, 0xFF },
#if !defined(CAMERA_s90) && !defined(CAMERA_s95)
    /* On S90/S95, 0x16/0x17/0x1E (Grey/LightGrey/LightRed) are semi-transparent */
    { IDX_COLOR_GREY,       0x78, 0x78, 0x78 },
    { IDX_COLOR_GREY_LT,    0xC8, 0xC8, 0xC8 },
    { IDX_COLOR_RED_LT,     0xFF, 0x90, 0x90 },
#endif
    { IDX_COLOR_RED_DK,     0x88, 0x20, 0x20 },
    { IDX_COLOR_RED,        0xE0, 0x38, 0x38 },
    { IDX_COLOR_GREEN_DK,   0x20, 0x70, 0x30 },
    { IDX_COLOR_GREEN,      0x38, 0xB8, 0x48 },
    { IDX_COLOR_GREEN_LT,   0x98, 0xE8, 0x98 },
    { IDX_COLOR_BLUE_DK,    0x20, 0x38, 0x88 },
    { IDX_COLOR_BLUE,       0x38, 0x70, 0xE0 },
    { IDX_COLOR_BLUE_LT,    0x88, 0xD0, 0xF8 },
    { IDX_COLOR_YELLOW_DK,  0xB0, 0x88, 0x20 },
    { IDX_COLOR_YELLOW,     0xF0, 0xD0, 0x30 },
    { IDX_COLOR_YELLOW_LT,  0xFF, 0xF0, 0xA8 },
    { IDX_COLOR_MAGENTA,    0xC8, 0x40, 0xA8 },
};

static uint8_t rgb_to_chdk_color(pix_rgb_t c) {
#if defined(CAMERA_s90) || defined(CAMERA_s95)
    /*
     * On DIGIC 4 cameras (e.g. S90, palette type 3 = 256 x uint32_t AYVU with A=0..3),
     * read the real 256-color hardware palette directly and pick the closest entry with
     * A == 3 (100% opaque). Gives vastly richer, accurate swatches & preview with ZERO bleed!
     */
    if (vid_get_palette_type() == 3) {
        const uint32_t *hw_pal = (const uint32_t *)vid_get_bitmap_active_palette();
        if (hw_pal) {
            int32_t best_d = 0x7FFFFFFF;
            uint8_t best_hw = COLOR_BLACK;
            for (int i = 1; i < 256; i++) {
                uint32_t entry = hw_pal[i];
                /* Type 3 AYUV (DIGIC 4, verified via CHDK g12/lib.c):
                 * A = bits[31:24] (3=opaque), Y = bits[23:16] (unsigned),
                 * U = bits[15:8] (signed int8_t), V = bits[7:0] (signed int8_t). */
                uint8_t a = (uint8_t)((entry >> 24) & 0xFFu);
                if (a != 3u) continue; /* skip transparent (0) & semi-transparent (1,2) */
                uint8_t y = (uint8_t)((entry >> 16) & 0xFFu);
                int8_t  u = (int8_t)((entry >> 8) & 0xFFu);
                int8_t  v = (int8_t)(entry & 0xFFu);
                pix_rgb_t r;
                pix_yuv_to_rgb(y, u, v, &r);
                int32_t dr = (int32_t)c.r - (int32_t)r.r;
                int32_t dg = (int32_t)c.g - (int32_t)r.g;
                int32_t db = (int32_t)c.b - (int32_t)r.b;
                int32_t d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
                if (d < best_d) {
                    best_d = d;
                    best_hw = (uint8_t)i;
                }
            }
            return best_hw;
        }
    }
#endif

    int32_t best_d = 0x7FFFFFFF;
    uint8_t best_idx = IDX_COLOR_BLACK;
    for (size_t i = 0; i < sizeof(CHDK_REF_COLORS) / sizeof(CHDK_REF_COLORS[0]); i++) {
        int32_t dr = (int32_t)c.r - (int32_t)CHDK_REF_COLORS[i].r;
        int32_t dg = (int32_t)c.g - (int32_t)CHDK_REF_COLORS[i].g;
        int32_t db = (int32_t)c.b - (int32_t)CHDK_REF_COLORS[i].b;
        int32_t d = dr * dr + dg * dg + db * db;
        if (d < best_d) {
            best_d = d;
            best_idx = CHDK_REF_COLORS[i].idx;
        }
    }
    uint8_t hw = chdk_colors[best_idx];
    if (hw == 0 || hw == 0x44) {
        hw = COLOR_BLACK; /* 0xFF, guaranteed opaque */
    }
    return hw;
}

int pix_hal_is_active(void) {
    /* Active whenever CHDK ALT mode is ON (both Record shooting & Play gallery) */
    return camera_info.state.gui_mode_alt;
}

int pix_hal_is_play_mode(void) {
    return camera_info.state.mode_play;
}

int pix_hal_get_viewport(pix_viewport_t *out) {
    if (!pix_hal_is_active()) return 0;

    uint8_t *fb = (uint8_t *)vid_get_viewport_live_fb();
    if (!fb) {
        fb = (uint8_t *)vid_get_viewport_fb();
    }
    if (!fb) return 0;

    int w_proper  = vid_get_viewport_width_proper();  /* visible Y samples (e.g. 720) */
    int h_proper  = vid_get_viewport_height_proper(); /* visible rows (240 still, 480 video) */
    int row_bytes = vid_get_viewport_byte_width();    /* physical byte stride per row */

    if (w_proper <= 0) w_proper = PIXELED_VP_Y_WIDTH;
    if (h_proper <= 0) h_proper = PIXELED_VP_HEIGHT;
    /* Still Photo mode = 240 rows; 640x480 Video mode = 480 rows */
    if (camera_info.state.mode_video && h_proper == 240) {
        h_proper = 480;
    }
    if (row_bytes <= 0) row_bytes = (w_proper / 4) * 6;

    out->buf       = fb;
    out->blocks    = (uint16_t)(w_proper / 4);
    out->height    = (uint16_t)h_proper;
    out->row_bytes = (uint16_t)row_bytes;
    return 1;
}

/*
 * Blit the quantized pixel-art grid onto CHDK's 8-bit bitmap overlay (360x240, double-buffered).
 * Canon's 30fps sensor DMA never overwrites the bitmap overlay, so the preview is rock-solid!
 */
void pix_hal_present_overlay(const pix_workspace_t *ws, const pix_palette_t *pal) {
    if (!ws || !pal || ws->width == 0 || ws->height == 0) return;

    uint8_t *bm0 = (uint8_t *)vid_get_bitmap_fb();
    if (!bm0) return;

    int scr_w = camera_screen.physical_width;
    if (scr_w <= 0) scr_w = camera_screen.width;
    int scr_h = camera_screen.height;
    int buf_w = camera_screen.buffer_width;
    int buf_sz = camera_screen.buffer_size;
    if (scr_w <= 0 || scr_h <= 0 || buf_w <= 0) return;

    uint8_t *bm1 = bm0 + buf_sz;

    /* Pre-map the active palette (<=16 colors) to hardware 8-bit overlay color bytes */
    uint8_t pal_hw[PIXELED_MAX_COLORS];
    for (uint8_t i = 0; i < pal->count && i < PIXELED_MAX_COLORS; i++) {
        pal_hw[i] = rgb_to_chdk_color(pal->rgb[i]);
    }

    /* Precompute horizontal lookup table (static to save stack; up to 720px on DIGIC 4) */
    static uint16_t x_map[720];
    static uint16_t x_map_w = 0;
    static int x_map_scr_w = 0;
    int max_w = (scr_w > 720) ? 720 : scr_w;
    if (x_map_w != ws->width || x_map_scr_w != max_w) {
        for (int x = 0; x < max_w; x++) {
            x_map[x] = (uint16_t)(((uint32_t)x * ws->width) / (uint32_t)max_w);
        }
        x_map_w = ws->width;
        x_map_scr_w = max_w;
    }

    /* Blit scanlines using 32-bit word writes (4x fewer uncached bus stalls on ARM9) */
    int words = max_w >> 2;
    for (int y = 0; y < scr_h; y++) {
        uint16_t sy = (uint16_t)(((uint32_t)y * ws->height) / (uint32_t)scr_h);
        const uint8_t *idx_row = ws->indices + (size_t)sy * ws->width;
        uint32_t *dst0 = (uint32_t *)(bm0 + y * buf_w);
        uint32_t *dst1 = (uint32_t *)(bm1 + y * buf_w);

        for (int w = 0; w < words; w++) {
            int x = w << 2;
            uint32_t p0 = pal_hw[idx_row[x_map[x + 0]]];
            uint32_t p1 = pal_hw[idx_row[x_map[x + 1]]];
            uint32_t p2 = pal_hw[idx_row[x_map[x + 2]]];
            uint32_t p3 = pal_hw[idx_row[x_map[x + 3]]];
            uint32_t word = p0 | (p1 << 8) | (p2 << 16) | (p3 << 24);
            dst0[w] = word;
            dst1[w] = word;
        }
    }
    /* Arm CHDK guard pixel so we detect immediately if Canon's UI erases our overlay */
    draw_set_guard();
}

static uint8_t g_picker_bg_drawn = 0;

int pix_hal_overlay_intact(void) {
    int ok = draw_test_guard();
    if (!ok) {
        g_picker_bg_drawn = 0; /* force full black background repaint if Canon wiped overlay */
    }
    return ok;
}

void pix_hal_clear_overlay(void) {
    g_picker_bg_drawn = 0;
    uint8_t *bm0 = (uint8_t *)vid_get_bitmap_fb();
    if (!bm0 || camera_screen.buffer_size <= 0) return;
    memset(bm0, 0, (size_t)camera_screen.buffer_size * 2u);
}

/* Fill rectangle in logical 360x240 coordinates (auto-scales to 720px on DIGIC 4) */
static void fill_overlay_rect(int x0, int y0, int w, int h, uint8_t hw) {
    uint8_t *bm0 = (uint8_t *)vid_get_bitmap_fb();
    if (!bm0) return;
    int buf_w = camera_screen.buffer_width;
    int buf_sz = camera_screen.buffer_size;
    int phys_w = (camera_screen.physical_width > 0) ? camera_screen.physical_width : camera_screen.width;
    int scr_h = camera_screen.height;
    int sx = (camera_screen.width > 0 && phys_w >= camera_screen.width * 2) ? 2 : 1;
    int px0 = x0 * sx;
    int pw = w * sx;
    uint8_t *bm1 = bm0 + buf_sz;
    for (int y = y0; y < y0 + h && y < scr_h; y++) {
        if (y < 0) continue;
        for (int x = px0; x < px0 + pw && x < phys_w; x++) {
            if (x < 0) continue;
            bm0[y * buf_w + x] = hw;
            bm1[y * buf_w + x] = hw;
        }
    }
}

void pix_hal_draw_picker(uint8_t selected_idx) {
    const int rows_per_page = 11;
    uint8_t total = PIXELED_PALETTE_COUNT;
    if (total == 0) return;

    /* Clear full screen ONCE when picker opens (avoids full-screen flicker on scroll) */
    if (!g_picker_bg_drawn) {
        fill_overlay_rect(0, 0, camera_screen.width, camera_screen.height, COLOR_BLACK);
        g_picker_bg_drawn = 1;
    }

    static char hdr[48];
    sprintf(hdr, "PALETTES (%02u/%02u) U/D:1 L/R:6 SET:OK ",
            (unsigned)(selected_idx + 1), (unsigned)total);
    draw_string(4, 4, hdr, MAKE_COLOR(COLOR_BLACK, COLOR_YELLOW));

    uint8_t start = 0;
    if (selected_idx >= rows_per_page) {
        start = (uint8_t)(selected_idx - rows_per_page + 1);
    }

    for (int r = 0; r < rows_per_page; r++) {
        uint8_t idx = (uint8_t)(start + r);
        int y = 24 + r * 19;
        if (idx >= total) {
            fill_overlay_rect(0, y - 1, camera_screen.width, 19, COLOR_BLACK);
            continue;
        }

        const pix_palette_t *pal = pix_get_palette(idx);
        uint8_t is_sel = (idx == selected_idx);
        uint8_t row_bg = is_sel ? chdk_colors[IDX_COLOR_BLUE_DK] : COLOR_BLACK;

        /* Paint only this row's swatch strip background (text overwrites left side cleanly) */
        fill_overlay_rect(144, y - 1, camera_screen.width - 144, 18, row_bg);
        fill_overlay_rect(0, y - 1, 4, 18, row_bg);

        static char line[32];
        sprintf(line, "%c%-16.16s ", is_sel ? '>' : ' ', pal->name);
        draw_string(4, y, line,
                    MAKE_COLOR(row_bg, is_sel ? COLOR_WHITE : chdk_colors[IDX_COLOR_GREY_LT]));

        /* Draw visual palette swatches on the right half (x = 148..348) with 1px border so dark swatches stand out */
        uint8_t cnt = pal->count;
        if (cnt > PIXELED_MAX_COLORS) cnt = PIXELED_MAX_COLORS;
        int sw_area = 200;
        int sw_w = (cnt > 0) ? (sw_area / cnt) : 12;
        if (sw_w > 24) sw_w = 24;
        fill_overlay_rect(147, y, cnt * sw_w + 1, 16, COLOR_WHITE);
        for (uint8_t c = 0; c < cnt; c++) {
            uint8_t hw = rgb_to_chdk_color(pal->rgb[c]);
            fill_overlay_rect(148 + c * sw_w, y + 1, sw_w - 1, 14, hw);
        }
    }
    draw_set_guard();
}

uint16_t pix_hal_gallery_find_last(void) {
    static char p[64];
    uint16_t last = 0;
    for (uint16_t i = 1; i <= 500; i++) {
        sprintf(p, "A/DCIM/100PIXEL/PIX_%04u.BMP", (unsigned)i);
        FILE *f = fopen(p, "rb");
        if (f) {
            fclose(f);
            last = i;
        } else if (last > 0 && i > last + 5) {
            break;
        }
    }
    return last;
}

static uint32_t get_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int pix_hal_gallery_show_bmp(uint16_t seq, uint16_t total) {
    fill_overlay_rect(0, 0, camera_screen.width, camera_screen.height, COLOR_BLACK);
    if (seq == 0 || total == 0) {
        draw_string(40, 110, "NO PIXELED PHOTOS YET", MAKE_COLOR(COLOR_BLACK, COLOR_WHITE));
        return 0;
    }

    static char path[64];
    sprintf(path, "A/DCIM/100PIXEL/PIX_%04u.BMP", (unsigned)seq);
    FILE *f = fopen(path, "rb");
    if (!f) {
        draw_string(40, 110, "MISSING FILE", MAKE_COLOR(COLOR_BLACK, COLOR_RED));
        return 0;
    }

    uint8_t hdr[54];
    if (fread(hdr, 1, 54, f) != 54 || hdr[0] != 'B' || hdr[1] != 'M') {
        fclose(f);
        return 0;
    }

    uint32_t data_off = get_le32(&hdr[10]);
    uint32_t bmp_w = get_le32(&hdr[18]);
    uint32_t bmp_h = get_le32(&hdr[22]);
    uint16_t bpp = (uint16_t)(hdr[28] | (hdr[29] << 8));

    if (bpp != 8 || bmp_w == 0 || bmp_h == 0 || bmp_w > 720) {
        fclose(f);
        draw_string(40, 110, "UNSUPPORTED BMP", MAKE_COLOR(COLOR_BLACK, COLOR_YELLOW));
        return 0;
    }

    uint32_t pal_entries = (data_off > 54) ? ((data_off - 54) / 4) : 0;
    if (pal_entries > 256) pal_entries = 256;

    static uint8_t pal_hw[256];
    for (uint32_t i = 0; i < pal_entries; i++) {
        uint8_t bgra[4];
        if (fread(bgra, 1, 4, f) != 4) break;
        pix_rgb_t c = { bgra[2], bgra[1], bgra[0] };
        pal_hw[i] = rgb_to_chdk_color(c);
    }

    uint8_t *bm0 = (uint8_t *)vid_get_bitmap_fb();
    int scr_w = (camera_screen.physical_width > 0) ? camera_screen.physical_width : camera_screen.width;
    int scr_h = camera_screen.height;
    int buf_w = camera_screen.buffer_width;
    uint8_t *bm1 = bm0 + camera_screen.buffer_size;

    uint32_t row_bytes = (bmp_w + 3u) & ~3u;
    static uint8_t line_buf[724];

    for (int sy = 0; sy < scr_h; sy++) {
        /* BMP is bottom-up */
        uint32_t src_row = (bmp_h - 1u) - (((uint32_t)sy * bmp_h) / (uint32_t)scr_h);
        fseek(f, (long)(data_off + src_row * row_bytes), SEEK_SET);
        if (fread(line_buf, 1, (long)row_bytes, f) != (long)row_bytes) break;

        uint8_t *d0 = bm0 + sy * buf_w;
        uint8_t *d1 = bm1 + sy * buf_w;
        for (int sx = 0; sx < scr_w; sx++) {
            uint32_t bx = ((uint32_t)sx * bmp_w) / (uint32_t)scr_w;
            uint8_t hw = pal_hw[line_buf[bx]];
            d0[sx] = hw;
            d1[sx] = hw;
        }
    }
    fclose(f);

    static char hud[48];
    sprintf(hud, "PIX_%04u.BMP (%u/%u) L/R:BROWSE", (unsigned)seq, (unsigned)seq, (unsigned)total);
    draw_string(4, 4, hud, MAKE_COLOR(COLOR_BLACK, COLOR_WHITE));
    draw_set_guard();
    return 1;
}

pix_key_t pix_hal_poll_key(void) {
    if (!pix_hal_is_active()) return PIX_KEY_NONE;
    if (kbd_is_key_clicked(KEY_LEFT))            return PIX_KEY_LEFT;
    if (kbd_is_key_clicked(KEY_RIGHT))           return PIX_KEY_RIGHT;
    if (kbd_is_key_clicked(KEY_UP))              return PIX_KEY_UP;
    if (kbd_is_key_clicked(KEY_DOWN))            return PIX_KEY_DOWN;
    if (kbd_is_key_clicked(KEY_SET))             return PIX_KEY_SET;
    if (kbd_is_key_clicked(KEY_SHOOT_FULL))      return PIX_KEY_SHUTTER;
    if (kbd_is_key_clicked(KEY_SHOOT_FULL_ONLY)) return PIX_KEY_SHUTTER;
#if defined(CAMERA_s90) || defined(CAMERA_s95)
    {
        /* DIGIC 4 front lens control ring quadrature counter MMIO register */
        static short s_front_init = 0;
        static short s_old_front = 0;
        short cur_front = *(volatile short *)0xC0240306;
        if (!s_front_init) {
            s_old_front = cur_front;
            s_front_init = 1;
        } else {
            short diff = (short)(cur_front - s_old_front);
            if (diff != 0) {
                s_old_front = cur_front;
                return (diff > 0) ? PIX_KEY_RIGHT : PIX_KEY_LEFT;
            }
        }
    }
#endif
#ifdef CAM_HAS_JOGDIAL
    {
        long jog = get_jogdial_direction();
#if defined(CAMERA_s90) || defined(CAMERA_s95)
        /* On S90/S95: front lens ring switches palettes; rear jog dial controls EV exposure */
        if (jog == JOGDIAL_LEFT)  return PIX_KEY_EV_DOWN;
        if (jog == JOGDIAL_RIGHT) return PIX_KEY_EV_UP;
#else
        if (jog == JOGDIAL_LEFT)  return PIX_KEY_LEFT;
        if (jog == JOGDIAL_RIGHT) return PIX_KEY_RIGHT;
#endif
    }
#endif
    return PIX_KEY_NONE;
}

void pix_hal_msleep(uint32_t ms) {
    msleep((long)ms);
}

uint32_t pix_hal_ticks_ms(void) {
    return (uint32_t)get_tick_count();
}

void *pix_hal_file_open_next_bmp(char *path_out, size_t path_cap) {
    (void)path_cap;
    mkdir_if_not_exist("A/DCIM/100PIXEL");
    while (g_file_seq < 9999) {
        sprintf(path_out, "A/DCIM/100PIXEL/PIX_%04u.BMP", (unsigned)g_file_seq);
        g_file_seq++;
        /* Use fopen("rb") to check existence reliably on VxWorks */
        FILE *probe = fopen(path_out, "rb");
        if (probe) {
            fclose(probe);
            continue;
        }
        /* fopen("wb") uses Canon's internal 32KB uncached DMA-safe buffer */
        FILE *f = fopen(path_out, "wb");
        if (f) {
            return (void *)f;
        }
    }
    return NULL;
}

int pix_hal_file_write(void *fh, const uint8_t *buf, size_t len) {
    if (!fh) return -1;
    return (int)fwrite(buf, 1, (long)len, (FILE *)fh);
}

void pix_hal_file_close(void *fh) {
    if (fh) {
        fclose((FILE *)fh);
    }
}

int16_t pix_hal_adjust_ev(int8_t step_third_ev) {
#if defined(CAMERA_s90) || defined(CAMERA_s95)
    short ev = shooting_get_ev_correction1();
    if (step_third_ev != 0) {
        int next = (int)ev + (int)step_third_ev * 32; /* 32 = 1/3 EV stop */
        if (next < -192) next = -192; /* -2.0 EV */
        if (next >  192) next =  192; /* +2.0 EV */
        ev = (short)next;
        set_property_case(PROPCASE_EV_CORRECTION_1, &ev, sizeof(ev));
        set_property_case(PROPCASE_EV_CORRECTION_2, &ev, sizeof(ev));
    }
    return (int16_t)ev;
#else
    (void)step_third_ev;
    return 0;
#endif
}

void pix_hal_draw_hud(const char *palette_name, uint8_t low_res, uint8_t dither,
                      uint8_t view_mode, int16_t ev96, uint8_t saved_flash) {
    static char hud[64];
    const char *mode_str = (dither == PIX_MODE_BAYER) ? "BAYER"
                         : (dither == PIX_MODE_ATKINSON) ? "ATKIN"
                         : "KMEAN";
#if defined(CAMERA_s90) || defined(CAMERA_s95)
    const char *live_lbl = "[3FPS]";
    const char *res_shrt = low_res ? "120  "   : "240  ";
#else
    (void)ev96;
    const char *live_lbl = "[1FPS]";
#endif
    const char *res_str  = low_res ? "120x90 " : "240x180";
    const char *view_str = (view_mode == 0) ? live_lbl
                         : (view_mode == 1) ? "[FRZ] "
                         : "[RAW] ";
    if (saved_flash) {
        sprintf(hud, "%-12.12s %s %s SAVED!      ",
                palette_name, res_str, mode_str);
#if defined(CAMERA_s90) || defined(CAMERA_s95)
    } else if (ev96 != 0) {
        int a = (ev96 < 0) ? -ev96 : ev96;
        int whole = a / 96;
        int tenth = ((a % 96) * 10 + 48) / 96;
        if (tenth >= 10) { whole++; tenth = 0; }
        sprintf(hud, "%-12.12s %s %s EV%c%d.%d ",
                palette_name, res_shrt, view_str,
                (ev96 < 0) ? '-' : '+', whole, tenth);
#endif
    } else {
        sprintf(hud, "%-12.12s %s %s %s  ",
                palette_name, res_str, mode_str, view_str);
    }
    draw_string(4, 4, hud, MAKE_COLOR(COLOR_BLACK, COLOR_WHITE));
}

void pix_hal_load_cfg(pix_config_t *cfg) {
    if (!cfg) return;
    FILE *f = fopen("A/DCIM/100PIXEL/PIXELED.CFG", "rb");
    if (!f) return;
    uint8_t b[8];
    if (fread(b, 1, 8, f) == 8 && b[0] == 'P' && b[1] == 'X' && b[2] == 'C' && b[3] == '1') {
        if (b[4] < PIXELED_PALETTE_COUNT) cfg->palette_idx = b[4];
        cfg->low_res = b[5] ? 1u : 0u;
        if (b[6] < PIX_MODE_COUNT) cfg->dither = b[6];
        cfg->palette_strip = b[7] ? 1u : 0u;
    }
    fclose(f);
}

void pix_hal_save_cfg(const pix_config_t *cfg) {
    if (!cfg) return;
    mkdir_if_not_exist("A/DCIM/100PIXEL");
    FILE *f = fopen("A/DCIM/100PIXEL/PIXELED.CFG", "wb");
    if (!f) return;
    uint8_t b[8] = {
        'P', 'X', 'C', '1',
        cfg->palette_idx,
        cfg->low_res,
        cfg->dither,
        cfg->palette_strip
    };
    fwrite(b, 1, 8, f);
    fclose(f);
}

void pix_hal_set_led(int on) {
    debug_led(on ? 1 : 0);
}
