/* Temporary data, never code. The ICAP extra arena is returned empty to
 * the application on the first successful mount, before ICAP can run. */
#pragma once
#include <stdint.h>
#define SD_VIEW ((uint8_t *)0x207f0000u)
#define SD_BYTES 0x40000u
#define SD_LIMIT 0x3fb60u
#define SD_SLOT 0x3fc80u
#define SD_TAG 0x34424f4fu
#define SD_META ((struct sd_meta *)(SD_VIEW + 0x3fe00))
struct sd_meta { uint32_t magic, stamp, base, index_crc; };

/* Transient adapter-to-service evidence only. Never serialized in a CFG. */
#define SD_REPLAY 0x31504c52u
struct sd_resume { uint32_t mask, page_check, catalog_check, trailer; };
#define SD_RESUME ((struct sd_resume *)(SD_VIEW + 0x3fe10))
/* One verified predecessor and one later index with a bad page CRC.
 * Never serialized. The mounted worker must see the same two catalogs. */
struct sd_fallback { uint32_t rejected, index_crc, page, body, tail; };
#define SD_FALLBACK ((struct sd_fallback *)(SD_VIEW + 0x3fe20))

/* The adapter and storage service share these reservation markers.
 * They carry no generation, radio identity or page data. */
#define SD_CATALOG_MARKER_MAGIC 0x31565352u /* "RSV1" */
#define SD_PAGE_MARKER_MAGIC 0x50565352u    /* "RSVP" */
#define SD_MARKER_TARGET ((705u << 16) | 141u)
#define SD_CATALOG_BYTES 284u
#define SD_PAGE_BYTES 4632u
#define SD_PAGE_MARKER_VERSION 1u
#define SD_PAGE_COUNT 64u

static inline uint32_t sd_marker_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint32_t sd_marker_crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (unsigned i = 0; i < 8; i++)
            c = (c >> 1) ^ (0xedb88320u & -(c & 1u));
    }
    return ~c;
}

static inline int sd_catalog_marker(const uint8_t *p, uint32_t n)
{
    uint32_t i, trailer, crc;
    if (n != SD_CATALOG_BYTES || sd_marker_u32(p) != SD_CATALOG_MARKER_MAGIC ||
        sd_marker_u32(p + 4) != SD_MARKER_TARGET ||
        sd_marker_u32(p + 8) || sd_marker_u32(p + 12) ||
        sd_marker_u32(p + 16) != 255u)
        return 0;
    for (i = 20; i < 280; i++)
        if (p[i])
            return 0;
    trailer = sd_marker_u32(p + 280);
    crc = sd_marker_crc32(p, 280);
    return trailer != crc && trailer == (crc ^ 0xffffffffu);
}

static inline int sd_page_marker_header(const uint8_t *p, uint32_t page, uint32_t side)
{
    uint32_t i;
    if (page >= SD_PAGE_COUNT || side > 1u ||
        sd_marker_u32(p) != SD_PAGE_MARKER_MAGIC ||
        sd_marker_u32(p + 4) != SD_MARKER_TARGET ||
        sd_marker_u32(p + 8) || sd_marker_u32(p + 12) ||
        sd_marker_u32(p + 16) != page || sd_marker_u32(p + 20) != side ||
        sd_marker_u32(p + 24) != SD_PAGE_MARKER_VERSION ||
        sd_marker_u32(p + 28) != sd_marker_crc32(p, 28))
        return 0;
    for (i = 32; i < 512; i++)
        if (p[i])
            return 0;
    return 1;
}

/* The optional full check extends the first-sector check at boot. */
static inline int sd_page_marker_full(const uint8_t *p, uint32_t n, uint32_t page, uint32_t side)
{
    uint32_t i;
    if (n != SD_PAGE_BYTES || !sd_page_marker_header(p, page, side))
        return 0;
    for (i = 512; i < 4628; i++)
        if (p[i])
            return 0;
    return sd_marker_u32(p + 4628) == sd_marker_crc32(p, 4628);
}

/* A complete 4 KiB page of pinned defaults. Bytes 0..127 describe
 * offsets within the authenticated service image, never in a CFG file. */
static void expand_defaults(const uint8_t *seed, unsigned page, uint8_t *dst)
{
    unsigned pos = seed[2*page] | (unsigned)seed[2*page+1] << 8;
    unsigned i = 0;
    if (!pos) {
        while (i < 4096) dst[i++] = 0;
        return;
    }
    while (i < 4096) {
        unsigned flags = seed[pos++];
        for (unsigned mask = 1; mask < 256 && i < 4096; mask <<= 1) {
            unsigned v = seed[pos++];
            if (!(flags & mask)) {
                dst[i++] = v;
                continue;
            }
            v |= (unsigned)seed[pos++] << 8;
            unsigned count = (v >> 12) + 3, from = i - (v & 4095) - 1;
            while (count--) dst[i++] = dst[from++];
        }
    }
}
