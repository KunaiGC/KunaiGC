#include "ui.h"
#include "cube.h"
#include "etc/netmon.h"
#include <ogc/lwp_watchdog.h>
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
enum { WIDTH = 640, HEIGHT = 480, STRIDE = WIDTH * 2, MASK = 24 * 28 };
typedef struct {
    u8 advance; // Eighths of a pixel
    u8 alpha[MASK];
} Glyph;
static struct {
    u8 background[HEIGHT * STRIDE];
    Glyph font[3][95];
    s8 kerning[95][95]; // 1/256 em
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

// Approximate shell colors. Nintendo's console colors, then common
// replacement shells.
const ThemePreset theme_presets[2][THEME_PRESETS] = {
    {{"Indigo", 0x4f3f8f},
     {"Jet Black", 0x202022},
     {"Platinum", 0xc4c6ca},
     {"Spice", 0xf0801c},
     {"Emerald Blue", 0x1f9e9a},
     {"Starlight Gold", 0xc8a45a},
     {"Symphonic Green", 0x8cc7a6}},
    {{"Atomic Purple", 0x7a4fc2},
     {"Clear Blue", 0x2f7fe0},
     {"Clear Red", 0xe0383c},
     {"Clear Green", 0x35b85a},
     {"Glacier", 0x9ed8f2},
     {"Pink", 0xf27db4},
     {"Glow", 0xc6f25a}}};

int ui_theme_preset(ThemeStyle style, int rgb)
{
    if (style != STYLE_GAMECUBE && style != STYLE_AFTERMARKET)
        return -1;
    for (int i = 0; i < THEME_PRESETS; ++i)
        if (theme_presets[style - STYLE_GAMECUBE][i].rgb == rgb)
            return i;
    return -1;
}

ThemeStyle ui_theme_style(int menu, int console)
{
    if (menu < 0)
        return STYLE_ORIGINAL;
    if (menu == console && ui_theme_preset(STYLE_GAMECUBE, menu) >= 0)
        return STYLE_GAMECUBE;
    if (menu == console && ui_theme_preset(STYLE_AFTERMARKET, menu) >= 0)
        return STYLE_AFTERMARKET;
    return STYLE_CUSTOM;
}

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
    // The packed background uses indigo lighting. Map its chroma to the new
    // hue while preserving luminance and antialiasing.
    for (int i = 0; i < 256; ++i) {
        int amount = i <= 128 ? 0 : i >= 192 ? 160 : (i - 128) * 5 / 2;
        Color tint = blend(black, base, amount);
        tint_cb[i] = tint.cb;
        tint_cr[i] = tint.cr;
    }
}

static int console = -1;

int ui_console(void) { return console; }

