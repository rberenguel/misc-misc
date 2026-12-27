#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/pixeled.h"
#include "../src/palettes.h"

static uint8_t g_vp_src[PIXELED_VP_SIZE];
static uint8_t g_vp_dst[PIXELED_VP_SIZE];
static pix_workspace_t g_ws;

static int file_write_cb(void *ctx, const uint8_t *data, size_t len) {
    FILE *f = (FILE *)ctx;
    size_t n = fwrite(data, 1, len, f);
    return (n == len) ? (int)n : -1;
}

/*
 * Generate a colorful synthetic scene in Canon UYVYYY 720x240 format (180 blocks x 240 rows)
 * mapped to a physical 4:3 sensor/LCD (so 1 block width = 16/9 of 1 row height).
 */
static void generate_test_viewport(uint8_t *vp) {
    for (uint16_t y = 0; y < PIXELED_VP_HEIGHT; y++) {
        uint8_t *row = vp + (size_t)y * PIXELED_VP_ROW_BYTES;
        for (uint16_t bx = 0; bx < PIXELED_VP_Y_WIDTH / 4; bx++) {
            /* Physical 4:3 coordinates scaled to 320x240 (square pixels) */
            int32_t px = ((int32_t)bx * 320) / 180;
            int32_t py = (int32_t)y;
            int32_t dx = px - 220;
            int32_t dy = py - 72;
            int32_t dist2 = dx * dx + dy * dy;

            pix_rgb_t c;
            if (dist2 < 34 * 34) {
                /* True circular sun in 4:3 physical space */
                c.r = 255;
                c.g = (uint8_t)(220 - (dist2 * 50) / (34 * 34));
                c.b = 110;
            } else if (py > 168 + ((px * 3) % 29) / 3 - (px / 18)) {
                /* Foreground dark hill */
                c.r = (uint8_t)(30 + (px / 10));
                c.g = (uint8_t)(55 + ((py - 140) / 3));
                c.b = 45;
            } else if (py > 136 + ((px * 5) % 37) / 4) {
                /* Midground purple-blue ridge */
                c.r = 70;
                c.g = 65;
                c.b = 115;
            } else {
                /* Sky gradient */
                c.r = (uint8_t)(40 + (py * 200) / 168);
                c.g = (uint8_t)(55 + (py * 90) / 168);
                c.b = (uint8_t)(145 - (py * 65) / 168);
            }

            pix_yuv_t yuv;
            pix_rgb_to_yuv(c, &yuv);
            uint8_t *b = row + (size_t)bx * 6;
            b[0] = (uint8_t)yuv.u;
            b[1] = yuv.y;
            b[2] = (uint8_t)yuv.v;
            b[3] = yuv.y;
            b[4] = yuv.y;
            b[5] = yuv.y;
        }
    }
}

static int run_case(const char *out_path, pix_config_t cfg) {
    pix_viewport_t src_vp = {
        .buf = g_vp_src,
        .blocks = PIXELED_VP_Y_WIDTH / 4,
        .height = PIXELED_VP_HEIGHT,
        .row_bytes = PIXELED_VP_ROW_BYTES,
    };
    pix_viewport_t dst_vp = {
        .buf = g_vp_dst,
        .blocks = PIXELED_VP_Y_WIDTH / 4,
        .height = PIXELED_VP_HEIGHT,
        .row_bytes = PIXELED_VP_ROW_BYTES,
    };

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    pix_process_viewport(&src_vp, &dst_vp, &cfg, &g_ws);
    clock_gettime(CLOCK_MONOTONIC, &t1);

    double ms = (double)(t1.tv_sec - t0.tv_sec) * 1000.0 +
                (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;

    FILE *f = fopen(out_path, "wb");
    if (!f) {
        perror(out_path);
        return 1;
    }
    const pix_palette_t *pal = pix_get_palette(cfg.palette_idx);
    uint8_t scale = cfg.low_res ? 8u : 4u;
    int rc = pix_write_bmp(&g_ws, pal, cfg.palette_strip, scale, file_write_cb, f);
    fclose(f);

    printf("  %-34s | %-13s | %3ux%-3u | %-6s | %.2f ms\n",
           out_path,
           pal ? pal->name : "?",
           g_ws.width, g_ws.height,
           cfg.dither ? "bayer" : "kmeans",
           ms);
    return rc != 0;
}

int main(int argc, char **argv) {
    const char *out_dir = (argc > 1) ? argv[1] : "build/out";
    printf("Pixeled offline simulator (workspace=%zu bytes, viewport=%u bytes, palettes=%u)\n",
           sizeof(g_ws), PIXELED_VP_SIZE, PIXELED_PALETTE_COUNT);

    generate_test_viewport(g_vp_src);

    char path[256];
    int failures = 0;

    snprintf(path, sizeof(path), "%s/slso8_160x120_kmeans.bmp", out_dir);
    failures += run_case(path, (pix_config_t){.palette_idx = 3, .low_res = 0, .dither = 0, .palette_strip = 1});

    snprintf(path, sizeof(path), "%s/slso8_160x120_bayer.bmp", out_dir);
    failures += run_case(path, (pix_config_t){.palette_idx = 3, .low_res = 0, .dither = 1, .palette_strip = 1});

    snprintf(path, sizeof(path), "%s/gameboy_80x60_kmeans.bmp", out_dir);
    failures += run_case(path, (pix_config_t){.palette_idx = 0, .low_res = 1, .dither = 0, .palette_strip = 1});

    snprintf(path, sizeof(path), "%s/twilight5_80x60_bayer.bmp", out_dir);
    failures += run_case(path, (pix_config_t){.palette_idx = 1, .low_res = 1, .dither = PIX_MODE_BAYER, .palette_strip = 1});

    snprintf(path, sizeof(path), "%s/dawnbringer8_160x120_atkinson.bmp", out_dir);
    failures += run_case(path, (pix_config_t){.palette_idx = 4, .low_res = 0, .dither = PIX_MODE_ATKINSON, .palette_strip = 1});

    /* Sanity check: verify viewport writeback round-trip is non-zero */
    size_t non_zero = 0;
    for (size_t i = 0; i < PIXELED_VP_SIZE; i++) {
        if (g_vp_dst[i] != 0) non_zero++;
    }
    if (non_zero < PIXELED_VP_SIZE / 2) {
        fprintf(stderr, "FAIL: UYVYYY writeback buffer looks empty (%zu bytes)\n", non_zero);
        return 1;
    }

    return failures ? 1 : 0;
}
