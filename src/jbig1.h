#ifndef JBIG1_H
#define JBIG1_H

#include <stddef.h>
#include <stdint.h>

/*
 * Clean-room ITU-T T.82 (JBIG1) single-layer encoder matching the
 * Ricoh SP 150 / SP 150w LHPL wire parameters:
 *   D = 0, DL = 0, P = 1, L0 = 128, MX = 0, MY = 0,
 *   ORDER = 0, OPTIONS = 0x40 (LRLTWO, 2-line template),
 *   stripe termination = SDRST (0xFF 0x03).
 */

typedef struct {
    uint8_t *data;
    size_t   len;
    size_t   cap;
} jbig1_buf_t;

int  jbig1_encode_lhpl(const uint8_t *bitmap,
                       uint32_t width,
                       uint32_t height,
                       jbig1_buf_t *out);

void jbig1_buf_free(jbig1_buf_t *buf);

#endif /* JBIG1_H */
