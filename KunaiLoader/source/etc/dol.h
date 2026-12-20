#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOOT_LIMIT (19u * 1024 * 1024)
// data must contain at least the 256-byte header. length is the full file size.
bool valid_boot_header(const unsigned char *data, size_t length);
