/* Host unit test for muse_near_lag.h (T-7223). cc -std=c11 -Wall -Wextra -Werror */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "muse_near_lag.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { FRAMES = 16000, OUT_CAP = FRAMES + MUSE_NEAR_MAX_LAG };

static int16_t near[FRAMES];
static int16_t out[OUT_CAP];

/* Deterministic speech-like signal: LCG noise through a 32-tap moving
 * average. Its autocorrelation is a triangle about 32 samples wide, like the
 * low-passed energy of real speech, so the 16-sample coarse grid lands within
 * reach of the peak and the per-sample refine must resolve the exact lag. */
static void fill_near(void)
{
    static int32_t noise[FRAMES + 32];
    uint32_t x = 12345;
    for (size_t k = 0; k < FRAMES + 32; k++) {
        x = x * 1103515245u + 12345u;
        noise[k] = (int32_t)(x >> 16) - 32768;
    }
    for (size_t k = 0; k < FRAMES; k++) {
        int64_t acc = 0;
        for (size_t t = 0; t < 32; t++) acc += noise[k + t];
        int64_t v = acc / 32 * 3;   /* ~10k rms; clamp the rare tail */
        near[k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

/* Build the AFE output the bench would save if output i carried input i - lag
 * (at gain 1), with silence where no input maps. */
static size_t make_out(int lag, size_t injected, size_t out_n)
{
    for (size_t i = 0; i < out_n; i++) {
        long j = (long)i - lag;
        out[i] = (j >= 0 && (size_t)j < injected) ? (int16_t)(near[FRAMES - 1 - (size_t)j] / 4) : 0;
    }
    return out_n;
}

static void check_lag(int lag)
{
    muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, 0};
    in.out_n = make_out(lag, FRAMES, OUT_CAP);
    float corr = 0, gain = 0;
    int got = muse_near_lag_search(&in, &corr, &gain);
    if (got != lag) printf("lag %d: got %d (corr %.3f)\n", lag, got, corr);
    CHECK(got == lag);
    CHECK(corr > 0.99f);
    CHECK(gain > -0.1f && gain < 0.1f);
}

int main(void)
{
    fill_near();
    /* Negative lags (D < 0): the old 0..MAX search clamped all of these to 0. */
    check_lag(-1);
    check_lag(-7);
    check_lag(-16);
    check_lag(-333);
    check_lag(MUSE_NEAR_MIN_LAG);
    /* Zero and positive lags still resolve exactly. */
    check_lag(0);
    check_lag(1);
    check_lag(13);
    check_lag(512);
    check_lag(MUSE_NEAR_MAX_LAG);

    /* Index safety: a short injection and a short output buffer never read
     * outside near[] or out[], at either end of the lag range. */
    {
        size_t injected = 9000, out_n = 6000;
        make_out(-100, injected, out_n);
        muse_near_lag_in_t in = {near, FRAMES, injected, out, out_n};
        for (int lag = MUSE_NEAR_MIN_LAG; lag <= MUSE_NEAR_MAX_LAG; lag++) {
            int64_t begin = (int64_t)MUSE_NEAR_SKIP + lag;
            int64_t end = (int64_t)injected + lag;
            if (end > (int64_t)out_n) end = (int64_t)out_n;
            if (begin < end) {
                CHECK(begin >= 0);
                CHECK(end - 1 - lag < (int64_t)injected);   /* last j inside near[] */
                CHECK(begin - lag >= MUSE_NEAR_SKIP);       /* first j past the onset skip */
            }
        }
        float corr = 0, gain = 0;
        int got = muse_near_lag_search(&in, &corr, &gain);
        if (got != -100) printf("short buffers: got %d (corr %.3f)\n", got, corr);
        CHECK(got == -100);
    }

    /* No lag has enough overlap: no estimate (NaN), never a fake D.
     * (a) Short output: every overlap is under MIN_SPAN, some are empty.
     * (b) Short injection: every lag overlaps, but by under MIN_SPAN. */
    {
        muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, 3000};
        make_out(0, FRAMES, in.out_n);
        float corr = 1, gain = 0;
        CHECK(muse_near_lag_search(&in, &corr, &gain) == 0);
        CHECK(isnan(corr) && isnan(gain));
    }
    {
        size_t injected = MUSE_NEAR_SKIP + 1000;
        muse_near_lag_in_t in = {near, FRAMES, injected, out, OUT_CAP};
        make_out(0, injected, OUT_CAP);
        for (int lag = MUSE_NEAR_MIN_LAG; lag <= MUSE_NEAR_MAX_LAG; lag += 16) {
            muse_near_lag_sums_t t = muse_near_lag_sums(&in, lag, 16);
            CHECK(t.span > 0 && t.span < MUSE_NEAR_MIN_SPAN);
        }
        float corr = 1, gain = 0;
        CHECK(muse_near_lag_search(&in, &corr, &gain) == 0);
        CHECK(isnan(corr) && isnan(gain));
    }

    /* Inverted output polarity (gain -1): the |corr| comparison still finds
     * the lag, and the estimate reports the negative sign at 0 dB. */
    {
        int lag = -37;
        make_out(lag, FRAMES, OUT_CAP);
        for (size_t i = 0; i < OUT_CAP; i++) out[i] = (int16_t)-out[i];
        muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, OUT_CAP};
        float corr = 0, gain = 0;
        CHECK(muse_near_lag_search(&in, &corr, &gain) == lag);
        CHECK(corr < -0.99f);
        CHECK(gain > -0.1f && gain < 0.1f);
    }

    /* T-7374 windowed search: output whose alignment jumps at an AEC toggle.
     * Input j at j < switch_j maps to output j + l1, later input to j + l2.
     * Each window must report its own lag, including a short window that
     * starts right at the switch (where a transient would show). */
    {
        static const int cases[][2] = {{-512, 0}, {0, -512}, {0, 256}, {-512, -512}, {0, 0}};
        size_t switch_j = FRAMES / 2;
        for (size_t c = 0; c < sizeof cases / sizeof *cases; c++) {
            int l1 = cases[c][0], l2 = cases[c][1];
            /* A real stream never rewrites earlier output: from output index
             * switch_j + l1 on, it carries input i - l2, skipping input (l2 < l1)
             * or repeating it (l2 > l1). */
            long switch_i = (long)switch_j + l1;
            for (long i = 0; i < OUT_CAP; i++) {
                long j = i - (i < switch_i ? l1 : l2);
                out[i] = (j >= 0 && j < FRAMES) ? (int16_t)(near[FRAMES - 1 - j] / 4) : 0;
            }
            muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, OUT_CAP};
            float corr = 0, gain = 0;
            int before = muse_near_lag_search_window(&in, MUSE_NEAR_SKIP, switch_j, &corr, &gain);
            if (before != l1) printf("case %zu before: got %d want %d\n", c, before, l1);
            CHECK(before == l1 && corr > 0.99f);
            /* The short window holds the skipped/repeated stretch (up to 512 of
             * 4096 samples), so its corr is lower; the lag must still be exact. */
            int shortw = muse_near_lag_search_window(&in, switch_j, switch_j + 4096, &corr, &gain);
            if (shortw != l2) printf("case %zu short: got %d want %d (corr %.3f)\n", c, shortw, l2, corr);
            CHECK(shortw == l2 && corr > 0.8f);
            /* Steady state after the switch: start past the transition. */
            int after = muse_near_lag_search_window(&in, switch_j + 1024, FRAMES, &corr, &gain);
            if (after != l2) printf("case %zu after: got %d want %d\n", c, after, l2);
            CHECK(after == l2 && corr > 0.99f);
        }
        /* The default search equals the window from MUSE_NEAR_SKIP to the end. */
        make_out(-77, FRAMES, OUT_CAP);
        muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, OUT_CAP};
        float c1 = 0, g1 = 0, c2 = 0, g2 = 0;
        CHECK(muse_near_lag_search(&in, &c1, &g1) ==
              muse_near_lag_search_window(&in, MUSE_NEAR_SKIP, FRAMES, &c2, &g2));
        CHECK(c1 == c2 && g1 == g2);
        /* A window too short to score gives no estimate. */
        CHECK(muse_near_lag_search_window(&in, 8000, 8000 + MUSE_NEAR_MIN_SPAN - 1, &c1, &g1) == 0);
        CHECK(isnan(c1));
    }

    /* T-7374 review: a short LATE transient at the switch that returns to 0.
     * Output i carries input i - lag(i), lag = l for i in [sw, sw + t), else
     * base. The old fixed 4096-sample at-switch window reports base (blind);
     * the sliding scan must report the late lag as its max for t >= 1536, and
     * a shorter one must at least dent min_corr. */
    {
        size_t sw = FRAMES / 2;
        static const int tr[][3] = {   /* base, late lag, length */
            {0, 512, 1536}, {0, 1024, 1536}, {0, 512, 2048}, {-512, 0, 1536},
        };
        for (size_t c = 0; c < sizeof tr / sizeof *tr; c++) {
            int base = tr[c][0], l = tr[c][1], t = tr[c][2];
            for (long i = 0; i < OUT_CAP; i++) {
                int lag = (i >= (long)sw && i < (long)sw + t) ? l : base;
                long j = i - lag;
                out[i] = (j >= 0 && j < FRAMES) ? (int16_t)(near[FRAMES - 1 - j] / 4) : 0;
            }
            muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, OUT_CAP};
            float corr = 0, gain = 0;
            int fixed = muse_near_lag_search_window(&in, sw, sw + 4096, &corr, &gain);
            if (t < 2048) CHECK(fixed == base);   /* the blind spot the scan closes */
            muse_near_lag_scan_t r = muse_near_lag_scan(&in, sw - 2048, sw + 4096 + 2048, 2048, 256, sw);
            if (r.max_lag != l) printf("transient %zu: scan max %d want %d\n", c, r.max_lag, l);
            CHECK(r.max_lag == l);
            CHECK(r.windows == 25);
        }
        /* Too short to move any window's lag: it must still dent min_corr. */
        for (long i = 0; i < OUT_CAP; i++) {
            int lag = (i >= (long)sw && i < (long)sw + 512) ? 512 : 0;
            long j = i - lag;
            out[i] = (j >= 0 && j < FRAMES) ? (int16_t)(near[FRAMES - 1 - j] / 4) : 0;
        }
        muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, OUT_CAP};
        muse_near_lag_scan_t r = muse_near_lag_scan(&in, sw - 2048, sw + 4096 + 2048, 2048, 256, sw);
        if (!(r.min_corr < 0.9f)) printf("short transient: min_corr %.3f\n", r.min_corr);
        CHECK(r.min_corr < 0.9f);
        /* A clean step (the real off2on, -512 -> 0) with no transient: max lag
         * is the post-switch 0 and the non-straddling windows stay clean. */
        for (long i = 0; i < OUT_CAP; i++) {
            int lag = i < (long)sw - 512 ? -512 : 0;   /* switch at output sw + l1 */
            long j = i - lag;
            out[i] = (j >= 0 && j < FRAMES) ? (int16_t)(near[FRAMES - 1 - j] / 4) : 0;
        }
        r = muse_near_lag_scan(&in, sw - 2048, sw + 4096 + 2048, 2048, 256, sw);
        if (r.max_lag != 0 || !(r.min_corr > 0.99f)) printf("clean step: max %d min_corr %.3f\n", r.max_lag, r.min_corr);
        CHECK(r.max_lag == 0 && r.min_corr > 0.99f);
    }

    /* T-7375 bench: just after a real turn-on the AFE's AEC onset leaves
     * output with no alignment to the input (device: min corr ~0). Such a
     * window's best lag is noise and must not become max_lag (the device read
     * max D 3376 with corr 0.05). Clean step -512 -> 0 with [sw, sw + 2600)
     * replaced by uncorrelated noise: max_lag stays 0 and the noise windows
     * are counted as unaligned, while min_corr still shows the dent. */
    {
        size_t sw = FRAMES / 2;
        uint32_t x = 12345;
        for (long i = 0; i < OUT_CAP; i++) {
            int lag = i < (long)sw - 512 ? -512 : 0;
            long j = i - lag;
            out[i] = (j >= 0 && j < FRAMES) ? (int16_t)(near[FRAMES - 1 - j] / 4) : 0;
            if (i >= (long)sw && i < (long)sw + 2600) {
                x = x * 1103515245u + 12345u;
                out[i] = (int16_t)((int)((x >> 16) & 0x7fff) - 0x4000) / 4;
            }
        }
        muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, OUT_CAP};
        muse_near_lag_scan_t r = muse_near_lag_scan(&in, sw - 2048, sw + 4096 + 2048, 2048, 256, sw);
        printf("onset noise: max %d min_corr %.3f windows %d unaligned %d\n", r.max_lag,
               r.min_corr, r.windows, r.unaligned);
        /* A half-noise window can move the fine search by a sample (+-1 at
         * corr 0.6-0.7), far below the scan's resolution for late stretches;
         * without the floor the max is a noise lag in the thousands. */
        CHECK(r.max_lag >= 0 && r.max_lag <= 2);
        CHECK(r.unaligned > 0);
        CHECK(r.min_corr < 0.9f);
    }

    /* PR #31 carry-over: a scan where no window scores (too little output)
     * reports no estimate, never a fake lag: removing the NaN skip fails this. */
    {
        make_out(0, FRAMES, OUT_CAP);
        muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, 3000};   /* out ends before any window */
        muse_near_lag_scan_t r = muse_near_lag_scan(&in, 4000, 12000, 2048, 256, 8000);
        CHECK(r.windows == 0 && r.max_lag == INT_MIN && isnan(r.min_corr));
    }

    /* T-7375 review: the change point locates the repeat in the OUTPUT
     * stream. Off2on as measured: output i carries input i + 512 before the
     * repeat, input i from it on; the repeat starts at output sw - 512 for a
     * switch at input sw. The estimator must return exactly that, and a
     * stream stepped at sw must return sw (so the two anchors differ). */
    {
        size_t sw = FRAMES / 2;
        static const long steps[] = {(long)(FRAMES / 2) - 512, (long)(FRAMES / 2)};
        for (size_t c = 0; c < 2; c++) {
            long b = steps[c];
            for (long i = 0; i < OUT_CAP; i++) {
                long j = i < b ? i + 512 : i;
                out[i] = (j >= 0 && j < FRAMES) ? (int16_t)(near[FRAMES - 1 - j] / 4) : 0;
            }
            muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, OUT_CAP};
            size_t got = muse_near_lag_change_point(&in, -512, 0, sw - 4096, sw + 4096);
            if ((long)got != b) printf("change point: got %zu want %ld\n", got, b);
            CHECK((long)got == b);
        }
    }

    /* Independent reference: exhaustive search (every lag, every pair) must
     * agree with the coarse/refine search on the speech-like fixture. */
    {
        static const int lags[] = {-513, 0, 7, 3000};
        for (size_t c = 0; c < sizeof lags / sizeof *lags; c++) {
            make_out(lags[c], FRAMES, OUT_CAP);
            muse_near_lag_in_t in = {near, FRAMES, FRAMES, out, OUT_CAP};
            float best = 0;
            int ref = 0;
            for (int lag = MUSE_NEAR_MIN_LAG; lag <= MUSE_NEAR_MAX_LAG; lag++) {
                muse_near_lag_sums_t t = muse_near_lag_sums(&in, lag, 1);
                if (t.span < MUSE_NEAR_MIN_SPAN) continue;
                float cr = muse_near_lag_corr(t);
                if (fabsf(cr) > fabsf(best)) { best = cr; ref = lag; }
            }
            float corr = 0, gain = 0;
            int got = muse_near_lag_search(&in, &corr, &gain);
            if (got != ref) printf("reference lag %d: search %d exhaustive %d\n", lags[c], got, ref);
            CHECK(got == ref && ref == lags[c]);
        }
    }

    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("test_near_lag: all passed\n");
    return 0;
}
