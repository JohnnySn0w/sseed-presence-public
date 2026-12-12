/*
 * Mote LVGL measurement backend (T-6114 phase 0), compiled into the LVGL
 * component library (prepare.py: target_sources on lvgl__lvgl) so LVGL's own
 * references to it resolve inside its archive. See muse_lv_prof.h and
 * muse_lv_blend_hooks.h.
 */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
int64_t esp_timer_get_time(void);   /* esp_timer: declared here, LVGL may not REQUIRE it */
#include "muse_lv_blend_hooks.h"
#include "muse_lv_prof.h"

volatile uint32_t muse_blend_calls[MUSE_BLEND_KINDS];
volatile uint32_t muse_blend_px[MUSE_BLEND_KINDS];
volatile uint64_t muse_blend_skip;
volatile int muse_simd_on = 0;   /* off until verified on hardware (>simd=on) */

/* Espressif's asm descriptor (esp_lvgl_port_lv_blend.h); offsets are read by
 * the .S files. */
typedef struct {
    uint32_t opa;
    void *dst_buf;
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t dst_stride;
    const void *src_buf;
    uint32_t src_stride;
    const uint8_t *mask_buf;
    uint32_t mask_stride;
} asm_dsc_t;

extern int lv_color_blend_to_rgb565_swapped_esp(asm_dsc_t *dsc);
extern int lv_rgb565_blend_normal_to_rgb565_esp(asm_dsc_t *dsc);

int muse_simd_fill_565s(void *dst, int32_t w, int32_t h, int32_t stride, const void *color)
{
    /* The asm does a 32-bit load at the color's address: hand it an aligned
     * copy of the 3-byte lv_color_t (blue, green, red). */
    uint32_t c = 0;
    memcpy(&c, color, 3);
    asm_dsc_t d = { .dst_buf = dst, .dst_w = (uint32_t)w, .dst_h = (uint32_t)h,
                    .dst_stride = (uint32_t)stride, .src_buf = &c };
    return lv_color_blend_to_rgb565_swapped_esp(&d);
}

int muse_simd_copy_565s(void *dst, int32_t w, int32_t h, int32_t dstride, const void *src, int32_t sstride)
{
    /* A swapped -> swapped opaque blend is a plain copy: the RGB565 routine
     * moves bytes without looking at them. */
    asm_dsc_t d = { .dst_buf = dst, .dst_w = (uint32_t)w, .dst_h = (uint32_t)h,
                    .dst_stride = (uint32_t)dstride, .src_buf = src, .src_stride = (uint32_t)sstride };
    return lv_rgb565_blend_normal_to_rgb565_esp(&d);
}

/* ---- masked fill (COLOR_BLEND_TO_RGB565_SWAPPED_WITH_MASK), T-6114 phase 2 ---- */

extern void muse_mix565s_body(uint16_t *dst, const uint16_t *mix, uint32_t blocks, const uint16_t *tbl);

static inline uint16_t swap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

