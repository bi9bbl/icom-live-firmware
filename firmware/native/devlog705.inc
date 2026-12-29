/* Included once at the end of native/storage.c only when LIVE_DEVLOG is set.
 * All state is in the existing service BSS; no settings/cache buffers used. */

struct devlog_record {
    u32 magic, seq, event, a, b, c, notice, reserved;
};
_Static_assert(sizeof(struct devlog_record) == DEVLOG_RECORD, "devlog record size");
_Static_assert(DEVLOG_ENTRIES * DEVLOG_RECORD == DEVLOG_BYTES, "devlog ring size");
static struct devlog_record devlog_ring[DEVLOG_ENTRIES];
static u32 devlog_notices, devlog_started, devlog_disabled;
static u32 devlog_lost;
static const char devlog_path[] = "C:\\IC-705\\LIVE.LOG";
char devlog_alert[5 * 16];
static const char hex[] = "0123456789ABCDEF";

__attribute__((target("thumb")))
static void panel_word(unsigned line, const char *label, u32 value)
{
    char *row = devlog_alert + 16 * line;
    copy(row, label, 3);
    for (unsigned i = 0; i < 8; i++)
        row[10-i] = hex[(value >> (i*4)) & 15];
}

/* The last three slots are reserved for GAP, SHUTDOWN and the terminator. */
__attribute__((target("thumb"), noinline))
static void devlog_append(u32 event, u32 a, u32 b, u32 c)
{
    struct devlog_record *r = &devlog_ring[devlog_head++];
    *r = (struct devlog_record){DEVLOG_MAGIC, devlog_written + devlog_head,
        event, a, b, c, devlog_notices, 0};
}

/* Internal logging helpers use Thumb-2 to stay in the original reservation.
 * The fixed application hooks and externally replayed event entry stay A32. */
__attribute__((target("thumb")))
static void devlog_push(u32 event, u32 a, u32 b, u32 c)
{
    /* Keep the ring stable while its snapshot is being written to the card. */
    if (devlog_flushing || devlog_disabled) return;
    /* Run-length encode only consecutive identical CMD13 responses within
     * one transfer. The first and last poll are both reconstructible. */
    if (event == DEVLOG_EV_R1 && devlog_head && b > 1) {
        struct devlog_record *last = &devlog_ring[devlog_head-1];
        if (last->event == event && last->c == c && last->b + 1 == b &&
            (last->a & 255) == a && last->notice == devlog_notices) {
            last->a += 256;
            last->b = b;
            return;
        }
    }
    if (devlog_head >= DEVLOG_ENTRIES-3) {
        ++devlog_lost;
        return;
    }
    devlog_append(event, a, b, c);
}

__attribute__((target("thumb")))
static void devlog_boot_entry(void)
{
    devlog_started = 1;
    devlog_push(DEVLOG_EV_BOOT, early, boot_pending,
                (WORD(MOUNT) == 1) | ((media_lost & 1u) << 8) |
                ((checked & 1u) << 16) | ((ready & 1u) << 24));
}

__attribute__((target("thumb"), noinline))
static void devlog_event_impl(uint32_t event, uint32_t a, uint32_t b, uint32_t c)
{
    /* A full or unusable log must not disable the panel diagnostic. */
    if (devlog_flushing) return;
    if (!devlog_started) devlog_boot_entry();
    if (event == (DEVLOG_EV_WRITE_WAIT | DEVLOG_LEVEL_ERROR) && devlog_phase)
        devlog_detail = c;
    if ((event & DEVLOG_ID_MASK) == DEVLOG_EV_RESULT && c &&
        (devlog_phase == 'R' || devlog_phase == 'Q')) {
        devlog_read_op = a;
        devlog_detail = c;
    }
    if ((event & DEVLOG_ID_MASK) == DEVLOG_EV_R1) {
        devlog_r1 = c;
        devlog_polls_seen++;
    }
    if ((event & DEVLOG_ID_MASK) == DEVLOG_EV_SYNC && devlog_phase) {
        devlog_rc = b;
        devlog_unlock = c;
        if (!devlog_detail) devlog_detail = b ? b : c;
    }
    /* Keep the event payload intact before formatting the panel fields. */
    devlog_push(event, a, b, c);
    /* A failed initial catalog read never reaches publish(). Render the
     * latched failure from RAM even when the log file is inaccessible. */
    unsigned id = event & DEVLOG_ID_MASK;
    if ((id == DEVLOG_EV_PUBLISH_FAIL || id == DEVLOG_EV_FAIL) && !devlog_alert[0]) {
        if (id == DEVLOG_EV_FAIL) {
            devlog_phase = 'I';
            devlog_detail = a;
            a = 0xff;
            c = 0;
        }
        u32 detail = c == 3 ? b : devlog_detail;
        u32 mount = WORD(MOUNT), lost = media_lost;
        if (c != 3 && !(detail & 0xffff)) {
            if (lost) detail = 0xe003;
            else if (mount != 1) detail = 0xe004;
            else if (detail) detail = 0xe005;
        }
        copy(devlog_alert + 16, "60D M0 L0 P00", 13);
        devlog_alert[21] = hex[mount & 15];
        devlog_alert[24] = hex[lost & 15];
        devlog_alert[27] = hex[(devlog_polls_seen >> 4) & 15];
        devlog_alert[28] = hex[devlog_polls_seen & 15];
        if (clock_timeout >> 16 == 0xdb1c) panel_word(2, "ER ", clock_origin);
        else panel_word(2, "SY ", devlog_rc);
        if (devlog_phase == 'R' || devlog_phase == 'Q') {
            const char *op = devlog_read_op == 15 ? "OP " : devlog_read_op == 16 ? "CL " :
                             devlog_read_op == 17 ? "RD " : "SZ ";
            panel_word(3, op, devlog_read_op ? devlog_detail : count);
        } else if ((devlog_phase == 'S' || devlog_phase == 'Z') &&
                   devlog_rc == FAT_IO && !devlog_unlock)
            panel_word(3, "IO ", WORD(SD_CONTEXT + 0x34));
        else panel_word(3, "UL ", devlog_unlock);
        if (clock_timeout) panel_word(4, "CK ", clock_timeout);
        else panel_word(4, "R1 ", devlog_r1);
        if (pio_fault) {
            panel_word(2, "PI ", pio_fault);
            panel_word(3, "SD ", pio_info);
            panel_word(4, "BA ", pio_sector);
        }
        /* No driver, file or UI calls from the error path. Publish the
         * first character last so the resolver never sees a partial code. */
        copy(devlog_alert + 1, "D ERR ", 6);
        devlog_alert[7] = devlog_phase;
        devlog_alert[8] = hex[(a >> 4) & 15];
        devlog_alert[9] = hex[a & 15];
        devlog_alert[10] = ' ';
        for (unsigned i = 0; i < 4; ++i)
            devlog_alert[14-i] = hex[(detail >> (i*4)) & 15];
        __atomic_store_n(devlog_alert, 'S', __ATOMIC_RELEASE);
        devlog_push(DEVLOG_EV_PANEL | DEVLOG_LEVEL_ERROR, devlog_phase, a, detail);
    }
}

