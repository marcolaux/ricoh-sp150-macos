#include "jbig1.h"

#include <stdlib.h>
#include <string.h>

/*
 * ITU-T T.82 / ISO/IEC 11544 Table 24:
 * QM-coder probability estimation state machine (113 states).
 */
static const uint16_t t82_lsz[113] = {
    0x5a1d, 0x2586, 0x1114, 0x080b, 0x03d8, 0x01da, 0x00e5, 0x006f,
    0x0036, 0x001a, 0x000d, 0x0006, 0x0003, 0x0001, 0x5a7f, 0x3f25,
    0x2cf2, 0x207c, 0x17b9, 0x1182, 0x0cef, 0x09a1, 0x072f, 0x055c,
    0x0406, 0x0303, 0x0240, 0x01b1, 0x0144, 0x00f5, 0x00b7, 0x008a,
    0x0068, 0x004e, 0x003b, 0x002c, 0x5ae1, 0x484c, 0x3a0d, 0x2ef1,
    0x261f, 0x1f33, 0x19a8, 0x1518, 0x1177, 0x0e74, 0x0bfb, 0x09f8,
    0x0861, 0x0706, 0x05cd, 0x04de, 0x040f, 0x0363, 0x02d4, 0x025c,
    0x01f8, 0x01a4, 0x0160, 0x0125, 0x00f6, 0x00cb, 0x00ab, 0x008f,
    0x5b12, 0x4d04, 0x412c, 0x37d8, 0x2fe8, 0x293c, 0x2379, 0x1edf,
    0x1aa9, 0x174e, 0x1424, 0x119c, 0x0f6b, 0x0d51, 0x0bb6, 0x0a40,
    0x5832, 0x4d1c, 0x438e, 0x3bdd, 0x34ee, 0x2eae, 0x299a, 0x2516,
    0x5570, 0x4ca9, 0x44d9, 0x3e22, 0x3824, 0x32b4, 0x2e17, 0x56a8,
    0x4f46, 0x47e5, 0x41cf, 0x3c3d, 0x375e, 0x5231, 0x4c0f, 0x4639,
    0x415e, 0x5627, 0x50e7, 0x4b85, 0x5597, 0x504f, 0x5a10, 0x5522,
    0x59eb
};

static const uint8_t t82_nlps[113] = {
      1,  14,  16,  18,  20,  23,  25,  28,
     30,  33,  35,   9,  10,  12,  15,  36,
     38,  39,  40,  42,  43,  45,  46,  48,
     49,  51,  52,  54,  56,  57,  59,  60,
     62,  63,  32,  33,  37,  64,  65,  67,
     68,  69,  70,  72,  73,  74,  75,  77,
     78,  79,  48,  50,  50,  51,  52,  53,
     54,  55,  56,  57,  58,  59,  61,  61,
     65,  80,  81,  82,  83,  84,  86,  87,
     87,  72,  72,  74,  74,  75,  77,  77,
     80,  88,  89,  90,  91,  92,  93,  86,
     88,  95,  96,  97,  99,  99,  93,  95,
    101, 102, 103, 104,  99, 105, 106, 107,
    103, 105, 108, 109, 110, 111, 110, 112,
    112
};

static const uint8_t t82_nmps[113] = {
      1,   2,   3,   4,   5,   6,   7,   8,
      9,  10,  11,  12,  13,  13,  15,  16,
     17,  18,  19,  20,  21,  22,  23,  24,
     25,  26,  27,  28,  29,  30,  31,  32,
     33,  34,  35,   9,  37,  38,  39,  40,
     41,  42,  43,  44,  45,  46,  47,  48,
     49,  50,  51,  52,  53,  54,  55,  56,
     57,  58,  59,  60,  61,  62,  63,  32,
     65,  66,  67,  68,  69,  70,  71,  72,
     73,  74,  75,  76,  77,  78,  79,  48,
     81,  82,  83,  84,  85,  86,  87,  71,
     89,  90,  91,  92,  93,  94,  86,  96,
     97,  98,  99, 100,  93, 102, 103, 104,
     99, 106, 107, 103, 109, 107, 111, 109,
    111
};

static const uint8_t t82_swtch[113] = {
    1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
    1
};

static int buf_reserve(jbig1_buf_t *b, size_t add) {
    if (b->len + add <= b->cap) return 0;
    size_t ncap = b->cap ? b->cap * 2 : 65536;
    while (ncap < b->len + add) ncap *= 2;
    uint8_t *nd = (uint8_t *)realloc(b->data, ncap);
    if (!nd) return -1;
    b->data = nd;
    b->cap = ncap;
    return 0;
}

static inline int buf_put(jbig1_buf_t *b, uint8_t v) {
    if (b->len >= b->cap) {
        if (buf_reserve(b, 1) < 0) return -1;
    }
    b->data[b->len++] = v;
    return 0;
}

