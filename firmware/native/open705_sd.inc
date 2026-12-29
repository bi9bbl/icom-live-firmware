/* Open705 src/drivers/sd.c, a5ad4fc1, adapted for the E141 block worker.
 * Copyright (c) 2026 The Open705 authors. MIT, see Open705-LICENSE.
 * Keep E141 identification, bus width and filesystem. Only the selected
 * card's read/write path owns SD_BUF0. No second FAT cache or heap buffer.
 */
#define SDHI0           0xe804e000u
#define SD_CMD          HALF(SDHI0)
#define SD_ARG0         HALF(SDHI0+4)
#define SD_ARG1         HALF(SDHI0+6)
#define SD_STOP         HALF(SDHI0+8)
#define SD_SECCNT       HALF(SDHI0+10)
#define SD_INFO1        HALF(SDHI0+0x1c)
#define SD_INFO2        HALF(SDHI0+0x1e)
#define SD_INFO1_MASK   HALF(SDHI0+0x20)
#define SD_INFO2_MASK   HALF(SDHI0+0x22)
#define SD_CLK_CTRL     HALF(SDHI0+0x24)
#define SD_SIZE         HALF(SDHI0+0x26)
#define SD_BUF0         WORD(SDHI0+0x30)
#define CC_EXT_MODE     HALF(SDHI0+0xd8)
/* RZ/A1H manual 50.2.19. Bits 12 and 4 read high with DMA disabled. */
#define DMASDRW         (1u << 1)
#define INFO1_RESP_END  1u
#define INFO1_ACCESS_END 4u
#define INFO1_CARD_IN   32u
#define INFO2_ERRORS    0x807fu
#define INFO2_BRE       0x100u
#define INFO2_BWE       0x200u
#define INFO2_SCLKDIVEN 0x2000u
#define INFO2_CBSY      0x4000u
#define STOP_STP        1u
#define STOP_SEC        0x100u
#define CLK_EN          0x100u
#define CLK_DIV4        1u

/* Never retry a failed transaction through DMA. The port remains owned by
 * the native queue, including its final unmount writes. */
volatile u32 pio_session;
static volatile u32 pio_locked;
static u32 pio_rca, pio_budget;
#ifdef LIVE_DEVLOG
static u32 pio_fault, pio_info, pio_sector;
#endif

#pragma GCC push_options
#pragma GCC target("thumb")
static int pio_valid(void)
{
    return !media_lost && !HALF(SD_CONTEXT+0x38) && (SD_INFO1 & INFO1_CARD_IN)
        && HALF(SD_CONTEXT+0x8a) == pio_rca && !(CC_EXT_MODE & DMASDRW);
}

/* Fast FIFO handshakes spin briefly. Bound the total number of RTX sleeps
 * across every block, command and status poll, even on a stalled medium.
 * Never mask IRQs, service the watchdog or depend on a loader timer. */
static int pio_pause(void)
{
    if (!pio_valid()) return -1;
    if (pio_budget) --pio_budget;
    else {
        if (!first_writing || !first_grace) return -1;
        if (first_grace == 50) DEVLOG(DEVLOG_EV_GRACE, SD_CMD, 101, WORD(SD_CONTEXT+0x58));
        --first_grace;
    }
    return SD58_DELAY(1) >= 0x80 || !pio_valid() ? -1 : 0;
}

static int pio_wait(u32 bit)
{
    do {
        for (unsigned i = 0; i < 512; i++) {
            u32 e = SD_INFO2;
            if (e & INFO2_ERRORS) return -1;
            if (!bit) {
                if (!(e & INFO2_CBSY)) return 0;
            } else if (bit >= 256 ? e & bit : SD_INFO1 & bit) {
                if (bit >= 256) SD_INFO2 = (uint16_t)~bit;
                else SD_INFO1 = (uint16_t)~bit;
                return 0;
            }
        }
    } while (!pio_pause());
    return -1;
}

static int pio_command(u32 cmd, u32 arg)
{
    if (!pio_valid() || pio_wait(0)) return -1;
    SD_INFO1 = (uint16_t)~(INFO1_RESP_END | INFO1_ACCESS_END);
    SD_INFO2 = (uint16_t)~(INFO2_ERRORS | INFO2_BRE | INFO2_BWE);
    SD_ARG0 = (uint16_t)arg;
    SD_ARG1 = (uint16_t)(arg >> 16);
    SD_CMD = cmd;
    if (pio_wait(INFO1_RESP_END)) return -1;
    u32 r1 = HALF(SDHI0+12) | (u32)HALF(SDHI0+14) << 16;
    WORD(SD_CONTEXT+0x58) = r1;
    /* Check errors before READY, including the original data command. */
    if (r1 & 0xfdffe008u) return -2;
    return cmd == 13 ? pio_wait(0) : 0;
}

static int pio_ready(u32 cmd)
{
    (void)cmd;
    ++write_checks;
    for (unsigned i = 1; ; ++i) {
        int rc = pio_command(13, pio_rca << 16);
        u32 s = WORD(SD_CONTEXT+0x58);
        DEVLOG(DEVLOG_EV_R1, cmd, i, s);
        if (rc) return -1;
        if ((s & 0x1f00) == 0x900) {
#ifdef LIVE_DEVLOG
            u32 bit = cmd == 24 ? 1 : 2;
            if (i > 1 && !(devlog_slow_seen & bit)) {
                devlog_slow_seen |= bit;
                DEVLOG(DEVLOG_EV_WRITE_WAIT, cmd, i, s);
            }
#endif
            return 0;
        }
        if ((s & 0x1f00) != 0x800 && (s & 0x1e00) != 0xe00) return -1;
        if (i > 1 && pio_pause()) return -1;
    }
}

