// Exercise the actual XFB renderer with a simulated vertical retrace.
#include <assert.h>
#include "../source/ui.c"

#define FRAME_BYTES (640 * 576 * 2)
_Alignas(32) u8 __xfb[FRAME_BYTES], __xfb_back[FRAME_BYTES], console_font_8x16[4096];
static void *front, *pending;
static int swaps;
void VIDEO_SetNextFramebuffer(void *fb)
{
    assert(fb != front);
    pending = fb;
}
void VIDEO_Flush(void) { assert(pending); }
void VIDEO_WaitVSync(void)
{
    if (pending) {
        front = pending;
        pending = NULL;
        ++swaps;
    }
}
void *VIDEO_GetCurrentFramebuffer(void) { return front; }
u32 PAD_ScanPads(void) { return 0; }
u32 PAD_ButtonsDown(int port) { return port == 3 ? 8 : 0; }
u32 PAD_ButtonsHeld(int port) { return port == 2 ? 4 : 0; }

int main(int argc, char **argv)
{
    memset(console_font_8x16, 0xff, sizeof(console_font_8x16));
    if (argc == 2) {
        FILE *font = fopen(argv[1], "rb");
        assert(font && fread(console_font_8x16, 1, 4096, font) == 4096);
        fclose(font);
    }
    for (unsigned h = 480; h <= 576; h += 96) {
        front = __xfb;
        swaps = 0;
        GXRModeObj mode = {640, h};
        memset(__xfb_back, 0, FRAME_BYTES);
        ui_init(&mode);
        ui_home(0, "1.0", 0xef4015, "");
        assert(ui_wait() == 8 && ui_held() == 4);
        assert(front == __xfb_back && swaps == 1);
        ui_present();
        assert(swaps == 1);
        const u32 *pixels = front;
        unsigned top = (h - ROWS * 16) / 2;
        assert(pixels[(top + 64) * 320 + 20] == 0xb097b052);
        assert(pixels[(top + 64) * 320 + 19] == pixels[0]);
        for (unsigned i = h * 640 * 2; i < FRAME_BYTES; ++i)
            assert(__xfb_back[i] == 0);
        if (argc == 2 && h == 480) {
            for (unsigned i = 0; i < h * 320; ++i) {
                u32 word = pixels[i];
                for (int shift = 24; shift >= 0; shift -= 8)
                    putchar((word >> shift) & 255);
            }
        }
        for (unsigned i = 0; i < 80; ++i)
            ui_printf("%0191u\n", i);
        assert(!memcmp(lines[0], "  KunaiGC", 9));
        ui_present();
        assert(front == __xfb && swaps == 2);
        ui_progress("Downloading", 100, "B  Cancel");
        assert(front == __xfb_back && swaps == 3);
    }
    if (argc == 1)
        puts("480/576-line rendering, buffer swaps and controller tests passed");
}
