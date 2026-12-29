/* Card-only IC-705 E1.41 adapter for controlled bench tests.
 * The separate factory comparison can write to nonvolatile storage. */
#include "board.h"
#include "remote.h"
#include "sd.h"
#include "identity.h"

#define VECTOR 0x20005000u
#ifdef LIVE_705
_Static_assert(RES_BASE >= BOOT_END && RES_BASE + ((RES_SIZE + 511u) & ~511u)
               <= 0x207f0000u, "overlapping card stage or ICAP memory");
#else
#define SYSTEM_BYTES 0x3651a0u
#endif
#define ROOM ((SYSTEM_BYTES + 511u) & ~511u)
#define P10 REG16(0xFCFE3028)
#define PWRDS (1u << 3)
#define P11 REG16(0xFCFE302C)
#define PM11 REG16(0xFCFE332C)
#define PMC11 REG16(0xFCFE342C)
#define PFC11 REG16(0xFCFE352C)
#define PBDC11 REG16(0xFCFE712C)
#define PIPC11 REG16(0xFCFE722C)
#define STBCR12 REG8(0xFCFE0444)

_Static_assert(VECTOR + ROOM <= 0x20400000u - 512, "overlapping adapter");
void sha256(const uint8_t *, uint32_t, uint8_t [32]);
int fat_mount(void);
int fat_find_in(uint32_t, const char *, int, uint32_t *, uint32_t *);
int fat_load(uint32_t, uint32_t, uint8_t *, uint32_t);
void factory_entry(uint32_t) __attribute__((noreturn));

#ifdef LIVE_705
/* BOOT.BIN has already set P10_3 to output and started the cycle counter.
 * Only update the indicator while work advances. Never wait for a tick or
 * touch the supply, card power, key input or interrupt configuration. */
static uint32_t led_tick;

__attribute__((noinline)) void card_progress(void)
{
    uint32_t now = ticks();
    if (now - led_tick >= 250u * TICKS_PER_MS) {
        P10 ^= PWRDS;
        led_tick = now;
    }
}

/* Match the upstream driver's 128-sector command limit. Poll between
 * commands even when fat_load coalesces the whole file into one run. */
int __real_sd_read(uint32_t sector, uint32_t count, void *buffer);
int __wrap_sd_read(uint32_t sector, uint32_t count, void *buffer)
{
    uint8_t *p = buffer;
    while (count) {
        uint32_t n = count > 128 ? 128 : count;
        card_progress();
        int rc = __real_sd_read(sector, n, p);
        if (rc) return rc;
        sector += n;
        count -= n;
        p += n * 512;
    }
    return 0;
}
#endif

static int matches(uint32_t addr, uint32_t size, const uint8_t *digest)
{
    uint8_t actual[32];
    sha256((const uint8_t *)addr, size, actual);
    for (unsigned i = 0; i < sizeof actual; i++)
        if (actual[i] != digest[i])
            return 0;
    return 1;
}

/* The resident card stage is still intact. Keep the SD controller live
 * for sd_adopt() and request upstream maintenance, never retry APP.BIN. */
static void maintenance(const char *reason) __attribute__((noreturn));
static void maintenance(const char *reason)
{
    unsigned i = 0;
    for (; reason[i] && i < REMOTE_WHY_SIZE - 1; i++)
        REMOTE_WHY[i] = reason[i];
    REMOTE_WHY[i] = 0;
    REMOTE_STAY = REMOTE_STAY_MAGIC;
#ifdef LIVE_705
    P10 &= ~PWRDS;
#endif
    __asm__ volatile("dsb sy\n\tisb" ::: "memory");
    ((void (*)(void))RAM_BOOT)();
    for (;;)
        __asm__ volatile("wfi");
}

#ifdef LIVE_705
#include "profile705.h"
/* Check the running Open705 build except its two mutable card globals.
 * Identify the active factory bank exactly as the original selector does.
 * Only the two measured marker states qualify for the experiment. */