typedef struct {
    uint8_t      st[1024];  /* state index 0..112 per 10-bit context */
    uint8_t      mps[1024]; /* MPS bit (0 or 1) per 10-bit context */
    uint32_t     a;         /* interval size (0x8000 .. 0x10000) */
    uint32_t     c;         /* code register */
    int          ct;        /* bit counter */
    int          sc;        /* stacked 0xFF byte counter */
    int          buffer;    /* buffered output byte (-1 = none) */
    int          err;
    jbig1_buf_t *out;
} qm_enc_t;

static void qm_init(qm_enc_t *e, jbig1_buf_t *out) {
    memset(e->st, 0, sizeof(e->st));
    memset(e->mps, 0, sizeof(e->mps));
    e->a = 0x10000u;
    e->c = 0;
    e->ct = 11;
    e->sc = 0;
    e->buffer = -1;
    e->err = 0;
    e->out = out;
}

static inline void qm_emit_byte(qm_enc_t *e, uint8_t b) {
    if (buf_put(e->out, b) < 0) e->err = -1;
}

static void qm_byteout(qm_enc_t *e) {
    uint32_t temp = e->c >> 19;
    if (temp > 0xffu) {
        if (e->buffer >= 0) {
            uint8_t b = (uint8_t)(e->buffer + 1);
            qm_emit_byte(e, b);
            if (b == 0xffu) {
                qm_emit_byte(e, 0x00u);
            }
        }
        while (e->sc > 0) {
            qm_emit_byte(e, 0x00u);
            e->sc--;
        }
        e->buffer = (int)(temp & 0xffu);
    } else if (temp == 0xffu) {
        e->sc++;
    } else {
        if (e->buffer >= 0) {
            qm_emit_byte(e, (uint8_t)e->buffer);
        }
        while (e->sc > 0) {
            qm_emit_byte(e, 0xffu);
            qm_emit_byte(e, 0x00u);
            e->sc--;
        }
        e->buffer = (int)temp;
    }
    e->c &= 0x7ffffu;
}

static inline void qm_encode(qm_enc_t *e, int cx, int pix) {
    uint8_t s = e->st[cx];
    uint32_t lsz = t82_lsz[s];
    e->a -= lsz;

    if (pix == e->mps[cx]) {
        /* MPS */
        if (e->a < 0x8000u) {
            if (e->a < lsz) {
                e->c += e->a;
                e->a = lsz;
            }
            e->st[cx] = t82_nmps[s];
            do {
                e->a <<= 1;
                e->c <<= 1;
                e->ct--;
                if (e->ct == 0) {
                    qm_byteout(e);
                    e->ct = 8;
                }
            } while (e->a < 0x8000u);
        }
    } else {
        /* LPS */
        if (e->a >= lsz) {
            e->c += e->a;
            e->a = lsz;
        }
        if (t82_swtch[s]) {
            e->mps[cx] ^= 1u;
        }
        e->st[cx] = t82_nlps[s];
        do {
            e->a <<= 1;
            e->c <<= 1;
            e->ct--;
            if (e->ct == 0) {
                qm_byteout(e);
                e->ct = 8;
            }
        } while (e->a < 0x8000u);
    }
}

static void qm_flush(qm_enc_t *e) {
    /* ITU-T T.82 CLEARBITS + FINALWRITES */
    uint32_t temp = (e->a - 1u + e->c) & 0xffff0000u;
    if (temp < e->c) {
        e->c = temp + 0x8000u;
    } else {
        e->c = temp;
    }
    e->c <<= e->ct;

    if (e->c & 0xf8000000u) {
        if (e->buffer >= 0) {
            uint8_t b = (uint8_t)(e->buffer + 1);
            qm_emit_byte(e, b);
            if (b == 0xffu) {
                qm_emit_byte(e, 0x00u);
            }
        }
        if (e->c & 0x07fff800u) {
            while (e->sc > 0) {
                qm_emit_byte(e, 0x00u);
                e->sc--;
            }
        }
    } else {
        if (e->buffer >= 0) {
            qm_emit_byte(e, (uint8_t)e->buffer);
        }
        while (e->sc > 0) {
            qm_emit_byte(e, 0xffu);
            qm_emit_byte(e, 0x00u);
            e->sc--;
        }
    }

    if (e->c & 0x07fff800u) {
        uint8_t b1 = (uint8_t)((e->c >> 19) & 0xffu);
        qm_emit_byte(e, b1);
        if (b1 == 0xffu) {
            qm_emit_byte(e, 0x00u);
        }
        if (e->c & 0x0007f800u) {
            uint8_t b2 = (uint8_t)((e->c >> 11) & 0xffu);
            qm_emit_byte(e, b2);
            if (b2 == 0xffu) {
                qm_emit_byte(e, 0x00u);
            }
        }
    }
}

