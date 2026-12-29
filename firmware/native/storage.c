/* Application-side settings service for the two pinned, offline SD profiles.
 * The two physical EEPROM writers have no call path from this module. */
#include <stdint.h>
#include <stddef.h>
#include "devlog705.h"

typedef uint32_t u32;
typedef uint8_t u8;
extern volatile u32 boot_pending;
#define BYTE(a) (*(volatile u8 *)(a))
#define WORD(a) (*(volatile u32 *)(a))
#define HALF(a) (*(volatile uint16_t *)(a))
#define CALL(a) ((int (*)(void))(a))
#define RUN(a) ((void (*)(u32))(a))
#define FILE_OP(a) ((int (*)(u32,u32,u32,u32))(a))

#if MODEL == 705
#define RELEASE 141
#define DISPLAY 0x20373260
#define MIRRORS 0x202deb5c
#define RING_LOAD 0x200603d4
#define RING_CURRENT 0x203ebc2e
#define RING_INITIAL 0x2039a01e
#define RING_BYTES 361
#define OPEN 0x201f2b80
#define WAIT 0x201ef874
#define MOUNT 0x204e7e8c
#ifdef LIVE_705
#include "oobe705.h"
#define PATH "C:\\IC-705\\SYSTEM\\S70500A.CFG"
const uint8_t oobe_seed[] = {
#include "oobe.inc"
};
#else
#define PATH "C:\\IC-705\\SYSTEM\\L70500A.CFG"
#endif
#define POP 0x20047a38
#define POP_ID 0x55
#define POP_STATE 0x20392fe0
#define CLEAN 0x201e948c
#define BUILD_ALERT 0x20048b9c
#define FAT_CTX 0x20380fc8
#define TAKE 0x202d4b1d
#define GIVE 0x202d4ad5
#define SYNC 0x201ea624
#define FLUSH 0x2005e954
#define SKIP 0x20380707
#define SKIP_FN 0x2006533c
#define FLAGS 0x20380732
#elif MODEL == 9700
#define RELEASE 150
#define DISPLAY 0x2040f2d8
#define MIRRORS 0x202ebea4
#define RING_LOAD 0x20053b38
#define RING_CURRENT 0x20482a55
#define RING_INITIAL 0x204271d6
#define RING_BYTES 718
#define OPEN 0x201d8b2c
#define WAIT 0x201d5a64
#define MOUNT 0x205226ec
#define PATH "C:\\IC-9700\\ICOMLIVE\\L97000A.CFG"
#define POP 0x2003c2cc
#define POP_ID 0x56
#define POP_STATE 0x2042187c
#define CLEAN 0x201cf684
#define BUILD_ALERT 0x2003d268
#define FAT_CTX 0x20410e6c
#define TAKE 0x202e5d55
#define GIVE 0x202e5d0d
#define SYNC 0x201d081c
#define FLUSH 0x20052090
#define SKIP 0x2041061b
#define SKIP_FN 0x20057d04
#define FLAGS 0x2041065a
#else
#error Unsupported model
#endif

#define PAGE_SIZE 4096u
#define SIZE 0x40000u
#define PAGES (SIZE / PAGE_SIZE)
#define SIDE 0x80000000u
#ifdef LIVE_705
#define MAGIC SD_TAG
#else
#define MAGIC 0x33534c49u
#endif
#define NO_FILE ((int)0xffffb9f3)
#define FAT_IO 0xffffb9ffu
#define READ_IO (-4) /* Failed open without a handle, or failed read followed by a good close. */
#define CATALOG 255u
#define CATALOG_MARKER (-3) /* catalog() status: exact RSV1 reservation marker */

enum { MEDIA = 1, IO, DAMAGED, PROTECTED, BUSY, LATE };
struct header { u32 magic, target, base, stamp, page; };
struct index { struct header h; u32 entry[PAGES], display, crc; };
struct changes { struct header h; u8 mask[PAGE_SIZE/8], value[PAGE_SIZE]; u32 crc; };
_Static_assert(sizeof(struct changes) == 4632, "page layout");
_Static_assert(sizeof(struct index) == 284, "catalog layout");

extern int original_read(u32, void *, u32);
extern int alternate_read(u32, void *, u32);

/* Bound workspace and avoid using the system task stack for file buffers. */
static struct changes cache;
static union { struct changes item; u8 raw[sizeof(struct changes)+4]; } verify;
static struct index active, next, candidate;
_Static_assert(sizeof PATH <= 32, "settings path including terminator");
static char path[sizeof PATH];
static u32 info[128], fd, count, base, ready, closed, cached;
volatile u32 error, pending, commits;
static volatile u32 busy;
static u32 closing, aborted, staging, dirty, early;
#ifdef LIVE_705
static u32 checked;
volatile u32 media_lost;
#define CARD_READY() (!media_lost && WORD(MOUNT) == 1)
#else
#define CARD_READY() (WORD(MOUNT) == 1)
#endif
struct mirror { u8 *working, *previous; u32 offset, length; };
static const struct mirror *const mirrors = (const struct mirror *)MIRRORS;
static int activate(void);
int sync_language(void);
static u32 initialized, selected, retry;
#ifdef LIVE_705
/* Set when the boot observed a catalog reservation marker. It is recomputed
 * on each boot and only tightens reserved-mode write targets; legacy paths
 * keep their existing create/grow semantics. */
static u32 reserved;
static u32 recovering, recovery_crc, default_cached;
/* Shared across first-use page and catalog writes, never replenished per
 * sector. Only the file worker consumes the allowance. */
static volatile u32 first_grace, first_writing;
static volatile u32 fixed_close;
/* Updated by the two write completion hooks, including failed CMD13s. */
static volatile u32 write_checks;
#define SD_CONTEXT 0x203d9f28u
#define SD58_DELAY ((u32 (*)(u32))0x202d47e9)
/* The service serializes reads. The receive buffer is idle while expanding
 * a default page. Invalidate the cached page before every file receive. */
#define initial_page verify.raw
#endif

static void copy(void *to, const void *from, u32 n)
{
    u8 *d = to;
    const u8 *s = from;
    while (n--) *d++ = *s++;
}

static void zero(void *to, u32 n)
{
    u8 *s = to;
    while (n--) *s++ = 0;
}

