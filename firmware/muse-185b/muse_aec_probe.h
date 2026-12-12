/* AEC turn-on repeat probe (T-7375). Pure C, host-tested by test_aec_probe.c.
 *
 * When the AEC turns on mid-stream the AFE re-emits the last 512 samples at
 * output indices [B - 512, B) (muse_epc1_aec_on_range). With the cut off the
 * emitted stream holds the same input twice: the 512 emitted samples before
 * the re-emit point T = B - 512 carry inputs B - 512..B - 1, and so do the
 * 512 after it. With the cut on, the 512 after it are fresh. The probe
 * correlates those two stretches of the EMITTED stream (dup), and, as a
 * control, the two DISTINCT stretches [T + 512, T + 1024) and
 * [T + 1024, T + 1536) (ctl): a sustained tone or vowel makes distinct
 * windows correlate too, so dup only means a repeat when ctl is low. Only
 * numbers leave the probe; no samples are logged.
 *
 * How to read it (bench item 4):
 * - A repeat exactly at [B - 512, B): cut off reads dup ~1, cut on reads low.
 *   A repeat starting at s in (B - 512, B] reads about (B - s) / 512 with the
 *   cut off; one starting before B - 512 reads low both ways while the stream
 *   still repeats and has a gap. So a low dup with the cut ON means nothing
 *   unless the cut-OFF dup was ~1.
 * - Source: a broadband near-end sound at reply start (pink noise, or a
 *   sustained "shhh"), not speech or tones. Below min_rms on either side
 *   (nobody making sound) there is no estimate.
 * - Decision, over at least 5 estimated turn-ons per state: cut off, median
 *   dup >= 0.9 with ctl <= 0.3; then cut on, median dup <= 0.3.
 */
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "muse_epc1.h"

enum { MUSE_AEC_PROBE_N = 512 };

typedef struct {
    bool estimate;     /* false: a stretch was below min_rms */
    float corr;        /* signed normalised cross-correlation, NAN without estimate */
    float rms_a, rms_b;
} muse_aec_probe_t;

static inline muse_aec_probe_t muse_aec_probe_dup(const int16_t *a, const int16_t *b, size_t n,
                                                  float min_rms)
{
    muse_aec_probe_t r = {false, NAN, 0, 0};
    if (!n) return r;
    double xy = 0, xx = 0, yy = 0;
    for (size_t i = 0; i < n; i++) {
        double x = a[i], y = b[i];
        xy += x * y;
        xx += x * x;
        yy += y * y;
    }
    r.rms_a = (float)sqrt(xx / (double)n);
    r.rms_b = (float)sqrt(yy / (double)n);
    if (r.rms_a < min_rms || r.rms_b < min_rms) return r;
    r.estimate = true;
    r.corr = (float)(xy / sqrt(xx * yy));
    return r;
}

/* The probe's state over the emitted stream. ring (ring_n samples) and
 * scratch (2 * MUSE_AEC_PROBE_N) are caller-owned. */
typedef struct {
    int16_t *ring, *scratch;
    size_t ring_n;
    float min_rms;
    uint64_t emitted;      /* samples taken since the struct was set up */
    uint64_t valid_from;   /* first emitted position from the current enable */
    uint64_t target;       /* re-emit point T (output index) */
    uint64_t q;            /* emitted position of the first sample with index >= T */
    bool armed;
} muse_aec_probe_sm_t;

typedef enum { MUSE_AEC_PROBE_IDLE, MUSE_AEC_PROBE_WAIT, MUSE_AEC_PROBE_DONE,
               MUSE_AEC_PROBE_INVALID } muse_aec_probe_status_t;

typedef struct {
    muse_aec_probe_t dup, ctl;
} muse_aec_probe_result_t;

/* The probe was (re)enabled: nothing before this point may be used. */
static inline void muse_aec_probe_restart(muse_aec_probe_sm_t *p)
{
    p->valid_from = p->emitted;
    p->armed = false;
    p->q = UINT64_MAX;
}

/* An AEC turn-on at input index b_in: probe the re-emit point B - 512. */
static inline void muse_aec_probe_arm(muse_aec_probe_sm_t *p, uint64_t b_in)
{
    uint64_t to;
    muse_epc1_aec_on_range(b_in, &p->target, &to);
    p->q = UINT64_MAX;
    p->armed = true;
}

/* The emitted position of the first sample whose output index is >= target
 * in a result [idx0, ...) of count samples after a cut (at, n), or SIZE_MAX. */
static inline size_t muse_aec_probe_locate(uint64_t idx0, size_t count, size_t at, size_t n,
                                           uint64_t target)
{
    for (size_t pos = 0; pos < count; pos++) {
        if (muse_epc1_out_index(idx0, pos, at, n) >= target) return pos;
    }
    return SIZE_MAX;
}

/* Take one emitted (post-cut) result of count samples whose output indices
 * start at idx0, with a cut (at, n) or none (at = SIZE_MAX, n = 0). Returns
 * DONE with *out filled once 3 * N samples past the re-emit point are out,
 * INVALID if the needed window predates the enable or left the ring. */
static inline muse_aec_probe_status_t muse_aec_probe_take(muse_aec_probe_sm_t *p,
                                                          const int16_t *s, size_t count,
                                                          uint64_t idx0, size_t at, size_t n,
                                                          muse_aec_probe_result_t *out)
{
    const uint64_t N = MUSE_AEC_PROBE_N;
    if (p->armed && p->q == UINT64_MAX) {
        size_t pos = muse_aec_probe_locate(idx0, count, at, n, p->target);
        if (pos != SIZE_MAX) p->q = p->emitted + pos;
    }
    for (size_t i = 0; i < count; i++) p->ring[(p->emitted + i) % p->ring_n] = s[i];
    p->emitted += count;
    if (!p->armed) return MUSE_AEC_PROBE_IDLE;
    if (p->q == UINT64_MAX || p->emitted < p->q + 3 * N) return MUSE_AEC_PROBE_WAIT;
    uint64_t q = p->q;
    p->armed = false;
    p->q = UINT64_MAX;
    if (q < p->valid_from + N || p->emitted - (q - N) > p->ring_n) return MUSE_AEC_PROBE_INVALID;
    for (size_t i = 0; i < 2 * N; i++) p->scratch[i] = p->ring[(q - N + i) % p->ring_n];
    out->dup = muse_aec_probe_dup(p->scratch, p->scratch + N, N, p->min_rms);
    for (size_t i = 0; i < 2 * N; i++) p->scratch[i] = p->ring[(q + N + i) % p->ring_n];
    out->ctl = muse_aec_probe_dup(p->scratch, p->scratch + N, N, p->min_rms);
    return MUSE_AEC_PROBE_DONE;
}
