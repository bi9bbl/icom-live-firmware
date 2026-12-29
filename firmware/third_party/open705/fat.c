/*
 * Read-only FAT16/FAT32: find a file in the root directory and load it.
 * The card has an MBR whose first FAT partition holds the file system, as
 * cards are sold and as ic705_emu.py makes them; a card formatted without a
 * partition table (the boot sector at sector 0) works too. Long names are
 * skipped: files are found by their 8.3 name, e.g. BOOT.BIN.
 */
#include "sdboot.h"

static uint8_t sec[512] __attribute__((aligned(4)));
static uint32_t cached;                 /* sector in sec[] when cache_valid */
static int cache_valid;                 /* zero-initialised: also runs from flash (sdhook) */

static struct {
    uint32_t fat_lba;           /* first FAT */
    uint32_t root_lba;          /* FAT16: the fixed root directory */
    uint32_t root_sectors;      /* FAT16: its size; FAT32: 0 */
    uint32_t root_cluster;      /* FAT32: first cluster of the root directory */
    uint32_t data_lba;          /* cluster 2 */
    uint32_t spc;               /* sectors per cluster */
    uint32_t clusters;
    int fat32;
} v;

static uint32_t le16(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | le16(p + 2) << 16;
}

static int read_sector(uint32_t lba)
{
    int r;

    if (cache_valid && lba == cached)
        return 0;
    r = sd_read(lba, 1, sec);
    cached = lba;
    cache_valid = !r;
    return r;
}

static int is_boot_sector(const uint8_t *b)
{
    uint32_t spc = b[13];

    return le16(b + 510) == 0xAA55 && le16(b + 11) == 512 && spc && !(spc & (spc - 1)) &&
           le16(b + 14) && (b[16] == 1 || b[16] == 2);
}

int fat_mount(void)
{
    uint32_t part = 0, span = UINT32_MAX, reserved, fats, entries, total, fat_size;
    int r;

    cache_valid = 0;                    /* a new card may be in the slot */
    if ((r = read_sector(0)))
        return r;
    if (le16(sec + 510) != 0xAA55)
        return E_NOFS;
    if (!is_boot_sector(sec)) {         /* an MBR: take the first FAT partition */
        for (int i = 0; i < 4 && !part; i++) {
            const uint8_t *e = sec + 446 + 16 * i;
            uint8_t type = e[4];

            if (type == 0x04 || type == 0x06 || type == 0x0E || type == 0x0B || type == 0x0C) {
                part = le32(e + 8);
                span = le32(e + 12);
            }
        }
        if (!part)
            return E_NOFS;
        if ((r = read_sector(part)))
            return r;
        if (!is_boot_sector(sec))
            return E_NOFS;
    }
    v.spc = sec[13];
    reserved = le16(sec + 14);
    fats = sec[16];
    entries = le16(sec + 17);
    total = le16(sec + 19) ? le16(sec + 19) : le32(sec + 32);
    fat_size = le16(sec + 22) ? le16(sec + 22) : le32(sec + 36);

    if (total > span || total > UINT32_MAX - part || reserved >= total ||
        !fat_size || fat_size > (total - reserved) / fats)
        return E_NOFS;
    v.fat_lba = part + reserved;
    v.root_lba = v.fat_lba + fats * fat_size;
    v.root_sectors = (entries * 32 + 511) / 512;
    if (v.root_sectors >= part + total - v.root_lba)
        return E_NOFS;
    v.data_lba = v.root_lba + v.root_sectors;
    v.clusters = (total - (v.data_lba - part)) / v.spc;
    if (v.clusters < 4085)
        return E_FAT12;
    v.fat32 = v.clusters >= 65525;
    if (v.clusters > 0x0FFFFFEEu ||
        fat_size <= (v.clusters + 1) / (v.fat32 ? 128 : 256))
        return E_NOFS;
    v.root_cluster = v.fat32 ? le32(sec + 44) : 0;
    if (v.fat32 ? (entries || le16(sec + 22) || v.root_cluster < 2 ||
                   v.root_cluster >= v.clusters + 2) : (!entries || !le16(sec + 22)))
        return E_NOFS;
    return 0;
}

/* Preserve errors. A missing optional asset must be distinguishable from I/O failure. */
static uint32_t next(uint32_t c)
{
    uint32_t off = c * (v.fat32 ? 4 : 2), n;

    if (read_sector(v.fat_lba + off / 512))
        return UINT32_MAX;
    n = v.fat32 ? le32(sec + off % 512) & 0x0FFFFFFFu : le16(sec + off % 512);
    if (n >= (v.fat32 ? 0x0FFFFFF8u : 0xFFF8u))
        return 0;
    return n >= 2 && n < v.clusters + 2 && n < (v.fat32 ? 0x0FFFFFF0u : 0xFFF0u)
           ? n : UINT32_MAX;
}

static uint32_t cluster_lba(uint32_t c)
{
    return v.data_lba + (c - 2) * v.spc;
}

/* Call @fn for each file and directory in a directory until it returns
 * non-zero: @dir is the directory's first cluster, or 0 for the root.
 * @fn must not read sectors: @e points into sec[]. */