static u32 crc(const void *p, u32 n)
{
    const u8 *b = p;
    u32 c = ~0u;
    while (n--) {
        c ^= *b++;
        for (unsigned i = 0; i < 8; i++)
            c = (c >> 1) ^ (0xedb88320u & -(c & 1));
    }
    return ~c;
}

static int failed(u32 why)
{
#ifdef LIVE_DEVLOG
    u32 before = error;
#endif
    if (!aborted) error = why;
#ifdef LIVE_DEVLOG
    if (!before || before != error) {
        DEVLOG(DEVLOG_EV_FAIL | DEVLOG_LEVEL_ERROR, why, early,
               (ready & 1u) | ((boot_pending & 1u) << 8) |
               ((media_lost & 1u) << 16) | ((closed & 1u) << 24));
    }
#endif
#ifdef LIVE_705
    /* A remount is not evidence of the same card or of durable media.
     * Require a new verified handoff after losing the active session. */
    if (checked && (why == MEDIA || why == IO || why == DAMAGED)) aborted = 1;
#endif
    if (closing) aborted = 1;
    pending = 1;
#if MODEL == 705
    BYTE(0x203806f7) |= 0x40;
#else
    BYTE(0x204105fd) |= 0x40;
#endif
    return -1;
}

#ifdef LIVE_705
/* The first E141 index build normalizes blank records before interaction.
 * Use those defaults as the comparison baseline for tables read before SD
 * mount. Otherwise an edit back to the raw EEPROM byte can disappear from
 * a differential save, including one byte of a two-byte channel link.
 * activate() will replace both copies with each saved byte, except for a
 * working byte edited after this point. No SD changes are acknowledged here. */
volatile u32 boot_defaults;
extern volatile u32 boot_pending;
u32 rebuild_index;

/* Count panel updates, not wall time. The media task can still be mounting
 * when the first periodic comparison sees a dirty byte. An intervening
 * read may load the index before the panel acknowledges the mount. */
static u32 mount_frames;
static int awaiting_first_mount(void)
{
    return boot_pending && early && (!ready || WORD(MOUNT) == 1)
        && !closed && !closing && !aborted && !error;
}

void boot_index(void)
{
    CALL(0x2009b290)();
    if (!boot_pending || !early || boot_defaults) return;
    u32 count = 0;
    for (unsigned i = 0; i < 5; i++) {
        if (!(early & (4u << i))) continue;
        const struct mirror *m = &mirrors[i];
        for (u32 n = 0; n < m->length; n++) {
            if (m->working[n] == m->previous[n]) continue;
            m->previous[n] = m->working[n];
            count++;
        }
    }
    boot_defaults = count + 1;
}

/* E141 repeatedly invokes the alert handler while the panel is active.
 * Suppress dismissal after a terminal storage fault. The hardware power
 * key is serviced separately and still runs normal shutdown. */
static int hold_fault(int *allow)
{
    if (allow) *allow = 0;
    return 3;
}
#endif

/* Display only from the front-panel task, never from the SD worker. */
void notice(void)
{
    DEVLOG_NOTICE();
#ifdef LIVE_705
    if (checked && !closed && !closing && !aborted && (media_lost || (ready && !CARD_READY())))
        failed(MEDIA);
    if (mount_frames && awaiting_first_mount() && WORD(MOUNT) != 1 && ++mount_frames > 256) {
        /* A late card could be a different one. Require a fresh boot before
         * applying or publishing settings. Stock SD cleanup still runs. */
        DEVLOG(DEVLOG_EV_TIMEOUT | DEVLOG_LEVEL_ERROR, mount_frames,
               DEVLOG_NOTICE_COUNT(), (WORD(MOUNT) == 1) | ((boot_pending & 1u) << 8));
        closed = 1;
        failed(MEDIA);
    }
#endif
    if (!closed && !closing && CARD_READY()) {
#ifdef LIVE_DEVLOG
        if (early && !ready && !retry)
            DEVLOG(DEVLOG_EV_MOUNT, DEVLOG_NOTICE_COUNT(), mount_frames, boot_pending);
#endif
        if (retry) retry--;
        else if ((early && activate()) || sync_language()) retry = 128;
#ifdef LIVE_DEVLOG
        /* Checkpoint only between transactions. Never change the timing of
         * first activation or recursively submit from the SD worker. */
        if (ready && !busy && !aborted && !boot_pending && !staging &&
            ((!devlog_written && commits) || devlog_head >= 96))
            DEVLOG_FLUSH();
#endif
    }
#ifdef LIVE_705
    if (checked && error && (aborted || closed)) {
        if (!HALF(POP_STATE) && !HALF(POP_STATE + 32)) {
            ((void (*)(int,int,int (*)(int *)))POP)(POP_ID, 0, hold_fault);
            if (HALF(POP_STATE) == POP_ID) pending = 0;
        }
        return;
    }
#endif
    if (!pending || HALF(POP_STATE) || HALF(POP_STATE + 32)) return;
    ((void (*)(int,int,int))POP)(POP_ID, 1, 0);
    if (HALF(POP_STATE) == POP_ID) pending = 0;
}

static int wait_for(int request, int operation)
{
    if (request <= 0 || (request & 255) != operation) {
        DEVLOG(DEVLOG_EV_RESULT | DEVLOG_LEVEL_ERROR, operation, request, -1);
        return -1;
    }
    int status;
    do {
        status = ((int (*)(int,int))WAIT)(request, 1);
    } while (status > 0);
    DEVLOG(DEVLOG_EV_RESULT, operation, request, status);
    return status < 0 && status != NO_FILE ? -1 : status;
}

/* CLOSE can hide a deferred sector error. Serialize against the stock
 * worker and flush only drive 2's two cache lists before accepting a write.
 * Acquire the underlying semaphore directly so an unavailable lock fails. */
