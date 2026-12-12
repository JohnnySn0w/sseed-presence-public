/*
 * LVGL profiler backend for the Mote (T-6114 phase 0), included by LVGL's
 * lv_profiler.h through CONFIG_LV_PROFILER_INCLUDE (only CONFIG_LV_PROFILER_DRAW
 * is on). Instead of a trace it keeps, per marked function, the call count and
 * the inclusive time, so `>blend` can say how much of a frame is blending
 * (lv_draw_sw_blend) versus everything else (masks, glyphs, arcs).
 *
 * Nesting is tracked per FreeRTOS task (the LVGL worker and the draw-unit
 * threads run on both cores). Overhead is about a microsecond per marker,
 * which inflates the totals a little; the shares are what matter.
 */
#pragma once

#include <stdint.h>

void muse_prof_begin(const char *tag);
void muse_prof_end(const char *tag);

/* lv_conf_internal.h maps LV_PROFILER_BEGIN & co. to these names (lazily),
 * which lv_profiler_builtin.h would otherwise provide. */
#define LV_PROFILER_BUILTIN_BEGIN          muse_prof_begin(__func__)
#define LV_PROFILER_BUILTIN_END            muse_prof_end(__func__)
#define LV_PROFILER_BUILTIN_BEGIN_TAG(tag) muse_prof_begin(tag)
#define LV_PROFILER_BUILTIN_END_TAG(tag)   muse_prof_end(tag)
