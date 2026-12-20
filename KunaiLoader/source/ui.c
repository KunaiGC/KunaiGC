#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <zlib.h>

extern u8 __xfb[], __xfb_back[];
extern const u8 gui_data[], gui_end[];
static GXRModeObj *video;
static u8 *back;
static bool dirty, ready, connected;
static char storage[24];
enum { METER_X = 328, METER_WIDTH = 272 };
static char capacity[48] = "Unavailable";
static int used_pixels = -1;

void ui_flash(unsigned free_kib, unsigned total_kib)
{
    if (!total_kib || free_kib > total_kib) {
        strcpy(capacity, "Unavailable");
        used_pixels = -1;
        return;
    }
    snprintf(capacity, sizeof(capacity), "%u free / %u KiB", free_kib, total_kib);
    // Each YCbCr pair shares chroma. Round the fill to an even pixel count.
    used_pixels =
        (int)(((total_kib - free_kib) * (METER_WIDTH / 2) + total_kib / 2) / total_kib) * 2;
}

// tools/gui.cjs packs static imagery as Y0/Cb/Y1/Cr and glyphs as alpha masks.
// Compose in cached memory. Each display update is one sequential XFB copy.
enum { WIDTH = 640, HEIGHT = 480, STRIDE = WIDTH * 2, SIDE = 204, MASK = 24 * 28 };
typedef struct {
    u8 advance, alpha[MASK];
} Glyph;
static struct {
    u8 background[HEIGHT * STRIDE], console[SIDE * SIDE * 2];
    Glyph font[3][95];
    u8 icons[NO_ICON][MASK];
} art;
static u8 frame[HEIGHT * STRIDE] __attribute__((aligned(32)));
typedef enum { SMALL, BODY, TITLE } Font;
typedef struct {
    u8 y, cb, cr;
} Color;
static const Color white = {228, 132, 128}, lilac = {170, 161, 130}, muted = {184, 143, 128},
                   mint = {189, 132, 79}, dark = {36, 141, 123}, shadow = {111, 138, 94},
                   pink = {170, 116, 174};

void ui_init(GXRModeObj *mode)
{
    video = mode;
    back = __xfb_back;
}

void ui_status(const char *device, bool online)
{
    snprintf(storage, sizeof(storage), "%s", device);
    connected = online;
}

static void box(int x, int y, int w, int h, int radius, Color color)
{
    for (int j = 0; j < h; j++) {
        int d = j < h / 2 ? j : h - 1 - j, inset = 0;
        if (d < radius) {
            while ((radius - inset) * (radius - inset) + (radius - d - 1) * (radius - d - 1) >
                   radius * radius)
                inset++;
        }
        // Preserve single-pixel edges even though each pair shares chroma.
        if (inset & 1) {
            u8 *line = frame + (y + j) * STRIDE;
            line[(x + inset) * 2] = line[(x + w - inset - 1) * 2] = color.y;
            inset++;
        }
        u8 *p = frame + (y + j) * STRIDE + 2 * (x + inset);
        for (int i = inset; i + 1 < w - inset; i += 2, p += 4) {
            p[0] = p[2] = color.y;
            p[1] = color.cb;
            p[3] = color.cr;
        }
    }
}

static u8 mix(u8 a, u8 b, int coverage)
{
    return (a * (255 - coverage) + b * coverage + 127) / 255;
}

static void stamp(int x, int cy, const u8 *alpha, Color c)
{
    for (int j = 0; j < 28; j++) {
        int y = cy - 14 + j;
        if (y < 0 || y >= HEIGHT)
            continue;
        for (int i = 0; i < 24; i++) {
            int a = alpha[j * 24 + i], px = x + i;
            if (!a || px < 0 || px >= WIDTH)
                continue;
            u8 *p = frame + y * STRIDE + (px & ~1) * 2;
            int k = (px & 1) * 2;
            p[k] = mix(p[k], c.y, a);
            p[1] = mix(p[1], c.cb, a / 2);
            p[3] = mix(p[3], c.cr, a / 2);
        }
    }
}

