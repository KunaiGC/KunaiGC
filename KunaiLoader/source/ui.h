#pragma once
#include <gccore.h>

void ui_init(GXRModeObj *mode);
void ui_clear(void);
void ui_printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
void ui_present(void);
u16 ui_wait(void);
u16 ui_held(void);
void ui_progress(const char *label, unsigned percent, const char *hint);
enum { HOME_ITEMS = 6 };
void ui_home(unsigned cursor, const char *version, u32 id, const char *status);
