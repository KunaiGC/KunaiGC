#pragma once
#include <gccore.h>

enum { HOME_ITEMS = 5, UI_PAGE = 5 };
typedef enum {
    PLAY,
    DOWNLOAD,
    PAD,
    CHIP,
    CARD,
    FOLDER,
    NETWORK,
    NEXT,
    NO_ICON,
    BTN_A,
    BTN_B,
    BTN_X,
    BTN_Y,
    BTN_Z,
    BTN_START,
    DP_LEFT,
    DP_RIGHT,
    DP_UP,
    DP_DOWN,
    DP_HORIZONTAL,
    DP_VERTICAL,
    ICON_COUNT
} Icon;

void ui_init(GXRModeObj *mode);
enum { THEME_SEED = 0x7bf0d6, THEME_PRESETS = 7 };
typedef enum { STYLE_ORIGINAL, STYLE_GAMECUBE, STYLE_AFTERMARKET, STYLE_CUSTOM, STYLE_COUNT } ThemeStyle;
typedef struct {
    const char *name;
    int rgb;
} ThemePreset;
// Presets of STYLE_GAMECUBE and STYLE_AFTERMARKET, in that order.
extern const ThemePreset theme_presets[2][THEME_PRESETS];
int ui_theme(void);
void ui_set_theme(int rgb);
// A preset sets the console shell and derives the menu from the same color.
// Custom has separate console and menu colors.
ThemeStyle ui_theme_style(int menu, int console);
int ui_theme_preset(ThemeStyle style, int rgb);
// Shell color of the console artwork, or -1 to tint it with the menu.
int ui_console(void);
void ui_set_console(int rgb);
// Row 0 selects the style. A preset style uses row 1 for its shell. Custom
// row 1 picks the console or menu color, and rows 2-4 edit its red, green
// and blue.
void ui_theme_editor(ThemeStyle style, unsigned row, bool shell, bool fine);
void ui_flash(unsigned free_kib, unsigned total_kib);
void ui_status(const char *device);
void ui_home(unsigned cursor, const char *app, const char *device);
void ui_page(const char *title, const char *detail);
// Returns whether the whole name fits.
bool ui_item(unsigned row, bool selected, Icon icon, const char *name, const char *detail);
// One of two lines below the rows. A long path keeps its end.
void ui_hint(unsigned line, const char *text);
// One text on both lines.
void ui_detail(const char *text);
typedef enum { NAV_NONE, NAV_MOVE, NAV_PAGE, NAV_FILE, NAV_MENU, NAV_EDIT, NAV_CONFIRM } Navigation;
void ui_controls(const char *accept, const char *back, Navigation nav);
// Navigation for a list: paging only if it does not fit on the screen.
Navigation ui_nav(unsigned count);
void ui_options(const char *x, const char *y, const char *note);
// Lines break between words or path parts. A tab starts the value column.
void ui_message(const char *title, const char *message);
void ui_busy(const char *title, const char *message);
void ui_progress(const char *label, unsigned percent, const char *hint);
void ui_present(void);
u16 ui_wait(void);
// Also returns 0 once changed() says that the screen is out of date.
u16 ui_wait_until(bool (*changed)(void));
u16 ui_held(void);
unsigned ui_move(unsigned pos, unsigned count, u16 keys);
// A list longer than the screen. Moving past the last visible row scrolls by
// one row, Left and Right by a page. Row 0 shows entry top.
typedef struct {
    unsigned pos, top;
} List;
void ui_scroll(List *list, unsigned count, u16 keys);
void ui_scrollbar(const List *list, unsigned count);
