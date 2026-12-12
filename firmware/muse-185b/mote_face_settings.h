#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MOTE_FACE_POWER    = 1u << 0,
    MOTE_FACE_WIFI     = 1u << 1,
    MOTE_FACE_BLE      = 1u << 2,
    MOTE_FACE_ACTIVITY = 1u << 3,
    MOTE_FACE_ID       = 1u << 4,
    MOTE_FACE_CAPTIONS = 1u << 5,
    MOTE_FACE_ALL      = (1u << 6) - 1,
} mote_face_field_t;

/* The LVGL task reads and writes these after settings are loaded at boot. */
uint8_t mote_face_hidden(void);
bool mote_face_set_visible(mote_face_field_t field, bool visible);
