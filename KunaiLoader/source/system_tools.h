#pragma once
#include <stdbool.h>
void *system_tools(void);
void hardware_menu(void);
void *try_default_ipl(void);
// Set up video for a pending BS2 payload. Returns whether the payload is BS2.
bool prepare_ipl_boot(void);