/* LVGL's lv_color_16_16_mix(), per channel (bit-identical, see the .S). */
static inline uint16_t mix565(uint16_t fg, uint16_t bg, int mix5)
{
    int r = (((int)(fg >> 11) - (int)(bg >> 11)) * mix5 >> 5) + (bg >> 11);
    int g = (((int)((fg >> 5) & 63) - (int)((bg >> 5) & 63)) * mix5 >> 5) + ((bg >> 5) & 63);
    int b = (((int)(fg & 31) - (int)(bg & 31)) * mix5 >> 5) + (bg & 31);
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t color_to_565(const uint8_t *c)   /* lv_color_t: blue, green, red */
{
    return (uint16_t)(((c[2] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[0] >> 3));
}

#define MIX_CHUNK 128

int muse_simd_fill_mask_565s(void *dst, int32_t w, int32_t h, int32_t stride, const void *color,
                             const uint8_t *mask, int32_t mask_stride)
{
    const uint16_t fg = color_to_565(color);
    const uint16_t tbl[9] __attribute__((aligned(16))) = {
        1, 256, 31, 63, 32, 2048, (uint16_t)(fg >> 11), (uint16_t)((fg >> 5) & 63), (uint16_t)(fg & 31),
    };
    uint16_t mix[MIX_CHUNK] __attribute__((aligned(16)));
    for (int32_t y = 0; y < h; y++) {
        uint16_t *row = (uint16_t *)((uint8_t *)dst + (size_t)y * stride);
        const uint8_t *m = mask + (size_t)y * mask_stride;
        int32_t x = 0;
        while (x < w && ((uintptr_t)&row[x] & 15)) {   /* head, to 16-byte alignment */
            row[x] = swap16(mix565(fg, swap16(row[x]), (m[x] + 4) >> 3));
            x++;
        }
        while (w - x >= 8) {
            int32_t n = (w - x) & ~7;
            if (n > MIX_CHUNK) n = MIX_CHUNK;
            for (int32_t i = 0; i < n; i++) mix[i] = (uint16_t)((m[x + i] + 4) >> 3);
            muse_mix565s_body(&row[x], mix, (uint32_t)n / 8, tbl);
            x += n;
        }
        for (; x < w; x++) {                             /* tail */
            row[x] = swap16(mix565(fg, swap16(row[x]), (m[x] + 4) >> 3));
        }
    }
    return 1;   /* LV_RESULT_OK */
}

/* LVGL 9.5's own C loop for the same case (lv_draw_sw_blend_to_rgb565_swapped.c),
 * using its lv_color_16_16_mix(), as the self-test reference. */
static uint16_t lv_mix_ref(uint16_t c1, uint16_t c2, uint8_t mix)
{
    if (mix == 255) return c1;
    if (mix == 0) return c2;
    if (c1 == c2) return c1;
    mix = (uint32_t)((uint32_t)mix + 4) >> 3;
    uint32_t bg = (uint32_t)(c2 | ((uint32_t)c2 << 16)) & 0x7E0F81F;
    uint32_t fgp = (uint32_t)(c1 | ((uint32_t)c1 << 16)) & 0x7E0F81F;
    uint32_t result = ((((fgp - bg) * mix) >> 5) + bg) & 0x7E0F81F;
    return (uint16_t)(result >> 16) | (uint16_t)result;
}

static void ref_fill_mask_565s(uint16_t *dst, int32_t w, int32_t h, int32_t stride, const uint8_t *color,
                               const uint8_t *mask, int32_t mask_stride)
{
    uint16_t c16 = color_to_565(color);
    for (int32_t y = 0; y < h; y++) {
        uint16_t *row = (uint16_t *)((uint8_t *)dst + (size_t)y * stride);
        const uint8_t *m = mask + (size_t)y * mask_stride;
        for (int32_t x = 0; x < w; x++) row[x] = swap16(lv_mix_ref(c16, swap16(row[x]), m[x]));
    }
}

#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_cpu.h"

/* ">simdtest=N": N random cases of the masked fill against LVGL's C loop
 * (widths 1..360, every alignment, masks mixing 0, 255 and partial values,
 * random colors and backgrounds), then a timing of both on a full row set. */
void muse_lv_simdtest(int cases)
{
    if (cases < 1) cases = 1;
    const int W = 368, H = 4, ST = W * 2 + 32;
    uint8_t *a = heap_caps_aligned_alloc(16, (size_t)ST * H + 64, MALLOC_CAP_8BIT);
    uint8_t *b = heap_caps_aligned_alloc(16, (size_t)ST * H + 64, MALLOC_CAP_8BIT);
    uint8_t *mk = heap_caps_malloc((size_t)(W + 32) * H, MALLOC_CAP_8BIT);
    if (!a || !b || !mk) {
        printf("@simdtest no memory\n");
        goto out;
    }
    unsigned bad = 0;
    for (int k = 0; k < cases; k++) {
        int w = 1 + (int)(esp_random() % 360), h = 1 + (int)(esp_random() % H);
        int doff = (int)(esp_random() % 16) & ~1, moff = (int)(esp_random() % 16);
        uint8_t color[3] = { (uint8_t)esp_random(), (uint8_t)esp_random(), (uint8_t)esp_random() };
        int style = (int)(esp_random() % 3);
        for (int i = 0; i < ST * H + 64; i++) a[i] = b[i] = (uint8_t)esp_random();
        for (int i = 0; i < (W + 32) * H; i++) {
            uint32_t r = esp_random();
            mk[i] = style == 0 ? (uint8_t)r : style == 1 ? ((r & 3) == 0 ? 0 : (r & 3) == 1 ? 255 : (uint8_t)(r >> 8))
                                         : (uint8_t)((r & 1) ? 255 : 0);
        }
        muse_simd_fill_mask_565s(a + doff, w, h, ST, color, mk + moff, W + 16);
        ref_fill_mask_565s((uint16_t *)(b + doff), w, h, ST, color, mk + moff, W + 16);
        if (memcmp(a, b, (size_t)ST * H + 64)) {
            if (bad < 5) {
                for (int i = 0; i < ST * H + 64; i++) {
                    if (a[i] != b[i]) {
                        printf("@simdtest case %d w=%d h=%d doff=%d moff=%d: byte %d simd %02x ref %02x\n",
                               k, w, h, doff, moff, i, a[i], b[i]);
                        break;
                    }
                }
            }
            bad++;
        }
    }
    printf("@simdtest %d cases, %u mismatches\n", cases, bad);
    /* timing: 360 x 4 rows, partial masks (worst case for the C path) and all-255 */
    for (int style = 0; style < 2; style++) {
        for (int i = 0; i < (W + 32) * H; i++) mk[i] = style ? 255 : (uint8_t)(1 + esp_random() % 254);
        uint8_t color[3] = { 40, 120, 200 };
        uint32_t c0 = esp_cpu_get_cycle_count();
        for (int r = 0; r < 20; r++) muse_simd_fill_mask_565s(a, 360, H, ST, color, mk, W + 16);
        uint32_t c1 = esp_cpu_get_cycle_count();
        for (int r = 0; r < 20; r++) ref_fill_mask_565s((uint16_t *)b, 360, H, ST, color, mk, W + 16);
        uint32_t c2 = esp_cpu_get_cycle_count();
        double px = 20.0 * 360 * H;
        printf("@simdtest %s masks: simd %.2f cycles/px, C %.2f cycles/px\n", style ? "all-255" : "partial",
               (c1 - c0) / px, (c2 - c1) / px);
    }
out:
    heap_caps_free(a);
    heap_caps_free(b);
    heap_caps_free(mk);
}

void muse_lv_simd(int on)
{
    muse_simd_on = on;
    printf("@simd %s\n", on ? "on" : "off");
}

#define PROF_TASKS 6
#define PROF_DEPTH 8
#define PROF_TAGS 24

typedef struct {
    TaskHandle_t task;
    int depth;
    int64_t start[PROF_DEPTH];
} prof_stack_t;

typedef struct {
    const char *tag;
    uint32_t calls;
    uint64_t us;
} prof_tag_t;

static prof_stack_t s_stacks[PROF_TASKS];
static prof_tag_t s_tags[PROF_TAGS];
static portMUX_TYPE s_prof_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_prof_on;

static prof_stack_t *stack_for(TaskHandle_t t)
{
    for (int i = 0; i < PROF_TASKS; i++) if (s_stacks[i].task == t) return &s_stacks[i];
    for (int i = 0; i < PROF_TASKS; i++) {
        if (!s_stacks[i].task) {
            s_stacks[i].task = t;
            s_stacks[i].depth = 0;
            return &s_stacks[i];
        }
    }
    return NULL;
}

void muse_prof_begin(const char *tag)
{
    (void)tag;
    if (!s_prof_on) return;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL_SAFE(&s_prof_lock);
    prof_stack_t *st = stack_for(xTaskGetCurrentTaskHandle());
    if (st && st->depth < PROF_DEPTH) st->start[st->depth] = now;
    if (st) st->depth++;
    portEXIT_CRITICAL_SAFE(&s_prof_lock);
}

void muse_prof_end(const char *tag)
{
    if (!s_prof_on) return;
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL_SAFE(&s_prof_lock);
    prof_stack_t *st = stack_for(xTaskGetCurrentTaskHandle());
    if (st && st->depth > 0) {
        st->depth--;
        if (st->depth < PROF_DEPTH) {
            int64_t us = now - st->start[st->depth];
            for (int i = 0; i < PROF_TAGS; i++) {
                if (s_tags[i].tag == tag || !s_tags[i].tag) {
                    s_tags[i].tag = tag;
                    s_tags[i].calls++;
                    s_tags[i].us += (uint64_t)us;
                    break;
                }
            }
        }
    }
    portEXIT_CRITICAL_SAFE(&s_prof_lock);
}

static const char *const s_kind_names[MUSE_BLEND_KINDS] = {
    "fill", "fill+opa", "fill+mask", "fill+mask+opa",
    "L8", "L8+opa", "L8+mask", "L8+mask+opa",
    "AL88", "AL88+opa", "AL88+mask", "AL88+mask+opa",
    "565", "565+opa", "565+mask", "565+mask+opa",
    "565S", "565S+opa", "565S+mask", "565S+mask+opa",
    "888", "888+opa", "888+mask", "888+mask+opa",
    "8888", "8888+opa", "8888+mask", "8888+mask+opa",
    "8888P", "8888P+opa", "8888P+mask", "8888P+mask+opa",
    "I1", "I1+opa", "I1+mask", "I1+mask+opa",
};

/* ">blend.skip=fill|mask|565|all|none" (bench upper-bound test). */
void muse_lv_blend_skip(const char *arg)
{
    uint64_t m = 0;
    if (!strcmp(arg, "fill")) m = 1ULL << MUSE_BLEND_FILL;
    else if (!strcmp(arg, "mask")) m = 1ULL << MUSE_BLEND_FILL_MASK;
    else if (!strcmp(arg, "565")) m = 1ULL << MUSE_BLEND_565;
    else if (!strcmp(arg, "all")) m = ~0ULL;
    muse_blend_skip = m;
    printf("@blend.skip %s (mask 0x%llx)\n", arg, (unsigned long long)m);
}

/* ">blend=on|off|dump": start counting (clears), stop, or print and clear. */
void muse_lv_blend_cmd(const char *arg)
{
    if (!strcmp(arg, "on") || !strcmp(arg, "dump")) {
        bool dump = !strcmp(arg, "dump");
        portENTER_CRITICAL_SAFE(&s_prof_lock);
        uint32_t calls[MUSE_BLEND_KINDS], px[MUSE_BLEND_KINDS];
        prof_tag_t tags[PROF_TAGS];
        for (int i = 0; i < MUSE_BLEND_KINDS; i++) {
            calls[i] = muse_blend_calls[i];
            px[i] = muse_blend_px[i];
            muse_blend_calls[i] = muse_blend_px[i] = 0;
        }
        memcpy(tags, s_tags, sizeof(tags));
        memset(s_tags, 0, sizeof(s_tags));
        memset(s_stacks, 0, sizeof(s_stacks));
        s_prof_on = true;
        portEXIT_CRITICAL_SAFE(&s_prof_lock);
        if (!dump) {
            printf("@blend on\n");
            return;
        }
        uint64_t total = 0;
        for (int i = 0; i < MUSE_BLEND_KINDS; i++) total += px[i];
        printf("@blend kinds (calls, kpx, share of blended px):\n");
        for (int i = 0; i < MUSE_BLEND_KINDS; i++) {
            if (!calls[i]) continue;
            printf("@blend %-16s %7lu %8lu %5.1f%%\n", s_kind_names[i], (unsigned long)calls[i],
                   (unsigned long)(px[i] / 1000), total ? 100.0 * px[i] / total : 0.0);
        }
        printf("@blend profiler (calls, ms inclusive):\n");
        for (int i = 0; i < PROF_TAGS && tags[i].tag; i++) {
            printf("@blend %-28s %7lu %8llu\n", tags[i].tag, (unsigned long)tags[i].calls,
                   (unsigned long long)(tags[i].us / 1000));
        }
        printf("@blend end\n");
        return;
    }
    s_prof_on = false;
    printf("@blend off\n");
}
