/*
 * rastertoricoh150 - Native Apple Silicon (arm64/x86_64) CUPS Raster Filter
 * for RICOH SP 150 / SP 150w / SP 150SU / SP 150SUw (LHPL/JBIG1 protocol).
 *
 * Zero external library dependencies beyond POSIX libc.
 * Speaks the exact Ricoh PJL + LHPL (@sj / @sp / JBIG1-LRLTWO-SDRST / @ep) protocol.
 */

#include "cups_raster.h"
#include "halftone.h"
#include "jbig1.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_canceled = 0;

static void handle_signal(int sig) {
    (void)sig;
    g_canceled = 1;
}

typedef struct {
    int  toner_save;
    int  brightness;
    int  density_low;
    int  density_mid;
    int  density_high;
    int  image_rotation;
    int  skip_blank;
    int  collate;
    int  duplex_mode; /* 0 = none, 1 = NoTumble (long edge), 2 = Tumble (short edge) */
    char media_type[64];
    char page_size[64];
} filter_opts_t;

typedef struct {
    uint8_t      sp[64];
    jbig1_buf_t  jbig;
    uint32_t     dpi;
    uint32_t     copies;
    int          collate;
} encoded_page_t;

static uint8_t xor_checksum_63(const uint8_t *pkt) {
    uint8_t x = 0;
    for (int i = 0; i < 63; i++) x ^= pkt[i];
    return x;
}

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void sanitize_pjl_str(const char *in, char *out, size_t out_sz) {
    if (!in) in = "";
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < out_sz; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '\r' || c == '\n' || c == '\x1b') continue;
        if (c < 0x20) c = ' ';
        out[j++] = (char)c;
    }
    out[j] = '\0';
}

/* Parse a single CUPS key=value or boolean option */
static void apply_option(filter_opts_t *o, const char *key, const char *val) {
    if (!key || !*key) return;

    int is_true = (!val || !*val ||
                   strcasecmp(val, "true") == 0 ||
                   strcasecmp(val, "on") == 0 ||
                   strcasecmp(val, "yes") == 0 ||
                   strcmp(val, "1") == 0);

    if (strcasecmp(key, "TonerMode") == 0) {
        o->toner_save = (val && (strcmp(val, "1") == 0 || strcasecmp(val, "on") == 0 || strcasecmp(val, "true") == 0)) ? 1 : 0;
    } else if (strcasecmp(key, "StpBrightness") == 0 && val) {
        o->brightness = atoi(val);
    } else if (strcasecmp(key, "RIColorDensityBlackLow") == 0 && val) {
        o->density_low = atoi(val);
    } else if (strcasecmp(key, "RIColorDensityBlackMid") == 0 && val) {
        o->density_mid = atoi(val);
    } else if (strcasecmp(key, "RIColorDensityBlackHigh") == 0 && val) {
        o->density_high = atoi(val);
    } else if (strcasecmp(key, "ImageRotation") == 0) {
        o->image_rotation = is_true ? 1 : 0;
    } else if (strcasecmp(key, "noImageRotation") == 0) {
        o->image_rotation = 0;
    } else if (strcasecmp(key, "RISaveBlankSheet") == 0) {
        o->skip_blank = is_true ? 1 : 0;
    } else if (strcasecmp(key, "noRISaveBlankSheet") == 0) {
        o->skip_blank = 0;
    } else if (strcasecmp(key, "Collate") == 0) {
        o->collate = is_true ? 1 : 0;
    } else if (strcasecmp(key, "noCollate") == 0) {
        o->collate = 0;
    } else if (strcasecmp(key, "DrvDuplex") == 0 && val) {
        if (strcasecmp(val, "DrvDuplexNoTumble") == 0) o->duplex_mode = 1;
        else if (strcasecmp(val, "DrvDuplexTumble") == 0) o->duplex_mode = 2;
        else o->duplex_mode = 0;
    } else if (strcasecmp(key, "Duplex") == 0 && val) {
        if (strcasecmp(val, "DuplexNoTumble") == 0) o->duplex_mode = 1;
        else if (strcasecmp(val, "DuplexTumble") == 0) o->duplex_mode = 2;
        else if (strcasecmp(val, "None") == 0) o->duplex_mode = 0;
    } else if (strcasecmp(key, "MediaType") == 0 && val) {
        snprintf(o->media_type, sizeof(o->media_type), "%s", val);
    } else if ((strcasecmp(key, "PageSize") == 0 || strcasecmp(key, "media") == 0) && val) {
        snprintf(o->page_size, sizeof(o->page_size), "%s", val);
    }
}

