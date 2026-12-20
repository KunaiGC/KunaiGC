#pragma once
#include "system_data.h"
bool read_sram(Sram *out);
bool write_sram(const Sram *before, const Sram *after);
bool read_ipl(uint8_t *image);
