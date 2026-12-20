#include "ui.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

extern u8 console_font_8x16[], __xfb[], __xfb_back[];
static GXRModeObj *video;
static u8 *back;
enum { COLS = 70, ROWS = 25 };
static char lines[ROWS][COLS];
static unsigned row, col;
static bool dirty;

void ui_init(GXRModeObj *mode)
{
    video = mode;
    back = __xfb_back;
    ui_clear();
}

void ui_clear(void)
{
    memset(lines, ' ', sizeof(lines));
    row = col = 0;
    dirty = true;
}

static void newline(void)
{
    col = 0;
    if (++row == ROWS) {
        // Keep the title and scroll the body within the TV-safe rectangle.
        memmove(lines[1], lines[2], (ROWS - 2) * COLS);
        memset(lines[--row], ' ', COLS);
    }
}

void ui_printf(const char *format, ...)
{
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    for (const unsigned char *p = (unsigned char *)text; *p; ++p) {
        if (*p == '\n') {
            newline();
            continue;
        }
        if (col == COLS)
            newline();
        lines[row][col++] = *p >= 32 && *p < 127 ? *p : '?';
    }
    dirty = true;
}

// One XFB word contains two luma samples with shared Cb and Cr.
static void band(u32 *base, unsigned stride, unsigned width, unsigned height, u32 color)
{
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x)
            base[y * stride + x] = color;
}

static void render(u32 *frame, unsigned width, unsigned height)
{
    unsigned stride = width / 2;
    unsigned top = (height - ROWS * 16) / 2;
    unsigned left = (width - COLS * 8) / 4;
    const u32 dark = 0x1b8a1b7b, teal = 0xb097b052;
    band(frame, stride, stride, height, dark);
    for (unsigned i = 0; i < ROWS; ++i) {
        u32 *line = frame + (top + i * 16) * stride + left;
        bool selected = lines[i][2] == '>' && lines[i][0] == ' ' && lines[i][1] == ' ';
        u32 bg = selected ? teal : dark;
        if (selected)
            band(line, stride, COLS * 4, 16, bg);
        if (!i && lines[1][2] == ' ')
            band(line + 18 * stride, stride, COLS * 4, 2, teal);
        u32 ink = selected ? 0x18 : i ? 0xd8 : 0xeb;
        for (unsigned x = 0; x < COLS; ++x) {
            unsigned ch = lines[i][x];
            if (ch == ' ')
                continue;
            for (unsigned y = 0; y < 16; ++y) {
                unsigned bits = console_font_8x16[ch * 16 + y];
                for (unsigned pair = 0; pair < 4; ++pair, bits <<= 2) {
                    u32 word = bg;
                    if (bits & 0x80)
                        word = (word & 0x00ffffff) | (ink << 24);
                    if (bits & 0x40)
                        word = (word & 0xffff00ff) | (ink << 8);
                    line[y * stride + x * 4 + pair] = word;
                }
            }
        }
    }
}

void ui_present(void)
{
    if (!dirty)
        return;
    render((u32 *)back, video->fbWidth, video->xfbHeight);
    VIDEO_SetNextFramebuffer(back);
    VIDEO_Flush();
    do {
        VIDEO_WaitVSync();
    } while (VIDEO_GetCurrentFramebuffer() != back);
    back = back == __xfb ? __xfb_back : __xfb;
    dirty = false;
}

u16 ui_held(void)
{
    PAD_ScanPads();
    u16 keys = 0;
    for (int i = 0; i < PAD_CHANMAX; ++i)
        keys |= PAD_ButtonsHeld(i);
    return keys;
}

u16 ui_wait(void)
{
    ui_present();
    u16 keys = 0;
    do {
        VIDEO_WaitVSync();
        PAD_ScanPads();
        for (int i = 0; i < PAD_CHANMAX; ++i)
            keys |= PAD_ButtonsDown(i);
    } while (!keys);
    return keys;
}

void ui_progress(const char *label, unsigned percent, const char *hint)
{
    char bar[41];
    memset(bar, '-', 40);
    memset(bar, '=', percent > 100 ? 40 : percent * 40 / 100);
    bar[40] = 0;
    ui_clear();
    ui_printf("  %s\n\n\n  [%s]  %3u%%\n\n  %s", label, bar, percent, hint);
    ui_present();
}

void ui_home(unsigned cursor, const char *version, u32 id, const char *status)
{
    static const char *items[HOME_ITEMS] = {"Download packages",  "Boot hotkeys",
                                            "Deactivate KunaiGC", "Reactivate KunaiGC",
                                            "Enable passthrough", "Disable passthrough"};
    static const char *help[HOME_ITEMS] = {
        "Browse homebrew, install it to a card or launch from RAM.",
        "Choose the app that starts when you hold a button at boot.",
        "Disable KunaiGC on the EXI bus.",
        "Enable KunaiGC on the EXI bus.",
        "Reserve EXI channel 0 for direct flash access.",
        "Release EXI channel 0 for other devices."};
    ui_clear();
    ui_printf("  KunaiGC  v%-33s       Flash  %06X\n\n", version, id);
    for (unsigned i = 0; i < HOME_ITEMS; ++i) {
        if (i == 0 || i == 2)
            ui_printf("  %s\n\n", i ? "HARDWARE" : "HOMEBREW");
        ui_printf("  %c %s\n\n", i == cursor ? '>' : ' ', items[i]);
    }
    ui_printf("  %s\n  %s\n\n  Up/Down  Select       A  Open       B  Boot", help[cursor], status);
}