/* Load PPD defaults if PPD env var is set (simple lightweight parser, no libcups) */
static void load_ppd_defaults(filter_opts_t *o) {
    const char *ppd_path = getenv("PPD");
    if (!ppd_path || !*ppd_path) return;
    FILE *fp = fopen(ppd_path, "r");
    if (!fp) return;

    char line[512];
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "*Default", 8) != 0) continue;
        char *colon = strchr(line + 8, ':');
        if (!colon) continue;
        *colon = '\0';
        char *key = line + 8;
        char *val = colon + 1;
        while (*val && isspace((unsigned char)*val)) val++;
        char *end = val + strlen(val);
        while (end > val && isspace((unsigned char)end[-1])) *--end = '\0';
        apply_option(o, key, val);
    }
    fclose(fp);
}

/* Parse CUPS argv[5] options string (handles quotes and escaped spaces) */
static void parse_options_string(filter_opts_t *o, const char *str) {
    if (!str) return;
    const char *p = str;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;

        char key[128], val[256];
        size_t ki = 0, vi = 0;
        int has_val = 0;

        while (*p && !isspace((unsigned char)*p) && *p != '=') {
            if (ki + 1 < sizeof(key)) key[ki++] = *p;
            p++;
        }
        key[ki] = '\0';

        if (*p == '=') {
            has_val = 1;
            p++;
            char quote = 0;
            if (*p == '\'' || *p == '"') {
                quote = *p++;
            }
            while (*p) {
                if (quote) {
                    if (*p == quote) { p++; break; }
                } else if (isspace((unsigned char)*p)) {
                    break;
                }
                if (*p == '\\' && p[1]) p++;
                if (vi + 1 < sizeof(val)) val[vi++] = *p;
                p++;
            }
        }
        val[vi] = '\0';
        apply_option(o, key, has_val ? val : NULL);
    }
}

/*
 * Map CUPS PageSize (in points) to Ricoh SP 150 LHPL paper size code.
 * Verified against official RICOH_SP_150Filter across all PPD sizes:
 *   Letter=0, A4=2, A5=3, A6=4, B5=5, B6=6, Executive=7, 16K=8, Legal=9, Custom=0
 */
static uint8_t detect_paper_size_code(uint32_t pt_w, uint32_t pt_h, const char *name_hint) {
    struct { uint32_t w, h; uint8_t code; } table[] = {
        { 612,  792, 0 }, /* Letter */
        { 595,  842, 2 }, /* A4 */
        { 420,  595, 3 }, /* A5 */
        { 297,  420, 4 }, /* A6 */
        { 516,  729, 5 }, /* JIS B5 */
        { 363,  516, 6 }, /* JIS B6 */
        { 522,  756, 7 }, /* Executive */
        { 524,  737, 8 }, /* 16K */
        { 612, 1008, 9 }, /* Legal */
    };

    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        int dw = (int)pt_w - (int)table[i].w;
        int dh = (int)pt_h - (int)table[i].h;
        if (dw >= -3 && dw <= 3 && dh >= -3 && dh <= 3) {
            return table[i].code;
        }
    }

    if (name_hint && *name_hint) {
        if (strcasecmp(name_hint, "A4") == 0) return 2;
        if (strcasecmp(name_hint, "A5") == 0) return 3;
        if (strcasecmp(name_hint, "A6") == 0) return 4;
        if (strcasecmp(name_hint, "B5") == 0) return 5;
        if (strcasecmp(name_hint, "B6") == 0) return 6;
        if (strcasecmp(name_hint, "Executive") == 0) return 7;
        if (strcasecmp(name_hint, "16K") == 0) return 8;
        if (strcasecmp(name_hint, "Legal") == 0) return 9;
    }

    return 0; /* Letter / Custom */
}

