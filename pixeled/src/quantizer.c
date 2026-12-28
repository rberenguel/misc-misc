#include "pixeled.h"
#include "palettes.h"

static inline uint8_t clamp_u8(int32_t v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static inline int8_t clamp_i8(int32_t v) {
    if (v < -128) return -128;
    if (v > 127) return 127;
    return (int8_t)v;
}

void pix_yuv_to_rgb(uint8_t y, int8_t u, int8_t v, pix_rgb_t *out) {
    int32_t yi = (int32_t)y;
    int32_t ui = (int32_t)u;
    int32_t vi = (int32_t)v;

    out->r = clamp_u8(yi + ((359 * vi) >> 8));
    out->g = clamp_u8(yi - ((88 * ui + 183 * vi) >> 8));
    out->b = clamp_u8(yi + ((454 * ui) >> 8));
}

#ifndef LOW_LEVEL
void pix_rgb_to_yuv(pix_rgb_t c, pix_yuv_t *out) {
    int32_t r = (int32_t)c.r;
    int32_t g = (int32_t)c.g;
    int32_t b = (int32_t)c.b;

    out->y = (uint8_t)((77 * r + 150 * g + 29 * b) >> 8);
    out->u = clamp_i8((-43 * r - 85 * g + 128 * b) >> 8);
    out->v = clamp_i8((128 * r - 107 * g - 21 * b) >> 8);
}
#endif

void pix_downsample_uyvyyy(const pix_viewport_t *vp, uint16_t dst_w, uint16_t dst_h,
                           pix_workspace_t *ws) {
    if (!vp || !vp->buf || vp->blocks == 0 || vp->height == 0) return;
    if (dst_w > PIXELED_NORMAL_W) dst_w = PIXELED_NORMAL_W;
    if (dst_h > PIXELED_NORMAL_H) dst_h = PIXELED_NORMAL_H;
    ws->width = dst_w;
    ws->height = dst_h;

    const uint8_t *vp_buf = vp->buf;
    const uint16_t vp_blocks = vp->blocks;
    const uint16_t vp_h = vp->height;
    const size_t stride = vp->row_bytes;

    /* Fast path: 160x120 from 240-row viewport (2 rows averaged per pixel) */
    if (dst_w == 160 && dst_h == 120 && vp_h == 240) {
        for (uint16_t dy = 0; dy < dst_h; dy++) {
            const uint8_t *row0 = vp_buf + (size_t)(dy * 2) * stride;
            const uint8_t *row1 = row0 + stride;
            pix_rgb_t *out_row = ws->pixels + (size_t)dy * dst_w;

            for (uint16_t dx = 0; dx < dst_w; dx++) {
                uint16_t bx = (uint16_t)(((uint32_t)dx * vp_blocks) / dst_w);
                const uint8_t *b0 = row0 + (size_t)bx * 6;
                const uint8_t *b1 = row1 + (size_t)bx * 6;

                int32_t y_sum = b0[1] + b0[3] + b0[4] + b0[5]
                              + b1[1] + b1[3] + b1[4] + b1[5];
                int32_t u_sum = (int8_t)b0[0] + (int8_t)b1[0];
                int32_t v_sum = (int8_t)b0[2] + (int8_t)b1[2];

                pix_yuv_to_rgb((uint8_t)(y_sum >> 3),
                               (int8_t)(u_sum >> 1),
                               (int8_t)(v_sum >> 1),
                               &out_row[dx]);
            }
        }
        return;
    }

    /* Fast path: 80x60 from 240-row viewport (4 rows x 2 blocks averaged per pixel) */
    if (dst_w == 80 && dst_h == 60 && vp_h == 240 && vp_blocks >= 2) {
        for (uint16_t dy = 0; dy < dst_h; dy++) {
            pix_rgb_t *out_row = ws->pixels + (size_t)dy * dst_w;
            for (uint16_t dx = 0; dx < dst_w; dx++) {
                uint16_t bx = (uint16_t)(((uint32_t)dx * vp_blocks) / dst_w);
                if (bx + 1 >= vp_blocks) bx = (uint16_t)(vp_blocks - 2);
                int32_t y_sum = 0;
                int32_t u_sum = 0;
                int32_t v_sum = 0;
                for (uint16_t sy = 0; sy < 4; sy++) {
                    const uint8_t *row = vp_buf + (size_t)(dy * 4 + sy) * stride;
                    const uint8_t *b0 = row + (size_t)bx * 6;
                    const uint8_t *b1 = b0 + 6;
                    y_sum += b0[1] + b0[3] + b0[4] + b0[5]
                           + b1[1] + b1[3] + b1[4] + b1[5];
                    u_sum += (int8_t)b0[0] + (int8_t)b1[0];
                    v_sum += (int8_t)b0[2] + (int8_t)b1[2];
                }
                pix_yuv_to_rgb((uint8_t)(y_sum >> 5),
                               (int8_t)(u_sum >> 3),
                               (int8_t)(v_sum >> 3),
                               &out_row[dx]);
            }
        }
        return;
    }

    /* Generic high-detail path: samples individual Y pixels inside UYVYYY blocks (sharp 240x180!) */
    static const uint8_t y_off[4] = { 1, 3, 4, 5 };
    uint32_t vp_y_w = (uint32_t)vp_blocks * 4u;
    for (uint16_t dy = 0; dy < dst_h; dy++) {
        uint16_t sy = (uint16_t)(((uint32_t)dy * vp_h) / dst_h);
        const uint8_t *row = vp_buf + (size_t)sy * stride;
        pix_rgb_t *out_row = ws->pixels + (size_t)dy * dst_w;
        for (uint16_t dx = 0; dx < dst_w; dx++) {
            uint32_t x_y = ((uint32_t)dx * vp_y_w) / dst_w;
            const uint8_t *b = row + (size_t)(x_y >> 2) * 6u;
            uint8_t y_val = b[y_off[x_y & 3u]];
            pix_yuv_to_rgb(y_val, (int8_t)b[0], (int8_t)b[2], &out_row[dx]);
        }
    }
}

#ifndef LOW_LEVEL
void pix_upsample_to_uyvyyy(const pix_workspace_t *ws, pix_viewport_t *vp) {
    if (!ws || !vp || !vp->buf || ws->width == 0 || ws->height == 0 || vp->blocks == 0) return;

    uint16_t w = ws->width;
    uint16_t h = ws->height;
    uint16_t vp_blocks = vp->blocks;
    uint16_t vp_h = vp->height;
    size_t stride = vp->row_bytes;

    for (uint16_t y = 0; y < vp_h; y++) {
        uint16_t dy = (uint16_t)(((uint32_t)y * h) / vp_h);
        const pix_rgb_t *src_row = ws->pixels + (size_t)dy * w;
        uint8_t *dst_row = vp->buf + (size_t)y * stride;
        for (uint16_t bx = 0; bx < vp_blocks; bx++) {
            uint16_t dx = (uint16_t)(((uint32_t)bx * w) / vp_blocks);
            pix_yuv_t yuv;
            pix_rgb_to_yuv(src_row[dx], &yuv);
            uint8_t *b = dst_row + (size_t)bx * 6;
            b[0] = (uint8_t)yuv.u;
            b[1] = yuv.y;
            b[2] = (uint8_t)yuv.v;
            b[3] = yuv.y;
            b[4] = yuv.y;
            b[5] = yuv.y;
        }
    }
}
#endif

static inline int32_t rgb_dist_sq(pix_rgb_t a, pix_rgb_t b) {
    int32_t dr = (int32_t)a.r - (int32_t)b.r;
    int32_t dg = (int32_t)a.g - (int32_t)b.g;
    int32_t db = (int32_t)a.b - (int32_t)b.b;
    return dr * dr + dg * dg + db * db;
}

/* Simple insertion sort of indices 0..k-1 by luminance array */
static void sort_by_lum(uint8_t *order, const uint8_t *lum, uint8_t k) {
    for (uint8_t i = 0; i < k; i++) order[i] = i;
    for (uint8_t i = 1; i < k; i++) {
        uint8_t key = order[i];
        uint8_t key_lum = lum[key];
        int j = (int)i - 1;
        while (j >= 0 && lum[order[j]] > key_lum) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }
}

void pix_quantize_kmeans(pix_workspace_t *ws, const pix_palette_t *pal) {
    if (!pal || pal->count == 0) return;

    uint32_t n = (uint32_t)ws->width * (uint32_t)ws->height;
    uint8_t k = pal->count;
    if (k > PIXELED_MAX_COLORS) k = PIXELED_MAX_COLORS;
    if (n == 0) return;

    pix_rgb_t centroids[PIXELED_MAX_COLORS];
    uint32_t step = n / k;
    if (step == 0) step = 1;
    for (uint8_t j = 0; j < k; j++) {
        centroids[j] = ws->pixels[(j * step) % n];
    }

    /* Subsample during centroid estimation (~4000 samples) for fast live view even at 240x180 */
    uint32_t sample_stride = (n > 4800u) ? (n / 4000u) : 1u;
    if (sample_stride == 0) sample_stride = 1u;

    for (uint8_t iter = 0; iter < PIXELED_KMEANS_ITERS; iter++) {
        uint32_t sum_r[PIXELED_MAX_COLORS] = {0};
        uint32_t sum_g[PIXELED_MAX_COLORS] = {0};
        uint32_t sum_b[PIXELED_MAX_COLORS] = {0};
        uint32_t counts[PIXELED_MAX_COLORS] = {0};

        for (uint32_t i = 0; i < n; i += sample_stride) {
            pix_rgb_t px = ws->pixels[i];
            int32_t best_d = 0x7FFFFFFF;
            uint8_t best_j = 0;
            for (uint8_t j = 0; j < k; j++) {
                int32_t d = rgb_dist_sq(px, centroids[j]);
                if (d < best_d) {
                    best_d = d;
                    best_j = j;
                }
            }
            sum_r[best_j] += px.r;
            sum_g[best_j] += px.g;
            sum_b[best_j] += px.b;
            counts[best_j]++;
        }

        uint8_t changed = 0;
        for (uint8_t j = 0; j < k; j++) {
            pix_rgb_t nc;
            if (counts[j] > 0) {
                nc.r = (uint8_t)(sum_r[j] / counts[j]);
                nc.g = (uint8_t)(sum_g[j] / counts[j]);
                nc.b = (uint8_t)(sum_b[j] / counts[j]);
            } else {
                /* Deterministic re-seed for empty cluster */
                nc = ws->pixels[((uint32_t)iter * 997u + (uint32_t)j * 131u) % n];
            }
            if (nc.r != centroids[j].r || nc.g != centroids[j].g || nc.b != centroids[j].b) {
                changed = 1;
                centroids[j] = nc;
            }
        }
        if (!changed) break;
    }

    /* Map image centroids to target palette by Rec. 601 luminance rank */
    uint8_t c_lum[PIXELED_MAX_COLORS];
    uint8_t p_lum[PIXELED_MAX_COLORS];
    uint8_t c_ord[PIXELED_MAX_COLORS];
    uint8_t p_ord[PIXELED_MAX_COLORS];
    pix_rgb_t color_map[PIXELED_MAX_COLORS];

    for (uint8_t j = 0; j < k; j++) {
        c_lum[j] = pix_luminance(centroids[j].r, centroids[j].g, centroids[j].b);
        p_lum[j] = pix_luminance(pal->rgb[j].r, pal->rgb[j].g, pal->rgb[j].b);
    }
    sort_by_lum(c_ord, c_lum, k);
    sort_by_lum(p_ord, p_lum, k);

    uint8_t idx_map[PIXELED_MAX_COLORS];
    for (uint8_t rank = 0; rank < k; rank++) {
        color_map[c_ord[rank]] = pal->rgb[p_ord[rank]];
        idx_map[c_ord[rank]] = p_ord[rank];
    }

    /* Single final assignment pass over all pixels */
    for (uint32_t i = 0; i < n; i++) {
        pix_rgb_t px = ws->pixels[i];
        int32_t best_d = 0x7FFFFFFF;
        uint8_t best_j = 0;
        for (uint8_t j = 0; j < k; j++) {
            int32_t d = rgb_dist_sq(px, centroids[j]);
            if (d < best_d) {
                best_d = d;
                best_j = j;
            }
        }
        ws->indices[i] = idx_map[best_j];
        ws->pixels[i] = color_map[best_j];
    }
}

static const uint8_t BAYER_8X8[8][8] = {
    { 0, 32,  8, 40,  2, 34, 10, 42},
    {48, 16, 56, 24, 50, 18, 58, 26},
    {12, 44,  4, 36, 14, 46,  6, 38},
    {60, 28, 52, 20, 62, 30, 54, 22},
    { 3, 35, 11, 43,  1, 33,  9, 41},
    {51, 19, 59, 27, 49, 17, 57, 25},
    {15, 47,  7, 39, 13, 45,  5, 37},
    {63, 31, 55, 23, 61, 29, 53, 21},
};

void pix_quantize_bayer(pix_workspace_t *ws, const pix_palette_t *pal) {
    if (!pal || pal->count == 0) return;

    const int32_t dither_strength = 32; /* +/- 16 per channel */
    uint8_t k = pal->count;
    if (k > PIXELED_MAX_COLORS) k = PIXELED_MAX_COLORS;

    for (uint16_t y = 0; y < ws->height; y++) {
        const uint8_t *b_row = BAYER_8X8[y & 7];
        pix_rgb_t *p_row = ws->pixels + (size_t)y * ws->width;
        uint8_t *i_row = ws->indices + (size_t)y * ws->width;

        for (uint16_t x = 0; x < ws->width; x++) {
            int32_t offset = (((int32_t)b_row[x & 7] - 32) * dither_strength) >> 6;
            pix_rgb_t px;
            px.r = clamp_u8((int32_t)p_row[x].r + offset);
            px.g = clamp_u8((int32_t)p_row[x].g + offset);
            px.b = clamp_u8((int32_t)p_row[x].b + offset);

            int32_t best_d = 0x7FFFFFFF;
            uint8_t best_j = 0;
            for (uint8_t j = 0; j < k; j++) {
                int32_t d = rgb_dist_sq(px, pal->rgb[j]);
                if (d < best_d) {
                    best_d = d;
                    best_j = j;
                }
            }
            i_row[x] = best_j;
            p_row[x] = pal->rgb[best_j];
        }
    }
}

void pix_quantize_atkinson(pix_workspace_t *ws, const pix_palette_t *pal) {
    if (!pal || pal->count == 0) return;

    uint16_t w = ws->width;
    uint16_t h = ws->height;
    uint8_t k = pal->count;
    if (k > PIXELED_MAX_COLORS) k = PIXELED_MAX_COLORS;

    /* 3-row rolling error ring buffer (static, ~2.9 KB, zero stack) */
    static int16_t err[3][PIXELED_NORMAL_W][3];
    for (int r = 0; r < 3; r++) {
        for (uint16_t x = 0; x < w; x++) {
            err[r][x][0] = 0;
            err[r][x][1] = 0;
            err[r][x][2] = 0;
        }
    }

    for (uint16_t y = 0; y < h; y++) {
        int r0 = y % 3;
        int r1 = (y + 1) % 3;
        int r2 = (y + 2) % 3;
        pix_rgb_t *p_row = ws->pixels + (size_t)y * w;
        uint8_t *i_row = ws->indices + (size_t)y * w;

        for (uint16_t x = 0; x < w; x++) {
            int32_t cr = (int32_t)p_row[x].r + err[r0][x][0];
            int32_t cg = (int32_t)p_row[x].g + err[r0][x][1];
            int32_t cb = (int32_t)p_row[x].b + err[r0][x][2];
            err[r0][x][0] = 0;
            err[r0][x][1] = 0;
            err[r0][x][2] = 0;

            pix_rgb_t px = { clamp_u8(cr), clamp_u8(cg), clamp_u8(cb) };

            int32_t best_d = 0x7FFFFFFF;
            uint8_t best_j = 0;
            for (uint8_t j = 0; j < k; j++) {
                int32_t d = rgb_dist_sq(px, pal->rgb[j]);
                if (d < best_d) {
                    best_d = d;
                    best_j = j;
                }
            }
            i_row[x] = best_j;
            p_row[x] = pal->rgb[best_j];

            /* Atkinson diffuses 6/8 of quantization error (1/8 to 6 neighbors) */
            int16_t er = (int16_t)(((int32_t)px.r - (int32_t)pal->rgb[best_j].r) >> 3);
            int16_t eg = (int16_t)(((int32_t)px.g - (int32_t)pal->rgb[best_j].g) >> 3);
            int16_t eb = (int16_t)(((int32_t)px.b - (int32_t)pal->rgb[best_j].b) >> 3);

            if (x + 1 < w) {
                err[r0][x + 1][0] += er; err[r0][x + 1][1] += eg; err[r0][x + 1][2] += eb;
            }
            if (x + 2 < w) {
                err[r0][x + 2][0] += er; err[r0][x + 2][1] += eg; err[r0][x + 2][2] += eb;
            }
            if (y + 1 < h) {
                if (x > 0) {
                    err[r1][x - 1][0] += er; err[r1][x - 1][1] += eg; err[r1][x - 1][2] += eb;
                }
                err[r1][x][0] += er; err[r1][x][1] += eg; err[r1][x][2] += eb;
                if (x + 1 < w) {
                    err[r1][x + 1][0] += er; err[r1][x + 1][1] += eg; err[r1][x + 1][2] += eb;
                }
            }
            if (y + 2 < h) {
                err[r2][x][0] += er; err[r2][x][1] += eg; err[r2][x][2] += eb;
            }
        }
    }
}

void pix_process_viewport(const pix_viewport_t *src_vp, pix_viewport_t *dst_vp,
                          const pix_config_t *cfg, pix_workspace_t *ws) {
    const pix_palette_t *pal = pix_get_palette(cfg->palette_idx);
    if (!pal) return;

    uint16_t target_w = cfg->low_res ? PIXELED_LOWRES_W : PIXELED_NORMAL_W;
    uint16_t target_h = cfg->low_res ? PIXELED_LOWRES_H : PIXELED_NORMAL_H;

    pix_downsample_uyvyyy(src_vp, target_w, target_h, ws);
    if (cfg->dither == PIX_MODE_BAYER) {
        pix_quantize_bayer(ws, pal);
    } else if (cfg->dither == PIX_MODE_ATKINSON) {
        pix_quantize_atkinson(ws, pal);
    } else {
        pix_quantize_kmeans(ws, pal);
    }
#ifndef LOW_LEVEL
    if (dst_vp && dst_vp->buf) {
        pix_upsample_to_uyvyyy(ws, dst_vp);
    }
#else
    (void)dst_vp;
#endif
}
