/* Read-only subset of Open705's interface for the offline ARM harness. */
#pragma once
#include <stdint.h>

#define REG8(a)  (*(volatile uint8_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define TICKS_PER_MS 1u
uint32_t ticks(void);
int over_budget(void);
enum {
    E_NOCARD = -1, E_TIMEOUT = -2, E_CARD = -3, E_BUSY = -4, E_UNUSABLE = -5,
    E_NOFS = -6, E_FAT12 = -7, E_NOFILE = -8, E_TOOBIG = -9, E_CHAIN = -10, E_EMPTY = -11
};
int sd_init(void);
void sd_stop(void);
int sd_read(uint32_t sector, uint32_t count, void *buffer);
int fat_mount(void);
int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size);
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room);
