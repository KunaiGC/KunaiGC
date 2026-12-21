// Entry of a packed DOL. Uses the translation and caches of the launcher, as
// an unpacked loader would.
#define STACK 0x81300000

    .section .init, "ax"
    .globl _start, pack
_start:
    b       1f

    // Filled in by tools/pack.py
pack:
    .long   0               // Packed loader
    .long   0               // Its size
    .long   0               // Load address and entry point of the loader
    .long   0               // Size of the loader
    .long   0               // Address of the update descriptor in the loader
    // The update descriptor. It stays unpacked so that tools/flash_image.py
    // and an installed loader can change it. See source/etc/update.c.
    .ascii  "KunaiUpdateBase!"
    .space  36

1:  mfmsr   3
    rlwinm  3, 3, 0, 17, 15 // External interrupts off
    mtmsr   3
    isync
    lis     1, STACK@h
    li      0, 0
    stwu    0, -16(1)
    lis     3, __bss_start@ha
    addi    3, 3, __bss_start@l
    lis     4, __bss_words@ha
    addi    4, 4, __bss_words@l
    mtctr   4
    addi    3, 3, -4
2:  stwu    0, 4(3)
    bdnz    2b
    bl      unpack
    mtctr   3
    bctr