/* SD_STOP.SEC and SD_SECCNT request auto CMD12 for multi-block I/O.
 * Each burst consumes the caller's buffer directly, one FIFO at a time. */
int pio_transfer(u32 ctx, u32 *p, u32 sector, u32 count)
{
    u32 psr;
    __asm__ volatile("mrs %0, cpsr" : "=r"(psr));
    int wr = count >> 31;
    count &= 0x7fffffffu;
    if (ctx != SD_CONTEXT || WORD(0x20381f3c) != ctx || WORD(ctx) != SDHI0 ||
        (psr & 0xdf) != 0x1f || __atomic_exchange_n(&pio_locked, 1, __ATOMIC_ACQUIRE))
        return -1;
    u32 sectors = WORD(ctx+4), stage = 1;
    u32 cmd = (wr ? 24 : 17) + (count > 1);
    int rc = -1, rejected = 0, recoverable = 0;
    if (pio_session == 2 || !count || sector >= sectors || count > sectors-sector ||
        (u32)p < 0x20000000 || (u32)p >= 0x20a00000 || ((u32)p & 3) ||
        count > (0x20a00000-(u32)p)/512 || BYTE(ctx+0x11) != 1 ||
        BYTE(ctx+0x3a) != 1 || (wr && BYTE(ctx+0x1e))) goto done;
    if (!pio_session) pio_rca = HALF(ctx+0x8a);
    if (!pio_rca || !pio_valid() || (SD_INFO2 & (INFO2_CBSY | INFO2_ERRORS))) goto done;
    u32 m1 = SD_INFO1_MASK, m2 = SD_INFO2_MASK, clk = SD_CLK_CTRL;
    if (SD_SIZE != 512 && !(SD_INFO2 & INFO2_SCLKDIVEN)) goto done;
    if (clk & CLK_EN) {
        if (!pio_session || clk != (CLK_EN | CLK_DIV4)) goto done;
    } else {
        if (!(SD_INFO2 & INFO2_SCLKDIVEN)) goto done;
        SD_CLK_CTRL = CLK_DIV4;
        SD_CLK_CTRL = CLK_EN | CLK_DIV4;
    }
    pio_session = 1;
    SD_INFO1_MASK = 0x031d;
    SD_INFO2_MASK = 0x8b7f;
    if (SD_SIZE != 512) SD_SIZE = 512;
    pio_budget = 100;
    while (count) {
        u32 n = count > 32 ? 32 : count;
        cmd = (wr ? 24 : 17) + (n > 1);
        SD_STOP = n == 1 ? 0 : STOP_SEC;
        if (n > 1) SD_SECCNT = n;
        stage = 2;
        int result = pio_command(cmd, sector);
        if (result) {
            rejected = result == -2;
            goto stop;
        }
        stage = 3;
        for (u32 b = 0; b < n; b++) {
            if (!pio_valid() || pio_wait(wr ? INFO2_BWE : INFO2_BRE)) goto stop;
            if (wr)
                for (int i = 0; i < 128; i++) SD_BUF0 = *p++;
            else
                for (int i = 0; i < 128; i++) *p++ = SD_BUF0;
        }
        stage = 4;
        if (pio_wait(INFO1_ACCESS_END) || pio_wait(0)) goto stop;
        stage = 5;
        if ((wr && pio_ready(cmd)) || !pio_valid()) goto stop;
        sector += n;
        count -= n;
    }
    rc = 0;
stop:
    if (rc) {
#ifdef LIVE_DEVLOG
        pio_info = ((u32)SD_INFO1 << 16) | SD_INFO2;
#endif
        SD_STOP = STOP_STP;
        SD_STOP = 0;
        SD_INFO1 = (uint16_t)~5u;
        SD_INFO2 = (uint16_t)~(INFO2_ERRORS | INFO2_BRE | INFO2_BWE);
        /* Return the failure even if the controller recovers. A read
         * fault can coincide with response end. An explicit rejection
         * before the first FIFO write permits later native teardown.
         * Never revive an uncertain write or a failed status check. */
        if (((!wr && (stage == 2 || stage == 3)) || (wr && rejected))
            && pio_valid() && !(SD_INFO2 & INFO2_CBSY) &&
            !pio_command(13, pio_rca << 16) &&
            (WORD(ctx+0x58) & 0x1f00) == 0x900) recoverable = 1;
    }
    /* Leave a running 16 MHz clock untouched if the divider is locked.
     * Never delay a completed write waiting for SCLKDIVEN alone. */
    if ((SD_INFO2 & (INFO2_CBSY | INFO2_SCLKDIVEN)) == INFO2_SCLKDIVEN)
        SD_CLK_CTRL = clk & ~CLK_EN;
    SD_INFO2_MASK = m2;
    SD_INFO1_MASK = m1;
done:
    if (rc) {
#ifdef LIVE_DEVLOG
        if (!pio_fault) {
            pio_fault = (stage << 24) | (cmd << 16) |
                        (stage == 1 ? CC_EXT_MODE : pio_budget);
            pio_sector = sector;
            if (stage == 1) pio_info = ((u32)SD_INFO1 << 16) | SD_INFO2;
        }
#else
        (void)stage;
#endif
        if (!recoverable) pio_session = 2;
    } else {
#ifdef LIVE_DEVLOG
        pio_fault = 0;
#endif
    }
    WORD(ctx+0x34) = (u32)rc;
    __atomic_store_n(&pio_locked, 0, __ATOMIC_RELEASE);
    return rc;
}
#pragma GCC pop_options
