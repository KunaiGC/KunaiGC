    .section .rodata.gui,"a"
    .balign 32
    .global gui_data
    .global gui_end
gui_data:
    .incbin "../assets/gui.bin"
gui_end:
    .global cube_data
    .global cube_end
cube_data:
    .incbin "../assets/cube.bin"
cube_end:
#ifdef __linux__
    .section .note.GNU-stack,"",@progbits
#endif
