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
    u8 buttons[ICON_COUNT - BTN_A][32][32][4];
} art;
static u8 frame[HEIGHT * STRIDE] __attribute__((aligned(32)));
typedef enum { SMALL, BODY, TITLE } Font;
typedef struct {
    u8 y, cb, cr;
} Color;
typedef struct {
    Color text, label, muted, accent, ink, shadow, warning, track;
} Palette;
static const Palette original = {{228, 132, 128}, {170, 161, 130}, {184, 143, 128}, {189, 132, 79},
                                 {36, 141, 123},  {111, 138, 94},  {170, 116, 174}, {76, 151, 129}};
static Palette palette;
static int theme = -1;
static u8 tint_cb[256], tint_cr[256];

int ui_theme(void) { return theme; }

// Use the same limited-range BT.601 conversion as the asset packer.
static Color rgb_color(int rgb)
{
    int r = rgb >> 16, g = (rgb >> 8) & 255, b = rgb & 255;
    return (Color){16 + (66 * r + 129 * g + 25 * b + 128) / 256,
                   128 + (-38 * r - 74 * g + 112 * b) / 256,
                   128 + (112 * r - 94 * g - 18 * b) / 256};
}

static Color blend(Color a, Color b, int amount)
{
    return (Color){a.y + (b.y - a.y) * amount / 255, a.cb + (b.cb - a.cb) * amount / 255,
                   a.cr + (b.cr - a.cr) * amount / 255};
}

void ui_set_theme(int rgb)
{
    theme = rgb < 0 || rgb > 0xffffff ? -1 : rgb;
    palette = original;
    if (theme < 0)
        return;
    const Color black = {16, 128, 128}, paper = {235, 128, 128};
    Color base = rgb_color(theme);
    // Raise dark accents toward white so even black and blue remain legible.
    Color accent = base;
    if (base.y < 148)
        accent = blend(base, paper, (149 - base.y) * 255 / (235 - base.y));
    palette.accent = accent;
    palette.text = blend(accent, paper, 232);
    palette.label = blend(accent, paper, 88);
    palette.muted = blend(black, blend(accent, paper, 186), 212);
    palette.ink = blend(black, base, 20);
    palette.shadow = blend(black, accent, 130);
    palette.track = blend(black, palette.label, 82);
    Color inverse = rgb_color(0xffffff ^ theme);
    // A complementary hue alone cannot distinguish a grayscale warning.
    palette.warning = accent.y < 190 ? blend(inverse, paper, 180) : blend(inverse, paper, 104);
    // Both packed images use indigo lighting. Map its chroma to the new hue
    // while preserving luminance, antialiasing and the console's shading.
    for (int i = 0; i < 256; ++i) {
        int amount = i <= 128 ? 0 : i >= 192 ? 160 : (i - 128) * 5 / 2;
        Color tint = blend(black, base, amount);
        tint_cb[i] = tint.cb;
        tint_cr[i] = tint.cr;
    }
}

static void copy_art(u8 *dst, const u8 *src, size_t size)
{
    if (theme < 0) {
        memcpy(dst, src, size);
        return;
    }
    for (size_t i = 0; i < size; i += 4) {
        dst[i] = src[i];
        dst[i + 1] = tint_cb[src[i + 1]];
        dst[i + 2] = src[i + 2];
        dst[i + 3] = tint_cr[src[i + 1]];
    }
}

void ui_init(GXRModeObj *mode)
{
    ui_set_theme(-1);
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
    copy_art(frame, art.background, sizeof(frame));
    dirty = true;
    if (storage[0]) {
        box(METER_X, 22, 8, 8, 4, palette.accent);
        text(METER_X + 14, 26, 144, SMALL, palette.text, storage);
    }
    stamp(498, 26, art.icons[NETWORK], connected ? palette.accent : palette.muted);
    text(528, 26, 72, SMALL, connected ? palette.text : palette.muted,
         connected ? "Online" : "Offline");
    text(METER_X, 50, 92, SMALL, palette.label, "Kunai Flash");
    int n = width(SMALL, capacity);
    text(600 - n, 50, n, SMALL, palette.text, capacity);
    if (used_pixels >= 0) {
        box(METER_X, 64, METER_WIDTH, 8, 4, palette.track);
        if (used_pixels)
            box(METER_X, 64, used_pixels, 8, used_pixels < 8 ? 0 : 4,
                used_pixels * 10 >= METER_WIDTH * 9 ? palette.warning : palette.accent);
    }
}

