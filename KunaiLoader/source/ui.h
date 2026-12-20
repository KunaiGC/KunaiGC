#pragma once
#include <gccore.h>

enum { HOME_ITEMS = 5, UI_PAGE = 5 };
typedef enum { PLAY, DOWNLOAD, PAD, CHIP, CARD, FOLDER, NETWORK, NEXT, NO_ICON } Icon;

void ui_init(GXRModeObj *mode);
void ui_flash(unsigned free_kib, unsigned total_kib);
void ui_status(const char *device, bool online);
void ui_home(unsigned cursor, const char *app, const char *device);
void ui_page(const char *title, const char *detail);
void ui_item(unsigned row, bool selected, Icon icon, const char *name, const char *detail);
void ui_hint(unsigned line, const char *text);
void ui_controls(const char *accept, const char *back, const char *extra);
void ui_message(const char *title, const char *message);
void ui_busy(const char *title, const char *message);
void ui_progress(const char *label, unsigned percent, const char *hint);
void ui_present(void);
u16 ui_wait(void);
u16 ui_held(void);
unsigned ui_move(unsigned pos, unsigned count, u16 keys);
