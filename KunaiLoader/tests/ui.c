// Exercise the actual XFB renderer with a simulated vertical retrace.
#include <assert.h>
#include "../source/ui.c"

#define FRAME_BYTES (640 * 576 * 2)
_Alignas(32) u8 __xfb[FRAME_BYTES], __xfb_back[FRAME_BYTES];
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

static void dump(const char *file)
{
    FILE *f = fopen(file, "wb");
    assert(f && fwrite(front, 1, 480 * STRIDE, f) == 480 * STRIDE);
    fclose(f);
}

int main(int argc, char **argv)
{
    bool capture = argc == 2 && !strcmp(argv[1], "--capture");
    assert(ui_move(0, 69, PAD_BUTTON_UP) == 68);
    assert(ui_move(68, 69, PAD_BUTTON_DOWN) == 0);
    assert(ui_move(65, 69, PAD_BUTTON_RIGHT) == 68);
    assert(ui_move(8, 9, PAD_BUTTON_LEFT) == 3);
    for (unsigned h = 480; h <= 576; h += 96) {
        GXRModeObj mode = {640, h};
        swaps = 0;
        front = __xfb;
        memset(__xfb_back, 0, FRAME_BYTES);
        ui_init(&mode);
        ui_status("MMCE A", true);
        ui_flash(10240, 16128);
        ui_home(0, "Swiss", "MMCE A");
        assert(width(SMALL, capacity) <= METER_WIDTH - 92);
        assert(frame[68 * STRIDE + 2 * (METER_X + 6)] == palette.accent.y);
        assert(frame[68 * STRIDE + 2 * (METER_X + 150)] != palette.accent.y);
        assert(ready && ui_wait() == 8 && ui_held() == 4);
        // Only the requested D-pad arms should carry bright arrowheads.
        for (Icon icon = DP_LEFT; icon <= DP_VERTICAL; ++icon) {
            const u8(*sprite)[32][4] = art.buttons[icon - BTN_A];
            assert((sprite[15][6][0] > 200) == (icon == DP_LEFT || icon == DP_HORIZONTAL));
            assert((sprite[15][25][0] > 200) == (icon == DP_RIGHT || icon == DP_HORIZONTAL));
            assert((sprite[6][16][0] > 200) == (icon == DP_UP || icon == DP_VERTICAL));
            assert((sprite[25][16][0] > 200) == (icon == DP_DOWN || icon == DP_VERTICAL));
        }
        assert(front == __xfb_back && swaps == 1);
        ui_present();
        assert(swaps == 1);
        unsigned y = 166 * h / 480;
        assert(__xfb_back[y * STRIDE + 2 * 48] == palette.accent.y);
        assert(__xfb_back[y * STRIDE + 2 * 38] != palette.accent.y);
        for (unsigned i = h * STRIDE; i < FRAME_BYTES; i++)
            assert(!__xfb_back[i]);
        if (capture && h == 480)
            dump("build/gui-home.yuv");
        ui_flash(0, 1792);
        ui_home(3, "Swiss", "MMCE A");
        assert(used_pixels == METER_WIDTH &&
               frame[68 * STRIDE + 2 * (METER_X + 150)] == palette.warning.y);
        ui_flash(1792, 1792);
        assert(used_pixels == 0);
        ui_flash(0, 0);
        assert(used_pixels < 0 && !strcmp(capacity, "Unavailable"));
        ui_flash(1024, 1792);
        ui_page("Dolphin Depot", "21 / 69");
        const char *names[] = {"Cubiboot New UI", "Dolphin Depot", "Dolphin Hifi", "Enhanced mGBA",
                               "Eye Dropped"};
        const char *sizes[] = {"523 KiB", "785 KiB", "619 KiB", "2174 KiB", "1678 KiB"};
        for (unsigned i = 0; i < 5; i++)
            ui_item(i, i == 0, DOWNLOAD, names[i], sizes[i]);
        ui_hint(0, names[0]);
        ui_hint(1, "Release v1.13.0");
        ui_controls("Download", "Back", NAV_PAGE);
        ui_present();
        assert(front == __xfb && swaps == 2);
        if (capture && h == 480)
            dump("build/gui-depot.yuv");
        ui_progress("Downloading", 100, NULL);
        assert(front == __xfb_back && swaps == 3);
        char path[192];
        memset(path, 'W', sizeof(path) - 1);
        path[191] = 0;
        ui_page(path, path);
        for (unsigned i = 0; i < 9; i++)
            ui_item(i, true, CARD, path, path);
        ui_hint(0, path);
        ui_controls("Install", "Back", NAV_PAGE);
        ui_present();
        ui_message("Install package?", path);
        ui_controls("START   Confirm", "Cancel", NAV_CONFIRM);
        ui_present();
    }
    for (int r = 0; r <= 255; r += 17)
        for (int g = 0; g <= 255; g += 17)
            for (int b = 0; b <= 255; b += 17) {
                ui_set_theme(r << 16 | g << 8 | b);
                assert(palette.accent.y - palette.ink.y >= 110);
                assert(palette.text.y >= 220 && palette.label.y >= 170);
            }
    GXRModeObj preview = {640, 480};
    ui_init(&preview);
    front = __xfb;
    ui_set_theme(0xff8247);
    ui_theme_editor(1, false);
    ui_present();
    if (capture)
        dump("build/gui-theme.yuv");
    ui_home(0, "Swiss", "MMCE A");
    ui_present();
    if (capture)
        dump("build/gui-theme-home.yuv");
    assert(frame[1] != art.background[1]);
    ui_set_theme(-1);
    begin();
    assert(frame[1] == art.background[1] && !memcmp(&palette, &original, sizeof(palette)));
    puts("Theme contrast across 4096 colors and original artwork restoration passed");
    puts("480/576-line rendering, buffer swaps, pagination and controller tests passed");
}
