/* Original Mote avatar: a cream-colored blob with mint crosshair eyes. */
#include "mote_pixel.h"

#include <math.h>
#include <string.h>

enum { MAX_SIZE = 512 };

#define RGB565(rgb) ((uint16_t)((((rgb) >> 8) & 0xf800u) | \
                               (((rgb) >> 5) & 0x07e0u) | (((rgb) >> 3) & 0x1fu)))

static const uint16_t outline = RGB565(0x4b514d);
static const uint16_t cream = RGB565(0xf2ebd9);
static const uint16_t underside[] = {
    RGB565(0xeae1cf), RGB565(0xddd4c1),
};
static const uint16_t shine = RGB565(0xfffaf0);
static const uint16_t ink = RGB565(0x183739);
static const uint16_t mint = RGB565(0x9af2be);
static const uint16_t mint_dark = RGB565(0x347d64);
static const uint16_t blush = RGB565(0xf398a0);
static const uint16_t blush_shade = RGB565(0xe3828e);
static uint16_t frame[MUSE_PX_H][MUSE_PX_W];
static uint16_t shadow_frame[MOTE_SHADOW_END - MOTE_SHADOW_TOP][MUSE_PX_W];
static uint8_t x_map[MAX_SIZE];
static uint8_t y_map[MAX_SIZE];

typedef enum {
    BASE_TRIMMED,
    BASE_FLAT,
    BASE_SOFT,
    BASE_ROUND,
} blob_base_t;

static const struct {
    uint8_t count;
    uint8_t rows[5][2];
} bases[] = {
    [BASE_TRIMMED] = {1, {{17, 47}}},
    [BASE_FLAT] = {5, {{17, 47}, {18, 46}, {19, 45}, {20, 44}, {21, 43}}},
    [BASE_SOFT] = {5, {{17, 46}, {19, 45}, {20, 43}, {22, 42}, {23, 41}}},
    [BASE_ROUND] = {5, {{18, 45}, {20, 43}, {23, 41}, {26, 39}, {29, 36}}},
};

/* One key frame every 40 ms. Positive tuft bend folds the tip down and right. */
static const struct {
    blob_base_t base;
    uint8_t rise;
    uint8_t squash;
    int8_t tuft_bend;
} hop_frames[] = {
    {BASE_TRIMMED, 0, 0, 0}, {BASE_TRIMMED, 0, 1, -1}, {BASE_TRIMMED, 0, 2, 0},
    {BASE_FLAT, 0, 2, 1}, {BASE_SOFT, 1, 1, 2}, {BASE_ROUND, 3, 0, 2},
    {BASE_ROUND, 5, 0, 1}, {BASE_ROUND, 6, 0, 0}, {BASE_ROUND, 7, 0, -1},
    {BASE_ROUND, 7, 0, -1}, {BASE_ROUND, 6, 0, -1}, {BASE_ROUND, 4, 0, -1},
    {BASE_SOFT, 2, 0, -1}, {BASE_FLAT, 0, 1, 1}, {BASE_TRIMMED, 0, 2, 2},
    {BASE_TRIMMED, 0, 1, 1}, {BASE_TRIMMED, 0, 0, -1}, {BASE_TRIMMED, 0, 0, 0},
};

uint32_t muse_pixel_accent(muse_mode_t mode)
{
    static const uint32_t accent[MUSE_MODE_COUNT] = {
        [MUSE_MODE_BOOT] = 0xa9c0ff,
        [MUSE_MODE_IDLE] = 0xa77dff,
        [MUSE_MODE_LISTENING] = 0x5cb8ff,
        [MUSE_MODE_THINKING] = 0xe07bff,
        [MUSE_MODE_SPEAKING] = 0x6ff0bf,
        [MUSE_MODE_ERROR] = 0xff5c5c,
        [MUSE_MODE_OFF] = 0x7c72d0,
    };
    return accent[(unsigned)mode < MUSE_MODE_COUNT ? mode : MUSE_MODE_IDLE];
}

/* All sprites fit inside the 64x64 grid, including at the top of a hop. */
static void span(int x, int y, int width, uint16_t color)
{
    for (int i = 0; i < width; ++i) {
        frame[y][x + i] = color;
    }
}

static void oval(int x, int y, int rx, int ry, uint16_t color)
{
    int dx = rx;
    int rx2 = rx * rx;
    int ry2 = ry * ry;
    for (int dy = 0; dy <= ry; ++dy) {
        while (dx * dx * ry2 + dy * dy * rx2 > rx2 * ry2) {
            --dx;
        }
        span(x - dx, y + dy, 2 * dx + 1, color);
        if (dy) {
            span(x - dx, y - dy, 2 * dx + 1, color);
        }
    }
}

