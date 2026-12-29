/* Development event log for the IC-705 E1.41 Live build.
 *
 * This header is harmless in normal builds: all call sites compile to
 * ((void)0). Only a build with -DLIVE_DEVLOG links native/devlog705.inc,
 * which stages trace entries in RAM and writes them to IC-705/LIVE.LOG.
 * No settings contents, serial numbers, channel names or calibration data
 * are logged; events carry service state, offsets, lengths and error codes.
 */
#ifndef DEVLOG705_H
#define DEVLOG705_H

#include <stdint.h>

/* Record: 8 little-endian u32 fields = 32 bytes.
 * magic=0x4556494c ("LIVE" on disk), seq, event|level, a, b, c,
 * notice (panel-update counter), CRC32 of the preceding 28 bytes on disk. */
#define DEVLOG_MAGIC 0x4556494cu
#define DEVLOG_ENTRIES 256u
#define DEVLOG_RECORD 32u
#define DEVLOG_BYTES (DEVLOG_ENTRIES * DEVLOG_RECORD)
#define DEVLOG_CAPACITY 65536u
#define DEVLOG_LEVEL_INFO 0x0000u
#define DEVLOG_LEVEL_WARN 0x0100u
#define DEVLOG_LEVEL_ERROR 0x0200u
#define DEVLOG_LEVEL_MASK 0xff00u
#define DEVLOG_ID_MASK 0x00ffu

enum {
    DEVLOG_EV_BOOT = 1,
    DEVLOG_EV_STATE = 2,
    DEVLOG_EV_LOAD_INDEX = 3,
    DEVLOG_EV_ACTIVATE = 4,
    DEVLOG_EV_SAVE_START = 5,
    DEVLOG_EV_END = 6,
    DEVLOG_EV_MIRROR_DEFER = 7,
    DEVLOG_EV_MIRROR = 8,
    DEVLOG_EV_FAIL = 9,
    DEVLOG_EV_WRITE_WAIT = 10,
    DEVLOG_EV_SHUTDOWN = 11,
    DEVLOG_EV_PUBLISH_FAIL = 12,
    DEVLOG_EV_TIMEOUT = 13,
    DEVLOG_EV_RECOVER = 14,
    DEVLOG_EV_MOUNT = 15,
    DEVLOG_EV_ROLLBACK = 16,
    DEVLOG_EV_GRACE = 17,
    DEVLOG_EV_PANEL = 18,
    DEVLOG_EV_FILE = 19,
    DEVLOG_EV_RESULT = 20,
    DEVLOG_EV_SYNC = 21,
    DEVLOG_EV_R1 = 22,
    DEVLOG_EV_ACCEPT = 23,
    DEVLOG_EV_GAP = 24,
};

#ifdef LIVE_DEVLOG
/* Shared with sd58_ready.inc (included in the same translation unit). */
static uint32_t devlog_slow_seen, devlog_head, devlog_written, devlog_flushing;
static volatile uint32_t devlog_phase, devlog_detail;
static uint32_t devlog_rc, devlog_unlock, devlog_r1, devlog_polls_seen;
static uint32_t devlog_read_op;
#define DEVLOG_PHASE(p) (devlog_phase = (p))

void devlog_event(uint32_t event, uint32_t a, uint32_t b, uint32_t c);
void devlog_notice(void);
uint32_t devlog_notice_count(void);
int devlog_flush(void);
#define DEVLOG(event, a, b, c) devlog_event((uint32_t)(event), (uint32_t)(a), (uint32_t)(b), (uint32_t)(c))
#define DEVLOG_NOTICE() devlog_notice()
#define DEVLOG_FLUSH() devlog_flush()
#define DEVLOG_NOTICE_COUNT() devlog_notice_count()
#else
#define DEVLOG_PHASE(p) ((void)0)
#define DEVLOG(event, a, b, c) ((void)0)
#define DEVLOG_NOTICE() ((void)0)
#define DEVLOG_FLUSH() ((void)0)
#define DEVLOG_NOTICE_COUNT() (0u)
#endif

#endif
