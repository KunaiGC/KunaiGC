// Exercise the actual XFB renderer with a simulated vertical retrace.
#include <assert.h>
#include <stdlib.h>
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
static unsigned idle_frames;
static u64 now = 1;
static unsigned frame_ms;
u64 gettime(void) { return now; }
u32 diff_msec(u64 start, u64 end) { return end - start; }
u32 PAD_ButtonsDown(int port) { return port == 3 && !idle_frames ? 8 : 0; }
// The connection changes while the user does nothing, then a key arrives.
static bool online;
bool netmon_online(void) { return online; }
NetState netmon_poll(void)
{
    if (idle_frames && !--idle_frames)
        online = !online;
    now += frame_ms;
    return online ? NET_ONLINE : NET_OFFLINE;
}
u32 PAD_ButtonsHeld(int port) { return port == 2 ? 4 : 0; }

static void dump(const char *file)
{
    FILE *f = fopen(file, "wb");
    assert(f && fwrite(front, 1, 480 * STRIDE, f) == 480 * STRIDE);
    fclose(f);
}

// A waiting screen must show a changed connection without any input, and
// exactly as if the whole page had been drawn again.
static void test_live_status(void)
{
    static u8 expected[sizeof(frame)];
    for (int i = 0; i < 2; ++i) {
        bool before = online;
        online = !before;
        ui_home(0, "Swiss", "MMCE A");
        memcpy(expected, frame, sizeof(frame));
        online = before;
        ui_home(0, "Swiss", "MMCE A");
        assert(memcmp(expected, frame, sizeof(frame)));
        ui_present();
        int shown = swaps;
        idle_frames = 3;
        assert(ui_wait() == 8 && swaps == shown + 1 && online != before);
        assert(!memcmp(expected, frame, sizeof(frame)));
    }
}

