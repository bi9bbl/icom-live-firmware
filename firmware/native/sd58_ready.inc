/* Only the two E141 completion checks after CMD24 and CMD25 call this
 * function. Retain the driver's SDHI ownership, RCA, IRQs and error path.
 * A completed DMA transfer does not imply a ready card. */
#define SD58_COMMAND ((int (*)(u32,u32,u32,u32,u32))0x202cac48)
#define SD58_ABSENT ((int (*)(u32))0x202ca4d8)
#ifdef LIVE_DEVLOG
static volatile u32 clock_timeout, clock_origin;
#endif

/* Spend the same first-use allowance as CMD13. Never issue a command
 * here, change the clock, or accept a previous R1 as evidence of readiness.
 * The stock driver still owns the port throughout this wait. */
__attribute__((target("thumb")))
int sd17_clock_poll(u32 ctx, u32 caller)
{
    u32 psr;
    __asm__ volatile("mrs %0, cpsr" : "=r"(psr));
    if ((psr & 0xdf) != 0x1f || ctx != SD_CONTEXT ||
        !first_writing || !reserved) return 0;
    u32 rca = HALF(ctx+0x8a);
    for (;;) {
        if (closing || aborted) break;
        if (!rca || !CARD_READY() ||
            WORD(0x20381f3c) != ctx || WORD(ctx) != 0xe804e000u ||
            HALF(ctx+0x38) || HALF(ctx+0x8a) != rca || SD58_ABSENT(ctx)) {
            /* Keep a later cleanup visit from adopting a replacement RCA. */
            media_lost = 1;
            break;
        }
        if (HALF(0xe804e01e) & 0x2000) return 1;
        if (!first_grace) break;
        --first_grace;
        if (SD58_DELAY(1) >= 0x80) {
            first_grace = 0;
            break;
        }
    }
#ifdef LIVE_DEVLOG
    if (!clock_timeout) {
        /* Clock disable can overwrite the failing transaction's status. */
        clock_origin = (WORD(ctx+0x34) << 16) | HALF(0xe804e01e);
        clock_timeout = ((caller-4) << 16) | first_grace;
    }
#else
    (void)caller;
#endif
    return 0;
}

/* E141's existing 50-tick POWER hold test is described as ~500 ms, i.e. a
 * ~10 ms RTX tick. SDXC single/multiple-block writes may hold busy up to
 * 500 ms. The old 32-poll bound was only ~320 ms; a 1024-poll bound (derived
 * from a wrong ~1 ms assumption) is ~10 s per write and froze the UI/power
 * path for about a minute. Allow 100 polls (~1 s at 10 ms/tick) before
 * failing; first-start r3 uses this corrected bound. */
#define SD58_RETRIES 101u /* One immediate retry, then at most 100 delayed retries. */

int sd58_write_status(u32 ctx, u32 cmd, u32 type, u32 rca, u32 low)
{
    ++write_checks;
#ifdef LIVE_DEVLOG
    /* The incoming command is always CMD13. Identify the write by the
     * pinned ARM return site, not by the status command itself. */
    u32 caller = (u32)__builtin_return_address(0);
    u32 write_cmd = caller == 0x202cf084u ? 24 : caller == 0x202cf5fcu ? 25 : 0;
#endif
    int rc = SD58_COMMAND(ctx, cmd, type, rca, low);
    if (rc) DEVLOG(DEVLOG_EV_WRITE_WAIT | DEVLOG_LEVEL_ERROR, write_cmd, 1, (u32)rc);
    if (rc || cmd != 13 || type != 1 || low || ctx != 0x203d9f28u ||
        WORD(0x20381f3c) != ctx || WORD(ctx) != 0xe804e000u) return rc;
#ifdef LIVE_DEVLOG
    u32 devlog_polls = 1;
#endif

    for (unsigned retry = 0; ; ++retry) {
        /* Native R1 decode stores the response at +0x58 and the driver
         * result at +0x34. Never retry a command or R1 error. */
        u32 status = WORD(ctx+0x58);
        DEVLOG(DEVLOG_EV_R1, write_cmd, devlog_polls, status);
        if (WORD(ctx+0x34)) {
#ifdef LIVE_DEVLOG
            DEVLOG(DEVLOG_EV_WRITE_WAIT | DEVLOG_LEVEL_ERROR, write_cmd, devlog_polls, WORD(ctx+0x34));
#endif
            return (int)WORD(ctx+0x34);
        }
        if (status & 0xfdffe008u) break;
        if ((status & 0x1f00u) == 0x0900u) {
#ifdef LIVE_DEVLOG
            if (devlog_polls > 1) {
                /* One slow-success record per command per boot; timeout/error
                 * records still log every occurrence. */
                u32 bit = write_cmd == 24 ? 1u : write_cmd == 25 ? 2u : 4u;
                if (!(devlog_slow_seen & bit)) {
                    devlog_slow_seen |= bit;
                    DEVLOG(DEVLOG_EV_WRITE_WAIT, write_cmd, devlog_polls, status);
                }
            }
#endif
            return 0;
        }
        if ((status & 0x1f00u) != 0x0800u && (status & 0x1e00u) != 0x0e00u) break;

        /* Yield only for TRAN without READY_FOR_DATA or PRG. The stock
         * card-detect helper selects the correct CD pin for this port.
         * Leave an interrupted or timed-out transfer to native cleanup. */
        if (retry >= SD58_RETRIES) {
            if (!first_writing || !first_grace) break;
            if (first_grace == 50) DEVLOG(DEVLOG_EV_GRACE, write_cmd, retry, status);
            --first_grace;
        }
        if (media_lost || HALF(ctx+0x38) ||
            SD58_ABSENT(ctx) || (retry && SD58_DELAY(1) >= 0x80) ||
            media_lost || HALF(ctx+0x38) || SD58_ABSENT(ctx) ||
            HALF(ctx+0x8a) != rca) break;
        rc = SD58_COMMAND(ctx, cmd, type, rca, low);
        if (rc) {
#ifdef LIVE_DEVLOG
            DEVLOG(DEVLOG_EV_WRITE_WAIT | DEVLOG_LEVEL_ERROR, write_cmd, devlog_polls, (u32)rc);
#endif
            return rc;
        }
#ifdef LIVE_DEVLOG
        devlog_polls++;
#endif
    }
#ifdef LIVE_DEVLOG
    DEVLOG(DEVLOG_EV_WRITE_WAIT | DEVLOG_LEVEL_ERROR, write_cmd, devlog_polls, WORD(ctx+0x58));
#endif
    WORD(ctx+0x34) = (u32)-1;
    return -1;
}