#ifdef LIVE_705
#define FINAL_SYNC() sync_card(1)
__attribute__((noinline)) int sync_card(u32 release_clean)
#else
#define FINAL_SYNC() sync_card()
__attribute__((noinline)) int sync_card(void)
#endif
{
    u32 ctx = WORD(FAT_CTX);
    if (!ctx || !WORD(ctx) || !WORD(WORD(ctx))) {
        DEVLOG(DEVLOG_EV_SYNC, devlog_phase, 0, 0xe001);
        return -1;
    }
    u32 sem = WORD(WORD(ctx));
    if (((int (*)(u32,u32))TAKE)(sem, 0) <= 0) {
        DEVLOG(DEVLOG_EV_SYNC, devlog_phase, 0, 0xe002);
        return -1;
    }
#ifdef LIVE_705
    /* Keep clean directory entries available to CLOSE during initial data
     * drains. Always release both lists after CLOSE and before readback.
     * Flag 2 would discard failed buffers and is forbidden. */
    int rc = ((int (*)(u32,u32))SYNC)(2, release_clean);
#else
    int rc = ((int (*)(u32,u32))SYNC)(2, 0);
#endif
    int release = ((int (*)(u32))GIVE)(sem);
    DEVLOG(DEVLOG_EV_SYNC, devlog_phase, rc, release);
#ifdef LIVE_705
    return release ? -1 : rc;
#else
    return rc || release ? -1 : 0;
#endif
}

#ifdef LIVE_705
/* A fixed record has already passed a length check before OPEN. Confirm
 * identity and every structural field again under the native directory
 * lock. Never clear a dirty cache entry, including a shared neighbour. */
__attribute__((target("thumb")))
int sd18_unchanged(u32 entry, u32 file, u32 cluster, u32 caller)
{
    u32 size = fixed_close;
    if (!size || caller != 0x201e44b8 || !CARD_READY() ||
        cluster < 2 || cluster >= 0x0ffffff0 ||
        HALF(entry+26) != (uint16_t)cluster || HALF(entry+20) != cluster >> 16 ||
        WORD(entry+28) != size || WORD(file+20) != size ||
        BYTE(entry+11) != 0x20 || BYTE(file+36) != 0x20) return 0;
#ifdef LIVE_DEVLOG
    if (size == DEVLOG_CAPACITY * DEVLOG_RECORD) {
        const char *log = "LIVE    LOG";
        for (unsigned i = 0; i < 11; ++i)
            if (BYTE(entry+i) != log[i]) return 0;
        return 1;
    }
#endif
    const char *leaf = path + sizeof path - 12;
    for (unsigned i = 0; i < 11; ++i)
        if (BYTE(entry+i) != (i == 7 ? ' ' : leaf[i])) return 0;
    return 1;
}
#endif

/* The application wrappers marshal queue operations 15 through 18.
 * Always complete the request before reusing a buffer or closing a file. */
#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int file(u32 page, unsigned side, void *buffer, u32 length, int writing)
{
    static const char digits[] = "0123456789ABCDEF";
    if (closed || !CARD_READY()) return -1;
#ifdef LIVE_705
    if (!writing) default_cached = 0;
#endif
    copy(path, PATH, sizeof path);
    path[sizeof path - 8] = digits[page >> 4];
    path[sizeof path - 7] = digits[page & 15];
    path[sizeof path - 6] = side ? 'B' : 'A';
    fd = count = 0;
    DEVLOG(DEVLOG_EV_FILE, page, side | ((u32)writing << 8), length);
#ifdef LIVE_705
    /* Fixed-size inactive pages and catalogs start at offset zero. Create on
     * first use, then reuse their chains. Truncating an existing record
     * frees and reallocates its clusters on both FATs at every commit. */
    const u32 write_mode = reserved ? 0x8001 : 0x8201;
#else
    const u32 write_mode = 0x8601;
#endif
    int status = wait_for(FILE_OP(OPEN)((u32)path, writing ? write_mode : 0, (u32)&fd, (u32)info), 15);
#ifdef LIVE_705
    /* On an E141 directory I/O failure, OPEN stores the FAT status in
     * the output slot. Zero is a valid descriptor on success. */
    if (!writing && status == -1 && fd == FAT_IO) return READ_IO;
#endif
    if (status) return status;
    /* Ask for one extra byte on reads. Every receive buffer is oversized. */
#ifdef LIVE_705
    if (!CARD_READY()) {
        wait_for(FILE_OP(OPEN + 0x58)(fd, 0, 0, 0), 16);
        return -1;
    }
#endif
    u32 offset = 0;
#ifdef LIVE_705
    /* Only an initial, preallocated page crosses two 4 KiB cache windows.
     * Drain the first window before queuing the CRC-bearing tail. Keep the
     * descriptor and position, but hold no FAT lock across the yield. Never
     * replay a failed request. The usual close, drain and full readback
     * remain mandatory before the catalog can be written. */
    if (writing && first_writing && reserved && length == sizeof(struct changes)) {
        DEVLOG_PHASE('W');
        status = wait_for(FILE_OP(OPEN + 0x108)(fd, (u32)buffer, PAGE_SIZE, (u32)&count), 18);
        if (!status && count == PAGE_SIZE && CARD_READY()) {
            DEVLOG_PHASE('F');
            if (sync_card(0) || !CARD_READY()) status = -1;
            else {
                DEVLOG_PHASE('Y');
                if (SD58_DELAY(1) >= 0x80 || !CARD_READY()) status = -1;
            }
        } else status = -1;
        offset = PAGE_SIZE;
        count = 0;
        if (!status) DEVLOG_PHASE('T');
    }
#endif
    if (!status) {
        int request = FILE_OP(OPEN + (writing ? 0x108 : 0xb0))
                      (fd, (u32)buffer + offset, length - offset + !writing, (u32)&count);
        status = wait_for(request, writing ? 18 : 17);
    }
#ifdef LIVE_705
    /* CLOSE can dirty the directory. Drain fixed-size data first so the CRC
     * sector is not queued behind the directory in the same cache pass.
     * Always close the descriptor, including on a failed drain or yield. */
    if (writing && reserved && !status && count == length - offset) {
        DEVLOG_PHASE('D');
        if (!CARD_READY() || sync_card(!first_writing) || !CARD_READY()) status = -1;
        else if (first_writing) {
            DEVLOG_PHASE('J');
            if (SD58_DELAY(1) >= 0x80 || !CARD_READY()) status = -1;
        }
    }
#endif
    if (writing && !status && count == length - offset) DEVLOG_PHASE('C');
#ifdef LIVE_705
    if (writing && reserved && !status && count == length - offset) fixed_close = length;
#endif
    int finish = wait_for(FILE_OP(OPEN + 0x58)(fd, 0, 0, 0), 16);
#ifdef LIVE_705
    fixed_close = 0;
    if (!writing && !finish && status == -1 && CARD_READY()) return READ_IO;
#endif
    if (finish || status || !CARD_READY()) return -1;
#ifdef LIVE_705
    /* Let the native worker finish its post-close work before taking the
     * drive semaphore for the directory drain. No open descriptor or FAT
     * lock spans this pause. Never wait on a dismount or during teardown. */
    if (writing && reserved && first_writing && !closing && count == length - offset) {
        DEVLOG_PHASE('K');
        if (SD58_DELAY(3) >= 0x80 || !CARD_READY()) return -1;
    }
#endif
    if (writing && count == length - offset) DEVLOG_PHASE('S');
#ifdef LIVE_705
    if (writing) {
        u32 checks = write_checks;
        int result = FINAL_SYNC();
        /* Only the final directory drain on a first reserved record may
         * re-visit a retained dirty buffer. No data request, CLOSE, CMD13
         * error or semaphore failure is replayed. A no-op is not success. */
        if ((u32)result == FAT_IO && first_writing && reserved &&
            count == length - offset && write_checks == checks && CARD_READY() &&
            !closing && !aborted && WORD(0x20381f3c) == SD_CONTEXT &&
            !HALF(SD_CONTEXT + 0x38)) {
            u32 rca = HALF(SD_CONTEXT + 0x8a);
            DEVLOG_PHASE('Z');
            if (!rca || SD58_DELAY(10) >= 0x80 || !CARD_READY() || closing || aborted ||
                WORD(0x20381f3c) != SD_CONTEXT || HALF(SD_CONTEXT + 0x8a) != rca ||
                HALF(SD_CONTEXT + 0x38) || write_checks != checks) return -1;
            result = FINAL_SYNC();
            if (write_checks == checks) return -1;
        }
        if (result || !CARD_READY()) return -1;
    }
#else
    if (writing && (FINAL_SYNC() || !CARD_READY())) return -1;
#endif
    return count == length - offset ? 0 : -2;
}

