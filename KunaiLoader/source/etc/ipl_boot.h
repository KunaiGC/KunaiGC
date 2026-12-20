#pragma once
#include "internal.h"
#include "system_data.h"

const char *load_plain_ipl(IplTarget *target, bool pinned, const IplRevision **revision,
                           void **out);
void *default_ipl(const IplRevision **revision);
const char *preview_ipl(BootPath app);