static unsigned check_base(void)
{
    if (!matches(RAM_BOOT, BOOT_HEAD, boot_head_digest) ||
        !matches(RAM_BOOT + BOOT_HEAD + 44, BOOT_TAIL, boot_tail_digest))
        maintenance("BOOT.BIN mismatch");
    const uint8_t *tag = (const uint8_t *)0x180047e8u;
    const uint8_t *marker = (const uint8_t *)0x18bf0000u;
    unsigned exact = 1, erased = 1;
    for (unsigned i = 0; i < 16; i++) {
        exact &= marker[i] == tag[i];
        erased &= marker[i] == 0xff;
    }
    if (!exact && !erased)
        maintenance("Unrecognized bank marker");
    uint32_t bank = exact ? 0x18600000u : 0x18010000u;
    uint32_t bytes = *(const uint32_t *)bank;
    unsigned version;
    if (bytes == SLOT_141 && matches(bank, BANK_BYTES, slot141_digest))
        version = 141;
    else if (bytes == SLOT_140 && matches(bank, BANK_BYTES, slot140_digest))
        version = 140;
    else
        maintenance("Require factory E140 or E141");
    if (!matches(0x18c00000u, 0x3c0000u, shared_digest))
        maintenance("Shared resources mismatch");
    return version;
}

/* All addresses, lengths and digests originate in the pinned host build.
 * Never dispatch a pointer, version or section length supplied by the card. */
static void load_live(void)
{
    uint32_t radio, dir, cluster, length;
    uint32_t manifest[128];
    /* Zero denotes the volume root to the FAT reader. Do not allow a
     * missing or invalid subdirectory to select a legacy root payload. */
    if (fat_find_in(0, "IC-705", 1, &radio, &length) || radio < 2 ||
        fat_find_in(radio, "SYSTEM", 1, &dir, &length) || dir < 2 || dir == radio ||
        fat_find_in(dir, "LIVE.MAN", 0, &cluster, &length) || length != 256 ||
        fat_load(cluster, length, (uint8_t *)manifest, sizeof manifest) ||
        !matches((uint32_t)manifest, length, manifest_digest))
        maintenance("Live manifest mismatch");
    /* Bind the optional runtime font to this build. Do not read it on
     * the boot path. The mounted application checks each record on use. */
    if (manifest[44] != GLYPH_BYTES)
        maintenance("Live font size mismatch");
    for (unsigned i = 0; i < 32; i++)
        if (((const uint8_t *)manifest)[180 + i] != glyph_digest[i])
            maintenance("Live font identity mismatch");
    if (fat_find_in(dir, "RES.BIN", 0, &cluster, &length) || length != RES_SIZE ||
        fat_load(cluster, length, (uint8_t *)RES_BASE, 0x207f0000u - RES_BASE) ||
        !matches(RES_BASE, length, resource_digest))
        maintenance("Live resource mismatch");
    if (fat_find_in(dir, "SYSTEM.BIN", 0, &cluster, &length) || length != SYSTEM_BYTES ||
        fat_load(cluster, length, (uint8_t *)VECTOR, ROOM) ||
        !matches(VECTOR, length, system_digest))
        maintenance("Live application mismatch");
    preload(dir);
}
#endif

void adapter_main(void)
{
#ifndef LIVE_705
    uint32_t dir, cluster, length;
#else
    P10 |= PWRDS;
    led_tick = ticks();
#endif
    /* BOOT.BIN clears its BSS and mutates its globals. Check the immutable
     * bootstrap and the package identity, not a digest of running BOOT.BIN. */
    if (!matches(0x18000000u, 65536, bootstrap_digest))
        maintenance("E141 bootstrap mismatch");
    sd_adopt();
    if (sd_init() || fat_mount())
        maintenance("Card not ready");
#ifdef LIVE_705
    unsigned version = check_base();
    if (version != 141)
        maintenance("E140 DETECTED - PROBE ONLY");
    check_fat_copies();
    load_live();
#ifdef CARD_PROBE
    maintenance("PASS E141 CARD OK");
#endif
#else
    if (fat_find_in(0, "IC-705", 1, &dir, &length) ||
        fat_find_in(dir, "SYSTEM.BIN", 0, &cluster, &length))
        maintenance("Missing SYSTEM.BIN");
    if (length != SYSTEM_BYTES)
        maintenance("Wrong E141 size");
    if (fat_load(cluster, length, (uint8_t *)VECTOR, ROOM))
        maintenance("SYSTEM.BIN read failed");
    if (!matches(VECTOR, length, system_digest))
        maintenance("E141 digest mismatch");
#endif

    /* Return only the SD pins and module clock acquired on the cold path.
     * Leave the POWER indicator high for the original reset routine. */
    sd_stop();
    PMC11 &= ~0x0ff0u;
    PIPC11 &= ~0x0ff0u;
    PFC11 &= ~0x0ff0u;
    PBDC11 &= ~0x0ec0u;
    PM11 |= 8;
    P11 &= ~8u;
    STBCR12 |= 0x0c;
    (void)STBCR12;
    P10 |= PWRDS;
    factory_entry(VECTOR);
}
