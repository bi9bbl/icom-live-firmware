/* Read-only supplementary glyphs for the E141 application. The original
 * settings service owns the mount lifetime. A missing glyph never requests
 * an EEPROM read, submits a write or changes the user's name on media. */
#include "sd5_index.inc"
#define SD5_FACE ((u8 *)0x2079a004u)
#define SD5_MAP ((const uint16_t *)0x207eef9cu)
#define SD5_RAW ((volatile u8 *)0x20399dc8u)
#define SD5_FIRST 1202u
#define SD5_COUNT 48u
#define SD5_MISSING 1411u
#define SD5_WIDTH 832u

static u32 glyph_fd, glyph_count, glyph_info[128], glyph_lock, glyph_hand;
static u32 glyph_data[256] __attribute__((aligned(32)));
static uint16_t glyph_codes[SD5_COUNT];
static u8 recently_used[SD5_COUNT];
volatile u32 sd5_fault, sd5_loads, sd5_hits;

static unsigned hamming(u32 n)
{
    n -= (n >> 1) & 0x55555555u;
    n = (n & 0x33333333u) + ((n >> 2) & 0x33333333u);
    return (((n + (n >> 4)) & 0x0f0f0f0fu) * 0x01010101u) >> 24;
}

static unsigned glyph_number(unsigned cp)
{
    unsigned n = cp - 0x4e00u;
    if (n >= 0x5200) {
        /* Non-Han GB2312 scalars live after the dense Han records.
         * Only the name and CSV paths use these compatibility characters. */
        unsigned lo = 0, hi = SD5_SYMBOLS;
        while (lo < hi) {
            unsigned mid = (lo + hi) >> 1;
            if (sd5_symbols[mid] < cp) lo = mid + 1;
            else hi = mid;
        }
        if (lo < SD5_SYMBOLS && sd5_symbols[lo] == cp) return SD5_HAN + lo;
        return ~0u;
    }
    unsigned word = n >> 5, bit = 1u << (n & 31);
    if (!(sd5_bits[word] & bit)) return ~0u;
    unsigned rank = sd5_ranks[word / 16];
    for (unsigned i = word & ~15u; i < word; i++) rank += hamming(sd5_bits[i]);
    return rank + hamming(sd5_bits[word] & (bit - 1));
}

/* Operation 19 is absolute seek. All service requests finish before
 * reusing their storage. Never issue a read against an unverified offset. */
static int glyph_fetch(unsigned cp, unsigned record)
{
    static const char filename[] = "C:\\IC-705\\SYSTEM\\HAN.BIN";
    u32 offset = record * 1024;
    glyph_fd = glyph_count = 0;
    int rc = wait_for(FILE_OP(OPEN)((u32)filename, 0, (u32)&glyph_fd, (u32)glyph_info), 15);
    if (rc) return rc;
    rc = !CARD_READY() ? -1 : wait_for(FILE_OP(OPEN+0x160)(glyph_fd, offset, 0, (u32)&glyph_count), 19);
    if (!rc && glyph_count == offset && CARD_READY() && !closing && !closed) {
        glyph_count = 0;
        rc = wait_for(FILE_OP(OPEN+0xb0)(glyph_fd, (u32)glyph_data, 1024, (u32)&glyph_count), 17);
    } else rc = -1;
    if (wait_for(FILE_OP(OPEN+0x58)(glyph_fd, 0, 0, 0), 16) || rc ||
        !CARD_READY() || closing || closed || aborted || glyph_count != 1024) return -1;
    unsigned n = glyph_data[1] >> 16;
    if (glyph_data[0] != 0x3635485au || (glyph_data[1] & 65535) != cp ||
        n < 10 || n > SD5_WIDTH || glyph_data[2] != (record < SD5_HAN ? cp - 0x4e00 : cp) ||
        crc(glyph_data, 1020) != glyph_data[255] ||
        crc(glyph_data+211, 128) != sd5_groups[record >> 5] ||
        crc(glyph_data, 844) != glyph_data[211 + (record & 31)]) return -2;
    return 0;
}

/* Never evict a character under edit, including the saved cursor copy.
 * These 48 code points occupy CP932 F8AA..F8D9. */
