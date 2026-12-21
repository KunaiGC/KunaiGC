#include "system_data.h"
#include "dol.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <xxhash.h>
#include <zlib.h>

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = v >> 24;
    p[1] = v >> 16;
    p[2] = v >> 8;
    p[3] = v;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

void sram_checksum(Sram *s)
{
    uint16_t sum = 0, inverse = 0;
    for (int i = 12; i < 20; i += 2) {
        uint16_t v = s->bytes[i] << 8 | s->bytes[i + 1];
        sum += v;
        inverse += (uint16_t)~v;
    }
    put32(s->bytes, (uint32_t)sum << 16 | inverse);
}

bool sram_valid(const Sram *s)
{
    Sram copy = *s;
    sram_checksum(&copy);
    return !memcmp(copy.bytes, s->bytes, 4) && s->bytes[18] <= 5 && (s->bytes[19] & 3) != 3;
}

bool sram_backup_valid(const char *path, const Sram *s)
{
    if (!sram_valid(s))
        return false;
    // The hardware checksum covers only bytes 12..19. For our own backups
    // also verify every byte, including device IDs, against the filename.
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    if (strncasecmp(name, "sram-", 5))
        return true;
    char expected[24];
    snprintf(expected, sizeof(expected), "sram-%08X.bin", (unsigned)crc32(0, s->bytes, SRAM_BYTES));
    return !strcasecmp(name, expected);
}

bool sram_edit(Sram *s, unsigned field, int delta)
{
    uint8_t *p = s->bytes;
    switch (field) {
    case 0:
        p[18] = (p[18] + 6 + delta) % 6;
        break;
    case 1:
        p[19] ^= 4;
        break;
    case 2:
        p[19] ^= 0x80;
        break;
    case 3:
        p[17] ^= 0x40;
        break;
    case 4: {
        int value = (int8_t)p[16] + delta;
        if (value < -32 || value > 32)
            return false;
        p[16] = value;
        break;
    }
    default:
        return false;
    }
    sram_checksum(s);
    return true;
}

// Retail ROM CRCs from Dolphin Boot.cpp. Decrypted BS2 length (including its
// 32-byte header) and XXH3 identifiers from Swiss source/nkit.c.
static const IplRevision revisions[] = {
    {"NTSC 1.0", NTSC_TV, 0x6DAC1F2A, 1435200, 0x527D965731D24BEDULL},
    {"NTSC 1.1", NTSC_TV, 0xD5E6FEEA, 1583088, 0xBC8BFECC5C10F9C8ULL},
    {"NTSC 1.2 (001)", NTSC_TV, 0xD235E3F9, 1586352, 0xF8D5D0BDB63F6AA0ULL},
    {"NTSC 1.2 (101)", NTSC_TV, 0x86573808, 1587504, 0xB2DF84B4FC5D19C9ULL},
    {"PAL 1.0", PAL_TV, 0x4F319F43, 1763048, 0xFE619244E43783CDULL},
    {"MPAL 1.1", MPAL_TV, 0x667D0B64, 1561776, 0x42ABF623D3ECE19DULL},
    {"PAL 1.2", PAL_TV, 0xAD1B7F16, 1766768, 0x730C642334E6899CULL}};

const IplRevision *rom_revision(uint32_t crc)
{
    for (unsigned i = 0; i < sizeof(revisions) / sizeof(*revisions); ++i)
        if (revisions[i].rom_crc == crc)
            return &revisions[i];
    return NULL;
}

enum { HEADER = 0x800, BASE = 0x812fffe0u };
const IplRevision *ipl_revision(const uint8_t *image, size_t size)
{
    if (!image || size != IPL_BYTES)
        return NULL;
    const uint8_t *bs2 = image + HEADER;
    for (unsigned i = 0; i < sizeof(revisions) / sizeof(*revisions); ++i) {
        const IplRevision *r = &revisions[i];
        if (get32(bs2) == BASE + r->bs2_size && XXH3_64bits(bs2, r->bs2_size) == r->bs2_hash)
            return r;
    }
    return NULL;
}

// Bootrom descrambler reversed by segher, ported from Swiss
// (cube/swiss/source/devices/system/deviceHandler-SYS.c).
// Copyright 2008 Segher Boessenkool <segher@kernel.crashing.org>
// The ROM XORs bytes 0x100..0x1AFEFF with a fixed keystream; the copyright
// banner and fonts are stored in the clear. XOR makes this its own inverse.
// data holds the ROM bytes starting at offset.
enum { SCRAMBLE_START = 0x100, SCRAMBLE_END = 0x1aff00 };
void ipl_descramble(uint8_t *data, size_t offset, size_t length)
{
    uint16_t t = 0x2953, u = 0xd9c2, v = 0x3ff1;
    uint8_t x = 1;
    if (offset >= SCRAMBLE_END)
        return;
    size_t end = length > SCRAMBLE_END - offset ? SCRAMBLE_END : offset + length;
    for (size_t pos = SCRAMBLE_START; pos < end; ++pos) {
        uint8_t acc = 0;
        for (int bit = 0; bit < 8; ++bit) {
            unsigned t0 = t & 1, t1 = t >> 1 & 1, u0 = u & 1, u1 = u >> 1 & 1, v0 = v & 1;
            x ^= t1 ^ v0 ^ (u0 | u1) ^ ((t0 ^ u1 ^ v0) & (t0 ^ u0));
            if (t0 == u0) {
                v >>= 1;
                if (v0)
                    v ^= 0xb3d0;
            }
            if (!t0) {
                u >>= 1;
                if (u0)
                    u ^= 0xfb10;
            }
            t >>= 1;
            if (t0)
                t ^= 0xa740;
            acc = acc << 1 | x;
        }
        if (pos >= offset)
            data[pos - offset] ^= acc;
    }
}

