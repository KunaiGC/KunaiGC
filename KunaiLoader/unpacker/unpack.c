// Unpack the loader to its load address and return its entry point.
#include "xz/xz_crc32.c"
#include "xz/xz_dec_bcj.c"
#include "xz/xz_dec_lzma2.c"
#include "xz/xz_dec_stream.c"

extern const struct {
    const uint8_t *data;
    uint32_t size;
    uint8_t *loader;
    uint32_t loader_size;
    uint8_t *descriptor;
    uint8_t update[52];
} pack;

bool memeq(const void *a, const void *b, size_t size)
{
    const uint8_t *x = a, *y = b;
    while (size--)
        if (*x++ != *y++)
            return false;
    return true;
}

void memzero(void *buf, size_t size)
{
    uint8_t *p = buf;
    while (size--)
        *p++ = 0;
}

void *memmove(void *to, const void *from, size_t size)
{
    uint8_t *d = to;
    const uint8_t *s = from;
    if (d < s)
        while (size--)
            *d++ = *s++;
    else
        while (size--)
            d[size] = s[size];
    return to;
}

void *memset(void *to, int value, size_t size)
{
    uint8_t *p = to;
    while (size--)
        *p++ = value;
    return to;
}

void *unpack(void)
{
    static struct xz_dec decoder;
    static struct xz_dec_bcj bcj;
    static struct xz_dec_lzma2 lzma2;
    struct xz_buf buf = {.in = pack.data,
                         .in_size = pack.size,
                         .out = pack.loader,
                         .out_size = pack.loader_size};
    decoder.bcj = &bcj;
    decoder.lzma2 = &lzma2;
    xz_crc32_init();
    // The stream has a CRC32. There is nothing to fall back to.
    if (xz_dec_run(&decoder, &buf) != XZ_STREAM_END || buf.out_pos != pack.loader_size)
        for (;;)
            ;
    memmove(pack.descriptor, pack.update, sizeof(pack.update));
    for (uint32_t i = 0; i < pack.loader_size; i += 32)
        __asm__ volatile("dcbst 0,%0" ::"r"(pack.loader + i));
    __asm__ volatile("sync");
    for (uint32_t i = 0; i < pack.loader_size; i += 32)
        __asm__ volatile("icbi 0,%0" ::"r"(pack.loader + i));
    __asm__ volatile("sync; isync");
    return pack.loader;
}
