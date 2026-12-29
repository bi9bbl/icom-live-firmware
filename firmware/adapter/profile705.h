/* Reconstruct the OOBE view before any E141 startup code runs. */
#include "../native/oobe705.h"
_Static_assert(BOOT_END <= (uint32_t)SD_VIEW && SD_BYTES == 64 * 4096, "staging RAM");
#define NO_ENTRY (-8) /* E_NOFILE from pinned Open705 FAT reader */
#define SIDE_B 0x80000000u
struct record { uint32_t magic, target, base, stamp, page; };
struct catalog705 { struct record h; uint32_t entries[64], display, crc; };
struct page705 { struct record h; uint8_t mask[512], value[4096]; uint32_t crc; };
_Static_assert(sizeof(struct catalog705) == 284 && sizeof(struct page705) == 4632, "CFG layout");

static uint32_t field16(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8;
}

static uint32_t field32(const uint8_t *p)
{
    return field16(p) | field16(p + 2) << 16;
}

static void read_meta(uint32_t lba, uint8_t *buf)
{
    if (__wrap_sd_read(lba, 1, buf)) maintenance("SD FAT read failed");
}

/* fat_mount has already accepted the geometry. Repeat the pinned reader's
 * partition selection without using its private globals. Bound the work
 * independently of SDXC capacity. This is not a whole-volume check. */
static void check_fat_copies(void)
{
    /* Reuse staging RAM before preload reconstructs every page. Read the
     * contiguous samples in two bursts, not sixteen single-sector calls. */
    uint8_t *a = SD_VIEW, *b = SD_VIEW + 4096;
    uint32_t start = 0;
    read_meta(0, a);
    if (field16(a + 11) != 512 || !a[13] || (a[13] & (a[13]-1)) ||
        !field16(a + 14) || (a[16] != 1 && a[16] != 2)) {
        for (unsigned i = 446; i < 510 && !start; i += 16) {
            uint8_t t = a[i+4];
            if (t == 4 || t == 6 || t == 14 || t == 11 || t == 12)
                start = field32(a+i+8);
        }
        if (!start) maintenance("SD FAT geometry");
        read_meta(start, a);
    }
    if (field16(a + 510) != 0xaa55 || field16(a + 11) != 512 ||
        (a[16] != 1 && a[16] != 2)) maintenance("SD FAT geometry");
    if (a[16] == 1 || field16(a + 22)) return; /* Single FAT or FAT16. */
    uint32_t reserved = field16(a + 14), size = field32(a + 36);
    uint32_t total = field16(a + 19);
    if (!total) total = field32(a + 32);
    if (!reserved || reserved >= total || start > UINT32_MAX - total ||
        size < 8 || size > (total - reserved)/2 || (a[40] & 0x80))
        maintenance("SD FAT geometry");
    uint32_t info = field16(a + 48), extra = 0;
    if (info && info < reserved) {
        read_meta(start + info, a);
        if (field32(a) == 0x41615252 && field32(a+484) == 0x61417272)
            extra = field32(a+492) / 128;
    }
    /* Cover the first 1,024 entries and the next allocation hint. Only
     * the low 28 bits of each FAT32 entry participate in allocation. */
    for (unsigned i = 0; i <= 8; i += 8) {
        if (i == 8 && (extra < 8 || extra >= size)) break;
        uint32_t lba = start + reserved + (i == 8 ? extra : i);
        unsigned n = i ? 1 : 8;
        if (__wrap_sd_read(lba, n, a) || __wrap_sd_read(lba + size, n, b))
            maintenance("SD FAT read failed");
        for (unsigned j = 0; j < n * 512; j += 4)
            if ((field32(a+j) ^ field32(b+j)) & 0x0fffffff)
                maintenance("SD FAT copies differ");
    }
}

static uint32_t checksum(const void *data, unsigned n)
{
    const uint8_t *p = data;
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (unsigned i = 0; i < 8; i++) c = (c >> 1) ^ (0xedb88320u & -(c & 1));
    }
    return ~c;
}

static int read_raw(unsigned dir, unsigned page, unsigned side, void *dest, unsigned bytes)
{
    static const char hex[] = "0123456789ABCDEF";
    char name[] = "S70500A.CFG";
    name[4] = hex[page >> 4];
    name[5] = hex[page & 15];
    name[6] += side;
    uint32_t first, n;
    int rc = fat_find_in(dir, name, 0, &first, &n);
    if (rc == NO_ENTRY) return 1;
    if (rc) maintenance("SD settings directory");
    if (n != bytes) return -1;
    if (fat_load(first, n, dest, (bytes+511u) & ~511u)) maintenance("SD settings read");
    return 0;
}