/*
 * Map CUPS MediaType / cupsMediaType to Ricoh SP 150 LHPL media type code:
 *   Plain=1, Recycled=2, PlainThick=3, PlainThin=4
 */
static uint8_t detect_media_type_code(const cups_page_header2_t *hdr, const filter_opts_t *opts) {
    if (hdr->cupsMediaType <= 3 && hdr->MediaType[0] != '\0') {
        return (uint8_t)(hdr->cupsMediaType + 1u);
    }
    const char *mt = hdr->MediaType[0] ? hdr->MediaType : opts->media_type;
    if (mt && *mt) {
        if (strcasecmp(mt, "Recycled") == 0) return 2;
        if (strcasecmp(mt, "PlainThick") == 0 || strcasecmp(mt, "Plain Thick") == 0 || strcasecmp(mt, "Thick") == 0) return 3;
        if (strcasecmp(mt, "PlainThin") == 0 || strcasecmp(mt, "Plain Thin") == 0 || strcasecmp(mt, "Thin") == 0) return 4;
    }
    if (hdr->cupsMediaType >= 1 && hdr->cupsMediaType <= 3) {
        return (uint8_t)(hdr->cupsMediaType + 1u);
    }
    return 1; /* Plain */
}

static int write_all(const void *buf, size_t len) {
    if (len == 0) return 0;
    return (fwrite(buf, 1, len, stdout) == len) ? 0 : -1;
}

static int write_pjl_and_sj(const char *user,
                            const char *title,
                            uint32_t dpi,
                            uint32_t copies,
                            int collate,
                            int duplex_mode,
                            uint32_t total_pages) {
    char host[256] = "localhost";
    gethostname(host, sizeof(host) - 1);
    host[sizeof(host) - 1] = '\0';

    char s_host[128], s_user[128], s_doc[128];
    sanitize_pjl_str(host, s_host, sizeof(s_host));
    sanitize_pjl_str(user, s_user, sizeof(s_user));
    sanitize_pjl_str(title, s_doc, sizeof(s_doc));

    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    char date_str[32], time_str[32];
    snprintf(date_str, sizeof(date_str), "%02d/%02d/%04d",
             lt.tm_mon + 1, lt.tm_mday, lt.tm_year + 1900);
    snprintf(time_str, sizeof(time_str), "%02d:%02d:%02d",
             lt.tm_hour, lt.tm_min, lt.tm_sec);

    char pjl[1024];
    int n = 0;

    n += snprintf(pjl + n, sizeof(pjl) - (size_t)n,
                  "\x1b%%-12345X"
                  "@PJL JOB NAME=PRINTER\r\n"
                  "@PJL SET JOBATTR=HST:%s\r\n"
                  "@PJL SET JOBATTR=USR:%s\r\n"
                  "@PJL SET JOBATTR=DOC:%s\r\n"
                  "@PJL SET JOBATTR=DATE:%s\r\n"
                  "@PJL SET JOBATTR=TIME:%s\r\n",
                  s_host, s_user, s_doc, date_str, time_str);

    if (duplex_mode) {
        uint32_t mdpxs = collate ? ((total_pages * copies) / 2u + 1u) : (total_pages / 2u + 1u);
        n += snprintf(pjl + n, sizeof(pjl) - (size_t)n,
                      "@PJL SET DUPLEX=ON\r\n"
                      "@PJL SET MDPXS=%u\r\n"
                      "@PJL SET JOBATTR=PCNT:%u\r\n",
                      mdpxs, total_pages);
    } else {
        n += snprintf(pjl + n, sizeof(pjl) - (size_t)n,
                      "@PJL SET DUPLEX=OFF\r\n");
    }

    n += snprintf(pjl + n, sizeof(pjl) - (size_t)n,
                  "@PJL SET MEDIASOURCE=0\r\n"
                  "@PJL SET RENDERMODE=GRAYSCALE\r\n"
                  "@PJL SET RESOLUTION=%u\r\n"
                  "@PJL SET BITSPERPIXEL=1\r\n",
                  dpi);

    if (collate) {
        n += snprintf(pjl + n, sizeof(pjl) - (size_t)n,
                      "@PJL SET QTY=1\r\n");
    } else {
        n += snprintf(pjl + n, sizeof(pjl) - (size_t)n,
                      "@PJL SET COPIES=%u\r\n",
                      copies ? copies : 1u);
    }

    n += snprintf(pjl + n, sizeof(pjl) - (size_t)n,
                  "@PJL ENTER LANGUAGE=LHPL\r\n");

    if (write_all(pjl, (size_t)n) < 0) return -1;

    /* 64-byte LHPL Start Job (@sj) packet */
    uint8_t sj[64];
    memset(sj, 0, sizeof(sj));
    sj[0] = 0x1b;
    sj[1] = 'L';
    sj[2] = 'H';
    sj[3] = '@';
    sj[4] = 's';
    sj[5] = 'j';
    sj[6] = 0x01;
    sj[7] = 0x00;
    put_le16(sj + 8, collate ? 1u : (uint16_t)(copies ? copies : 1u));
    sj[63] = xor_checksum_63(sj);

    return write_all(sj, sizeof(sj));
}

