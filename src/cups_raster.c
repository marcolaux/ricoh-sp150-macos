#include "cups_raster.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint32_t bswap32_u(uint32_t v) {
    return ((v & 0x000000FFu) << 24) |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0xFF000000u) >> 24);
}

static int read_exact(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n) {
        ssize_t rc = read(fd, p + got, n - got);
        if (rc <= 0) {
            return (got == 0 && rc == 0) ? 0 : -1;
        }
        got += (size_t)rc;
    }
    return 1;
}

static int read_byte(int fd, uint8_t *out) {
    ssize_t rc = read(fd, out, 1);
    return (rc == 1) ? 1 : 0;
}

int raster_open(raster_reader_t *r, int fd) {
    uint8_t sync[4];
    memset(r, 0, sizeof(*r));
    r->fd = fd;

    if (read_exact(fd, sync, 4) != 1) {
        return -1;
    }

    /*
     * Host is little-endian (arm64 / x86_64).
     * Big-endian magic:    "RaS2" (compressed v2), "RaS3" (uncompressed v3)
     * Little-endian magic: "2SaR" (compressed v2), "3SaR" (uncompressed v3)
     */
    if (memcmp(sync, "3SaR", 4) == 0) {
        r->swapped = 0;
        r->compressed = 0;
    } else if (memcmp(sync, "RaS3", 4) == 0) {
        r->swapped = 1;
        r->compressed = 0;
    } else if (memcmp(sync, "2SaR", 4) == 0) {
        r->swapped = 0;
        r->compressed = 1;
    } else if (memcmp(sync, "RaS2", 4) == 0) {
        r->swapped = 1;
        r->compressed = 1;
    } else {
        fprintf(stderr, "ERROR: Unsupported CUPS raster magic: %02x %02x %02x %02x\n",
                sync[0], sync[1], sync[2], sync[3]);
        return -1;
    }

    return 0;
}

void raster_close(raster_reader_t *r) {
    if (r->line_buf) {
        free(r->line_buf);
        r->line_buf = NULL;
    }
}

int raster_read_header(raster_reader_t *r, cups_page_header2_t *hdr) {
    uint8_t raw[1796];
    int rc = read_exact(r->fd, raw, sizeof(raw));
    if (rc <= 0) {
        return rc; /* 0 = clean EOF, -1 = error */
    }

    memcpy(hdr, raw, sizeof(*hdr));

    if (r->swapped) {
        /* Swap all 32-bit integer / float fields between offset 256 and 636 */
        uint32_t *u = (uint32_t *)((uint8_t *)hdr + 256);
        size_t count = (640 - 256) / 4;
        for (size_t i = 0; i < count; i++) {
            u[i] = bswap32_u(u[i]);
        }
    }

    r->bytes_per_line = hdr->cupsBytesPerLine;
    r->bpp = (hdr->cupsBitsPerPixel >= 8) ? (hdr->cupsBitsPerPixel / 8) : 1;
    if (r->bpp == 0) r->bpp = 1;
    r->line_repeat = 0;

    if (r->compressed && r->bytes_per_line > 0) {
        uint8_t *nb = (uint8_t *)realloc(r->line_buf, r->bytes_per_line);
        if (!nb) return -1;
        r->line_buf = nb;
    }

    return 1;
}

int raster_read_line(raster_reader_t *r, uint8_t *dst, uint32_t len) {
    if (!r->compressed) {
        return read_exact(r->fd, dst, len) == 1 ? 0 : -1;
    }

    /* CUPS Raster v2 PackBits decompression */
    if (r->line_repeat > 0) {
        r->line_repeat--;
        memcpy(dst, r->line_buf, len);
        return 0;
    }

    uint8_t rep = 0;
    if (!read_byte(r->fd, &rep)) return -1;
    r->line_repeat = rep; /* number of ADDITIONAL times to repeat this line */

    uint32_t pos = 0;
    uint32_t bpp = r->bpp;
    while (pos < r->bytes_per_line) {
        uint8_t code = 0;
        if (!read_byte(r->fd, &code)) return -1;

        if (code < 128) {
            /* Repeat next pixel (code + 1) times */
            uint32_t count = (uint32_t)code + 1;
            uint8_t px[16];
            if (bpp > sizeof(px)) return -1;
            if (read_exact(r->fd, px, bpp) != 1) return -1;
            for (uint32_t i = 0; i < count && pos < r->bytes_per_line; i++) {
                uint32_t c = (r->bytes_per_line - pos < bpp) ? (r->bytes_per_line - pos) : bpp;
                memcpy(r->line_buf + pos, px, c);
                pos += c;
            }
        } else {
            /* Literal run of (257 - code) pixels */
            uint32_t count = 257u - (uint32_t)code;
            uint32_t nbytes = count * bpp;
            if (pos + nbytes > r->bytes_per_line) {
                nbytes = r->bytes_per_line - pos;
            }
            if (read_exact(r->fd, r->line_buf + pos, nbytes) != 1) return -1;
            pos += nbytes;
        }
    }

    memcpy(dst, r->line_buf, len <= r->bytes_per_line ? len : r->bytes_per_line);
    return 0;
}
