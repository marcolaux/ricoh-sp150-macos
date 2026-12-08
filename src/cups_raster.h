#ifndef CUPS_RASTER_H
#define CUPS_RASTER_H

#include <stdint.h>
#include <stdio.h>

/*
 * Standalone CUPS Raster v2/v3 reader.
 * Zero dependency on deprecated libcups / libcupsimage.
 */

typedef struct {
    char     MediaClass[64];
    char     MediaColor[64];
    char     MediaType[64];
    char     OutputType[64];

    uint32_t AdvanceDistance;
    uint32_t AdvanceMedia;
    uint32_t Collate;
    uint32_t CutMedia;
    uint32_t Duplex;
    uint32_t HWResolution[2];
    uint32_t ImagingBoundingBox[4];
    uint32_t InsertSheet;
    uint32_t Jog;
    uint32_t LeadingEdge;
    uint32_t Margins[2];
    uint32_t ManualFeed;
    uint32_t MediaPosition;
    uint32_t MediaWeight;
    uint32_t MirrorPrint;
    uint32_t NegativePrint;
    uint32_t NumCopies;
    uint32_t Orientation;
    uint32_t OutputFaceUp;
    uint32_t PageSize[2];
    uint32_t Separations;
    uint32_t TraySwitch;
    uint32_t Tumble;

    uint32_t cupsWidth;
    uint32_t cupsHeight;
    uint32_t cupsMediaType;
    uint32_t cupsBitsPerColor;
    uint32_t cupsBitsPerPixel;
    uint32_t cupsBytesPerLine;
    uint32_t cupsColorOrder;
    uint32_t cupsColorSpace;
    uint32_t cupsCompression;
    uint32_t cupsRowCount;
    uint32_t cupsRowFeed;
    uint32_t cupsRowStep;

    uint32_t cupsNumColors;
    float    cupsBorderlessScalingFactor;
    float    cupsPageSize[2];
    float    cupsImagingBBox[4];
    uint32_t cupsInteger[16];
    float    cupsReal[16];
    char     cupsString[16][64];
    char     cupsMarkerType[64];
    char     cupsRenderingIntent[64];
    char     cupsPageSizeName[64];
} cups_page_header2_t;

typedef struct {
    FILE    *fp;
    int      fd;
    int      swapped;       /* 1 if input byte order differs from host */
    int      compressed;    /* 1 for v2 (RaS2/2SaR), 0 for v3 (RaS3/3SaR) */
    uint32_t bpp;           /* bytes per pixel unit for PackBits RLE */
    uint32_t bytes_per_line;
    uint8_t *line_buf;
    uint32_t line_repeat;   /* remaining repeated lines for v2 RLE */
} raster_reader_t;

int  raster_open(raster_reader_t *r, int fd);
void raster_close(raster_reader_t *r);
int  raster_read_header(raster_reader_t *r, cups_page_header2_t *hdr);
int  raster_read_line(raster_reader_t *r, uint8_t *dst, uint32_t len);

#endif /* CUPS_RASTER_H */