static void draw_blob(blob_base_t base, int lift, int squash, int tuft_bend)
{
    /* The upper contour is shared by all four base shapes. */
    static const uint8_t contour[][2] = {
        {29, 36}, {25, 39}, {22, 42}, {20, 44}, {18, 46}, {16, 48},
        {15, 49}, {14, 50}, {13, 51}, {12, 52}, {11, 52}, {11, 53},
        {10, 53}, {10, 53}, {10, 53}, {10, 53}, {10, 53}, {10, 53},
        {10, 53}, {10, 53}, {10, 52}, {11, 52}, {11, 51}, {12, 51},
        {13, 50}, {14, 49}, {15, 48}, {16, 47},
    };
    int upper_rows = (int)(sizeof(contour) / sizeof(contour[0]));
    int last_row = upper_rows + bases[base].count - 1;
    int height = last_row - 2 * squash;
    int top = 22 - lift + 2 * squash;
    int bottom = top + height;

    /* Join the tuft and dome before tracing their shared one-pixel edge. */
    oval(31, top, 7, 5, outline);
    oval(28 + tuft_bend, top - 5 + tuft_bend, 4, 4, outline);
    oval(26 + 2 * tuft_bend, top - 7 + tuft_bend, 2, 2, outline);
    for (int row = 0; row <= height; ++row) {
        int source = (row * last_row + height / 2) / height;
        const uint8_t *edges = source < upper_rows ? contour[source]
                                                   : bases[base].rows[source - upper_rows];
        int left = edges[0] - squash;
        int right = edges[1] + squash;
        span(left, top + row, right - left + 1, outline);
    }
    for (int row = top - 9; row < bottom; ++row) {
        int depth = bottom - row;
        uint16_t fill = depth <= 4 ? underside[(4 - depth) / 2] : cream;
        for (int x = 10 - squash; x <= 53 + squash; ++x) {
            if (frame[row][x] && frame[row][x - 1] && frame[row][x + 1]
                && frame[row - 1][x] && frame[row + 1][x]) {
                frame[row][x] = fill;
            }
        }
    }

    span(24, top + 4, 5, shine);
    span(21, top + 5, 9, shine);
    span(20, top + 6, 7, shine);
    span(20, top + 7, 3, shine);
}

static void draw_shadow(int rise)
{
    static const uint8_t bayer[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5},
    };
    const int half_width = 27 - rise * 4 / 5;
    const int width_percent[] = {68, 86, 100, 86, 68};

    /* The shadow stays anchored to the ground as the blob rises. */
    memset(shadow_frame, 0, sizeof(shadow_frame));
    for (int y = MOTE_SHADOW_TOP; y < MOTE_SHADOW_END; ++y) {
        int width = half_width * width_percent[y - MOTE_SHADOW_TOP] / 100;
        for (int dx = -width; dx <= width; ++dx) {
            int x = 32 + dx;
            int distance = dx < 0 ? -dx : dx;
            int density = 16 - distance * 13 / width;
            if (bayer[y & 3][x & 3] < density) {
                shadow_frame[y - MOTE_SHADOW_TOP][x] = RGB565(0x16101f);
            }
        }
    }
}

static void open_eye(int x, int y, int height)
{
    oval(x, y, 3, height, ink);
    oval(x, y, 2, height - 1, mint);

    /* One-cell strokes keep the crosshair legible at every eye height. */
    span(x, y - 1, 1, mint_dark);
    span(x - 1, y, 3, mint_dark);
    span(x, y + 1, 1, mint_dark);
}

static void closed_eye(int x, int y, bool happy)
{
    int arch = happy ? -1 : 1;
    span(x - 1, y + arch, 3, mint_dark);
    span(x - 2, y, 1, mint_dark);
    span(x + 2, y, 1, mint_dark);
}

static void draw_cheek(int x, int y)
{
    span(x - 2, y - 1, 5, blush);
    span(x - 3, y, 7, blush);
    span(x - 2, y + 1, 5, blush_shade);
}

static void draw_open_mouth(int y, bool wide)
{
    if (wide) {
        span(29, y - 2, 5, ink);
        span(28, y - 1, 7, ink);
        span(28, y,     8, ink);
        span(29, y + 1, 7, ink);
        span(29, y + 2, 6, ink);
        span(30, y + 3, 4, ink);
        span(32, y + 1, 2, blush_shade);
        span(31, y + 2, 3, blush_shade);
    } else {
        span(29, y - 1, 5, ink);
        span(29, y,     6, ink);
        span(30, y + 1, 4, ink);
    }
}