static const Glyph *glyph(Font f, unsigned char c)
{
    return &art.font[f][(c >= 32 && c < 127 ? c : '?') - 32];
}

static int width(Font f, const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += glyph(f, *s)->advance;
    return w;
}

static void text(int x, int y, int limit, Font f, Color color, const char *s)
{
    bool clip = width(f, s) > limit;
    if (clip)
        limit -= width(f, "...");
    for (; *s; s++) {
        const Glyph *g = glyph(f, *s);
        if (limit < g->advance)
            break;
        stamp(x, y, g->alpha, color);
        x += g->advance;
        limit -= g->advance;
    }
    if (clip)
        for (int i = 0; i < 3; i++) {
            const Glyph *dot = glyph(f, '.');
            stamp(x, y, dot->alpha, color);
            x += dot->advance;
        }
}

static void center(int x, int y, int max, Font f, Color color, const char *s)
{
    int n = width(f, s);
    text(x - (n > max ? max : n) / 2, y, max, f, color, s);
}

static void begin(void)
{
    if (!ready) {
        uLongf len = sizeof(art);
        if (uncompress((u8 *)&art, &len, gui_data, (uintptr_t)gui_end - (uintptr_t)gui_data) !=
                Z_OK ||
            len != sizeof(art))
            return;
        ready = true;
    }
    memcpy(frame, art.background, sizeof(frame));
    dirty = true;
    if (storage[0]) {
        box(METER_X, 22, 8, 8, 4, mint);
        text(METER_X + 14, 26, 144, SMALL, white, storage);
    }
    stamp(498, 26, art.icons[NETWORK], connected ? mint : muted);
    text(528, 26, 72, SMALL, connected ? white : muted, connected ? "Online" : "Offline");
    text(METER_X, 50, 92, SMALL, lilac, "Kunai Flash");
    int n = width(SMALL, capacity);
    text(600 - n, 50, n, SMALL, white, capacity);
    if (used_pixels >= 0) {
        const Color track = {76, 151, 129};
        box(METER_X, 64, METER_WIDTH, 8, 4, track);
        if (used_pixels)
            box(METER_X, 64, used_pixels, 8, used_pixels < 8 ? 0 : 4,
                used_pixels * 10 >= METER_WIDTH * 9 ? pink : mint);
    }
}

static void item(int x, int y, int w, int h, bool selected, Icon icon, const char *name,
                 const char *detail)
{
    Color fg = selected ? dark : white;
    if (selected) {
        box(x, y + 3, w, h, 7, shadow);
        box(x, y, w, h, 7, mint);
    }
    int left = x + 14, right = x + w - 14, cy = y + h / 2;
    if (icon != NO_ICON) {
        stamp(left, cy, art.icons[icon], selected ? dark : lilac);
        left += 34;
    }
    if (detail && *detail) {
        int n = width(SMALL, detail);
        if (n > 334)
            n = 334;
        text(right - n, cy, n, SMALL, selected ? dark : muted, detail);
        right -= n + 14;
    } else if (selected) {
        stamp(right - 20, cy, art.icons[NEXT], dark);
        right -= 26;
    }
    text(left, cy, right - left, BODY, fg, name);
}

void ui_item(unsigned row, bool selected, Icon icon, const char *name, const char *detail)
{
    if (row < UI_PAGE)
        item(40, 143 + row * 43, 560, 37, selected, icon, name, detail);
}

void ui_page(const char *title, const char *detail)
{
    begin();
    int n = width(SMALL, detail);
    if (n > 222)
        n = 222;
    text(40, 113, 548 - n, TITLE, white, title);
    text(600 - n, 113, n, SMALL, lilac, detail);
}

void ui_hint(unsigned line, const char *s)
{
    if (line < 2)
        text(40, 368 + line * 21, 560, SMALL, muted, s);
}

static int button(int x, const char *key, const char *action, Color color)
{
    int w = strlen(key) == 1 ? 24 : 58;
    box(x, 419, w, 24, 12, color);
    center(x + w / 2, 431, w, SMALL, dark, key);
    text(x + w + 7, 431, 164, SMALL, white, action);
    return (x + w + 30 + width(SMALL, action) + 1) & ~1;
}