#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int publish(u32 page, unsigned side, void *buffer, u32 length)
{
    /* Reserved cards must not create or grow a target through 0x8201. A
     * healthy preallocated record already has the exact length; a missing,
     * short or oversized record fails before any write or catalog publish. */
#ifdef LIVE_705
#ifdef LIVE_DEVLOG
    devlog_read_op = devlog_detail = 0;
    devlog_rc = devlog_unlock = devlog_r1 = devlog_polls_seen = 0;
#endif
    DEVLOG_PHASE('P');
    if (reserved && file(page, side, &verify, length, 0)) {
        DEVLOG(DEVLOG_EV_PUBLISH_FAIL | DEVLOG_LEVEL_WARN, page, length, 1);
        return -1;
    }
#endif
    u32 sum = crc(buffer, length - 4);
    *(u32 *)((u8 *)buffer + length - 4) = sum;
#ifdef LIVE_705
    DEVLOG_PHASE('O');
    first_writing = checked && !active.h.stamp && boot_pending && !closing;
#endif
    int write_fault = file(page, side, buffer, length, 1);
#ifdef LIVE_705
    int initial = first_writing && reserved;
    first_writing = 0;
#endif
    if (write_fault) {
        DEVLOG(DEVLOG_EV_PUBLISH_FAIL | DEVLOG_LEVEL_WARN, page, length, 2);
        return -1;
    }
    DEVLOG_PHASE('R');
    int read_fault = file(page, side, &verify, length, 0);
#ifdef LIVE_705
    /* Retry only the initial verification read. A bad size, failed close,
     * missing file, unequal content or card change remains terminal. */
    if (read_fault == READ_IO && initial && CARD_READY() && !closing && !aborted) {
        DEVLOG_PHASE('I');
#ifdef LIVE_DEVLOG
        devlog_read_op = devlog_detail = 0;
#endif
        if (SD58_DELAY(5) < 0x80 && CARD_READY() && !closing && !aborted &&
            !FINAL_SYNC() && CARD_READY()) {
            DEVLOG_PHASE('Q');
            read_fault = file(page, side, &verify, length, 0);
        }
    }
#endif
    if (read_fault) {
        DEVLOG(DEVLOG_EV_PUBLISH_FAIL | DEVLOG_LEVEL_WARN, page, length, 4);
        return -1;
    }
    for (u32 i = 0; i < length; i++)
        if (((u8 *)&verify)[i] != ((u8 *)buffer)[i]) {
            DEVLOG_PHASE('V');
            DEVLOG(DEVLOG_EV_PUBLISH_FAIL | DEVLOG_LEVEL_WARN, page, i, 3);
            return -1;
        }
    DEVLOG_PHASE(0);
    return 0;
}

static void header(struct header *h, u32 page, u32 stamp)
{
    h->magic = MAGIC;
    h->target = (MODEL << 16) | RELEASE;
    h->base = base;
    h->page = page;
    h->stamp = stamp;
}

static int valid(const struct header *h, u32 page, u32 stamp)
{
    return h->magic == MAGIC && h->target == ((MODEL << 16) | RELEASE)
        && h->base == base && h->page == page && h->stamp == stamp;
}

static int allowed(u32 at, u32 n)
{
    /* Preserve factory version, format, serial and calibration records.
     * The rotating shutdown slot has a single selector in the tagged area. */
    return (at < 0x3fb60 && n <= 0x3fb60 - at) || (at == 0x3fc80 && n == 1);
}

static int marked(u32 index)
{
    return cache.mask[index >> 3] & (1u << (index & 7));
}

#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int page_in(u32 page, u32 stamp)
{
    if (cached && cache.h.page == page && cache.h.stamp == stamp) return 0;
    cached = 0;
    if (!stamp) {
        zero(&cache, sizeof cache);
        header(&cache.h, page, 0);
    } else {
        if (file(page, stamp >> 31, &verify, sizeof cache, 0)) return -1;
        copy(&cache, &verify, sizeof cache);
        if (!valid(&cache.h, page, stamp) ||
            crc(&cache, sizeof cache - 4) != cache.crc) return -1;
        if (page == PAGES - 1) {
            for (u32 i = 0xb60; i < PAGE_SIZE; i++)
                if (marked(i) && !allowed(page * PAGE_SIZE + i, 1)) return -1;
        }
    }
    cached = 1;
    return 0;
}

