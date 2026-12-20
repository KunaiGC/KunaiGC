#include "dol.h"

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

bool valid_boot_header(const unsigned char *data, size_t length)
{
    if (length < 256 || length > BOOT_LIMIT)
        return false;
    // Reject archives, truncated sections and entry points outside MEM1 code.
    uint32_t entry = be32(data + 0xe0);
    bool executable = false;
    for (int i = 0; i < 18; ++i) {
        uint32_t offset = be32(data + i * 4);
        uint32_t dest = be32(data + 0x48 + i * 4);
        uint32_t size = be32(data + 0x90 + i * 4);
        if (!size)
            continue;
        if (offset < 256 || offset > length || size > length - offset || dest < 0x80000000 ||
            dest >= 0x81800000 || size > 0x81800000 - dest)
            return false;
        if (i < 7 && entry >= dest && entry - dest < size)
            executable = true;
    }
    uint32_t bss = be32(data + 0xd8), size = be32(data + 0xdc);
    return executable &&
           (!size || (bss >= 0x80000000 && bss < 0x81800000 && size <= 0x81800000 - bss));
}