void devlog_event(uint32_t event, uint32_t a, uint32_t b, uint32_t c)
{
    devlog_event_impl(event, a, b, c);
}

void devlog_notice(void)
{
    if (!devlog_started) devlog_boot_entry();
    devlog_notices++;
}

uint32_t devlog_notice_count(void)
{
    return devlog_notices;
}

/* Sequential checkpoints, with a zero terminator to delimit the current
 * session. Never create or extend a file, including a legacy 768-byte log.
 * No retry after a logging failure and no recursive recording of log I/O. */
__attribute__((target("thumb"))) int devlog_flush(void)
{
    /* Every non-final write leaves at least one complete RAM batch on disk
     * for shutdown. A full log never wraps into the boot evidence. */
    if ((!closing && (!devlog_head || devlog_written > DEVLOG_CAPACITY-2*DEVLOG_ENTRIES))
        || devlog_flushing || devlog_disabled || !CARD_READY()) return -1;
    devlog_flushing = 1;
    if (devlog_lost) {
        devlog_append(DEVLOG_EV_GAP | DEVLOG_LEVEL_ERROR, devlog_lost, 0, 0);
        devlog_lost = 0;
    }
    if (closing) devlog_append(DEVLOG_EV_SHUTDOWN, 2, error, commits);
    for (u32 i = 0; i < devlog_head; i++)
        devlog_ring[i].reserved = crc(&devlog_ring[i], DEVLOG_RECORD-4);
    zero(&devlog_ring[devlog_head], DEVLOG_RECORD);
    u32 lfd = 0, lcount = 0, offset = devlog_written*DEVLOG_RECORD;
    u32 length = (devlog_head+1)*DEVLOG_RECORD;
    int status = wait_for(FILE_OP(OPEN)((u32)devlog_path, 0x8001, (u32)&lfd, (u32)info), 15);
    if (!status) {
        if (!CARD_READY() || wait_for(FILE_OP(OPEN+0x160)(lfd, 0, 2, (u32)&lcount), 19) ||
            lcount != DEVLOG_CAPACITY*DEVLOG_RECORD || offset+length > lcount ||
            !CARD_READY() || wait_for(FILE_OP(OPEN+0x160)(lfd, offset, 0, (u32)&lcount), 19) ||
            lcount != offset) status = -1;
        for (u32 pos = 0; !status && pos < length; pos += PAGE_SIZE) {
            u32 n = length-pos > PAGE_SIZE ? PAGE_SIZE : length-pos;
            if (!CARD_READY() || wait_for(FILE_OP(OPEN+0x108)(lfd,
                (u32)devlog_ring+pos, n, (u32)&lcount), 18) || lcount != n) status = -1;
        }
        /* Separate checkpoint data from the directory update on CLOSE. */
        if (!status && !aborted && !closing &&
            (!CARD_READY() || FINAL_SYNC() || !CARD_READY())) status = -1;
        if (!status) fixed_close = DEVLOG_CAPACITY*DEVLOG_RECORD;
        if (wait_for(FILE_OP(OPEN+0x58)(lfd, 0, 0, 0), 16)) status = -1;
        fixed_close = 0;
        /* CLOSE alone can leave the entire checkpoint in the FAT cache.
         * Drain only between successful transactions. Once a storage fault
         * is latched do not retry unrelated dirty buffers for the log. */
        if (!status && !aborted && !closing &&
            (!CARD_READY() || FINAL_SYNC() || !CARD_READY())) status = -1;
    }
    devlog_written += devlog_head;
    devlog_head = 0;
    devlog_disabled = status || closing;
    devlog_flushing = 0;
    return status;
}
