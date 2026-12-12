/*
 * LVGL SW-blend hooks for the Mote (T-6114), included by LVGL's
 * src/draw/sw/blend/lv_draw_sw_blend_to_*.c through
 * CONFIG_LV_DRAW_SW_ASM_CUSTOM_INCLUDE.
 *
 * Phase 0 (measurement): every RGB565_SWAPPED blend hook only counts the call
 * and the pixels it covers, then returns LV_RESULT_INVALID so LVGL's own C
 * path runs. `>blend` (board_waveshare_s3_185b.c) prints the counts, so the
 * share of pixel work a SIMD routine could take over is measured, not guessed.
 * The display renders straight into RGB565_SWAPPED, so only these hooks fire.
 *
 * The counters live in muse_lv_prof.c, compiled into the LVGL library
 * itself (prepare.py), so LVGL's references resolve inside its own archive.
 */
#pragma once

#include <stdint.h>

enum {
    MUSE_BLEND_FILL, MUSE_BLEND_FILL_OPA, MUSE_BLEND_FILL_MASK, MUSE_BLEND_FILL_MASK_OPA,
    MUSE_BLEND_L8, MUSE_BLEND_L8_OPA, MUSE_BLEND_L8_MASK, MUSE_BLEND_L8_MASK_OPA,
    MUSE_BLEND_AL88, MUSE_BLEND_AL88_OPA, MUSE_BLEND_AL88_MASK, MUSE_BLEND_AL88_MASK_OPA,
    MUSE_BLEND_565, MUSE_BLEND_565_OPA, MUSE_BLEND_565_MASK, MUSE_BLEND_565_MASK_OPA,
    MUSE_BLEND_565S, MUSE_BLEND_565S_OPA, MUSE_BLEND_565S_MASK, MUSE_BLEND_565S_MASK_OPA,
    MUSE_BLEND_888, MUSE_BLEND_888_OPA, MUSE_BLEND_888_MASK, MUSE_BLEND_888_MASK_OPA,
    MUSE_BLEND_8888, MUSE_BLEND_8888_OPA, MUSE_BLEND_8888_MASK, MUSE_BLEND_8888_MASK_OPA,
    MUSE_BLEND_8888P, MUSE_BLEND_8888P_OPA, MUSE_BLEND_8888P_MASK, MUSE_BLEND_8888P_MASK_OPA,
    MUSE_BLEND_I1, MUSE_BLEND_I1_OPA, MUSE_BLEND_I1_MASK, MUSE_BLEND_I1_MASK_OPA,
    MUSE_BLEND_KINDS
};

extern volatile uint32_t muse_blend_calls[MUSE_BLEND_KINDS];   /* muse_lv_prof.c */
extern volatile uint32_t muse_blend_px[MUSE_BLEND_KINDS];

extern volatile uint64_t muse_blend_skip;   /* bit per kind: skip the work (upper-bound test) */

/* Racy across the two draw units by design: a lost increment now and then
 * does not change a share. A kind set in muse_blend_skip returns OK without
 * drawing: the frame gets faster by exactly what that work costs, which is
 * the most any SIMD routine for it could save (">blend.skip=", bench only:
 * the screen shows garbage meanwhile). */
#define MUSE_BLEND_COUNT(kind, dsc) \
    (muse_blend_calls[(kind)]++, \
     muse_blend_px[(kind)] += (uint32_t)((dsc)->dest_w * (dsc)->dest_h), \
     ((muse_blend_skip >> (kind)) & 1) ? LV_RESULT_OK : LV_RESULT_INVALID)

/* Phase 1: ESP32-S3 SIMD for the two cases Espressif's esp_lvgl_port covers,
 * ported to RGB565_SWAPPED (muse_lv_prof.c, lv_*_esp32s3.S). ">simd=off"
 * falls back to C for an A/B. */
extern volatile int muse_simd_on;
int muse_simd_fill_565s(void *dst, int32_t w, int32_t h, int32_t stride, const void *color);
int muse_simd_copy_565s(void *dst, int32_t w, int32_t h, int32_t dstride, const void *src, int32_t sstride);
#define MUSE_BLEND_SIMD(kind, dsc, call) \
    (muse_blend_calls[(kind)]++, \
     muse_blend_px[(kind)] += (uint32_t)((dsc)->dest_w * (dsc)->dest_h), \
     ((muse_blend_skip >> (kind)) & 1) ? LV_RESULT_OK \
     : muse_simd_on ? (lv_result_t)(call) : LV_RESULT_INVALID)

#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565_SWAPPED(dsc, ...) \
    MUSE_BLEND_SIMD(MUSE_BLEND_FILL, dsc, \
        muse_simd_fill_565s((dsc)->dest_buf, (dsc)->dest_w, (dsc)->dest_h, (dsc)->dest_stride, &(dsc)->color))
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)        MUSE_BLEND_COUNT(MUSE_BLEND_FILL_OPA, dsc)
int muse_simd_fill_mask_565s(void *dst, int32_t w, int32_t h, int32_t stride, const void *color,
                             const uint8_t *mask, int32_t mask_stride);
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...) \
    MUSE_BLEND_SIMD(MUSE_BLEND_FILL_MASK, dsc, \
        muse_simd_fill_mask_565s((dsc)->dest_buf, (dsc)->dest_w, (dsc)->dest_h, (dsc)->dest_stride, \
                                 &(dsc)->color, (dsc)->mask_buf, (dsc)->mask_stride))
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...)    MUSE_BLEND_COUNT(MUSE_BLEND_FILL_MASK_OPA, dsc)