static int write_page(const encoded_page_t *pg) {
    if (write_all(pg->sp, sizeof(pg->sp)) < 0) return -1;
    if (write_all(pg->jbig.data, pg->jbig.len) < 0) return -1;

    /* 64-byte LHPL End Page (@ep) packet */
    uint8_t ep[64];
    memset(ep, 0, sizeof(ep));
    ep[0] = 0x1b;
    ep[1] = 'L';
    ep[2] = 'H';
    ep[3] = '@';
    ep[4] = 'e';
    ep[5] = 'p';
    ep[6] = g_canceled ? 1u : 0u;
    ep[7] = 0x00;
    ep[63] = xor_checksum_63(ep);

    if (write_all(ep, sizeof(ep)) < 0) return -1;
    fflush(stdout);
    return 0;
}

static int write_pjl_eoj(void) {
    const char *eoj = g_canceled
        ? "\x1b%-12345X@PJL EOJ Abort\r\n"
        : "\x1b%-12345X@PJL EOJ\r\n";
    int rc = write_all(eoj, strlen(eoj));
    fflush(stdout);
    return rc;
}

static int encode_raster_page(raster_reader_t *reader,
                              const cups_page_header2_t *hdr,
                              const filter_opts_t *opts,
                              const halftone_ctx_t *ht,
                              uint32_t page_num,
                              uint32_t cli_copies,
                              int rotate_180,
                              encoded_page_t *out_pg,
                              int *out_is_blank) {
    memset(out_pg, 0, sizeof(*out_pg));
    *out_is_blank = 0;

    uint32_t dpi = hdr->HWResolution[0];
    if (dpi != 600 && dpi != 1200) dpi = 600;

    uint32_t width  = hdr->cupsWidth;
    uint32_t height = hdr->cupsHeight;
    uint32_t bpl_in = hdr->cupsBytesPerLine;

    if (width == 0 || height == 0 || bpl_in == 0) {
        fprintf(stderr, "ERROR: Invalid page dimensions %ux%u (bpl=%u)\n", width, height, bpl_in);
        return -1;
    }

    /*
     * Ricoh SP 150 firmware requires scanline width to be a multiple of
     * 512 pixels at 600 DPI (or 1024 pixels at 1200 DPI).
     */
    uint32_t align = (dpi >= 1200) ? 1024u : 512u;
    uint32_t fw_width = ((width + align - 1u) / align) * align;
    uint32_t fw_bpl = fw_width / 8u;
    size_t uncomp_size = (size_t)fw_bpl * (size_t)height;

    uint8_t *bitmap = (uint8_t *)calloc(1, uncomp_size);
    uint8_t *src_line = (uint8_t *)malloc(bpl_in);
    if (!bitmap || !src_line) {
        free(bitmap);
        free(src_line);
        fprintf(stderr, "ERROR: Out of memory allocating page buffer (%zu bytes)\n", uncomp_size);
        return -1;
    }

    int any_ink = 0;
    for (uint32_t y = 0; y < height; y++) {
        if (g_canceled) break;

        if (raster_read_line(reader, src_line, bpl_in) < 0) {
            fprintf(stderr, "ERROR: Unexpected EOF reading raster line %u/%u\n", y, height);
            free(bitmap);
            free(src_line);
            return -1;
        }

        uint32_t dst_y = rotate_180 ? (height - 1u - y) : y;
        uint8_t *dst_row = bitmap + (size_t)dst_y * fw_bpl;

        int row_ink = halftone_row(ht, src_line, width,
                                   hdr->cupsBitsPerPixel,
                                   hdr->cupsColorSpace,
                                   dst_y, dst_row, fw_width,
                                   rotate_180);
        if (row_ink) any_ink = 1;

        if ((y & 511u) == 0) {
            int pct = (int)((uint64_t)y * 100u / height);
            fprintf(stderr, "INFO: Printing page %u, %d%% complete...\n", page_num, pct);
        }
    }

    free(src_line);

    if (g_canceled) {
        free(bitmap);
        return 0;
    }

    if (opts->skip_blank && !any_ink) {
        free(bitmap);
        *out_is_blank = 1;
        fprintf(stderr, "INFO: Skipping blank page %u\n", page_num);
        return 0;
    }

    if (jbig1_encode_lhpl(bitmap, fw_width, height, &out_pg->jbig) < 0) {
        free(bitmap);
        fprintf(stderr, "ERROR: JBIG1 compression failed on page %u\n", page_num);
        return -1;
    }

    free(bitmap);

    uint8_t psize_code = detect_paper_size_code(hdr->PageSize[0], hdr->PageSize[1],
                                                hdr->cupsPageSizeName[0] ? hdr->cupsPageSizeName : opts->page_size);
    uint8_t mtype_code = detect_media_type_code(hdr, opts);
    uint16_t w_mm = (uint16_t)((uint64_t)hdr->PageSize[0] * 254u / 72u);
    uint16_t h_mm = (uint16_t)((uint64_t)hdr->PageSize[1] * 254u / 72u);

    /* Build 64-byte LHPL Start Page (@sp) packet */
    uint8_t *sp = out_pg->sp;
    memset(sp, 0, 64);
    sp[0] = 0x1b;
    sp[1] = 'L';
    sp[2] = 'H';
    sp[3] = '@';
    sp[4] = 's';
    sp[5] = 'p';
    sp[6] = psize_code;
    sp[7] = mtype_code;
    put_le32(sp + 8,  fw_width);
    put_le32(sp + 12, height);
    put_le32(sp + 16, (uint32_t)uncomp_size);
    put_le32(sp + 20, (uint32_t)out_pg->jbig.len); /* total compressed size */
    put_le32(sp + 24, (uint32_t)out_pg->jbig.len); /* K plane compressed size */
    /* bytes 28..39: C/M/Y plane sizes = 0 */
    /* bytes 40..41: reserved = 0 */
    put_le16(sp + 42, (uint16_t)dpi);
    put_le16(sp + 44, w_mm);
    put_le16(sp + 46, h_mm);
    sp[63] = xor_checksum_63(sp);

    out_pg->dpi = dpi;
    out_pg->copies = (hdr->NumCopies > 0) ? hdr->NumCopies : (cli_copies > 0 ? cli_copies : 1u);
    out_pg->collate = (hdr->Collate != 0 || opts->collate) ? 1 : 0;

    return 0;
}

