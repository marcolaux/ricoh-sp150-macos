#include "halftone.h"

#include <math.h>
#include <string.h>

/*
 * 8x8 45-degree clustered-dot halftone screen (values 1..64, scaled to 1..254).
 * Tuned for 600/1200x600 DPI monochrome laser engines:
 *  - Avoids isolated single-pixel toner dropout in midtones
 *  - Preserves pure black (255 -> always 1) and pure white (0 -> always 0)
 *  - Compresses very cleanly with JBIG1 to fit Ricoh SP 150's small page RAM
 */
static const uint8_t laser_screen_8x8[8][8] = {
    {  34,  48,  40,  32,  29,  15,  23,  31 },
    {  42,  58,  56,  50,  21,   5,   7,  13 },
    {  52,  60,  62,  46,  11,   3,   1,  17 },
    {  38,  54,  44,  36,  25,   9,  19,  27 },
    {  28,  14,  22,  30,  35,  49,  41,  33 },
    {  20,   4,   6,  12,  43,  59,  57,  51 },
    {  10,   2,   0,  16,  53,  61,  63,  47 },
    {  24,   8,  18,  26,  39,  55,  45,  37 }
};

void halftone_init(halftone_ctx_t *ctx,
                   int toner_save,
                   int brightness,
                   int density_low,
                   int density_mid,
                   int density_high) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->toner_save   = toner_save ? 1 : 0;
    ctx->brightness   = brightness;
    ctx->density_low  = density_low;
    ctx->density_mid  = density_mid;
    ctx->density_high = density_high;

    /* Clamp ranges */
    if (ctx->brightness < -100) ctx->brightness = -100;
    if (ctx->brightness >  100) ctx->brightness =  100;
    if (ctx->density_low  < -3) ctx->density_low  = -3;
    if (ctx->density_low  >  3) ctx->density_low  =  3;
    if (ctx->density_mid  < -3) ctx->density_mid  = -3;
    if (ctx->density_mid  >  3) ctx->density_mid  =  3;
    if (ctx->density_high < -3) ctx->density_high = -3;
    if (ctx->density_high >  3) ctx->density_high =  3;

    /* Build 256-entry ink LUT (input: 0=white .. 255=black) */
    ctx->lut[0] = 0;
    for (int i = 1; i < 256; i++) {
        double v = (double)i / 255.0; /* 0.0 = white, 1.0 = black */

        /* Mild laser dot-gain compensation (gamma ~0.92 keeps midtones open) */
        v = pow(v, 0.92);

        /* Brightness: positive = lighter (less ink), negative = darker (more ink) */
        if (ctx->brightness != 0) {
            v -= (double)ctx->brightness * 0.0025;
        }

        /* 3-band density tweaks (highlights, midtones, shadows) */
        if (ctx->density_low != 0) {
            double w = (1.0 - v) * (1.0 - v);
            v += (double)ctx->density_low * 0.04 * w;
        }
        if (ctx->density_mid != 0) {
            double w = 4.0 * v * (1.0 - v);
            v += (double)ctx->density_mid * 0.05 * w;
        }
        if (ctx->density_high != 0) {
            double w = v * v;
            v += (double)ctx->density_high * 0.04 * w;
        }

        /* Toner save mode: reduce maximum density to ~68% */
        if (ctx->toner_save) {
            v *= 0.68;
        }

        if (v < 0.0) v = 0.0;
        if (v > 1.0) v = 1.0;

        /* Keep pure solid black solid unless toner_save is active */
        if (i == 255 && !ctx->toner_save && ctx->brightness <= 0 && ctx->density_high >= 0) {
            ctx->lut[i] = 255;
        } else {
            int out_v = (int)lrint(v * 255.0);
            if (out_v < 0) out_v = 0;
            if (out_v > 255) out_v = 255;
            ctx->lut[i] = (uint8_t)out_v;
        }
    }
}

static inline uint8_t read_ink(const uint8_t *src_row,
                               uint32_t x,
                               uint32_t bpp,
                               uint32_t color_space) {
    /*
     * CUPS ColorSpace values:
     *   0  = CUPS_CSPACE_W    (0=black, 255=white)
     *   1  = CUPS_CSPACE_RGB  (0=black, 255=white)
     *   3  = CUPS_CSPACE_K    (0=white, 255=black)
     *   18 = CUPS_CSPACE_SW   (0=black, 255=white)
     *   19 = CUPS_CSPACE_SRGB (0=black, 255=white)
     */
    if (bpp == 1) {
        uint8_t bit = (src_row[x >> 3] >> (7 - (x & 7))) & 1u;
        if (color_space == 3) {
            return bit ? 255u : 0u;
        }
        return bit ? 0u : 255u;
    } else if (bpp == 8) {
        uint8_t g = src_row[x];
        return (color_space == 3) ? g : (uint8_t)(255u - g);
    } else if (bpp == 24) {
        const uint8_t *p = src_row + (size_t)x * 3u;
        /* Integer BT.601 luminance */
        uint32_t luma = (77u * p[0] + 150u * p[1] + 29u * p[2] + 128u) >> 8;
        return (uint8_t)(255u - luma);
    } else if (bpp == 32) {
        const uint8_t *p = src_row + (size_t)x * 4u;
        if (color_space == 6) { /* CMYK */
            uint32_t k = p[3] + ((77u * p[0] + 150u * p[1] + 29u * p[2]) >> 8);
            return (k > 255u) ? 255u : (uint8_t)k;
        }
        uint32_t luma = (77u * p[0] + 150u * p[1] + 29u * p[2] + 128u) >> 8;
        return (uint8_t)(255u - luma);
    }
    return 0;
}

int halftone_row(const halftone_ctx_t *ctx,
                 const uint8_t *src_row,
                 uint32_t src_width,
                 uint32_t bits_per_pixel,
                 uint32_t color_space,
                 uint32_t y,
                 uint8_t *dst_row,
                 uint32_t fw_width,
                 int flip_x) {
    uint32_t fw_bpl = (fw_width + 7u) / 8u;
    memset(dst_row, 0, fw_bpl);

    uint32_t limit = (src_width < fw_width) ? src_width : fw_width;
    const uint8_t *screen_row = laser_screen_8x8[y & 7u];
    int has_ink = 0;

    for (uint32_t x = 0; x < limit; x++) {
        uint32_t sx = flip_x ? (limit - 1u - x) : x;
        uint8_t raw_ink = read_ink(src_row, sx, bits_per_pixel, color_space);
        if (raw_ink == 0) continue;

        has_ink = 1;
        uint8_t ink = ctx->lut[raw_ink];
        if (ink == 0) continue;

        /* Screen threshold in [1..254] so ink=255 is ALWAYS black, ink=0 ALWAYS white */
        uint32_t thresh = (uint32_t)screen_row[x & 7u] * 4u + 1u;
        if ((uint32_t)ink >= thresh) {
            dst_row[x >> 3] |= (uint8_t)(0x80u >> (x & 7u));
        }
    }

    return has_ink;
}