#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int catalog(struct index *idx, unsigned side)
{
    int result = file(CATALOG, side, &verify, sizeof *idx, 0);
    if (result) return result;
    copy(idx, &verify, sizeof *idx);
#ifdef LIVE_705
    /* Only the exact, adapter-certified side A may be treated as an
     * interrupted initial write. Never accept a replacement or side B. */
    if (recovering && !side && crc(idx, sizeof *idx - 4) != idx->crc)
        return crc(idx, sizeof *idx) == recovery_crc ? CATALOG_MARKER : -1;
    /* A reservation marker is deliberately not a valid catalog. Detect it
     * before the legacy CRC check, which it always fails by design. */
    if (sd_catalog_marker((const uint8_t *)idx, sizeof *idx)) return CATALOG_MARKER;
#endif
    u32 seq = idx->h.stamp;
    if (crc(idx, sizeof *idx - 4) != idx->crc) return -2;
    /* Do not recycle a well-formed index for another radio or version. */
    if (!seq || seq >= SIDE || ((seq - 1) & 1) != side || idx->display > 2 ||
        !valid(&idx->h, CATALOG, seq)) return -1;
    for (unsigned i = 0; i < PAGES; i++) {
        u32 ref = idx->entry[i];
        if (ref && (!(ref & ~SIDE) || (ref & ~SIDE) > seq)) return -2;
    }
    return 0;
}

#ifdef LIVE_705
/* The E141 version record can carry a pending stock reset request.
 * Leave the command intact on the radio, invisible to the LIVE reset
 * dispatcher. Keep unknown version records subject to the stock check. */
static int reset_request(const u8 *p)
{
    unsigned partial = 1, vfo = 1;
    for (unsigned i = 0; i < 7; i++) {
        partial &= p[i] == "Partial"[i];
        vfo &= p[i] == "VFO Rst"[i];
    }
    return partial || vfo;
}

/* Only the immutable hardware records come from the radio. The selector
 * inside the protected span is virtual, even in multi-record reads. */
__attribute__((noinline)) int first_use(u32 at, u8 *dst, u32 len, int other, int mounted)
{
    if (!ready && !checked) {
        if (SD_META->magic != SD_TAG) return failed(DAMAGED);
        if (SD_META->stamp) {
            int rc = other ? alternate_read(0x3ff30, info, 0xd0) : original_read(0x3ff30, info, 0xd0);
            if (rc || crc(info, 0xd0) != SD_META->base) {
                closed = 1;
                return failed(DAMAGED);
            }
        }
        checked = 1;
    }
    while (len) {
        u32 n = len;
        if (at < SD_LIMIT || at == SD_SLOT) {
            u32 left = at == SD_SLOT ? 1 : SD_LIMIT - at;
            if (n > left) n = left;
            if (!mounted && !ready && !closed) copy(dst, SD_VIEW+at, n);
            /* Mounted reads fill defaults only after validating the page. */
        } else {
            if (at < SD_SLOT && n > SD_SLOT - at) n = SD_SLOT - at;
            int rc = other ? alternate_read(at, dst, n) : original_read(at, dst, n);
            if (rc) return rc;
            if (at <= 0x3fcc0 && at + n >= 0x3fcd0) {
                u8 *record = dst + (0x3fcc0 - at);
                if (reset_request(record)) copy(record, (const u8 *)0x202e2b51, 16);
            }
        }
        len -= n;
        at += n;
        dst += n;
    }
    return 0;
}

__attribute__((noinline)) void default_page(u32 page, u8 *dst)
{
    expand_defaults(oobe_seed, page, dst);
}
#endif

#ifdef LIVE_705
/* The adapter has verified the entire predecessor. Confirm the failed
 * record and the two catalogs again through the mounted file service.
 * Replace only the bad index with a verified copy of the old references
 * before any of its pages can be reused for another transaction. */
static int restore_previous(void)
{
    const struct sd_fallback *r = SD_FALLBACK;
    u32 seq = SD_META->stamp, p = r->page;
    if (!seq || p >= PAGES || r->rejected != seq + 1 ||
        active.h.stamp != r->rejected || active.crc != r->index_crc ||
        !active.entry[p] || file(p, active.entry[p] >> 31, &verify, sizeof cache, 0) ||
        verify.item.crc != r->tail || r->tail == r->body ||
        crc(&verify, sizeof cache - 4) != r->body ||
        catalog(&candidate, (seq - 1) & 1) || candidate.h.stamp != seq ||
        candidate.crc != SD_META->index_crc || base != SD_META->base ||
        candidate.entry[p] == active.entry[p]) return -1;
    for (u32 i = 0; i < PAGES; ++i)
        if (candidate.entry[i] && page_in(i, candidate.entry[i])) return -1;
    cached = 0;
    if (catalog(&next, seq & 1) || next.crc != active.crc ||
        next.h.stamp != r->rejected || !CARD_READY()) return -1;
    candidate.h.stamp = r->rejected;
    if (publish(CATALOG, seq & 1, &candidate, sizeof candidate)) return -1;
    copy(&active, &candidate, sizeof active);
    DEVLOG(DEVLOG_EV_ROLLBACK, r->rejected, seq, p);
    return 0;
}
#endif

