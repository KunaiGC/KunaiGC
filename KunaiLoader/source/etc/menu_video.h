#pragma once
#include <gccore.h>

// Keep the configured TV family and refresh rate. The cable flag indicates
// progressive output capability, but cannot tell us what the TV accepts.
static inline GXRModeObj *menu_video_mode(unsigned tv, bool component, u16 buttons)
{
    bool progressive = component && !(buttons & PAD_TRIGGER_L);
    switch (tv) {
    case VI_PAL:
    case VI_DEBUG_PAL:
        return progressive ? &TVPal576ProgScale : &TVPal576IntDfScale;
    case VI_EURGB60:
        return progressive ? &TVEurgb60Hz480Prog : &TVEurgb60Hz480IntDf;
    case VI_MPAL:
        return progressive ? &TVNtsc480Prog : &TVMpal480IntDf;
    default:
        return progressive ? &TVNtsc480Prog : &TVNtsc480IntDf;
    }
}
