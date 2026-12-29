/* E141 starts before the media task can mount the card. Only defer the
 * power-on operations at 0x2007bfc0 and 0x2007b1b4. All user writes retain normal errors. */
#include <stdint.h>

#define FLAGS ((volatile uint16_t *)0x20380732)
#define MOUNT (*(volatile uint32_t *)0x204e7e8c)

extern int save(uint32_t, const uint8_t *, uint32_t);
extern void notice(void);
extern volatile uint32_t error;
extern uint32_t rebuild_index;
volatile uint32_t boot_pending;
static uint16_t initial;

void defer_power(void)
{
    if (!boot_pending) initial = FLAGS[0];
    boot_pending = 1;
}

/* Let the storage service restore the card mirrors first. The factory
 * power-on path only sets bit 7 and clears bit 4. Retain all other bits
 * from the card, plus any edits since the startup request. */
void mounted_notice(void)
{
    uint16_t requested = FLAGS[0];
    notice();
    if (!boot_pending || MOUNT != 1 || error) return;
    if (rebuild_index) {
        rebuild_index = 0;
        ((void (*)(void))0x2009b290)();
        if (error) return;
    }
    uint16_t previous = FLAGS[1];
    uint16_t mask = (requested ^ initial) | 0x90;
    uint16_t value = (previous & ~mask) | (requested & mask);
    uint16_t current = FLAGS[0];
    if (previous != value && save(0x3fb40, (const uint8_t *)&value, 2)) return;
    if (FLAGS[0] == current) FLAGS[0] = value;
    FLAGS[1] = value;
    boot_pending = 0;
}