static int walk(uint32_t dir, int (*fn)(const uint8_t *e, void *ctx), void *ctx)
{
    uint32_t cluster = dir ? dir : v.root_cluster;
    uint32_t lba = v.root_lba, left = dir ? 0 : v.root_sectors;
    uint32_t sectors = 0;
    int r;

    for (;;) {
        if (++sectors > 64)
            return E_CHAIN;
        if (!left) {                    /* FAT32: on to the next cluster */
            if (cluster < 2)
                return 0;
            lba = cluster_lba(cluster);
            left = v.spc;
            cluster = next(cluster);
            if (cluster == UINT32_MAX)
                return E_CHAIN;
        }
        if ((r = read_sector(lba)))
            return r;
        for (int i = 0; i < 512; i += 32) {
            const uint8_t *e = sec + i;

            if (e[0] == 0)
                return 0;               /* end of the directory */
            if (e[0] == 0xE5 || (e[11] & 0x0F) == 0x0F || e[11] & 0x08)
                continue;               /* deleted, long-name part, volume label */
            if ((r = fn(e, ctx)))
                return r;
        }
        lba++;
        left--;
    }
}

/* Visit every visible entry of a directory with the same bounds, terminator
 * handling and filtering as walk(). @fn must not read sectors. A non-zero
 * return from @fn stops the walk and is returned to the caller; negative
 * returns from walk() remain read/chain errors. */
struct scan {
    int (*fn)(const uint8_t *name, uint8_t attr, uint32_t cluster,
              uint32_t size, void *ctx);
    void *ctx;
};

static int scan_entry(const uint8_t *e, void *ctx)
{
    struct scan *s = ctx;
    uint32_t cluster = le16(e + 26) | (v.fat32 ? (uint32_t)le16(e + 20) << 16 : 0);
    uint32_t size = le32(e + 28);

    return s->fn(e, e[11], cluster, size, s->ctx);
}

int fat_walk_dir(uint32_t dir,
                 int (*fn)(const uint8_t *name, uint8_t attr, uint32_t cluster,
                           uint32_t size, void *ctx),
                 void *ctx)
{
    struct scan s = { fn, ctx };

    return walk(dir, scan_entry, &s);
}

struct find {
    char name[11];
    int want_dir, found;
    uint32_t cluster, size;
};

static int match(const uint8_t *e, void *ctx)
{
    struct find *f = ctx;

    for (int i = 0; i < 11; i++)
        if (e[i] != (uint8_t)f->name[i])
            return 0;
    if (f->found || (!(e[11] & 0x10) != !f->want_dir))
        return E_CHAIN;
    f->cluster = le16(e + 26) | (v.fat32 ? le16(e + 20) << 16 : 0);
    f->size = le32(e + 28);
    if (f->cluster < 2 || f->cluster >= v.clusters + 2)
        return E_CHAIN;
    f->found = 1;
    return 0;   /* Reject a second record for the same short name. */
}

int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    struct find f;
    int i = 0, r;

    f.want_dir = want_dir;
    f.found = 0;

    for (int j = 0; j < 11; j++)
        f.name[j] = ' ';
    for (; *name && *name != '.' && i < 8; name++)
        f.name[i++] = *name >= 'a' && *name <= 'z' ? *name - 32 : *name;
    if (*name == '.')
        for (name++, i = 8; *name && i < 11; name++)
            f.name[i++] = *name >= 'a' && *name <= 'z' ? *name - 32 : *name;
    r = walk(dir, match, &f);
    if (r < 0)
        return r;
    if (!f.found)
        return E_NOFILE;
    *cluster = f.cluster;
    *size = f.size;
    return 0;
}

int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room)
{
    uint32_t sectors = (size + 511) / 512;

    if (!size)
        return E_EMPTY;
    if (size > room || sectors > room / 512)
        return E_TOOBIG;
    while (sectors) {
        uint32_t first = cluster, n = 1, count, nx;
        int r;

        if (cluster < 2 || cluster >= v.clusters + 2)
            return E_CHAIN;
        /* one transfer for a run of consecutive clusters */
        while (n * v.spc < sectors && (nx = next(cluster)) == cluster + 1) {
            cluster = nx;
            n++;
        }
        count = n * v.spc < sectors ? n * v.spc : sectors;
#ifdef LIVE_APPLICATION
        if (count == sectors && size % 512) {
            /* An application destination may end directly before live state. */
            uint32_t last[128];
            if (count > 1 && (r = sd_read(cluster_lba(first), count - 1, dest)))
                return r;
            if ((r = sd_read(cluster_lba(first) + count - 1, 1, last)))
                return r;
            for (uint32_t i = 0; i < size % 512; i++)
                dest[(count - 1) * 512 + i] = ((const uint8_t *)last)[i];
        } else
#endif
        if ((r = sd_read(cluster_lba(first), count, dest)))
            return r;
        dest += count * 512;
        sectors -= count;
        cluster = next(cluster);
        if (cluster == UINT32_MAX || !!sectors != !!cluster)
            return E_CHAIN;
    }
    return 0;
}
