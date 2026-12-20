#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef struct {
    unsigned fbWidth, xfbHeight;
} GXRModeObj;
#define PAD_CHANMAX 4
void VIDEO_SetNextFramebuffer(void *fb);
void *VIDEO_GetCurrentFramebuffer(void);
void VIDEO_Flush(void);
void VIDEO_WaitVSync(void);
u32 PAD_ScanPads(void);
u32 PAD_ButtonsDown(int port);
u32 PAD_ButtonsHeld(int port);
