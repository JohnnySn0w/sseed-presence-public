/* Near-end lag search for the doubletalk self-test (T-6895, T-7223).
 *
 * The bench injects a reversed utterance: input sample j (0-based, counted
 * from the first injected sample) is near[near_frames - 1 - j] / 4. The AFE
 * output is saved from its own first sample: out[i]. Lag L means output i
 * carries input i - L. The AFE delay D is then (out0 - in0) + L in absolute
 * EPC1 index terms (muse_aec.c).
 *
 * The search spans MUSE_NEAR_MIN_LAG..MUSE_NEAR_MAX_LAG. It used to start
 * at 0, so a measured lag of 0 sat on the lower bound and only showed
 * D <= 0 (T-6895 bench, 2026-11-24). Negative lags are now searched so the
 * sign and size of D resolve.
 *
 * Index arithmetic (signed, int64): for lag L the compared pairs are
 * j in [MUSE_NEAR_SKIP, injected) and i = j + L, clipped to i in [0, out_n).
 * So i_begin = MUSE_NEAR_SKIP + L, which stays >= 0 because
 * MUSE_NEAR_MIN_LAG >= -MUSE_NEAR_SKIP (asserted below), and
 * i_end = min(out_n, injected + L). Every j = i - L then lies in
 * [MUSE_NEAR_SKIP, injected), inside near[], for negative and positive L.
 * Pure C, host-tested by test_near_lag.c. */
#pragma once
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    MUSE_NEAR_SKIP = 4000,       /* skip the first 250 ms of input (onset) */
    MUSE_NEAR_MIN_LAG = -2048,   /* -128 ms at 16 kHz; multiple of 16 so 0 is on the coarse grid */
    MUSE_NEAR_MAX_LAG = 4096,    /* +256 ms */
    /* A lag whose overlap is shorter than this is not scored: at the range
     * edges the overlap shrinks toward a single pair, whose |corr| is 1 by
     * construction and would win the search outright. */
    MUSE_NEAR_MIN_SPAN = 2000,   /* 125 ms of compared samples */
};
_Static_assert(MUSE_NEAR_MIN_LAG >= -MUSE_NEAR_SKIP, "lag window would start before out[0]");
_Static_assert(MUSE_NEAR_MIN_LAG % 16 == 0, "coarse grid must include lag 0");

typedef struct {
    const int16_t *near;   /* embedded utterance, injected reversed */
    size_t near_frames;
    size_t injected;       /* samples actually injected (<= near_frames) */
    const int16_t *out;    /* saved AFE output */
    size_t out_n;
} muse_near_lag_in_t;

typedef struct {
    double cross, in_sq, out_sq;
    int64_t span;   /* output samples the overlap covers (0 if none) */
} muse_near_lag_sums_t;

/* Window form (T-7374): compare input j in [j_from, j_to) only, j_to clipped
 * to injected. With j_from >= 0 every compared j is >= 0 (begin is clipped to
 * i = 0 only for lag < 0, where j = i - lag > 0) and < injected. */
static inline muse_near_lag_sums_t muse_near_lag_sums_window(const muse_near_lag_in_t *in,
                                                             size_t j_from, size_t j_to,
                                                             int lag, size_t step)
{
    muse_near_lag_sums_t s = {0, 0, 0, 0};
    if (j_to > in->injected) j_to = in->injected;
    int64_t begin = (int64_t)j_from + lag;
    int64_t end = (int64_t)j_to + lag;
    if (end > (int64_t)in->out_n) end = (int64_t)in->out_n;
    if (begin < 0) begin = 0;
    s.span = end > begin ? end - begin : 0;
    for (int64_t i = begin; i < end; i += (int64_t)step) {
        int64_t j = i - lag;
        double x = in->near[in->near_frames - 1 - (size_t)j] / 4;
        double y = in->out[i];
        s.cross += x * y;
        s.in_sq += x * x;
        s.out_sq += y * y;
    }
    return s;
}

static inline muse_near_lag_sums_t muse_near_lag_sums(const muse_near_lag_in_t *in, int lag,
                                                      size_t step)
{
    return muse_near_lag_sums_window(in, MUSE_NEAR_SKIP, in->injected, lag, step);
}

static inline float muse_near_lag_corr(muse_near_lag_sums_t s)
{
    return (float)(s.cross / (sqrt(s.in_sq * s.out_sq) + 1e-9));
}

/* Coarse (16-sample grid, every 16th pair), refine (+-16 around the coarse
 * peak, every 4th pair), then a final every-2nd-pair estimate at the peak.
 * Lags with less than MUSE_NEAR_MIN_SPAN of overlap are skipped. Returns
 * the lag; *corr and *gain_db describe the final estimate. If no lag
 * qualifies there is no estimate: it returns 0 with *corr and *gain_db NAN,
 * and the caller must not derive D from it (muse_aec.c checks isfinite). */
