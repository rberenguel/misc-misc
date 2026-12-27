#ifndef PIXELED_H
#define PIXELED_H

#ifdef LOW_LEVEL
/* CHDK builds with -nostdinc and has no stdint.h */
#include "stddef.h"
typedef unsigned char      uint8_t;
typedef signed char        int8_t;
typedef unsigned short     uint16_t;
typedef signed short       int16_t;
typedef unsigned int       uint32_t;
typedef signed int         int32_t;
#else
#include <stdint.h>
#include <stddef.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Canon DIGIC II logical viewport dimensions (720x240 Y-samples, 360x240 logical) */
#define PIXELED_VP_Y_WIDTH    720
#define PIXELED_VP_WIDTH      360
#define PIXELED_VP_HEIGHT     240
#define PIXELED_VP_ROW_BYTES  ((PIXELED_VP_Y_WIDTH / 4) * 6) /* 1080 bytes/row */
#define PIXELED_VP_SIZE       (PIXELED_VP_ROW_BYTES * PIXELED_VP_HEIGHT) /* 259,200 bytes */

/* Pixel-art grid dimensions (exact 4:3 square pixels; exact vertical divisors of 240) */
#define PIXELED_NORMAL_W      160
#define PIXELED_NORMAL_H      120
#define PIXELED_LOWRES_W      80
#define PIXELED_LOWRES_H      60

#define PIXELED_MAX_PIXELS    (PIXELED_NORMAL_W * PIXELED_NORMAL_H) /* 19,200 */
#define PIXELED_MAX_COLORS    16
#define PIXELED_KMEANS_ITERS  6

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} pix_rgb_t;

typedef struct {
    uint8_t y;
    int8_t  u; /* signed chroma offset (-128..127) as used in Canon UYVYYY */
    int8_t  v;
} pix_yuv_t;

typedef struct {
    const char *name;
    uint8_t count;
    pix_rgb_t rgb[PIXELED_MAX_COLORS];
} pix_palette_t;

typedef enum {
    PIX_MODE_KMEANS   = 0,
    PIX_MODE_BAYER    = 1,
    PIX_MODE_ATKINSON = 2,
    PIX_MODE_COUNT    = 3
} pix_dither_mode_t;

typedef struct {
    uint8_t palette_idx;
    uint8_t low_res;      /* 0 = 160x120, 1 = 80x60 */
    uint8_t dither;       /* pix_dither_mode_t: 0=K-means, 1=Bayer, 2=Atkinson */
    uint8_t palette_strip;/* 1 = append palette bar to saved BMP */
} pix_config_t;

/*
 * Static workspace — zero malloc on VxWorks.
 * Total size: ~87 KB.
 */
typedef struct {
    uint16_t width;
    uint16_t height;
    pix_rgb_t pixels[PIXELED_MAX_PIXELS];      /* 64,800 bytes */
    uint8_t   indices[PIXELED_MAX_PIXELS];     /* 21,600 bytes (cluster or palette index) */
} pix_workspace_t;

/* Integer Rec. 601 luminance (0..255) */
static inline uint8_t pix_luminance(uint8_t r, uint8_t g, uint8_t b) {
    return (uint8_t)((77u * r + 150u * g + 29u * b) >> 8);
}

/* Color space conversions (Canon DIGIC II signed U/V UYVYYY) */
void pix_yuv_to_rgb(uint8_t y, int8_t u, int8_t v, pix_rgb_t *out);
void pix_rgb_to_yuv(pix_rgb_t c, pix_yuv_t *out);

typedef struct {
    uint8_t  *buf;
    uint16_t  blocks;     /* visible UYVYYY 6-byte blocks per row (e.g. 180 for 720px Y) */
    uint16_t  height;     /* visible rows (e.g. 240) */
    uint16_t  row_bytes;  /* byte stride per row (1080 on DIGIC II; may be padded on DIGIC 4) */
} pix_viewport_t;

/* Downsample Canon UYVYYY viewport into workspace RGB grid */
void pix_downsample_uyvyyy(const pix_viewport_t *vp, uint16_t dst_w, uint16_t dst_h,
                           pix_workspace_t *ws);

/* Upsample workspace RGB grid back into Canon UYVYYY viewport buffer */
void pix_upsample_to_uyvyyy(const pix_workspace_t *ws, pix_viewport_t *vp);

/* Quantize workspace in-place using Tesseŀla K-means + luminance-rank mapping */
void pix_quantize_kmeans(pix_workspace_t *ws, const pix_palette_t *pal);

/* Quantize workspace in-place using Tesseŀla 8x8 Bayer ordered dithering */
void pix_quantize_bayer(pix_workspace_t *ws, const pix_palette_t *pal);

/* Quantize workspace in-place using Atkinson error-diffusion dithering (crisp on faces/multi-hue) */
void pix_quantize_atkinson(pix_workspace_t *ws, const pix_palette_t *pal);

/* Full frame pipeline: UYVYYY -> downsample -> quantize -> (optional) UYVYYY writeback */
void pix_process_viewport(const pix_viewport_t *src_vp, pix_viewport_t *dst_vp,
                          const pix_config_t *cfg, pix_workspace_t *ws);

/* Streaming 24-bit BMP writer callback (returns bytes written, < len on error) */
typedef int (*pix_write_fn)(void *ctx, const uint8_t *data, size_t len);

/* Write workspace as 24-bit BMP (scale 1..8 nearest-neighbor, optional bottom palette strip) */
int pix_write_bmp(const pix_workspace_t *ws, const pix_palette_t *pal,
                  uint8_t include_strip, uint8_t scale,
                  pix_write_fn write_cb, void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* PIXELED_H */
