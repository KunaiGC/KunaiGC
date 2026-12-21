OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc:common)
ENTRY(_start)

/* The packed loader follows at the next 32-byte boundary. Launchers copy
   sections in order from a buffer behind this address, so nothing may lie
   between them. The work memory therefore ends below the loader. */
SECTIONS
{
    . = 0x80003100;
    .text : { KEEP(*(.init)) *(.text .text.*) *(.rodata .rodata.* .data .data.*) }
    . = 0x812F0000;
    .bss (NOLOAD) : { __bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(4); __bss_end = .; }
    __bss_words = (__bss_end - __bss_start) / 4;
    ASSERT(__bss_end <= 0x812FC000, "No room for the stack")
    /DISCARD/ : { *(.comment) *(.gnu.attributes) *(.eh_frame*) *(.note*) }
}
