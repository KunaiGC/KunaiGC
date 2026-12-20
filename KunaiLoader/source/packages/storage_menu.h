#pragma once
#include "../etc/ffshim.h"
typedef struct {
    const char *name;
    DISC_INTERFACE *read, *write;
} Storage;

const Storage *select_card(const char *title, bool writing);
bool select_backup(const Storage *device, BootPath path, size_t size);
bool confirm(const char *title, const char *detail);
void message(const char *text);
const Storage *card_named(const char *name);