// The console turns while a page waits. Only its own rectangle may change, and
// both display buffers must end up with the complete page.
static void test_turning_console(void)
{
    static u8 page[sizeof(frame)];
    ui_home(1, "Swiss", "MMCE A");
    memcpy(page, frame, sizeof(frame));
    ui_present();
    int shown = swaps;
    // The last frame toggles the connection. Toggle it once more to restore.
    for (int i = 0; i < 2; ++i) {
        idle_frames = 5;
        frame_ms = 400;
        assert(ui_wait() == 8);
        frame_ms = 0;
    }
    assert(swaps >= shown + 8 && memcmp(page, frame, sizeof(frame)));
    for (int y = 0; y < HEIGHT; ++y)
        for (int x = 0; x < WIDTH; ++x)
            if (y < CUBE_Y || y >= CUBE_Y + CUBE_HEIGHT || x < CUBE_X || x >= CUBE_X + CUBE_WIDTH)
                assert(!memcmp(page + y * STRIDE + 2 * x, frame + y * STRIDE + 2 * x, 2));
    for (int i = 0; i < 2; ++i) {
        for (unsigned y = 0; y < video->xfbHeight; ++y)
            assert(!memcmp((u8 *)front + y * STRIDE,
                           frame + y * HEIGHT / video->xfbHeight * STRIDE, STRIDE));
        now += 100; // One more step for the other buffer
        ui_wait();
    }
    // A full turn returns to the same picture, and a page without the
    // console stands still.
    u32 before = turned;
    memcpy(page, frame, sizeof(frame));
    now += CUBE_TURN_MS;
    draw_console();
    assert(turned == before && !memcmp(page, frame, sizeof(frame)));
    ui_page("Page", "");
    ui_present();
    shown = swaps;
    now += 1000;
    ui_wait();
    assert(swaps == shown);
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
        online = true;
        ui_status("MMCE A");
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
        test_live_status();
        test_turning_console();
        now = 1; // Back to the first view for the captures
        do {
            ui_home(0, "Swiss", "MMCE A");
            ui_present();
        } while (front != __xfb_back);
        swaps = 1;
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
        ui_scrollbar(&(List){20, 20}, 69);
        ui_hint(0, "Release v1.13.0");
        ui_controls("Download", "Back", ui_nav(69));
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
        ui_controls("START  Confirm", "Cancel", NAV_CONFIRM);
        ui_present();
    }
    // Down on the last visible row scrolls by one row, Up on the first one back.
    List list = {0};
    for (unsigned i = 1; i < 9; ++i) {
        ui_scroll(&list, 9, PAD_BUTTON_DOWN);
        assert(list.pos == i && list.top == (i < UI_PAGE ? 0 : i - UI_PAGE + 1));
    }
    for (unsigned i = 8; i--;) {
        ui_scroll(&list, 9, PAD_BUTTON_UP);
        assert(list.pos == i && list.top == (i < 4 ? i : 4));
    }
    ui_scroll(&list, 9, PAD_BUTTON_UP);
    assert(list.pos == 8 && list.top == 4);
    ui_scroll(&list, 9, PAD_BUTTON_DOWN);
    assert(!list.pos && !list.top);
    list = (List){2, 0};
    ui_scroll(&list, 20, PAD_BUTTON_RIGHT);
    assert(list.pos == 7 && list.top == 5);
    ui_scroll(&list, 20, PAD_BUTTON_LEFT);
    assert(list.pos == 2 && !list.top);
    list = (List){19, 15};
    ui_scroll(&list, 3, 0);
    assert(list.pos == 2 && !list.top);
    ui_scroll(&list, 0, PAD_BUTTON_DOWN);
    assert(!list.pos && !list.top);
    assert(ui_nav(0) == NAV_NONE && ui_nav(5) == NAV_MOVE && ui_nav(6) == NAV_PAGE);
    // Lines break between words, and a trailing space never cuts the line.
    char line[64];
    const char *words = "first second third";
    int limit = width(BODY, "first second");
    assert(!strcmp(wrap(BODY, words, limit, line, sizeof(line)), "third"));
    assert(!strcmp(line, "first second") && width(BODY, line) <= limit);
    assert(!*wrap(BODY, "third", limit, line, sizeof(line)) && !strcmp(line, "third"));
    // Hints, button options and the last row do not touch.
    assert(ROW_Y + (UI_PAGE - 1) * ROW_PITCH + ROW_HEIGHT <= HINT_Y - 9);
    assert(HINT_Y + 8 <= OPTION_Y - 14 && OPTION_Y + 14 <= 408);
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
    ui_set_console(0xf0801c);
    ui_theme_editor(STYLE_CUSTOM, 3, false, false);
    ui_present();
    if (capture)
        dump("build/gui-theme.yuv");
    for (ThemeStyle style = STYLE_GAMECUBE; style <= STYLE_AFTERMARKET; ++style)
        for (int i = 0; i < THEME_PRESETS; ++i) {
            int rgb = theme_presets[style - STYLE_GAMECUBE][i].rgb;
            assert(ui_theme_style(rgb, rgb) == style && ui_theme_preset(style, rgb) == i);
            assert(ui_theme_style(rgb, -1) == STYLE_CUSTOM);
        }
    assert(ui_theme_style(0xff8247, 0xff8247) == STYLE_CUSTOM && ui_theme_preset(STYLE_CUSTOM, 0) < 0);
    ui_set_theme(0xf0801c);
    ui_set_console(0xf0801c);
    ui_theme_editor(STYLE_GAMECUBE, 1, true, false);
    ui_present();
    if (capture)
        dump("build/gui-theme-gamecube.yuv");
    ui_set_theme(0x2f7fe0);
    ui_set_console(0x2f7fe0);
    ui_theme_editor(STYLE_AFTERMARKET, 1, true, false);
    ui_present();
    if (capture)
        dump("build/gui-theme-aftermarket.yuv");
    ui_set_theme(-1);
    ui_set_console(-1);
    ui_theme_editor(STYLE_ORIGINAL, 0, true, false);
    ui_present();
    if (capture)
        dump("build/gui-theme-original.yuv");
    // Recoloring the shell keeps the outline, the panel and the background.
    static u8 platinum[sizeof(frame)];
    ui_set_console(0xc4c6ca);
    ui_home(0, "Swiss", "MMCE A");
    memcpy(platinum, frame, sizeof(frame));
    ui_set_console(0xf0801c);
    ui_home(0, "Swiss", "MMCE A");
    unsigned shell_pixels = 0, other = 0;
    for (int y = CUBE_Y; y < CUBE_Y + CUBE_HEIGHT; ++y)
        for (int x = CUBE_X; x < CUBE_X + CUBE_WIDTH; x += 2) {
            const u8 *old = platinum + y * STRIDE + 2 * x, *new = frame + y * STRIDE + 2 * x;
            const u8 *bg = art.background + y * STRIDE + 2 * x;
            if (!memcmp(old, bg, 4))
                assert(!memcmp(new, bg, 4));
            if (memcmp(old, new, 4)) {
                shell_pixels += new[1] < 112 && new[3] > 144 && old[1] > 112;
            } else {
                other += !!memcmp(new, bg, 4);
            }
        }
    assert(shell_pixels > 5000 && other > 2000);
    ui_set_console(-1);
    // Jet Black preset: black console, grey menu derived from it.
    ui_set_theme(0x202022);
    ui_home(0, "Swiss", "MMCE A");
    ui_present();
    if (capture)
        dump("build/gui-home-console.yuv");
    ui_set_theme(-1);
    ui_set_console(-1);
    ui_set_theme(0xff8247);
    ui_set_console(0xf0801c);
    ui_home(0, "Swiss", "MMCE A");
    ui_present();
    if (capture)
        dump("build/gui-theme-home.yuv");
    assert(frame[1] != art.background[1]);
    ui_set_theme(-1);
    begin();
    assert(frame[1] == art.background[1] && !memcmp(&palette, &original, sizeof(palette)));
    puts("Theme contrast across 4096 colors and original artwork restoration passed");
    puts("480/576-line rendering, buffer swaps, scrolling, line breaks and controller tests passed");
}
