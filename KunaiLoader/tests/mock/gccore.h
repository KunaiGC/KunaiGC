#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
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
#define PAD_BUTTON_LEFT 1
#define PAD_BUTTON_RIGHT 2
#define PAD_BUTTON_DOWN 4
#define PAD_BUTTON_UP 8
#define PAD_BUTTON_A 0x100
#define PAD_BUTTON_B 0x200
#define PAD_BUTTON_X 0x400
#define PAD_BUTTON_Y 0x800
#define PAD_BUTTON_START 0x1000
#define PAD_TRIGGER_Z 0x0010
