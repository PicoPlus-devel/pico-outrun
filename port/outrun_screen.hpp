/*
 * The framebuffer as this port sees it: its size, a line of it and its colors.
 */

#pragma once

#include <stdint.h>

#include "FrensHelpers.h"

// OutRun is 320x224 inside pico_shared's 320x240 framebuffer: 8 blank lines top
// and bottom.
#define OUTRUN_WIDTH 320
#define OUTRUN_HEIGHT 224
#define OUTRUN_YOFFSET ((SCREENHEIGHT - OUTRUN_HEIGHT) / 2)

// Framebuffer access, the one place the two video back-ends differ for us.
static inline uint16_t *outrun_fb_line(int line)
{
#if HSTX
    return hstx_getlineFromFramebuffer(line);
#else
    return &Frens::framebuffer[line * SCREENWIDTH];
#endif
}

// RGB888 -> the back-end's native 16-bit format.
static inline uint16_t outrun_rgb(uint8_t r, uint8_t g, uint8_t b)
{
#if HSTX // RGB555: 0RRRRRGG GGGBBBBB
    return (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
#else    // RGB444: 0000RRRR GGGGBBBB
    return (uint16_t)(((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4));
#endif
}
