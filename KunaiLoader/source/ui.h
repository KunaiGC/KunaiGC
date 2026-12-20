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
enum { THEME_SEED = 0x7bf0d6 };
int ui_theme(void);
void ui_set_theme(int rgb);
void ui_theme_editor(unsigned channel, bool fine);
void ui_flash(unsigned free_kib, unsigned total_kib);
void ui_status(const char *device, bool online);
void ui_home(unsigned cursor, const char *app, const char *device);
void ui_page(const char *title, const char *detail);
void ui_item(unsigned row, bool selected, Icon icon, const char *name, const char *detail);
void ui_hint(unsigned line, const char *text);
typedef enum { NAV_NONE, NAV_MOVE, NAV_PAGE, NAV_FILE, NAV_MENU, NAV_EDIT, NAV_CONFIRM } Navigation;
void ui_controls(const char *accept, const char *back, Navigation nav);
void ui_options(const char *x, const char *y, const char *note);
void ui_message(const char *title, const char *message);
void ui_busy(const char *title, const char *message);
void ui_progress(const char *label, unsigned percent, const char *hint);
void ui_present(void);
u16 ui_wait(void);
u16 ui_held(void);
unsigned ui_move(unsigned pos, unsigned count, u16 keys);
