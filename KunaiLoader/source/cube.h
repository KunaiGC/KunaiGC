#pragma once
#include <gccore.h>

// A rotating 3D GameCube, drawn in software. It only touches cached memory,
// so launched programs find the graphics hardware untouched.
enum { CUBE_WIDTH = 272, CUBE_HEIGHT = 216, CUBE_TURN_MS = 24000 };

// rgb is the shell color.
void cube_color(int rgb);
// Blend the console over a Y0/Cb/Y1/Cr picture. A turn of 0 shows the front, 1
// is a full turn. It must not be negative.
void cube_draw(u8 *picture, unsigned stride, float turn);
