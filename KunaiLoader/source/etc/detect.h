#pragma once

// Storage ports, in the order of the device lists.
enum { PORT_MMCE_A, PORT_MMCE_B, PORT_SD_A, PORT_SD_B, PORT_SP2, PORTS };

// Both return one bit per port with storage connected. detect_all() checks
// every port, before a list is first shown. Call detect_poll() while the list
// waits for input: it checks one slot now and then.
unsigned detect_all(void);
unsigned detect_poll(void);