static int load_index(void)
{
    if (ready) return 0;
    if (original_read(0x3ff30, info, 0xd0)) return -1;
    base = crc(info, 0xd0);
#ifdef LIVE_705
    if (checked && !SD_META->stamp && SD_META->index_crc == SD_REPLAY) {
        if ((base & SD_RESUME->mask) != SD_META->base ||
            file(63, 0, &verify, sizeof cache, 0) ||
            verify.item.crc != SD_RESUME->trailer ||
            crc(&verify, sizeof cache - 4) != SD_RESUME->page_check) {
            DEVLOG(DEVLOG_EV_RECOVER | DEVLOG_LEVEL_ERROR, 1, 0, 0);
            return -1;
        }
        recovery_crc = SD_RESUME->catalog_check;
        recovering = 1;
    }
#endif
    int found = 0, missing = 0;
#ifdef LIVE_705
    int markers = 0;
#endif
    for (unsigned i = 0; i < 2; i++) {
        int status = catalog(&candidate, i);
        if (status == NO_FILE) missing++;
#ifdef LIVE_705
        else if (status == CATALOG_MARKER) markers++;
#endif
        else if (status == -2) { /* torn catalog: retained for rollback */ }
        else if (!status && (!found || candidate.h.stamp > active.h.stamp)) {
            copy(&active, &candidate, sizeof active);
            found = 1;
        } else if (status) return -1;
    }
#ifdef LIVE_705
    u32 now_reserved = 0;
    if (recovering && markers != 2) return -1;
#endif
    if (!found) {
#ifdef LIVE_705
        if (missing == 2) {
            /* Legacy fresh start: both catalogs absent. */
        } else if (markers == 2) {
            /* Reserved fresh start: the adapter certified the whole page set. */
            now_reserved = 1;
        } else return -1;
#else
        if (missing != 2) return -1;
#endif
        zero(&active, sizeof active);
        header(&active.h, CATALOG, 0);
        active.display = 2;
    }
#ifdef LIVE_705
    else if (markers) {
        /* A valid generation plus an inactive reservation marker. */
        now_reserved = 1;
    }
#endif
#ifdef LIVE_705
    if (checked) {
        int rollback = SD_META->stamp && SD_FALLBACK->rejected;
        if (SD_META->magic != SD_TAG || (rollback ? restore_previous() :
            (SD_META->stamp != active.h.stamp ||
             (active.h.stamp && (active.crc != SD_META->index_crc || base != SD_META->base))))) {
            DEVLOG(DEVLOG_EV_LOAD_INDEX | DEVLOG_LEVEL_ERROR, active.h.stamp,
                   (found ? 1u : 0u) | ((u32)markers << 8) |
                   ((u32)missing << 16) | (now_reserved << 24), SD_META->stamp);
            closed = 1;
            return -1;
        }
        zero(SD_VIEW, SD_BYTES);
        if (!active.h.stamp) first_grace = 50;
    }
#endif
#ifdef LIVE_705
    reserved = now_reserved;
    if (recovering) DEVLOG(DEVLOG_EV_RECOVER, 2, 0, 0);
    DEVLOG(DEVLOG_EV_LOAD_INDEX, active.h.stamp,
           (found ? 1u : 0u) | ((u32)markers << 8) |
           ((u32)missing << 16) | (now_reserved << 24),
           (checked & 1u) | ((reserved & 1u) << 1));
#endif
    ready = 1;
    return 0;
}

#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int current(void)
{
    /* Confirm the active generation before overwriting any inactive file. */
    if (active.h.stamp) {
        if (catalog(&candidate, (active.h.stamp - 1) & 1) ||
            candidate.crc != active.crc || candidate.h.stamp != active.h.stamp) return -1;
        int status = catalog(&candidate, active.h.stamp & 1);
        if (!status) return candidate.h.stamp < active.h.stamp ? 0 : -1;
#ifdef LIVE_705
        return status == NO_FILE || status == CATALOG_MARKER || status == -2 ? 0 : -1;
#else
        return status == NO_FILE || status == -2 ? 0 : -1;
#endif
    }
#ifdef LIVE_705
    /* Fresh: accept only the same intact pair load_index accepted, and never
     * write generation 1 if a valid catalog or a partial pair appeared. */
    int first = catalog(&candidate, 0);
    if (first != NO_FILE && first != CATALOG_MARKER) return -1;
    int second = catalog(&candidate, 1);
    if (first == NO_FILE && second == NO_FILE && !reserved) return 0;
    if (first == CATALOG_MARKER && second == CATALOG_MARKER && reserved) return 0;
    return -1;
#else
    int status = catalog(&candidate, active.h.stamp & 1);
    if (!status) return candidate.h.stamp < active.h.stamp ? 0 : -1;
    return status == NO_FILE ? 0 : -1;
#endif
}

#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int begin(void)
{
#ifdef LIVE_705
    if (closed || aborted) return -1;
    if (media_lost) return failed(MEDIA);
#endif
    if (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) return failed(BUSY);
    if (load_index()) {
        __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
        return failed(DAMAGED);
    }
    return 0;
}

#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int end(u32 fault)
{
#ifdef LIVE_705
    if (!fault && media_lost) fault = MEDIA;
#endif
    if (fault) {
        dirty = cached = 0;
        failed(fault);
    }
    DEVLOG(DEVLOG_EV_END | (fault ? DEVLOG_LEVEL_WARN : DEVLOG_LEVEL_INFO),
           fault, commits,
           (error & 0xffu) | ((dirty & 1u) << 8) | ((cached & 1u) << 9) |
           ((busy & 1u) << 10) | ((closed & 1u) << 11) | ((aborted & 1u) << 12));
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
    return fault ? -1 : 0;
}

static int drain(void)
{
    if (!dirty) return 0;
    if (publish(cache.h.page, cache.h.stamp >> 31, &cache, sizeof cache)) return -1;
    dirty = 0;
    cached = 1;
    return 0;
}

#ifdef LIVE_705
/* Apply SD5 language policy to returned bytes only. The SD4 page CRC,
 * its generation and the original hardware preferences remain intact. */
static void english_base(u32 at, u8 *dest, u32 length)
{
    if (!checked) return;
    if (0x396bcu - at < length) dest[0x396bcu - at] = 0;
    if (0x39316u - at < length) dest[0x39316u - at] = 0;
}
#endif