void ui_set_console(int rgb)
{
    console = rgb < 0 || rgb > 0xffffff ? -1 : rgb;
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

// Rows of the frame that changed for this display update and for the one
// before. The back buffer lacks both.
typedef struct {
    int from, to;
} Rows;
static Rows fresh = {0, HEIGHT}, shown = {0, HEIGHT};

static void touch(int from, int to)
{
    if (from < fresh.from)
        fresh.from = from;
    if (to > fresh.to)
        fresh.to = to;
    dirty = true;
}

// The turning console on the home screen and in the theme editor
// Its original color is a brighter indigo that stands out from the background.
enum { CUBE_X = 328, CUBE_Y = 93, SHELL_RGB = 0x6257bd };
static bool turning;
static u32 turned;

static u32 turn_time(void)
{
    static u64 start;
    if (!start)
        start = gettime();
    return diff_msec(start, gettime()) % CUBE_TURN_MS;
}

static void draw_console(void)
{
    turned = turn_time();
    for (int y = CUBE_Y; y < CUBE_Y + CUBE_HEIGHT; ++y) {
        size_t offset = y * STRIDE + CUBE_X * 2;
        copy_art(frame + offset, art.background + offset, CUBE_WIDTH * 2);
    }
    cube_color(console >= 0 ? console : theme >= 0 ? theme : SHELL_RGB);
    // Start with the front and the right side in view.
    cube_draw(frame + CUBE_Y * STRIDE + CUBE_X * 2, STRIDE,
              (float)turned / CUBE_TURN_MS + .93f);
    touch(CUBE_Y, CUBE_Y + CUBE_HEIGHT);
    turning = true;
}

void ui_init(GXRModeObj *mode)
{
    ui_set_theme(-1);
    ui_set_console(-1);
    video = mode;
    back = __xfb_back;
    turning = false;
    touch(0, HEIGHT);
    shown = fresh;
}

void ui_status(const char *device)
{
    snprintf(storage, sizeof(storage), "%s", device);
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

// Distance from this character to the next one in eighths of a pixel
static int advance(Font f, const char *s)
{
    static const u8 size[] = {15, 18, 22};
    unsigned a = (unsigned char)s[0] - 32, b = (unsigned char)s[1] - 32;
    int pair = a < 95 && b < 95 ? art.kerning[a][b] * size[f] : 0;
    return glyph(f, *s)->advance + (pair + (pair < 0 ? -16 : 16)) / 32;
}

static int width(Font f, const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += advance(f, s);
    return (w + 7) / 8;
}

static void text(int x, int y, int limit, Font f, Color color, const char *s)
{
    bool clip = width(f, s) > limit;
    int pen = 0;
    if (clip)
        limit -= width(f, "...");
    for (; *s; s++) {
        int next = pen + advance(f, s);
        if (next > limit * 8)
            break;
        stamp(x + (pen + 4) / 8, y, glyph(f, *s)->alpha, color);
        pen = next;
    }
    if (clip)
        for (int i = 0; i < 3; i++) {
            stamp(x + (pen + 4) / 8, y, glyph(f, '.')->alpha, color);
            pen += advance(f, ".");
        }
}

// Take one line that fits. Break after a space or path separator if possible.
static const char *wrap(Font f, const char *s, int limit, char *line, size_t size)
{
    size_t n = 0, last = 0;
    for (int w = 0; s[n] && s[n] != '\n' && n < size - 1; ++n) {
        w += advance(f, s + n);
        if (w > limit * 8 && s[n] != ' ')
            break;
        if (s[n] == ' ' || s[n] == '/')
            last = n + 1;
    }
    // A separator at the very start would leave an almost empty line.
    if (s[n] && s[n] != '\n' && last > n / 3)
        n = last;
    memcpy(line, s, n);
    line[n] = 0;
    for (size_t end = n; end && line[end - 1] == ' ';)
        line[--end] = 0;
    return s + n + (s[n] == '\n');
}

static void center(int x, int y, int max, Font f, Color color, const char *s)
{
    int n = width(f, s);
    text(x - (n > max ? max : n) / 2, y, max, f, color, s);
}

// Repaints its own background, so it also updates a page already drawn.
enum { NET_X = 498, NET_Y = 12, NET_WIDTH = 102, NET_HEIGHT = 24 };
static void draw_network(void)
{
    connected = netmon_online();
    for (int y = NET_Y; y < NET_Y + NET_HEIGHT; ++y) {
        size_t offset = y * STRIDE + NET_X * 2;
        copy_art(frame + offset, art.background + offset, NET_WIDTH * 2);
    }
    const char *state = connected ? "Online" : "Offline";
    int n = width(SMALL, state), x = NET_X + NET_WIDTH - n;
    stamp(x - 30, 26, art.icons[NETWORK], connected ? palette.accent : palette.muted);
    text(x, 26, n, SMALL, connected ? palette.text : palette.muted, state);
    touch(NET_Y, NET_Y + NET_HEIGHT);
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
    touch(0, HEIGHT);
    turning = false;
    if (storage[0]) {
        box(METER_X, 22, 8, 8, 4, palette.accent);
        text(METER_X + 14, 26, 144, SMALL, palette.text, storage);
    }
    draw_network();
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

// The sprites have different sizes. Find the visible columns.
static void extent(Icon icon, int *left, int *right)
{
    const u8(*sprite)[32][4] = art.buttons[icon - BTN_A];
    *left = 32;
    *right = 0;
    for (int j = 0; j < 32; ++j)
        for (int i = 0; i < 32; ++i)
            if (sprite[j][i][3] > 128) {
                *left = i < *left ? i : *left;
                *right = i >= *right ? i + 1 : *right;
            }
}

static bool item(int x, int y, int w, int h, bool selected, Icon icon, const char *name,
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
        left += 36;
    } else if (icon != NO_ICON) {
        stamp(left, cy, art.icons[icon], selected ? palette.ink : palette.label);
        left += 36;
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
    return width(BODY, name) <= right - left;
}

// Rows, two hint lines or one line of button options, then the footer rule
enum { ROW_Y = 138, ROW_PITCH = 42, ROW_HEIGHT = 37, HINT_Y = 362, OPTION_Y = 388 };

bool ui_item(unsigned row, bool selected, Icon icon, const char *name, const char *detail)
{
    return row >= UI_PAGE ||
           item(40, ROW_Y + row * ROW_PITCH, 560, ROW_HEIGHT, selected, icon, name, detail);
}

void ui_scrollbar(const List *list, unsigned count)
{
    if (count <= UI_PAGE)
        return;
    int height = (UI_PAGE - 1) * ROW_PITCH + ROW_HEIGHT;
    int thumb = height * UI_PAGE / count;
    if (thumb < 16)
        thumb = 16;
    int y = (height - thumb) * list->top / (count - UI_PAGE);
    box(604, ROW_Y, 4, height, 2, palette.track);
    box(604, ROW_Y + y, 4, thumb, 2, palette.accent);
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
    if (line >= 2)
        return;
    int y = HINT_Y + line * 21, limit = 560;
    if (*s == '/' && width(SMALL, s) > limit) {
        int dots = width(SMALL, "...");
        while (width(SMALL, s) > limit - dots)
            ++s;
        text(40, y, dots, SMALL, palette.muted, "...");
        text(40 + dots, y, limit - dots, SMALL, palette.muted, s);
        return;
    }
    text(40, y, limit, SMALL, palette.muted, s);
}

void ui_detail(const char *s)
{
    char line[128];
    s = wrap(SMALL, s, 560, line, sizeof(line));
    ui_hint(0, line);
    ui_hint(1, s);
}

Navigation ui_nav(unsigned count)
{
    return count > UI_PAGE ? NAV_PAGE : count > 1 ? NAV_MOVE : NAV_NONE;
}

// The icon starts at x and the label follows at the same distance for each.
static int prompt(int x, int cy, Icon icon, const char *label)
{
    int left, right;
    extent(icon, &left, &right);
    controller(x - left + 1, cy, icon);
    x += right - left + 8;
    text(x, cy, 600 - x, SMALL, palette.text, label);
    return x + 20 + width(SMALL, label);
}

static int prompt_right(int edge, int cy, Icon icon, const char *label)
{
    int left, right;
    extent(icon, &left, &right);
    int x = edge - width(SMALL, label) - 8 - (right - left);
    prompt(x, cy, icon, label);
    return x - 20;
}

void ui_options(const char *x, const char *y, const char *note)
{
    int left = 40;
    if (*x)
        left = prompt(left, OPTION_Y, BTN_X, x);
    if (*y)
        left = prompt(left, OPTION_Y, BTN_Y, y);
    if (*note)
        text(left, OPTION_Y, 600 - left, SMALL, palette.muted, note);
}

// Centered between the footer rule (y 408-409) and the bottom of the screen.
enum { CONTROLS_Y = 444 };

void ui_controls(const char *accept, const char *cancel, Navigation nav)
{
    int x = 40;
    if (*accept)
        x = prompt(x, CONTROLS_Y, nav == NAV_CONFIRM ? BTN_START : BTN_A, accept);
    if (*cancel)
        prompt(x, CONTROLS_Y, BTN_B, cancel);
    if (nav == NAV_MOVE || nav == NAV_FILE || nav == NAV_PAGE || nav == NAV_EDIT) {
        const char *action = nav == NAV_FILE ? "File" : "Move";
        int right = 600;
        if (nav == NAV_PAGE || nav == NAV_EDIT) {
            const char *horizontal = nav == NAV_EDIT ? "Change" : "Page";
            right = prompt_right(right, CONTROLS_Y, DP_HORIZONTAL, horizontal);
        }
        prompt_right(right, CONTROLS_Y, DP_VERTICAL, action);
    } else if (nav == NAV_MENU) {
        prompt_right(600, CONTROLS_Y, BTN_Z, "Menu");
    }
}

void ui_theme_editor(ThemeStyle style, unsigned row, bool shell, bool fine)
{
    static const char *const styles[] = {"Original", "GameCube", "Aftermarket", "Custom"};
    static const char *const labels[] = {"Red", "Green", "Blue"};
    bool custom = style == STYLE_CUSTOM;
    int menu = theme < 0 ? THEME_SEED : theme;
    int rgb = custom && shell && console >= 0 ? console : menu;
    char hex[8];
    snprintf(hex, sizeof(hex), "#%06X", (unsigned)rgb);
    enum { PANE = 272, BAR_X = 118, BAR = 138 };
    ui_page("Theme color", "");
    draw_console();
    const Color samples[] = {palette.track, palette.shadow, palette.accent, palette.label,
                             palette.text};
    for (int i = 0; i < 5; ++i)
        box(342 + i * 50, 324, 46, 22, 5, samples[i]);
    box(40, 144, 86, 36, 7, palette.muted);
    box(42, 146, 82, 32, 5, rgb_color(rgb));
    text(144, 162, 148, TITLE, palette.text, hex);
    item(40, 188, PANE, 32, row == 0, NO_ICON, "Style", styles[style]);
    if (style == STYLE_ORIGINAL) {
        text(40, 240, PANE, SMALL, palette.muted, "KunaiLoader's own indigo");
        text(40, 261, PANE, SMALL, palette.muted, "and mint colors.");
    } else if (!custom) {
        const ThemePreset *presets = theme_presets[style - STYLE_GAMECUBE];
        int current = ui_theme_preset(style, theme);
        item(40, 224, PANE, 32, row == 1, NO_ICON, "Console", current < 0 ? "" : presets[current].name);
        for (int i = 0; i < THEME_PRESETS; ++i) {
            int x = 40 + i * 40;
            box(x, 268, 32, 40, 7, i == current ? palette.text : palette.track);
            box(x + 4, 272, 24, 32, 5, rgb_color(presets[i].rgb));
        }
        text(40, 332, PANE, SMALL, palette.muted, "The menu follows the console.");
    } else {
        const char *part = shell ? "Console" : "Menu";
        item(40, 224, PANE, 32, row == 1, NO_ICON, "Edit", part);
        int x = (40 + PANE - 14 - width(SMALL, part) - 40) & ~1;
        box(x - 2, 230, 32, 20, 5, row == 1 ? palette.ink : palette.muted);
        box(x, 232, 28, 16, 4, rgb_color(rgb));
        for (unsigned i = 0; i < 3; ++i) {
            int y = 260 + 36 * i, shift = 16 - 8 * i;
            unsigned value = (rgb >> shift) & 255;
            char number[4];
            snprintf(number, sizeof(number), "%u", value);
            item(40, y, PANE, 32, row == i + 2, NO_ICON, labels[i], number);
            // Each bar previews the full range of one channel at the current
            // values of the other two. One sample per chroma pair.
            for (int x = 0; x < BAR; x += 2) {
                int sample = (rgb & ~(255 << shift)) | ((x * 255 / (BAR - 2)) << shift);
                box(BAR_X + x, y + 11, 2, 10, 0, rgb_color(sample));
            }
            int x = BAR_X + 2 * (value * (BAR / 2 - 1) / 255);
            box(x - 4, y + 5, 10, 22, 4, palette.ink);
            box(x - 2, y + 7, 6, 18, 3, palette.text);
        }
    }
    ui_options("Original", custom ? (fine ? "Step 1" : "Step 16") : "", "Preview until saved");
    ui_controls("Save", "Cancel", NAV_EDIT);
}

void ui_home(unsigned cursor, const char *app, const char *device)
{
    static const char *names[] = {"Launch", "Download packages", "Boot hotkeys", "Flash Manager",
                                  "System Tools"};
    begin();
    draw_console();
    text(40, 131, 260, SMALL, palette.label, "M A I N   M E N U");
    static const Icon icons[] = {PLAY, DOWNLOAD, PAD, CARD, CHIP};
    for (unsigned i = 0; i < HOME_ITEMS; i++)
        item(40, 151 + i * 49, 262, 42, cursor == i, icons[i], names[i], "");
    center(464, 329, 246, SMALL, palette.label, "D E F A U L T   B O O T");
    center(464, 354, 264, width(TITLE, app) > 264 ? BODY : TITLE, palette.text, app);
    center(464, 380, 246, SMALL, palette.muted, device);
    ui_controls("Open", "Boot", NAV_MOVE);
}

void ui_message(const char *title, const char *message)
{
    ui_page(title, "");
    // Long absolute paths must remain fully readable on confirmation screens.
    for (int y = 148; *message && y <= 392; y += 22) {
        char line[128];
        message = wrap(BODY, message, 560, line, sizeof(line));
        // Half an empty line separates paragraphs.
        if (!*line)
            y -= 10;
        char *value = strchr(line, '\t');
        if (value) {
            *value++ = 0;
            text(200, y, 400, BODY, palette.text, value);
        }
        text(40, y, 560, BODY, value ? palette.label : palette.text, line);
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
    int from = fresh.from < shown.from ? fresh.from : shown.from;
    int to = fresh.to > shown.to ? fresh.to : shown.to;
    for (unsigned y = 0; y < video->xfbHeight; y++) {
        int row = y * HEIGHT / video->xfbHeight;
        if (row >= from && row < to)
            memcpy(back + y * STRIDE, frame + row * STRIDE, STRIDE);
    }
    shown = fresh;
    fresh = (Rows){HEIGHT, 0};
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

u16 ui_wait_until(bool (*changed)(void))
{
    ui_present();
    u16 keys = 0;
    do {
        // Presenting a new picture waits for the display already.
        if (turning && turn_time() != turned) {
            draw_console();
            ui_present();
        } else {
            VIDEO_WaitVSync();
        }
        PAD_ScanPads();
        for (int i = 0; i < PAD_CHANMAX; i++)
            keys |= PAD_ButtonsDown(i);
        netmon_poll();
        if (!keys && netmon_online() != connected) {
            draw_network();
            ui_present();
        }
    } while (!keys && !(changed && changed()));
    return keys;
}

u16 ui_wait(void) { return ui_wait_until(NULL); }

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

void ui_scroll(List *list, unsigned count, u16 keys)
{
    unsigned old = list->pos, limit = count > UI_PAGE ? count - UI_PAGE : 0;
    unsigned pos = ui_move(old < count ? old : count ? count - 1 : 0, count, keys);
    // A page keeps the cursor on its row.
    if (!(keys & (PAD_BUTTON_UP | PAD_BUTTON_DOWN))) {
        if (keys & PAD_BUTTON_RIGHT)
            list->top += UI_PAGE;
        else if (keys & PAD_BUTTON_LEFT)
            list->top = list->top > UI_PAGE ? list->top - UI_PAGE : 0;
    }
    if (list->top > limit)
        list->top = limit;
    if (pos < list->top)
        list->top = pos;
    if (pos >= list->top + UI_PAGE)
        list->top = pos - UI_PAGE + 1;
    list->pos = pos;
}
