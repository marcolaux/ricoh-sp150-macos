#ifndef HALFTONE_H
#define HALFTONE_H

#include <stdint.h>

typedef struct {
    int toner_save;      /* 0 = off, 1 = on */
    int brightness;      /* -100 .. +100 (default 0) */
    int density_low;     /* -3 .. +3 (highlights) */
    int density_mid;     /* -3 .. +3 (midtones) */
    int density_high;    /* -3 .. +3 (shadows) */
    uint8_t lut[256];    /* ink_in (0=white..255=black) -> adjusted ink (0..255) */
} halftone_ctx_t;

void halftone_init(halftone_ctx_t *ctx,
                   int toner_save,
                   int brightness,
                   int density_low,
                   int density_mid,
                   int density_high);

/*
 * Convert one CUPS raster scanline into 1-bit MSB-first packed pixels
 * (1 = black toner, 0 = white paper) inside dst_row (zero-padded to fw_width).
 * Returns 1 if any non-white pixel was found on the row, 0 if completely blank.
 */
int halftone_row(const halftone_ctx_t *ctx,
                 const uint8_t *src_row,
                 uint32_t src_width,
                 uint32_t bits_per_pixel,
                 uint32_t color_space,
                 uint32_t y,
                 uint8_t *dst_row,
                 uint32_t fw_width,
                 int flip_x);

#endif /* HALFTONE_H */
