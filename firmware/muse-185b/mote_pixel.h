#pragma once

#include "muse_pixel.h"

enum {
    MOTE_SHADOW_TOP = 49,
    MOTE_SHADOW_END = 54,
};

typedef enum {
    MOTE_PIXEL_BODY,
    MOTE_PIXEL_SHADOW,
    MOTE_PIXEL_COMPOSITE,
} mote_pixel_layer_t;

/* Each layer uses the avatar's screen coordinates. Zero pixels are transparent. */
void mote_pixel_scale_layer(mote_pixel_layer_t layer, uint16_t *dst, int stride_px,
                            int x0, int x1, int y0, int y1);
