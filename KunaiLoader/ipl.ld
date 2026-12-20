/* Keep the loader above the payload arena and the relocation stub below it. */
SECTIONS { . = 0x81300000; }
__Arena1Lo = 0x80003100;
__Arena1Hi = 0x81300000;
INCLUDE libogc_common.ld

/* Uncached framebuffer in high MEM1, outside the payload arena. */
__xfb = ALIGN(__bss_end, 32) + 0x40000000;
__xfb_back = __xfb + 640 * 576 * 2;
ASSERT(__xfb_back + 640 * 576 * 2 <= 0xC1800000, "Framebuffer exceeds MEM1")