static inline int muse_near_lag_search_window(const muse_near_lag_in_t *in, size_t j_from,
                                              size_t j_to, float *corr, float *gain_db)
{
    float best = 0;
    int best_lag = 0;
    int scored = 0;
    for (int lag = MUSE_NEAR_MIN_LAG; lag <= MUSE_NEAR_MAX_LAG; lag += 16) {
        muse_near_lag_sums_t t = muse_near_lag_sums_window(in, j_from, j_to, lag, 16);
        if (t.span < MUSE_NEAR_MIN_SPAN) continue;
        scored++;
        float c = muse_near_lag_corr(t);
        if (fabsf(c) > fabsf(best)) {
            best = c;
            best_lag = lag;
        }
    }
    if (!scored) {
        *corr = NAN;
        *gain_db = NAN;
        return 0;
    }
    int lo = best_lag - 16 > MUSE_NEAR_MIN_LAG ? best_lag - 16 : MUSE_NEAR_MIN_LAG;
    int hi = best_lag + 16 < MUSE_NEAR_MAX_LAG ? best_lag + 16 : MUSE_NEAR_MAX_LAG;
    for (int lag = lo; lag <= hi; lag++) {
        muse_near_lag_sums_t t = muse_near_lag_sums_window(in, j_from, j_to, lag, 4);
        if (t.span < MUSE_NEAR_MIN_SPAN) continue;
        float c = muse_near_lag_corr(t);
        if (fabsf(c) > fabsf(best)) {
            best = c;
            best_lag = lag;
        }
    }
    muse_near_lag_sums_t s = muse_near_lag_sums_window(in, j_from, j_to, best_lag, 2);
    *corr = muse_near_lag_corr(s);
    *gain_db = 20.0f * log10f(fabsf((float)(s.cross / (s.in_sq + 1e-9))) + 1e-9f);
    return best_lag;
}

/* The full-utterance search: input from MUSE_NEAR_SKIP to the end. */
static inline int muse_near_lag_search(const muse_near_lag_in_t *in, float *corr, float *gain_db)
{
    return muse_near_lag_search_window(in, MUSE_NEAR_SKIP, in->injected, corr, gain_db);
}

/* T-7374 review: slide width-sample windows in step-sample steps over input
 * [from, to) and report the largest lag over every window (a late stretch
 * shows as a positive jump) and the smallest corr over windows that do not
 * straddle split (a window across a clean step mixes two alignments, so its
 * corr is low by construction; split = the switch index). Resolution: a late
 * stretch moves a window's lag only when it fills most of the window
 * (>= about 3/4 of width); a shorter one shows only as a corr dent. */
/* T-7375 bench: a window whose best |corr| is below this carries no real
 * alignment (on the device the AFE's AEC onset leaves such windows just after
 * a turn-on, corr ~0), and its best lag is noise; it must not set max_lag. A
 * late stretch long enough to move a window's lag still scores well above
 * it. Such windows still count toward min_corr (that is the dent signal). */
#define MUSE_NEAR_SCAN_ALIGNED 0.5f

typedef struct {
    int max_lag;            /* INT_MIN if no aligned window scored */
    size_t max_lag_from;    /* input start of that window */
    float min_corr;         /* NAN if no non-straddling window scored */
    size_t min_corr_from;
    int windows;            /* windows that scored */
    int unaligned;          /* of those, |corr| < MUSE_NEAR_SCAN_ALIGNED (no max_lag vote) */
} muse_near_lag_scan_t;

static inline muse_near_lag_scan_t muse_near_lag_scan(const muse_near_lag_in_t *in, size_t from,
                                                      size_t to, size_t width, size_t step,
                                                      size_t split)
{
    muse_near_lag_scan_t r = {INT_MIN, 0, NAN, 0, 0, 0};
    if (to > in->injected) to = in->injected;
    for (size_t a = from; a + width <= to; a += step) {
        float corr, gain;
        int lag = muse_near_lag_search_window(in, a, a + width, &corr, &gain);
        if (!isfinite(corr)) continue;
        r.windows++;
        if (!(fabsf(corr) >= MUSE_NEAR_SCAN_ALIGNED)) r.unaligned++;
        else if (lag > r.max_lag) {
            r.max_lag = lag;
            r.max_lag_from = a;
        }
        bool straddles = a < split && split < a + width;
        if (!straddles && !(fabsf(corr) >= fabsf(r.min_corr))) {
            r.min_corr = corr;
            r.min_corr_from = a;
        }
    }
    return r;
}

/* T-7375 review: WHERE in the output stream the alignment changes. Given the
 * lags before (l1) and after (l2) a switch, returns the output position b in
 * [i_from, i_to] that best splits out[] into "carries input i - l1" before b
 * and "carries input i - l2" from b on: it minimises the summed squared
 * error sum_{i<b} e(i, l1) + sum_{i>=b} e(i, l2), e(i, l) = (out[i] -
 * near_at(i - l))^2, where a sample whose input index falls outside
 * [0, injected) counts as 0. One pass, exact to the sample on clean data.
 * With a repeat at an AEC turn-on (l2 > l1 by the repeat length), b is the
 * output position where the re-emitted stretch begins. */
static inline double muse_near_lag_err(const muse_near_lag_in_t *in, size_t i, int lag)
{
    int64_t j = (int64_t)i - lag;
    double x = (j >= 0 && (size_t)j < in->injected) ? in->near[in->near_frames - 1 - (size_t)j] / 4 : 0;
    double d = in->out[i] - x;
    return d * d;
}

static inline size_t muse_near_lag_change_point(const muse_near_lag_in_t *in, int l1, int l2,
                                                size_t i_from, size_t i_to)
{
    if (i_to > in->out_n) i_to = in->out_n;
    if (i_from > i_to) i_from = i_to;
    double cost = 0;   /* all of [i_from, i_to) assigned to l2: b = i_from */
    for (size_t i = i_from; i < i_to; i++) cost += muse_near_lag_err(in, i, l2);
    double best = cost;
    size_t best_b = i_from;
    for (size_t b = i_from; b < i_to; b++) {
        cost += muse_near_lag_err(in, b, l1) - muse_near_lag_err(in, b, l2);
        if (cost < best) {
            best = cost;
            best_b = b + 1;
        }
    }
    return best_b;
}