int jbig1_encode_lhpl(const uint8_t *bitmap,
                      uint32_t width,
                      uint32_t height,
                      jbig1_buf_t *out) {
    memset(out, 0, sizeof(*out));
    if (buf_reserve(out, 65536) < 0) return -1;

    const uint32_t l0 = 128;
    const uint32_t bpl = (width + 7u) / 8u;

    /* 20-byte JBIG1 BIH matching Ricoh SP 150 LHPL exact parameters */
    uint8_t bih[20];
    bih[0]  = 0;                          /* DL = 0 */
    bih[1]  = 0;                          /* D  = 0 */
    bih[2]  = 1;                          /* P  = 1 */
    bih[3]  = 0;                          /* fill */
    bih[4]  = (uint8_t)(width >> 24);     /* XD */
    bih[5]  = (uint8_t)(width >> 16);
    bih[6]  = (uint8_t)(width >> 8);
    bih[7]  = (uint8_t)(width);
    bih[8]  = (uint8_t)(height >> 24);    /* YD */
    bih[9]  = (uint8_t)(height >> 16);
    bih[10] = (uint8_t)(height >> 8);
    bih[11] = (uint8_t)(height);
    bih[12] = (uint8_t)(l0 >> 24);        /* L0 = 128 */
    bih[13] = (uint8_t)(l0 >> 16);
    bih[14] = (uint8_t)(l0 >> 8);
    bih[15] = (uint8_t)(l0);
    bih[16] = 0;                          /* MX = 0 */
    bih[17] = 0;                          /* MY = 0 */
    bih[18] = 0;                          /* ORDER = 0 */
    bih[19] = 0x40;                       /* OPTIONS = LRLTWO */

    memcpy(out->data, bih, 20);
    out->len = 20;

    qm_enc_t enc;
    uint32_t num_stripes = (height + l0 - 1u) / l0;

    for (uint32_t s = 0; s < num_stripes; s++) {
        uint32_t y_start = s * l0;
        uint32_t y_end = y_start + l0;
        if (y_end > height) y_end = height;

        /* Reset QM encoder at every stripe (SDRST) */
        size_t stripe_start = out->len;
        qm_init(&enc, out);

        for (uint32_t y = y_start; y < y_end; y++) {
            const uint8_t *cur = bitmap + (size_t)y * bpl;
            /* With SDRST (0xFF 0x03), each stripe resets previous-line context to all-zero */
            const uint8_t *prv = (y > y_start) ? (bitmap + (size_t)(y - 1) * bpl) : NULL;

            /*
             * Shift-register implementation of ITU-T T.82 2-line template (LRLTWO):
             *   Row y-1: (x-3,y-1)..(x+2,y-1) -> context bits 9..4
             *   Row y  : (x-4,y)  ..(x-1,y)   -> context bits 3..0
             */
            uint32_t line_cur = 0;
            uint32_t line_prv = prv ? ((uint32_t)prv[0] << 8) : 0u;

            for (uint32_t byte_i = 0; byte_i < bpl; byte_i++) {
                line_cur |= (uint32_t)cur[byte_i];
                if (prv && (byte_i + 1u < bpl)) {
                    line_prv |= (uint32_t)prv[byte_i + 1u];
                }

                uint32_t x_base = byte_i * 8u;
                uint32_t bits = (width - x_base < 8u) ? (width - x_base) : 8u;

                for (uint32_t bit = 0; bit < bits; bit++) {
                    line_cur <<= 1;
                    line_prv <<= 1;

                    int pix = (int)((line_cur >> 8) & 1u);
                    int cx  = (int)(((line_cur >> 9) & 0x0fu) | ((line_prv >> 10) & 0x3f0u));
                    qm_encode(&enc, cx, pix);
                }
            }
            if (enc.err < 0) return -1;
        }

        qm_flush(&enc);
        /* Strip trailing 0x00 bytes before SDRST marker (per ITU-T T.82) */
        while (out->len > stripe_start && out->data[out->len - 1] == 0x00u) {
            if (out->len >= stripe_start + 2 && out->data[out->len - 2] == 0xffu) {
                /* Do not strip stuffed 0x00 after 0xFF! Wait: in T.82 a trailing 0xFF 0x00 is also kept. */
                break;
            }
            out->len--;
        }
        /* SDRST marker (0xFF 0x03) matching official Ricoh LHPL stream */
        qm_emit_byte(&enc, 0xffu);
        qm_emit_byte(&enc, 0x03u);
        if (enc.err < 0) return -1;
    }

    return 0;
}

void jbig1_buf_free(jbig1_buf_t *buf) {
    if (buf->data) {
        free(buf->data);
        buf->data = NULL;
    }
    buf->len = 0;
    buf->cap = 0;
}
