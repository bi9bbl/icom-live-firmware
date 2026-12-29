#pragma once
#include "sdboot.h"

enum status {
    PROBE_OK, SKIP_SOURCE, UNKNOWN_INTERNAL, SKIP_HELD, CLOCK_FAULT,
    SD_OWNED, NO_CARD, SD_ERROR, FILESYSTEM, MANIFEST, SYSTEM, RESOURCES,
    WEB_ASSET, DEADLINE, PROBE_ERROR
};

int board_begin(uint32_t cause);
void board_end(void);
void sha256(const uint8_t *data, uint32_t length, uint8_t hash[32]);