#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int read_view(u32 at, u8 *dest, u32 len, int other)
{
    if (!len || at >= SIZE || len > SIZE - at) return -1;
#ifdef LIVE_705
    if (closed || aborted) return -1;
    int mounted = WORD(MOUNT) == 1;
    if (media_lost || (ready && !mounted)) return failed(MEDIA);
    int rc = first_use(at, dest, len, other, mounted);
#else
    int rc = other ? alternate_read(at, dest, len) : original_read(at, dest, len);
#endif
    if (rc) return rc;
#ifdef LIVE_705
    if (mounted && !CARD_READY()) return failed(MEDIA);
    if (!mounted) {
        english_base(at, dest, len);
#else
    if (closed || WORD(MOUNT) != 1) {
#endif
        if (ready || closed) return failed(MEDIA);
        if (at == 0x3fb40 && len == 2) early |= 1;
        if (at == 0x3fc80 && len == 1) early |= 2;
        for (unsigned i = 0; i < 5; i++)
            if (at == mirrors[i].offset) early |= 4u << i;
        return 0;
    }
    if (begin()) return -1;
    /* While preparing shutdown, readers may need the original active page.
     * Persist the working page first, without publishing the new index. */
    if (dirty && drain()) return end(IO);
    while (len) {
        u32 page = at / PAGE_SIZE, off = at % PAGE_SIZE;
        u32 n = PAGE_SIZE - off;
        if (n > len) n = len;
#ifdef LIVE_705
        if (active.entry[page] && page_in(page, active.entry[page])) return end(DAMAGED);
        if (at < SD_LIMIT || (at <= SD_SLOT && at+n > SD_SLOT)) {
            if (default_cached != page + 1) {
                default_page(page, initial_page);
                default_cached = page + 1;
            }
            for (u32 i = 0; i < n; i++)
                if (at+i < SD_LIMIT || at+i == SD_SLOT) dest[i] = initial_page[off+i];
        }
#endif
        if (active.entry[page]) {
#ifndef LIVE_705
            if (page_in(page, active.entry[page])) return end(DAMAGED);
#endif
            for (u32 i = 0; i < n; i++)
                if (marked(off + i)) dest[i] = cache.value[off + i];
        }
#ifdef LIVE_705
        english_base(at, dest, n);
#endif
        at += n;
        dest += n;
        len -= n;
    }
    return end(0);
}

int read_primary(u32 at, u8 *dest, u32 len) { return read_view(at, dest, len, 0); }
int read_secondary(u32 at, u8 *dest, u32 len) { return read_view(at, dest, len, 1); }

/* An early stock read can precede SD mount. Apply a saved mirror once from
 * the panel task. Preserve edits made since that read. Never replace a dirty
 * rotating record or run a second instance of the early power sequence. */
#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int activate(void)
{
    if (!early) return 0;
#ifdef LIVE_DEVLOG
    u32 was = early;
    DEVLOG(DEVLOG_EV_ACTIVATE, was, boot_pending,
           (ready & 1u) | ((checked & 1u) << 1) | ((WORD(MOUNT) == 1) << 2));
#endif
    if (begin()) return -1;
#ifdef LIVE_705
    /* APP already reconstructed the entire view before E141 read it.
     * load_index verified the same generation. Reloading the rotating
     * record here would lose a VFO edit made while mount was finishing. */
    if (checked) {
        early = 0;
        return end(0);
    }
#endif
    for (unsigned i = 0; i < 5; i++) {
        if (!(early & (4u << i))) continue;
        const struct mirror *m = &mirrors[i];
        for (u32 n = 0; n < m->length; n++) {
            u32 at = m->offset + n, page = at / PAGE_SIZE, off = at % PAGE_SIZE;
            if (!active.entry[page]) continue;
            if (page_in(page, active.entry[page])) return end(DAMAGED);
            if (!marked(off)) continue;
            int restore = m->working[n] == m->previous[n];
#ifdef LIVE_705
            if (!i && boot_defaults && restore && m->working[n] != cache.value[off])
                rebuild_index = 1;
#endif
            if (restore) m->working[n] = cache.value[off];
            m->previous[n] = cache.value[off];
        }
        early &= ~(4u << i);
    }
    if (early & 1) {
        u32 stamp = active.entry[PAGES - 1];
        if (stamp && page_in(PAGES - 1, stamp)) return end(DAMAGED);
        for (unsigned i = 0; stamp && i < 2; i++) {
            if (!marked(0xb40 + i)) continue;
            if (BYTE(FLAGS+i) == BYTE(FLAGS+2+i)) BYTE(FLAGS+i) = cache.value[0xb40+i];
            BYTE(FLAGS+2+i) = cache.value[0xb40+i];
        }
        early &= ~1u;
    }
    if (early & 2) {
        for (unsigned i = 0; i < RING_BYTES; i++)
            if (BYTE(RING_CURRENT+i) != BYTE(RING_INITIAL+i)) return end(BUSY);
        early &= ~2u;
        end(0);
        CALL(RING_LOAD)();
        return error ? -1 : 0;
    }
    return end(0);
}

#ifdef LIVE_705
__attribute__((target("thumb")))
#endif
static int finish(void)
{
    if (drain() || current()) return IO;
    if (publish(CATALOG, (next.h.stamp - 1) & 1, &next, sizeof next)) return IO;
#ifdef LIVE_705
    if (!CARD_READY()) return MEDIA;
#endif
    copy(&active, &next, sizeof active);
    DEVLOG(DEVLOG_EV_ACCEPT, active.h.stamp, commits + 1, closing);
#ifdef LIVE_705
    if (recovering) {
        recovering = 0;
        DEVLOG(DEVLOG_EV_RECOVER, 3, 0, 0);
    }
#endif
    commits++;
    return 0;
}

/* The localized picker has a separate RAM cell. Preserve its three choices
 * without adding a third value to either original two-state preference. */
int sync_language(void)
{
    if (closed || early || aborted) return -1;
    u32 choice = BYTE(DISPLAY);
    if (initialized && selected == choice) return 0;
    if (choice > 2) return failed(PROTECTED);
    if (WORD(MOUNT) != 1) return failed(MEDIA);
    if (begin()) return -1;
    if (!initialized) {
        initialized = 1;
        selected = active.display;
#ifdef LIVE_705
        /* A legacy Japanese selection is read as Chinese. Do not trigger
         * an extra write merely to migrate the saved display number. */
        if (selected == 1) selected = active.display = 2;
#endif
        if (choice == 2) BYTE(DISPLAY) = choice = selected;
    }
    if (choice == selected) return end(0);
    if (active.h.stamp + 1 >= SIDE || current()) return end(DAMAGED);
    copy(&next, &active, sizeof next);
    next.h.stamp++;
    next.display = choice;
    staging = closing;
    int result = closing ? 0 : finish();
    if (!result) selected = choice;
    return end(result);
}

__attribute__((noinline)) int save(u32 at, const u8 *src, u32 len)
{
    if (closed) return failed(LATE);
    if (aborted) return -1;
    if (!len || !allowed(at,len)) return failed(PROTECTED);
    DEVLOG(DEVLOG_EV_SAVE_START, at, len,
           active.h.stamp | ((staging & 1u) << 16) | ((closing & 1u) << 17) |
           ((early & 0x7fu) << 24));
    if (!CARD_READY() || early) return failed(MEDIA);
    if (begin()) return -1;
    u32 seq = active.h.stamp + 1;
    if (!staging) {
        if (seq >= SIDE || current()) return end(DAMAGED);
        copy(&next, &active, sizeof next);
        next.h.stamp = seq;
        staging = closing;
    }
    while (len) {
        u32 page = at / PAGE_SIZE, off = at % PAGE_SIZE;
        u32 n = PAGE_SIZE - off;
        if (n > len) n = len;
        if (dirty && cache.h.page != page && drain()) return end(IO);
        if (!dirty && page_in(page, next.entry[page])) return end(DAMAGED);
        for (u32 i = 0; i < n; i++) {
            cache.mask[(off+i) >> 3] |= 1u << ((off+i) & 7);
            cache.value[off+i] = src[i];
        }
        u32 side = (active.entry[page] && !(active.entry[page] & SIDE)) ? 1 : 0;
        next.entry[page] = seq | (side << 31);
        header(&cache.h, page, next.entry[page]);
        dirty = 1;
        at += n;
        src += n;
        len -= n;
    }
    if (closing) return end(0);
    int result = finish();
    return end(result);
}

/* The original periodic routine advances its comparison copy before the
 * write. A failed request must leave the difference visible for a retry. */
int save_mirror(u32 at, const u8 *src, u32 len)
{
    u8 snapshot[32];
    for (unsigned i = 0; i < 5; i++) {
        const struct mirror *m = &mirrors[i];
        u32 delta = at - m->offset;
        if (delta >= m->length || !len || len > sizeof snapshot ||
            len > m->length - delta || src != m->working + delta) continue;
#ifdef LIVE_705
        /* Leave the shadow dirty for the next scan. Explicit user saves and
         * shutdown never pass through this startup-only deferral. */
        if (awaiting_first_mount()) {
            /* E141 normalises two bytes at 0x396A4 before HOME on a fresh
             * card. Deferring that write is correct, but it is boot state, not
             * a user edit: it must not start the 256-panel late-card timeout.
             * On the radio-formatted 256 GB layout the dirty-FAT mount takes
             * ~5,875 event steps; counting notices for this normalization
             * closed the service before the first activation. User edits in
             * the five tables still start that guard below. */
            if (!mount_frames && !(at >= 0x396A4u && at + len <= 0x396A6u && len <= 2u))
                mount_frames = 1;
            DEVLOG(DEVLOG_EV_MIRROR_DEFER, at, len,
                   mount_frames | ((boot_pending & 1u) << 16) | ((ready & 1u) << 17));
            return -1;
        }
#endif
        copy(snapshot, src, len);
#ifdef LIVE_DEVLOG
        int result = save(at, snapshot, len);
        DEVLOG(DEVLOG_EV_MIRROR | (result ? DEVLOG_LEVEL_WARN : DEVLOG_LEVEL_INFO),
               at, len, (u32)(result != 0));
        if (result) return -1;
#else
        if (save(at, snapshot, len)) return -1;
#endif
        copy(m->previous + delta, snapshot, len);
        return 0;
    }
    return failed(PROTECTED);
}

/* Prepare just the stock overlay. Do not re-enter the UI update loop or
 * block the hardware power sequence waiting for the next display frame. */
static void shutdown_notice(void)
{
    notice();
    if (error && HALF(POP_STATE) == POP_ID) CALL(BUILD_ALERT)();
}

int shutdown_wait(int request, int mode)
{
    int result = mode == 1 ? wait_for(request, 22) : -1;
    if (result && ready) {
        failed(IO);
        shutdown_notice();
    }
    return result;
}

void pre_shutdown(void)
{
    if (!closed) {
        closing = 1;
        DEVLOG(DEVLOG_EV_SHUTDOWN, 1, error, commits);
#ifdef LIVE_705
        if (media_lost) failed(MEDIA);
#endif
        if (early && (!CARD_READY() || activate())) failed(MEDIA);
        if (initialized && !aborted) sync_language();
        if (!BYTE(SKIP) && !CALL(SKIP_FN)()) RUN(FLUSH)(1);
        uint16_t flags = HALF(FLAGS);
#if MODEL == 705
        if (BYTE(0x20380744)) {
            if (BYTE(0x20380742))
                flags = (flags & ~0x90u) | ((BYTE(0x2038041a)&1u) << 7)
                        | ((BYTE(0x2038041b)&1u) << 4);
        } else if (!BYTE(0x20380737)) flags &= ~0x90u;
#else
        if (!BYTE(0x2041065e) && !BYTE(0x20410660)) flags &= ~0x80u;
#endif
        if (flags != HALF(FLAGS+2)) {
            save(0x3fb40, (const u8 *)&flags, 2);
            /* Never retry after SD teardown. The pending error stays latched. */
            HALF(FLAGS+2) = flags;
        }
        if (staging && !aborted && !begin()) end(finish());
        closed = 1;
#ifdef LIVE_705
        /* No new settings requests after this point. Drain both drive-2
         * cache lists while the native file service still owns the mount.
         * Unmount has its own completion check and must still run on error. */
        if (ready && !aborted) {
            if (busy) failed(BUSY);
            else if (!CARD_READY()) failed(MEDIA);
            else if (FINAL_SYNC() || !CARD_READY()) failed(IO);
        }
#endif
#ifdef LIVE_DEVLOG
        /* The flush appends stage 2 after any overflow marker, even on a
         * full ring. Attempt a final checkpoint even after a latched
         * error. The logger must not retry a failed settings transaction. */
        if (ready && CARD_READY()) DEVLOG_FLUSH();
#elif !defined(LIVE_705)
        /* Preserve the original volatile mount check on other profiles. */
        if (!aborted && ready && CARD_READY()) DEVLOG_FLUSH();
#endif
        closing = dirty = cached = staging = 0;
        shutdown_notice();
    } else {
        DEVLOG(DEVLOG_EV_SHUTDOWN, 3, error, commits);
    }
    CALL(CLEAN)();
}

#ifdef LIVE_705
/* Native MW publishes a slot index even if its storage request failed.
 * Reject before allocation as well as checking the request's actual result. */
int sd57_channel_ready(void)
{
    return ready && !early && !closed && !closing && !aborted && !busy &&
           !boot_pending && CARD_READY();
}

#include "sd5_glyph.h"
#include "sd58_ready.inc"
#include "open705_sd.inc"
#ifdef LIVE_DEVLOG
#include "devlog705.inc"
#endif
#endif
