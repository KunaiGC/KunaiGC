#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../source/etc/gecko.c"

static unsigned adapters, hosts, offered, polls, canceled;
static int winner;
static bool corrupt;

int usb_isgeckoalive(s32 ch) { return adapters & (1u << ch); }
s32 EXI_Probe(s32 ch) { return !!usb_isgeckoalive(ch); }
void usb_flush(s32 ch) { assert(usb_isgeckoalive(ch)); }
int usb_sendbuffer_safe_ex(s32 ch, const void *buf, int n, int retries)
{
    assert(n == 1 && retries > 0 && *(const u8 *)buf == GC_READY);
    offered |= 1u << ch;
    return 1;
}
int usb_recvbuffer_safe_ex(s32 ch, void *buf, int n, int retries)
{
    assert(offered == adapters && retries > 0);
    if (!(hosts & (1u << ch)))
        return 0;
    u8 *p = buf;
    if (n == 1)
        *p = PC_OK;
    else if (n == 4) {
        u32 size = __builtin_bswap32(512);
        memcpy(buf, &size, 4);
    } else {
        assert(n == 512);
        winner = ch;
        memset(p, 0, n);
        p[2] = p[0x92] = 1;
        p[0x48] = p[0xe0] = corrupt ? 0 : 0x80;
        p[0x4a] = p[0xe2] = 0x31;
    }
    return n;
}
void *allocate_dol(uint64_t size)
{
    assert(size == 512);
    return malloc(size);
}
void refresh_flash(void) {}
void ui_present(void) {}
void ui_controls(const char *accept, const char *cancel, Navigation nav)
{
    assert(!*accept && !*cancel && nav == NAV_MENU);
}
void ui_message(const char *title, const char *message)
{
    (void)title;
    (void)message;
}
void VIDEO_WaitVSync(void) { assert(++polls < 5); }
u16 ui_held(void)
{
    ++canceled;
    return PAD_TRIGGER_Z;
}

int main(void)
{
    u16 keys = PAD_BUTTON_START | PAD_BUTTON_A;
    assert(!gecko_boot(&keys) && !offered);
    adapters = 3;
    hosts = 1;
    void *dol = gecko_boot(&keys);
    assert(dol && winner == 0 && !polls);
    free(dol);
    hosts = 3;
    dol = gecko_boot(&keys);
    assert(dol && winner == 1);
    free(dol);
    corrupt = true;
    assert(!gecko_boot(&keys));
    hosts = 0;
    keys = 0;
    assert(!gecko_boot(&keys) && canceled && (keys & PAD_TRIGGER_Z));
    puts("Gecko priority, idle slot B, invalid upload and menu escape passed");
}
