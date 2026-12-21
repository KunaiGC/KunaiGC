#pragma once
// Restart the disc drive. The boot ROM leaves it held in reset.
void drive_reset(void);
// Unlock the drive's debug commands. Lasts until the drive is reset again.
void drive_debug(void);