static int editor_holds(unsigned slot)
{
    u8 trail = 0xaa + slot;
    for (unsigned copy = 0; copy <= 0x46; copy += 0x46)
        for (unsigned j = copy; j < copy+15; j++)
            if (SD5_RAW[j] == 0xf8 && SD5_RAW[j+1] == trail) return 1;
    return 0;
}

static unsigned victim(void)
{
    for (unsigned step=0; step<SD5_COUNT*2; ++step) {
        unsigned i=glyph_hand;
        glyph_hand = i+1 == SD5_COUNT ? 0 : i+1;
        if (!glyph_codes[i]) return i;
        if (editor_holds(i)) continue;
        if (!recently_used[i]) return i;
        recently_used[i] = 0;
    }
    return SD5_COUNT;
}

static void install_glyph(unsigned slot, unsigned cp)
{
    u32 *cell = (u32 *)(SD5_FACE + 254824 + SD5_WIDTH * slot);
    u32 delta = 0;
    glyph_codes[slot] = 0;
    for (unsigned i=0; i<SD5_WIDTH/4; i++) {
        u32 word = glyph_data[3+i];
        delta += __builtin_bswap32(word) - __builtin_bswap32(cell[i]);
        cell[i] = word;
    }
    /* Keep the native re-open checksum and sfnt directory valid. */
    u32 *sum = (u32 *)(SD5_FACE + SD5_GLYF_SUM);
    u32 *adjustment = (u32 *)(SD5_FACE + SD5_HEAD_ADJUST);
    *sum = __builtin_bswap32(__builtin_bswap32(*sum) + delta);
    *adjustment = __builtin_bswap32(__builtin_bswap32(*adjustment) - 2*delta);
    /* The E141 renderer retains paths by private Unicode code point.
     * Force only the changed slot to be outlined on its next use. */
    unsigned key = 0xe649u + slot;
    BYTE(0x202f55a8u + (key >> 3)) &= ~(1u << (key & 7));
    __atomic_store_n(&glyph_codes[slot], cp, __ATOMIC_RELEASE);
    recently_used[slot] = 1;
    sd5_loads++;
}

/* NULL is the validation path used by CSV. It cannot recurse into the
 * file task. The resident set contains all localized menu text and ZHI. */
unsigned sd5_glyph_id(unsigned cp, const void *destination)
{
    if (cp == 0x4e4b) return 1410;
    for (unsigned i=0; i<SD5_FIRST; ++i)
        if (SD5_MAP[i] == cp) return i;
    unsigned pos = glyph_number(cp);
    if (pos >= SD5_HAN + SD5_SYMBOLS) return ~0u;
    if (!destination) return SD5_FIRST;
    if (__atomic_exchange_n(&glyph_lock, 1, __ATOMIC_ACQUIRE)) return SD5_MISSING;
    unsigned answer = SD5_MISSING;
    for (unsigned i=0; i<SD5_COUNT; ++i) {
        if (glyph_codes[i] == cp) {
            recently_used[i] = 1;
            sd5_hits++;
            answer = SD5_FIRST + i;
            goto done;
        }
    }
    if (!sd5_fault && !busy && !aborted && !closed && !closing && CARD_READY()) {
        unsigned slot = victim();
        if (slot < SD5_COUNT) {
            int result = glyph_fetch(cp, pos);
            if (!result) {
                install_glyph(slot, cp);
                answer = SD5_FIRST + slot;
            } else {
                sd5_fault = result == NO_FILE ? 1 : result == -2 ? 3 : 2;
                if (!CARD_READY()) failed(MEDIA);
                else if (result == -1) failed(IO);
            }
        }
    }
done:
    __atomic_store_n(&glyph_lock, 0, __ATOMIC_RELEASE);
    return answer;
}

unsigned sd5_glyph_unicode(unsigned id)
{
    if (id < SD5_FIRST || id == 1410) return SD5_MAP[id];
    if (id - SD5_FIRST >= SD5_COUNT) return 0;
    return __atomic_load_n(&glyph_codes[id - SD5_FIRST], __ATOMIC_ACQUIRE);
}
