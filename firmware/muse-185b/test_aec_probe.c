/* Host unit test for muse_aec_probe.h (T-7375). cc -std=c11 -Wall -Wextra -Werror
 * Drives the real probe state machine (muse_aec_probe_take) through the real
 * turn-on cut (muse_epc1_aec_on_range / _cut / _out_index) over a modelled
 * AFE stream, so the anchor and the window positions are the production ones. */
#include <stdio.h>
#include <string.h>
#include "muse_aec_probe.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { N_IN = 24000, MIN_RMS = 100, RING = 4096 };
static int16_t in[N_IN];
static int16_t ring[RING], scratch[2 * MUSE_AEC_PROBE_N], buf[2048];

static void fill_noise(void)   /* speech-like broadband: smoothed LCG noise */
{
    static int32_t noise[N_IN + 32];
    uint32_t x = 777;
    for (size_t k = 0; k < N_IN + 32; k++) {
        x = x * 1103515245u + 12345u;
        noise[k] = (int32_t)(x >> 16) - 32768;
    }
    for (size_t k = 0; k < N_IN; k++) {
        int64_t acc = 0;
        for (size_t t = 0; t < 32; t++) acc += noise[k + t];
        int64_t v = acc / 32 * 3;
        in[k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

static void fill_tone(double hz)   /* a sustained vowel-like tone */
{
    for (size_t k = 0; k < N_IN; k++) in[k] = (int16_t)(8000 * sin(2 * 3.14159265358979 * hz * k / 16000));
}

static void sm_init(muse_aec_probe_sm_t *p)
{
    memset(p, 0, sizeof *p);
    p->ring = ring;
    p->scratch = scratch;
    p->ring_n = RING;
    p->min_rms = MIN_RMS;
    muse_aec_probe_restart(p);
}

/* Run the modelled AFE (bypassed: output k carries input k + 512; after the
 * turn-on at b_in: output k carries input k; 'invert' flips the post-switch
 * polarity) through the cut and the probe, in fetch chunks. The probe is
 * (re)enabled at output index enable_at and armed when idx0 passes b_in -
 * 1024 (the feed task arms at the turn-on, before B - 512 can go out). */
static muse_aec_probe_status_t run(uint64_t b_in, bool cut, size_t chunk, bool invert,
                                   uint64_t enable_at, muse_aec_probe_result_t *res)
{
    muse_aec_probe_sm_t p;
    sm_init(&p);
    uint64_t from = 0, to = 0;
    if (cut) muse_epc1_aec_on_range(b_in, &from, &to);
    bool enabled = false, armed = false;
    muse_aec_probe_status_t last = MUSE_AEC_PROBE_IDLE;
    for (uint64_t idx0 = 0; idx0 + chunk <= N_IN - 600; idx0 += chunk) {
        size_t at, n;
        from = muse_epc1_cut(idx0, chunk, from, to, &at, &n);
        if (!n) at = SIZE_MAX;
        size_t m = 0;
        for (size_t pos = 0; pos + n < chunk; pos++) {
            uint64_t k = muse_epc1_out_index(idx0, pos, at, n);
            bool after = k >= b_in - 512;
            uint64_t content = after ? k : k + 512;
            int16_t v = in[content];
            buf[m++] = (after && invert) ? (int16_t)-v : v;
        }
        if (!enabled && idx0 >= enable_at) {
            enabled = true;
            muse_aec_probe_restart(&p);
        }
        if (enabled && !armed && idx0 + chunk >= b_in - 1024) {   /* firmware arms only while on */
            armed = true;
            muse_aec_probe_arm(&p, b_in);
        }
        muse_aec_probe_status_t st = muse_aec_probe_take(&p, buf, m, idx0, at, n, res);
        if (st == MUSE_AEC_PROBE_DONE || st == MUSE_AEC_PROBE_INVALID) return st;
        last = st;
    }
    return last;
}

int main(void)
{
    muse_aec_probe_result_t r;
    static const size_t chunks[] = {512, 1024, 480};
    static const uint64_t bs[] = {8192, 9216, 10240};

    /* Broadband near-end: cut off reads a repeat (dup ~1, ctl low); cut on
     * reads none. */
    fill_noise();
    for (size_t c = 0; c < 3; c++) {
        for (size_t b = 0; b < 3; b++) {
            CHECK(run(bs[b], false, chunks[c], false, 0, &r) == MUSE_AEC_PROBE_DONE);
            if (!(r.dup.estimate && r.dup.corr > 0.999f && fabsf(r.ctl.corr) < 0.3f))
                printf("cut off chunk %zu b %llu: dup %.3f ctl %.3f\n", chunks[c],
                       (unsigned long long)bs[b], r.dup.corr, r.ctl.corr);
            CHECK(r.dup.estimate && r.dup.corr > 0.999f && r.ctl.estimate && fabsf(r.ctl.corr) < 0.3f);
            CHECK(run(bs[b], true, chunks[c], false, 0, &r) == MUSE_AEC_PROBE_DONE);
            if (!(r.dup.estimate && fabsf(r.dup.corr) < 0.3f))
                printf("cut on chunk %zu b %llu: dup %.3f\n", chunks[c], (unsigned long long)bs[b], r.dup.corr);
            CHECK(r.dup.estimate && fabsf(r.dup.corr) < 0.3f);
        }
    }

    /* Inverted polarity after the switch: dup is about -1, not a repeat
     * (a signed correlation; abs() would call it one). */
    CHECK(run(8192, false, 512, true, 0, &r) == MUSE_AEC_PROBE_DONE);
    CHECK(r.dup.estimate && r.dup.corr < -0.99f);

    /* A sustained tone fakes a "repeat" even with the cut ON; the control
     * pair reads high too, which is what exposes it. */
    fill_tone(250);
    CHECK(run(8192, true, 512, false, 0, &r) == MUSE_AEC_PROBE_DONE);
    CHECK(r.dup.corr > 0.9f && r.ctl.corr > 0.9f);

    /* Silence: no estimate for either pair, never a fake 1. */
    memset(in, 0, sizeof in);
    CHECK(run(8192, false, 512, false, 0, &r) == MUSE_AEC_PROBE_DONE);
    CHECK(!r.dup.estimate && isnan(r.dup.corr) && !r.ctl.estimate);

    /* Re-enabled right at the re-emit point: the 'before' window predates the
     * enable, so the result is INVALID rather than stale audio from an earlier
     * enable. Enabled well before, it measures normally. */
    fill_noise();
    CHECK(run(8192, false, 512, false, 8192 - 512, &r) == MUSE_AEC_PROBE_INVALID);
    CHECK(run(8192, false, 512, false, 2048, &r) == MUSE_AEC_PROBE_DONE && r.dup.corr > 0.999f);

    /* locate: the cut's dropped indices are skipped. */
    CHECK(muse_aec_probe_locate(7168, 1024, 512, 512, 7680) == 512);   /* T dropped: first kept is B */
    CHECK(muse_aec_probe_locate(7168, 1024, SIZE_MAX, 0, 7680) == 512);
    CHECK(muse_aec_probe_locate(0, 1024, SIZE_MAX, 0, 7680) == SIZE_MAX);

    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("test_aec_probe: all passed\n");
    return 0;
}