// XFB pairs share chroma. Blend each pair once, weighting each pixel by
// its own alpha to keep the circular edges clean against either row color.
static void controller(int x, int cy, Icon icon)
{
    x &= ~1;
    if (icon < BTN_A || icon >= ICON_COUNT || x < 0 || x + 32 > WIDTH || cy < 16 ||
        cy + 16 > HEIGHT)
        return;
    for (int j = 0; j < 32; ++j) {
        u8 *dst = frame + (cy - 16 + j) * STRIDE + x * 2;
        for (int i = 0; i < 32; i += 2, dst += 4) {
            const u8 *a = art.buttons[icon - BTN_A][j][i];
            const u8 *b = art.buttons[icon - BTN_A][j][i + 1];
            int rest = 510 - a[3] - b[3];
            if (rest == 510)
                continue;
            dst[0] = mix(dst[0], a[0], a[3]);
            dst[2] = mix(dst[2], b[0], b[3]);
            for (int k = 1; k <= 2; ++k)
                dst[2 * k - 1] = (dst[2 * k - 1] * rest + a[k] * a[3] + b[k] * b[3] + 255) / 510;
        }
    }
}

static void item(int x, int y, int w, int h, bool selected, Icon icon, const char *name,
                 const char *detail)
{
    Color fg = selected ? palette.ink : palette.text;
    if (selected) {
        box(x, y + 3, w, h, 7, palette.shadow);
        box(x, y, w, h, 7, palette.accent);
    }
    int left = x + 14, right = x + w - 14, cy = y + h / 2;
    if (icon > NO_ICON) {
        controller(left - 4, cy, icon);
        left += 38;
    } else if (icon != NO_ICON) {
        stamp(left, cy, art.icons[icon], selected ? palette.ink : palette.label);
        left += 34;
    }
    if (detail && *detail) {
        int n = width(SMALL, detail);
        if (n > 334)
            n = 334;
        text(right - n, cy, n, SMALL, selected ? palette.ink : palette.muted, detail);
        right -= n + 14;
    } else if (selected) {
        stamp(right - 20, cy, art.icons[NEXT], palette.ink);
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
    text(40, 113, 548 - n, TITLE, palette.text, title);
    text(600 - n, 113, n, SMALL, palette.label, detail);
}

void ui_hint(unsigned line, const char *s)
{
    if (line < 2)
        text(40, 368 + line * 21, 560, SMALL, palette.muted, s);
}

static int prompt(int x, int cy, Icon icon, const char *label)
{
    controller(x, cy, icon);
    text(x + 37, cy, 600 - x - 37, SMALL, palette.text, label);
    return x + 56 + width(SMALL, label);
}

void ui_options(const char *x, const char *y, const char *note)
{
    int left = 40;
    if (*x)
        left = prompt(left, 390, BTN_X, x);
    if (*y)
        left = prompt(left, 390, BTN_Y, y);
    if (*note)
        text(left, 390, 600 - left, SMALL, palette.muted, note);
}

void ui_controls(const char *accept, const char *cancel, Navigation nav)
{
    int x = 40;
    if (*accept)
        x = prompt(x, 432, nav == NAV_CONFIRM ? BTN_START : BTN_A, accept);
    if (*cancel)
        prompt(x, 432, BTN_B, cancel);
    if (nav == NAV_MOVE || nav == NAV_FILE || nav == NAV_PAGE || nav == NAV_EDIT) {
        const char *action = nav == NAV_FILE ? "File" : "Move";
        int right = 600;
        if (nav == NAV_PAGE || nav == NAV_EDIT) {
            const char *horizontal = nav == NAV_EDIT ? "Change" : "Page";
            int page = right - 37 - width(SMALL, horizontal);
            prompt(page, 432, DP_HORIZONTAL, horizontal);
            right = page - 18;
        }
        prompt(right - 37 - width(SMALL, action), 432, DP_VERTICAL, action);
    } else if (nav == NAV_MENU) {
        prompt(600 - 37 - width(SMALL, "Menu"), 432, BTN_Z, "Menu");
    }
}

void ui_theme_editor(unsigned channel, bool fine)
{
    static const char *const labels[] = {"Red", "Green", "Blue"};
    int rgb = theme < 0 ? THEME_SEED : theme;
    char hex[8];
    snprintf(hex, sizeof(hex), "#%06X", (unsigned)rgb);
    ui_page("Theme color", theme < 0 ? "Original" : "Custom");
    box(40, 146, 86, 46, 7, palette.muted);
    box(42, 148, 82, 42, 5, rgb_color(rgb));
    text(144, 169, 148, TITLE, palette.text, hex);
    const Color samples[] = {palette.track, palette.shadow, palette.accent, palette.label,
                             palette.text};
    for (int i = 0; i < 5; ++i)
        box(354 + i * 50, 152, 46, 34, 5, samples[i]);
    for (unsigned i = 0; i < 3; ++i) {
        int y = 206 + 49 * i, shift = 16 - 8 * i;
        unsigned value = (rgb >> shift) & 255;
        bool active = channel == i;
        char number[4];
        snprintf(number, sizeof(number), "%u", value);
        item(40, y, 560, 40, active, NO_ICON, labels[i], number);
        // Each bar previews the full range of one channel at the current values
        // of the other two. One sample per chroma pair.
        for (int x = 0; x < 360; x += 2) {
            int sample = (rgb & ~(255 << shift)) | ((x * 255 / 358) << shift);
            box(156 + x, y + 14, 2, 12, 0, rgb_color(sample));
        }
        int x = 156 + 2 * (value * 179 / 255);
        box(x - 4, y + 8, 10, 24, 4, palette.ink);
        box(x - 2, y + 10, 6, 20, 3, palette.text);
    }
    ui_options("Original", fine ? "Step 1" : "Step 16", "Preview until saved");
    ui_controls("Save", "Cancel", NAV_EDIT);
}

void ui_home(unsigned cursor, const char *app, const char *device)
{
    static const char *names[] = {"Launch", "Download packages", "Boot hotkeys", "Flash Manager",
                                  "System Tools"};
    begin();
    for (int i = 0; i < SIDE; i++)
        copy_art(frame + (101 + i) * STRIDE + 362 * 2, art.console + i * SIDE * 2, SIDE * 2);
    text(40, 131, 260, SMALL, palette.label, "M A I N   M E N U");
    static const Icon icons[] = {PLAY, DOWNLOAD, PAD, CARD, CHIP};
    for (unsigned i = 0; i < HOME_ITEMS; i++)
        item(40, 151 + i * 49, 262, 42, cursor == i, icons[i], names[i], "");
    center(464, 329, 246, SMALL, palette.label, "D E F A U L T   B O O T");
    center(464, 354, 246, TITLE, palette.text, app);
    center(464, 380, 246, SMALL, palette.muted, device);
    ui_controls("Open", "Boot", NAV_MOVE);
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
        text(42, y, 556, BODY, palette.text, line);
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
    box(40, 219, 560, 16, 6, palette.shadow);
    int w = (percent * 560 / 100) & ~1;
    if (w)
        box(40, 219, w, 16, w < 12 ? 0 : 6, palette.accent);
    if (hint)
        text(40, 267, 560, BODY, palette.text, hint);
    else
        ui_controls("", "Cancel", NAV_NONE);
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