static int read_cfg(unsigned dir, unsigned page, unsigned side, void *dest, unsigned bytes)
{
    int rc = read_raw(dir, page, side, dest, bytes);
    if (rc) return rc;
    return checksum(dest, bytes - 4) == ((uint32_t *)dest)[bytes/4 - 1] ? 0 : -2;
}

/* Catalog classification: 0 valid CRC, 1 missing, 2 RSV1 marker, -1 torn. */
static int read_catalog(unsigned dir, unsigned side, struct catalog705 *out)
{
    int rc = read_raw(dir, 255, side, out, sizeof *out);
    if (rc) return rc;
    if (sd_catalog_marker((const uint8_t *)out, sizeof *out)) return 2;
    return checksum(out, sizeof *out - 4) == ((uint32_t *)out)[sizeof *out/4 - 1] ? 0 : -1;
}

int fat_walk_dir(uint32_t dir,
                 int (*fn)(const uint8_t *name, uint8_t attr, uint32_t cluster,
                           uint32_t size, void *ctx),
                 void *ctx);

struct reservation {
    uint32_t pages[4];
    uint32_t clusters[128];
    uint32_t entries;
    uint8_t runtime, catalogs, dots;
};

static int same_name(const uint8_t *name, const char *want)
{
    for (unsigned i = 0; i < 11; i++)
        if (name[i] != (uint8_t)want[i]) return 0;
    return 1;
}