void muse_pixel_render(const muse_pose_t *pose)
{
    muse_mode_t mode = pose->mode;
    bool happy = pose->happy > 0.2f && mode == MUSE_MODE_IDLE;
    static bool was_happy;
    static float happy_start;
    if (happy && !was_happy) {
        happy_start = pose->t;
    }
    was_happy = happy;

    blob_base_t base = BASE_TRIMMED;
    int lift = 0;
    int rise = 0;
    int squash = 0;
    int tuft_bend = 0;
    if (mode == MUSE_MODE_BOOT || happy) {
        float elapsed = happy ? pose->t - happy_start : pose->mode_t;
        size_t count = sizeof(hop_frames) / sizeof(hop_frames[0]);
        size_t step = (size_t)fmodf(elapsed * 25.0f, (float)count);
        base = hop_frames[step].base;
        rise = hop_frames[step].rise;
        /* Raise the top as the shape lengthens so the base stays planted. */
        lift = rise + bases[base].count - 1;
        squash = hop_frames[step].squash;
        tuft_bend = hop_frames[step].tuft_bend;
    }
    if (mode == MUSE_MODE_OFF && pose->mode_t >= 0.3f) {
        squash = 2;
    }

    memset(frame, 0, sizeof(frame));
    draw_blob(base, lift, squash, tuft_bend);
    draw_shadow(rise);
    int y = 37 - lift + squash;
    draw_cheek(18, y + 6);
    draw_cheek(46, y + 6);

    bool blink = fmodf(pose->t, 3.6f) > 3.43f;
    if (happy || mode == MUSE_MODE_OFF || (mode == MUSE_MODE_IDLE && blink)) {
        closed_eye(24, y, happy);
        closed_eye(40, y, happy);
    } else if (mode == MUSE_MODE_THINKING) {
        open_eye(25, y, 3);
        open_eye(41, y, 3);
        span(22, y - 4, 6, outline);
        span(38, y - 4, 6, outline);
    } else {
        int height = mode == MUSE_MODE_LISTENING ? 6 : 4;
        open_eye(24, y, height);
        open_eye(40, y, height);
    }

    if (happy || (mode == MUSE_MODE_SPEAKING && pose->level > 0.12f)) {
        draw_open_mouth(y + 7, happy || pose->level > 0.45f);
    } else if (mode == MUSE_MODE_LISTENING) {
        span(31, y + 5, 2, ink);
        span(30, y + 6, 4, ink);
        span(30, y + 7, 4, ink);
        span(31, y + 8, 2, ink);
    } else if (mode == MUSE_MODE_ERROR) {
        span(30, y + 6, 5, ink);
        span(29, y + 7, 1, ink);
        span(35, y + 7, 1, ink);
    } else if (mode == MUSE_MODE_THINKING || mode == MUSE_MODE_OFF) {
        span(30, y + 7, 4, ink);
    } else {
        span(30, y + 7, 5, ink);
        span(29, y + 6, 1, ink);
        span(35, y + 6, 1, ink);
    }

    uint16_t accent = RGB565(muse_pixel_accent(mode));
    if (mode == MUSE_MODE_THINKING) {
        int dots = 1 + (int)(fmodf(pose->mode_t, 1.2f) / 0.4f);
        for (int i = 0; i < dots; ++i) {
            oval(46 + 5 * i, 23 - 4 * i, 1, 1, accent);
        }
    } else if (mode == MUSE_MODE_ERROR) {
        span(50, 20, 2, accent);
        span(50, 21, 2, accent);
        span(50, 22, 2, accent);
        span(50, 24, 2, accent);
    } else if (happy) {
        oval(47, 22 - lift, 2, 3, blush);
        oval(44, 22 - lift, 2, 3, blush);
        oval(46, 24 - lift, 2, 3, blush);
    }
}

void muse_pixel_set_size(int px)
{
    if (px > MAX_SIZE) {
        px = MAX_SIZE;
    }
    for (int i = 0; i < px; ++i) {
        x_map[i] = (uint8_t)(i * MUSE_PX_W / px);
        y_map[i] = (uint8_t)(i * MUSE_PX_H / px);
    }
}

void mote_pixel_scale_layer(mote_pixel_layer_t layer, uint16_t *dst, int stride_px,
                            int x0, int x1, int y0, int y1)
{
    int width = x1 - x0 + 1;
    for (int y = y0; y <= y1; ++y, dst += stride_px) {
        if (y > y0 && y_map[y] == y_map[y - 1]) {
            memcpy(dst, dst - stride_px, (size_t)width * sizeof(*dst));
        } else {
            int cell_y = y_map[y];
            const uint16_t *shadow = NULL;
            if (layer != MOTE_PIXEL_BODY && cell_y >= MOTE_SHADOW_TOP && cell_y < MOTE_SHADOW_END) {
                shadow = shadow_frame[cell_y - MOTE_SHADOW_TOP];
            }
            const uint16_t *row = layer == MOTE_PIXEL_SHADOW ? shadow : frame[cell_y];
            if (row) {
                for (int x = 0; x < width; ++x) {
                    dst[x] = row[x_map[x0 + x]];
                }
            } else {
                memset(dst, 0, (size_t)width * sizeof(*dst));
            }
            if (layer == MOTE_PIXEL_COMPOSITE && shadow) {
                for (int x = 0; x < width; ++x) {
                    if (!dst[x]) {
                        dst[x] = shadow[x_map[x0 + x]];
                    }
                }
            }
        }
    }
}

void muse_pixel_scale(uint16_t *dst, int stride_px, int x0, int x1, int y0, int y1)
{
    /* The host preview and the UI's dirty-cell comparison use the composite. */
    mote_pixel_scale_layer(MOTE_PIXEL_COMPOSITE, dst, stride_px, x0, x1, y0, y1);
}