void ui_controls(const char *accept, const char *cancel, const char *extra)
{
    int x = 40;
    if (*accept) {
        bool confirm = !strcmp(accept, "Confirm");
        x = button(x, confirm ? "START" : "A", accept, mint);
    }
    if (*cancel)
        x = button(x, "B", cancel, pink);
    if (*extra) {
        int n = width(SMALL, extra);
        text(600 - n > x ? 600 - n : x, 431, 600 - x, SMALL, muted, extra);
    }
}

void ui_home(unsigned cursor, const char *app, const char *device)
{
    static const char *names[] = {"Launch", "Download packages", "Boot hotkeys", "Flash Manager",
                                  "Hardware"};
    begin();
    for (int i = 0; i < SIDE; i++)
        memcpy(frame + (101 + i) * STRIDE + 362 * 2, art.console + i * SIDE * 2, SIDE * 2);
    text(40, 131, 260, SMALL, lilac, "M A I N   M E N U");
    static const Icon icons[] = {PLAY, DOWNLOAD, PAD, CARD, CHIP};
    for (unsigned i = 0; i < HOME_ITEMS; i++)
        item(40, 151 + i * 49, 262, 42, cursor == i, icons[i], names[i], "");
    center(464, 329, 246, SMALL, lilac, "D E F A U L T   B O O T");
    center(464, 354, 246, TITLE, white, app);
    center(464, 380, 246, SMALL, muted, device);
    ui_controls("Open", "Boot", "Up / Down   Move");
}

void ui_message(const char *title, const char *message)
{
    ui_page(title, "");
    // Long absolute paths must remain fully readable on confirmation screens.
    for (int y = 151; *message && y <= 390; y += 22) {
        char line[128];
        unsigned n = 0;
        int w = 0;
        while (*message && *message != '\n' && n < sizeof(line) - 1) {
            w += glyph(BODY, *message)->advance;
            if (w > 550)
                break;
            line[n++] = *message++;
        }
        if (*message == '\n')
            message++;
        line[n] = 0;
        text(42, y, 556, BODY, white, line);
    }
}

void ui_busy(const char *title, const char *message)
{
    ui_message(title, message);
    ui_present();
}

void ui_progress(const char *label, unsigned percent, const char *hint)
{
    char value[12];
    if (percent > 100)
        percent = 100;
    snprintf(value, sizeof(value), "%u%%", percent);
    ui_page(label, value);
    box(40, 219, 560, 16, 6, shadow);
    int w = (percent * 560 / 100) & ~1;
    if (w)
        box(40, 219, w, 16, w < 12 ? 0 : 6, mint);
    text(40, 267, 560, BODY, white, hint);
    ui_present();
}

void ui_present(void)
{
    if (!dirty)
        return;
    // Scale vertically for PAL without touching the preferred VI timing.
    for (unsigned y = 0; y < video->xfbHeight; y++)
        memcpy(back + y * STRIDE, frame + (y * HEIGHT / video->xfbHeight) * STRIDE, STRIDE);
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
    for (int i = 0; i < PAD_CHANMAX; i++)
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
        for (int i = 0; i < PAD_CHANMAX; i++)
            keys |= PAD_ButtonsDown(i);
    } while (!keys);
    return keys;
}

unsigned ui_move(unsigned pos, unsigned count, u16 keys)
{
    if (!count)
        return 0;
    if (keys & PAD_BUTTON_UP)
        return (pos + count - 1) % count;
    if (keys & PAD_BUTTON_DOWN)
        return (pos + 1) % count;
    if (count > UI_PAGE) {
        if (keys & PAD_BUTTON_LEFT)
            return pos >= UI_PAGE ? pos - UI_PAGE : 0;
        if (keys & PAD_BUTTON_RIGHT)
            return pos + UI_PAGE < count ? pos + UI_PAGE : count - 1;
    }
    return pos;
}