int main(int argc, char *argv[]) {
    if (argc < 6 || argc > 7) {
        fprintf(stderr, "Usage: %s job-id user title copies options [file]\n", argv[0]);
        return 1;
    }

    signal(SIGTERM, handle_signal);
    signal(SIGPIPE, handle_signal);

    const char *user    = argv[2];
    const char *title   = argv[3];
    uint32_t cli_copies = (uint32_t)atoi(argv[4]);
    if (cli_copies == 0) cli_copies = 1;
    const char *opt_str = argv[5];

    filter_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    load_ppd_defaults(&opts);
    parse_options_string(&opts, opt_str);

    int fd = STDIN_FILENO;
    if (argc == 7) {
        fd = open(argv[6], O_RDONLY);
        if (fd < 0) {
            fprintf(stderr, "ERROR: Unable to open raster file '%s': %s\n", argv[6], strerror(errno));
            return 1;
        }
    }

    raster_reader_t reader;
    if (raster_open(&reader, fd) < 0) {
        fprintf(stderr, "ERROR: Unable to open CUPS raster stream\n");
        if (fd != STDIN_FILENO) close(fd);
        return 1;
    }

    halftone_ctx_t ht;
    halftone_init(&ht, opts.toner_save, opts.brightness,
                  opts.density_low, opts.density_mid, opts.density_high);

    int buffer_all = (opts.duplex_mode != 0) || (opts.collate && cli_copies > 1);
    int job_started = 0;
    uint32_t page_num = 0;

    encoded_page_t *pages = NULL;
    size_t pages_len = 0, pages_cap = 0;

    cups_page_header2_t hdr;
    int rc;
    while (!g_canceled && (rc = raster_read_header(&reader, &hdr)) > 0) {
        page_num++;

        /* Honor raster header duplex/collate if set */
        if (hdr.Duplex && opts.duplex_mode == 0) {
            opts.duplex_mode = hdr.Tumble ? 2 : 1;
            buffer_all = 1;
        }
        if (hdr.Collate && (hdr.NumCopies > 1 || cli_copies > 1)) {
            opts.collate = 1;
            buffer_all = 1;
        }

        int rotate_180 = opts.image_rotation;
        /* For manual duplex tumble (short-edge flip), rotate even (back-side) pages 180 deg */
        if (opts.duplex_mode == 2 && (page_num % 2u == 0)) {
            rotate_180 = !rotate_180;
        }

        encoded_page_t pg;
        int is_blank = 0;
        if (encode_raster_page(&reader, &hdr, &opts, &ht, page_num, cli_copies, rotate_180, &pg, &is_blank) < 0) {
            rc = -1;
            break;
        }
        if (g_canceled) {
            jbig1_buf_free(&pg.jbig);
            break;
        }
        if (is_blank) {
            continue;
        }

        if (buffer_all) {
            if (pages_len >= pages_cap) {
                size_t ncap = pages_cap ? pages_cap * 2 : 16;
                encoded_page_t *np = (encoded_page_t *)realloc(pages, ncap * sizeof(*pages));
                if (!np) {
                    jbig1_buf_free(&pg.jbig);
                    rc = -1;
                    break;
                }
                pages = np;
                pages_cap = ncap;
            }
            pages[pages_len++] = pg;
        } else {
            if (!job_started) {
                if (write_pjl_and_sj(user, title, pg.dpi, pg.copies, pg.collate, 0, 0) < 0) {
                    jbig1_buf_free(&pg.jbig);
                    rc = -1;
                    break;
                }
                job_started = 1;
            }
            fprintf(stderr, "PAGE: %u %u\n", page_num, pg.copies);
            if (write_page(&pg) < 0) {
                jbig1_buf_free(&pg.jbig);
                rc = -1;
                break;
            }
            jbig1_buf_free(&pg.jbig);
        }
    }

    if (buffer_all && pages_len > 0 && !g_canceled && rc >= 0) {
        uint32_t copies = pages[0].copies;
        int collate = pages[0].collate;
        if (write_pjl_and_sj(user, title, pages[0].dpi, copies, collate,
                             opts.duplex_mode, (uint32_t)pages_len) == 0) {
            job_started = 1;
            uint32_t sets = collate ? copies : 1u;
            for (uint32_t s = 0; s < sets && !g_canceled; s++) {
                for (size_t i = 0; i < pages_len && !g_canceled; i++) {
                    fprintf(stderr, "PAGE: %zu %u\n", i + 1, collate ? 1u : copies);
                    if (write_page(&pages[i]) < 0) {
                        rc = -1;
                        break;
                    }
                }
            }
        } else {
            rc = -1;
        }
    }

    for (size_t i = 0; i < pages_len; i++) {
        jbig1_buf_free(&pages[i].jbig);
    }
    free(pages);

    if (job_started) {
        write_pjl_eoj();
    }

    raster_close(&reader);
    if (fd != STDIN_FILENO) close(fd);

    if (rc < 0) {
        return 1;
    }
    fprintf(stderr, "INFO: Ready to print.\n");
    return 0;
}
