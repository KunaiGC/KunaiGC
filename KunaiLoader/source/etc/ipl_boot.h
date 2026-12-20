#pragma once
#include "internal.h"
#include "system_data.h"

void *load_plain_ipl(IplTarget *target, bool pinned, const IplRevision **revision);
void *default_ipl(const IplRevision **revision);
const char *preview_ipl(BootPath app);
