#pragma once
#include <stdbool.h>

typedef enum { NET_STARTING, NET_OFFLINE, NET_ONLINE } NetState;

// Start the background network monitor. Further calls do nothing.
void netmon_start(void);
// Call regularly while the main thread waits for the user. Starting the
// adapter blocks EXI channel 0, so it only begins from here, never in the
// middle of a storage operation.
NetState netmon_poll(void);
// Latest known state, for drawing.
bool netmon_online(void);
// Whether starting the adapter blocks EXI channel 0 right now.
bool netmon_busy(void);
// Wait until the adapter no longer blocks EXI channel 0. Call before using
// the Kunai flash, SRAM, ROM or a card.
void netmon_settle(void);