#define LV_DRAW_SW_L8_BLEND_NORMAL_TO_RGB565_SWAPPED(dsc, ...)                          MUSE_BLEND_COUNT(MUSE_BLEND_L8, dsc)
#define LV_DRAW_SW_L8_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)                 MUSE_BLEND_COUNT(MUSE_BLEND_L8_OPA, dsc)
#define LV_DRAW_SW_L8_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...)                MUSE_BLEND_COUNT(MUSE_BLEND_L8_MASK, dsc)
#define LV_DRAW_SW_L8_BLEND_NORMAL_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...)             MUSE_BLEND_COUNT(MUSE_BLEND_L8_MASK_OPA, dsc)
#define LV_DRAW_SW_AL88_BLEND_NORMAL_TO_RGB565_SWAPPED(dsc, ...)                        MUSE_BLEND_COUNT(MUSE_BLEND_AL88, dsc)
#define LV_DRAW_SW_AL88_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)               MUSE_BLEND_COUNT(MUSE_BLEND_AL88_OPA, dsc)
#define LV_DRAW_SW_AL88_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...)              MUSE_BLEND_COUNT(MUSE_BLEND_AL88_MASK, dsc)
#define LV_DRAW_SW_AL88_BLEND_NORMAL_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...)           MUSE_BLEND_COUNT(MUSE_BLEND_AL88_MASK_OPA, dsc)
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_RGB565_SWAPPED(dsc, ...)                      MUSE_BLEND_COUNT(MUSE_BLEND_565, dsc)
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)             MUSE_BLEND_COUNT(MUSE_BLEND_565_OPA, dsc)
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...)            MUSE_BLEND_COUNT(MUSE_BLEND_565_MASK, dsc)
#define LV_DRAW_SW_RGB565_BLEND_NORMAL_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...)         MUSE_BLEND_COUNT(MUSE_BLEND_565_MASK_OPA, dsc)
#define LV_DRAW_SW_RGB565_SWAPPED_BLEND_NORMAL_TO_RGB565_SWAPPED(dsc, ...) \
    MUSE_BLEND_SIMD(MUSE_BLEND_565S, dsc, \
        muse_simd_copy_565s((dsc)->dest_buf, (dsc)->dest_w, (dsc)->dest_h, (dsc)->dest_stride, \
                            (dsc)->src_buf, (dsc)->src_stride))
#define LV_DRAW_SW_RGB565_SWAPPED_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)     MUSE_BLEND_COUNT(MUSE_BLEND_565S_OPA, dsc)
#define LV_DRAW_SW_RGB565_SWAPPED_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...)    MUSE_BLEND_COUNT(MUSE_BLEND_565S_MASK, dsc)
#define LV_DRAW_SW_RGB565_SWAPPED_BLEND_NORMAL_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...) MUSE_BLEND_COUNT(MUSE_BLEND_565S_MASK_OPA, dsc)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB565_SWAPPED(dsc, ...)                      MUSE_BLEND_COUNT(MUSE_BLEND_888, dsc)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)             MUSE_BLEND_COUNT(MUSE_BLEND_888_OPA, dsc)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...)            MUSE_BLEND_COUNT(MUSE_BLEND_888_MASK, dsc)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...)         MUSE_BLEND_COUNT(MUSE_BLEND_888_MASK_OPA, dsc)
#define LV_DRAW_SW_ARGB8888_BLEND_NORMAL_TO_RGB565_SWAPPED(dsc, ...)                    MUSE_BLEND_COUNT(MUSE_BLEND_8888, dsc)
#define LV_DRAW_SW_ARGB8888_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)           MUSE_BLEND_COUNT(MUSE_BLEND_8888_OPA, dsc)
#define LV_DRAW_SW_ARGB8888_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...)          MUSE_BLEND_COUNT(MUSE_BLEND_8888_MASK, dsc)
#define LV_DRAW_SW_ARGB8888_BLEND_NORMAL_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...)       MUSE_BLEND_COUNT(MUSE_BLEND_8888_MASK_OPA, dsc)
#define LV_DRAW_SW_ARGB8888_PREMULTIPLIED_BLEND_NORMAL_TO_RGB565_SWAPPED(dsc, ...)              MUSE_BLEND_COUNT(MUSE_BLEND_8888P, dsc)
#define LV_DRAW_SW_ARGB8888_PREMULTIPLIED_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)     MUSE_BLEND_COUNT(MUSE_BLEND_8888P_OPA, dsc)
#define LV_DRAW_SW_ARGB8888_PREMULTIPLIED_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...)    MUSE_BLEND_COUNT(MUSE_BLEND_8888P_MASK, dsc)
#define LV_DRAW_SW_ARGB8888_PREMULTIPLIED_BLEND_NORMAL_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...) MUSE_BLEND_COUNT(MUSE_BLEND_8888P_MASK_OPA, dsc)
#define LV_DRAW_SW_I1_BLEND_NORMAL_TO_RGB565_SWAPPED(dsc, ...)                          MUSE_BLEND_COUNT(MUSE_BLEND_I1, dsc)
#define LV_DRAW_SW_I1_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_OPA(dsc, ...)                 MUSE_BLEND_COUNT(MUSE_BLEND_I1_OPA, dsc)
#define LV_DRAW_SW_I1_BLEND_NORMAL_TO_RGB565_SWAPPED_WITH_MASK(dsc, ...)                MUSE_BLEND_COUNT(MUSE_BLEND_I1_MASK, dsc)
#define LV_DRAW_SW_I1_BLEND_NORMAL_TO_RGB565_SWAPPED_MIX_MASK_OPA(dsc, ...)             MUSE_BLEND_COUNT(MUSE_BLEND_I1_MASK_OPA, dsc)
