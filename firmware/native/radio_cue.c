/* IC-705 E141. Keep the existing 19-byte hidden preview and field ABI. */
#include <stdint.h>
#include "radio.h"

unsigned radio_cue(uint8_t *dst, const uint8_t *state)
{
    const uint8_t *key = *(const uint8_t *const *)(state + 20);
    const uint8_t *bits = (const uint8_t *)KEY_BITMAP;
    uintptr_t offset = (uintptr_t)key - KEY_BASE;
    unsigned many = offset < KEY_RANGE && (bits[offset >> 3] >> (offset & 7) & 1);
    unsigned n = state[16], i = 0;
    if (!key) key = state + 4;
    if (n > 12) return 0;
    dst[i++] = '[';
    if (many) dst[i++] = '<';
    for (unsigned j = 0; j < n; ++j) dst[i++] = key[j];
    if (many) dst[i++] = '>';
    dst[i++] = ']';
    return i;
}