static int hex_value(uint8_t c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int reserved_page(const uint8_t *name, unsigned *page, unsigned *side)
{
    int hi = hex_value(name[4]), lo = hex_value(name[5]);
    if (name[0] != 'S' || name[1] != '7' || name[2] != '0' || name[3] != '5' ||
        name[7] != ' ' || name[8] != 'C' || name[9] != 'F' || name[10] != 'G' ||
        hi < 0 || lo < 0 || (name[6] != 'A' && name[6] != 'B'))
        return 0;
    *page = (unsigned)hi * 16 + (unsigned)lo;
    if (*page >= SD_PAGE_COUNT) return 0;
    *side = name[6] == 'B';
    return 1;
}

/* Callback for fat_walk_dir: accept only the 136 expected visible entries of a
 * reserved IC-705/SYSTEM directory. Any other entry, duplicate, wrong size or
 * invalid page name stops the walk with a nonzero result. */
static int reservation_entry(const uint8_t *name, uint8_t attr, uint32_t cluster,
                             uint32_t size, void *ctx)
{
    struct reservation *r = ctx;
    unsigned page, side;
    uint32_t bit;
    r->entries++;
    if (attr & 0x10) {
        if (same_name(name, ".          ") && !(r->dots & 1)) { r->dots |= 1; return 0; }
        if (same_name(name, "..         ") && !(r->dots & 2)) { r->dots |= 2; return 0; }
        return 1;
    }
    if (same_name(name, "LIVE    MAN")) {
        if ((r->runtime & 1) || size != 256u) return 1;
        r->runtime |= 1;
        return 0;
    }
    if (same_name(name, "RES     BIN")) {
        if ((r->runtime & 2) || size != RES_SIZE) return 1;
        r->runtime |= 2;
        return 0;
    }
    if (same_name(name, "SYSTEM  BIN")) {
        if ((r->runtime & 4) || size != SYSTEM_BYTES) return 1;
        r->runtime |= 4;
        return 0;
    }
    if (same_name(name, "HAN     BIN")) {
        if ((r->runtime & 8) || size != GLYPH_BYTES) return 1;
        r->runtime |= 8;
        return 0;
    }
    if (same_name(name, "S705FFA CFG")) {
        if ((r->catalogs & 1) || size != SD_CATALOG_BYTES) return 1;
        r->catalogs |= 1;
        return 0;
    }
    if (same_name(name, "S705FFB CFG")) {
        if ((r->catalogs & 2) || size != SD_CATALOG_BYTES) return 1;
        r->catalogs |= 2;
        return 0;
    }
    if (reserved_page(name, &page, &side)) {
        unsigned at = page * 2 + side;
        bit = 1u << (at & 31);
        if ((r->pages[at >> 5] & bit) || size != SD_PAGE_BYTES || cluster < 2) return 1;
        r->pages[at >> 5] |= bit;
        r->clusters[at] = cluster;
        return 0;
    }
    return 1; /* extra, foreign or unrelated visible entry */
}

/* The first automatic E141 transaction is uniquely constrained: generation
 * one, page 3F side A, two power bytes, no channel or other settings. Only a
 * prefix of that exact transaction over the original marker is replayable.
 * Never consume bytes from the interrupted record as settings. */
static int prefix_of(const uint8_t *got, const void *new_data,
                     const void *old_data, unsigned n)
{
    const uint8_t *after = new_data, *before = old_data;
    unsigned i = 0;
    while (i < n && got[i] == after[i]) ++i;
    while (i < n && got[i] == before[i]) ++i;
    return i == n;
}

static uint32_t replay_base, replay_mask, replay_page, replay_catalog, replay_needed, replay_tail;

static void certify_start(const uint8_t *raw, const struct catalog705 *first, int torn)
{
    /* All templates are in the adapter's cleared BSS or on its own stack. */
    static struct page705 before, after;
    const uint32_t base = field32(raw + 8);
    before.h = (struct record){SD_PAGE_MARKER_MAGIC, SD_MARKER_TARGET, 0, 0, 63};
    before.mask[4] = SD_PAGE_MARKER_VERSION;
    uint32_t head = checksum(&before, 28);
    for (unsigned i = 0; i < 4; ++i) before.mask[8+i] = head >> (8*i);
    before.crc = checksum(&before, sizeof before - 4);
    after.h = (struct record){SD_TAG, SD_MARKER_TARGET, base, 1, 63};
    after.mask[0xb40 / 8] = 3;
    after.value[0xb40] = 0x80;
    after.crc = checksum(&after, sizeof after - 4);
    if (!prefix_of(raw, &after, &before, sizeof after))
        maintenance("SD settings reservation");

    if (torn) {
        static struct catalog705 old, next;
        old.h = (struct record){SD_CATALOG_MARKER_MAGIC, SD_MARKER_TARGET, 0, 0, 255};
        old.crc = ~checksum(&old, sizeof old - 4);
        next.h = (struct record){SD_TAG, SD_MARKER_TARGET, base, 1, 255};
        next.entries[63] = 1;
        next.display = 2;
        next.crc = checksum(&next, sizeof next - 4);
        for (unsigned i = 0; i < sizeof after; ++i)
            if (raw[i] != ((uint8_t *)&after)[i]) maintenance("SD settings catalog");
        if (!prefix_of((const uint8_t *)first, &next, &old, sizeof next))
            maintenance("SD settings catalog");
    }
    /* A cut inside the identity can only certify the prefix that survived.
     * Once the stamp appeared, every identity byte must match the unit. */
    replay_mask = field32(raw + 12) ? ~0u : 0u;
    for (unsigned i = 0; i < 4; ++i)
        if (raw[8+i]) replay_mask |= ~0u >> (24 - 8*i);
    replay_base = base;
    replay_page = checksum(raw, sizeof after - 4);
    replay_tail = field32(raw + sizeof after - 4);
    replay_catalog = checksum(first, sizeof *first);
    replay_needed = 1;
}

static void check_reservations(unsigned dir, const struct catalog705 *first, int torn)
{
    static struct reservation r;
    static uint8_t header[5120] __attribute__((aligned(32)));
    unsigned i;
    for (i = 0; i < sizeof r / sizeof(uint32_t); i++)
        ((uint32_t *)&r)[i] = 0;
    int rc = fat_walk_dir(dir, reservation_entry, &r);
    if (rc || r.entries != 136u || r.dots != 3u || r.runtime != 15u ||
        r.catalogs != 3u)
        maintenance("SD settings reservation");
    for (i = 0; i < 4; i++)
        if (r.pages[i] != 0xffffffffu) maintenance("SD settings reservation");
    /* Check the only possible first target before the other 127 markers.
     * Certification after interruption reads all bodies and CRCs. */
    if (fat_load(r.clusters[126], SD_PAGE_BYTES, header, sizeof header))
        maintenance("SD settings read");
    int resume = !sd_page_marker_full(header, SD_PAGE_BYTES, 63, 0);
    if (resume) certify_start(header, first, torn);
    else if (torn) maintenance("SD settings catalog");
    for (i = 0; i < 128u; i++) {
        if (i == 126) continue;
        card_progress();
        unsigned n = resume ? SD_PAGE_BYTES : 512;
        if (!r.clusters[i] || fat_load(r.clusters[i], n, header, sizeof header) ||
            !(resume ? sd_page_marker_full(header, n, i >> 1, i & 1)
                     : sd_page_marker_header(header, i >> 1, i & 1)))
            maintenance("SD settings reservation");
    }
}

static void copy_catalog(struct catalog705 *dst, const struct catalog705 *src)
{
    for (unsigned i = 0; i < sizeof *dst / 4; ++i)
        ((uint32_t *)dst)[i] = ((const uint32_t *)src)[i];
}

static void preload(unsigned dir)
{
    /* Whole-sector capacities, including the short final sector. */
    static union { struct catalog705 index; struct page705 data; uint32_t room[1280]; } io;
    struct catalog705 selected, first;
    static struct catalog705 previous;
    struct sd_fallback rollback = {0};
    int first_status = 0;
    uint32_t seq = 0, missing = 0, markers = 0;
    for (unsigned side = 0; side < 2; side++) {
        int rc = read_catalog(dir, side, &io.index);
        if (!side) {
            first_status = rc;
            for (unsigned i = 0; i < sizeof first/4; ++i) ((uint32_t *)&first)[i] = io.room[i];
        }
        if (rc == 1) { missing++; continue; }
        if (rc == 2) { markers++; continue; }
        if (rc) continue;
        const struct record *h = &io.index.h;
        if (h->magic != SD_TAG || h->target != ((705u << 16) | 141) || h->page != 255 ||
            !h->stamp || h->stamp >= SIDE_B || ((h->stamp - 1) & 1) != side ||
            io.index.display > 2 || (seq && selected.h.base != h->base))
            maintenance("SD settings format");
        if (seq < h->stamp) {
            if (seq) copy_catalog(&previous, &selected);
            seq = h->stamp;
            const uint32_t *src = io.room;
            for (unsigned i = 0; i < sizeof selected/4; i++) ((uint32_t *)&selected)[i] = src[i];
        } else copy_catalog(&previous, &io.index);
    }
    if (!seq) {
        if (missing == 2) {
            /* Legacy six-file/fresh start: both catalogs absent. */
        } else if (markers == 2 || (markers == 1 && first_status == -1 && !missing)) {
            check_reservations(dir, &first, first_status == -1);
        } else {
            maintenance("SD settings catalog");
        }
    }
    const uint8_t *seed = (const uint8_t *)(RES_BASE + OOBE_OFFSET);
restart_view:
    for (unsigned p = 0; p < 64; p++) {
        card_progress();
        uint8_t *dst = SD_VIEW + p * 4096;
        expand_defaults(seed, p, dst);
        if (!seq || !selected.entries[p]) continue;
        uint32_t stamp = selected.entries[p];
        if (!(stamp & ~SIDE_B) || (stamp & ~SIDE_B) > seq)
            maintenance("SD settings page");
        int status = read_cfg(dir, p, stamp >> 31, &io, sizeof io.data);
        if (status == -2 && !rollback.rejected && seq > 1 &&
            previous.h.stamp == seq - 1 && previous.entries[p] != stamp) {
            /* Retest a CRC error before considering rollback. A transport
             * error, missing record or inconsistent header is not a cut. */
            uint32_t body = checksum(&io.data, sizeof io.data - 4), tail = io.data.crc;
            status = read_cfg(dir, p, stamp >> 31, &io, sizeof io.data);
            if (status == -2 && body == checksum(&io.data, sizeof io.data - 4) &&
                tail == io.data.crc && io.data.h.magic == SD_TAG &&
                io.data.h.target == selected.h.target && io.data.h.base == selected.h.base &&
                io.data.h.page == p && io.data.h.stamp == stamp) {
                rollback = (struct sd_fallback){seq, selected.crc, p, body, tail};
                copy_catalog(&selected, &previous);
                seq = selected.h.stamp;
                goto restart_view; /* rebuild every page including untouched defaults */
            }
        }
        if (status) maintenance("SD settings page");
        const struct record *h = &io.data.h;
        if (h->magic != SD_TAG || h->target != selected.h.target || h->base != selected.h.base ||
            h->page != p || h->stamp != stamp) maintenance("SD settings generation");
        for (unsigned i = 0; i < 4096; i++) {
            if (!(io.data.mask[i >> 3] & (1u << (i & 7)))) continue;
            unsigned at = 4096 * p + i;
            if (at >= SD_LIMIT && at != SD_SLOT) maintenance("SD protected field");
            dst[i] = io.data.value[i];
        }
    }
    *SD_FALLBACK = rollback;
    SD_META->stamp = seq;
    SD_META->base = seq ? selected.h.base : 0;
    SD_META->index_crc = seq ? selected.crc : 0;
    if (!seq && replay_needed) {
        SD_META->index_crc = SD_REPLAY;
        SD_META->base = replay_base;
        *SD_RESUME = (struct sd_resume){replay_mask, replay_page, replay_catalog, replay_tail};
    }
    SD_META->magic = SD_TAG;
}