// Accept decrypted images and raw ROM dumps such as Swiss ipl.bin. A raw dump
// is descrambled in place. On failure the image is left unchanged.
const IplRevision *ipl_decode(uint8_t *image, size_t size, bool *encrypted)
{
    *encrypted = false;
    const IplRevision *rev = ipl_revision(image, size);
    if (rev || !image || size != IPL_BYTES)
        return rev;
    // Check the BS2 header first to reject unrelated files quickly.
    uint8_t header[4];
    memcpy(header, image + HEADER, sizeof(header));
    ipl_descramble(header, HEADER, sizeof(header));
    bool known = false;
    for (unsigned i = 0; i < sizeof(revisions) / sizeof(*revisions); ++i)
        known |= get32(header) == BASE + revisions[i].bs2_size;
    if (!known)
        return NULL;
    ipl_descramble(image, 0, size);
    if (!(rev = ipl_revision(image, size))) {
        ipl_descramble(image, 0, size);
        return NULL;
    }
    *encrypted = true;
    return rev;
}

// Validate the memory layout without modifying the image being imported.
bool valid_bs2_layout(const uint8_t *image, size_t size, const IplRevision *rev)
{
    if (!image || !rev || size != IPL_BYTES || rev->bs2_size <= 32 ||
        rev->bs2_size > size - HEADER || get32(image + HEADER) != BASE + rev->bs2_size)
        return false;
    uint32_t bss = get32(image + HEADER), length = get32(image + HEADER + 4);
    return length <= 0x81800000u - bss;
}

// USA and Japan share the NTSC boot code. It reads the console's region line
// (VI register 0xCC00206E, bit 1) wherever they differ. Each of these loads
// can become "li rD,value" with 2 for Japan and 0 for USA. A language in SRAM
// other than English would force Western cards, which no NTSC console has, so
// the card code always sees language 0. Offsets are known for NTSC 1.0 only.
static const struct {
    uint32_t address, load;
    bool region;
} region_code[] = {
    {0x81300e6c, 0xa063006e, true},  // Disc region check
    {0x8130b5b0, 0xa003206e, true},  // Menu language and fonts
    {0x813450f4, 0x88030012, false}, // Memory card mount: SRAM language
    {0x8134510c, 0xa003206e, true},  // Memory card mount: expected encoding
    {0x81346588, 0xa2a3206e, true},  // Memory card format: encoding
    {0x813465a0, 0x88030012, false}, // Memory card format: SRAM language
};
enum { REGION_LOADS = sizeof(region_code) / sizeof(*region_code) };

bool ipl_has_region(const uint8_t *image, size_t size, const IplRevision *rev)
{
    if (!valid_bs2_layout(image, size, rev) || rev != &revisions[0])
        return false;
    for (unsigned i = 0; i < REGION_LOADS; ++i)
        if (get32(image + HEADER + region_code[i].address - BASE) != region_code[i].load)
            return false;
    return true;
}

bool set_ipl_region(uint8_t *image, size_t size, const IplRevision *rev, IplRegion region)
{
    if (region == REGION_CONSOLE || !ipl_has_region(image, size, rev))
        return false;
    for (unsigned i = 0; i < REGION_LOADS; ++i)
        put32(image + HEADER + region_code[i].address - BASE,
              0x38000000 | (region_code[i].load & 0x03e00000) |
                  (region_code[i].region && region == REGION_JAPAN ? 2 : 0));
    return true;
}

// Use the existing low-memory DOL relocator. BS2 overwrites KunaiLoader itself.
bool wrap_bs2(uint8_t *image, size_t size, const IplRevision *rev)
{
    if (!valid_bs2_layout(image, size, rev))
        return false;
    uint32_t bss = get32(image + HEADER), length = get32(image + HEADER + 4);
    memset(image, 0, 256);
    put32(image, HEADER);
    put32(image + 0x48, BASE);
    put32(image + 0x90, rev->bs2_size);
    put32(image + 0xd8, bss);
    put32(image + 0xdc, length);
    put32(image + 0xe0, BASE + 32);
    return valid_boot_header(image, size);
}
