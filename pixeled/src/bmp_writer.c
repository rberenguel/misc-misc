#include "pixeled.h"

#define PIXELED_BMP_MAX_OUT_W 640
#define PIXELED_BMP_IO_BUF    4096

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

/* Buffered writer to minimize VxWorks SD card write() syscalls (~21 calls for 640x528) */
typedef struct {
    pix_write_fn cb;
    void *ctx;
    size_t pos;
    int err;
} bmp_buf_t;

static uint8_t s_io_buf[PIXELED_BMP_IO_BUF];

static void buf_flush(bmp_buf_t *b) {
    if (b->err || b->pos == 0) return;
    if (b->cb(b->ctx, s_io_buf, b->pos) != (int)b->pos) {
        b->err = 1;
    }
    b->pos = 0;
}

static void buf_write(bmp_buf_t *b, const uint8_t *data, size_t len) {
    if (b->err) return;
    while (len > 0) {
        size_t avail = PIXELED_BMP_IO_BUF - b->pos;
        size_t take = (len < avail) ? len : avail;
        for (size_t i = 0; i < take; i++) {
            s_io_buf[b->pos + i] = data[i];
        }
        b->pos += take;
        data += take;
        len -= take;
        if (b->pos == PIXELED_BMP_IO_BUF) {
            buf_flush(b);
            if (b->err) return;
        }
    }
}

/*
 * Zero-malloc, near-zero-stack 8-bit indexed BMP writer with nearest-neighbor upscaling.
 * Exact 24-bit RGB palette stored in BMP color table; 3x smaller & faster than 24-bit BMP
 * (640x528 = ~338 KB, ~21 buffered writes).
 */
int pix_write_bmp(const pix_workspace_t *ws, const pix_palette_t *pal,
                  uint8_t include_strip, uint8_t scale,
                  pix_write_fn write_cb, void *ctx) {
    if (!ws || !pal || pal->count == 0 || !write_cb || ws->width == 0 || ws->height == 0) {
        return -1;
    }
    if (scale == 0) scale = 1;
    while ((uint32_t)ws->width * (uint32_t)scale > PIXELED_BMP_MAX_OUT_W && scale > 1) {
        scale--;
    }

    uint16_t out_w = (uint16_t)(ws->width * scale);
    uint16_t out_h = (uint16_t)(ws->height * scale);
    uint16_t strip_h = include_strip
                           ? (uint16_t)((out_h >= 240) ? 48 : (out_h >= 120 ? 12 : 6))
                           : 0;
    uint16_t total_h = (uint16_t)(out_h + strip_h);

    uint32_t pal_entries = (pal->count > PIXELED_MAX_COLORS) ? PIXELED_MAX_COLORS : pal->count;
    uint32_t pal_bytes = pal_entries * 4u;
    uint32_t data_offset = 54u + pal_bytes;
    uint32_t row_bytes = ((uint32_t)out_w + 3u) & ~3u;
    uint32_t pixel_bytes = row_bytes * (uint32_t)total_h;
    uint32_t file_size = data_offset + pixel_bytes;

    bmp_buf_t out = { .cb = write_cb, .ctx = ctx, .pos = 0, .err = 0 };

    uint8_t hdr[54] = {0};
    hdr[0] = 'B';
    hdr[1] = 'M';
    put_le32(&hdr[2], file_size);
    put_le32(&hdr[10], data_offset);
    put_le32(&hdr[14], 40u);
    put_le32(&hdr[18], (uint32_t)out_w);
    put_le32(&hdr[22], (uint32_t)total_h);
    put_le16(&hdr[26], 1u);
    put_le16(&hdr[28], 8u); /* 8-bit indexed */
    put_le32(&hdr[34], pixel_bytes);
    put_le32(&hdr[46], pal_entries);
    put_le32(&hdr[50], pal_entries);
    buf_write(&out, hdr, sizeof(hdr));

    /* Write exact 24-bit RGB Lospec palette table (BGRA order) */
    for (uint32_t i = 0; i < pal_entries; i++) {
        uint8_t entry[4] = { pal->rgb[i].b, pal->rgb[i].g, pal->rgb[i].r, 0 };
        buf_write(&out, entry, 4);
    }

    static uint8_t row_buf[PIXELED_BMP_MAX_OUT_W + 4];
    for (uint32_t i = out_w; i < row_bytes; i++) {
        row_buf[i] = 0;
    }

    /* Bottom-up: write palette strip first if enabled */
    if (strip_h > 0) {
        for (uint16_t x = 0; x < out_w; x++) {
            uint8_t idx = (uint8_t)(((uint32_t)x * pal_entries) / out_w);
            if (idx >= pal_entries) idx = (uint8_t)(pal_entries - 1);
            row_buf[x] = idx;
        }
        for (uint16_t y = 0; y < strip_h; y++) {
            buf_write(&out, row_buf, row_bytes);
        }
    }

    /* Image rows bottom-up, nearest-neighbor upscaled by `scale` */
    for (int y = (int)ws->height - 1; y >= 0; y--) {
        const uint8_t *src = ws->indices + (size_t)y * ws->width;
        uint8_t *dst = row_buf;
        for (uint16_t x = 0; x < ws->width; x++) {
            uint8_t idx = src[x];
            if (idx >= pal_entries) idx = 0;
            for (uint8_t sx = 0; sx < scale; sx++) {
                *dst++ = idx;
            }
        }
        for (uint8_t sy = 0; sy < scale; sy++) {
            buf_write(&out, row_buf, row_bytes);
        }
    }

    buf_flush(&out);
    return out.err ? -1 : 0;
}
