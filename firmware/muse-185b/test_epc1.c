/* Host unit test for muse_epc1.h (T-6391). cc -std=c11 -Wall -Wextra -Werror */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "muse_epc1.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define RATE 16000u
#define MS 1000000ull
#define CHUNK_NS (20 * MS)

/* echo-prismatic test-data/audio-frame/v1.hex: the 40-byte header, then PCM 1, 32767. */
static const char *GOLDEN =
    "4550433101280100efcdab89674523012a00000000000000002f68590000000015cd0bdcacc66c18"
    "0100ff7f";

static void golden_header(void)
{
    uint8_t want[44], got[44];
    for (size_t i = 0; i < sizeof(want); i++) {
        unsigned b;
        sscanf(GOLDEN + 2 * i, "%2x", &b);
        want[i] = (uint8_t)b;
    }
    muse_epc1_header(got, MUSE_EPC1_FLAG_SYNTHETIC, 0x0123456789abcdefull, 42,
                     1500000000ull, 0x186cc6acdc0bcd15ll);
    got[40] = 0x01; got[41] = 0x00; got[42] = 0xff; got[43] = 0x7f;
    CHECK(memcmp(want, got, sizeof(want)) == 0);
}

/* 256-sample capture blocks stamped at the source; the consumer looks them up
 * however late it runs: a 900 ms stall (far past any fixed bound) changes no
 * stamp, because the stamp travels with the samples. */
static void map_survives_any_backlog(void)
{
    muse_epc1_map_t m;
    muse_epc1_map_init(&m, RATE);
    for (uint64_t b = 0; b < 40; b++) muse_epc1_map_push(&m, b * 256, 1000000 + (int64_t)b * 16000);
    /* consumer wakes 900 ms late and reads 320-sample chunks */
    for (uint64_t k = 0; k < 30; k++) {
        uint64_t idx = k * 320;
        int64_t t = muse_epc1_map_lookup(&m, idx);
        CHECK(t == 1000000 + (int64_t)(idx * 1000000 / RATE));
    }
}

/* A capture block lost to a full ring: indices stay contiguous but time jumps;
 * the next block's own anchor carries the jump. */
static void map_capture_gap(void)
{
    muse_epc1_map_t m;
    muse_epc1_map_init(&m, RATE);
    muse_epc1_map_push(&m, 0, 1000000);
    muse_epc1_map_push(&m, 256, 1016000 + 64000);   /* 4 blocks dropped before it */
    CHECK(muse_epc1_map_lookup(&m, 255) == 1000000 + 255 * 1000000 / RATE);
    CHECK(muse_epc1_map_lookup(&m, 256) == 1080000);
}

/* AFE-side loss: the output index runs behind the input index, so a sample is
 * mapped to an anchor at or before its true one (early, never late). */
static void map_afe_loss_is_early(void)
{
    muse_epc1_map_t m;
    muse_epc1_map_init(&m, RATE);
    for (uint64_t b = 0; b < 8; b++) muse_epc1_map_push(&m, b * 512, 1000000 + (int64_t)b * 32000);
    /* AFE dropped input block 2 (512 samples): output sample 1024 is really input 1536 */
    int64_t stamped = muse_epc1_map_lookup(&m, 1024);
    int64_t truth = 1000000 + 3 * 32000;
    CHECK(stamped <= truth);
}

static void map_unknown_cases(void)
{
    muse_epc1_map_t m;
    muse_epc1_map_init(&m, RATE);
    CHECK(muse_epc1_map_lookup(&m, 0) == MUSE_EPC1_UNKNOWN);   /* empty */
    for (uint64_t b = 0; b < MUSE_EPC1_MAP_DEPTH + 5; b++) muse_epc1_map_push(&m, b * 256, (int64_t)b);
    CHECK(muse_epc1_map_first(&m) == 5 * 256);                 /* oldest overwritten */
    CHECK(muse_epc1_map_lookup(&m, 10) == MUSE_EPC1_UNKNOWN);   /* its anchor is gone */
    muse_epc1_map_clear(&m);
    CHECK(muse_epc1_map_first(&m) == UINT64_MAX);
}

/* Reads whose start jitters inside the DMA window: anchors settle onto the
 * tightest lower bound, stay never-late, and a real gap shows up as a gap. */
static void anchor_settles_and_never_late(void)
{
    const int64_t dma = 45000, blk = 16000;
    int64_t prev = INT64_MIN;
    for (int k = 0; k < 200; k++) {
        int64_t truth = 1000000 + (int64_t)k * blk + (k >= 100 ? 300000 : 0);   /* 300 ms lost at k=100 */
        int64_t start = truth + (k % 4) * 9000;   /* read issued 0-27 ms after its first sample */
        int64_t a = muse_epc1_anchor(prev, start, dma, blk);
        CHECK(a <= truth);
        if (k > 8 && (k < 100 || k > 108)) CHECK(a - prev == blk);   /* jitter gone once settled */
        if (k == 100) CHECK(a - prev > blk);              /* the gap is visible */
        prev = a;
    }
}

/* ESP-IDF 6.0.1 I2S RX driver model (esp_driver_i2s/i2s_common.c), at the
 * board's 4 x 160-frame DMA and the capture task's 256-frame reads: the DMA
 * fills its buffers in a ring; each completed buffer is queued (depth
 * desc_num - 1, the ISR drops the oldest when full); a read takes queued
 * buffers in order and keeps a partly read one for the next read, unless
 * abandon_held (the 6.0.1 rule) drops it while at most one queue slot is free. */
enum { DRV_DESC = 4, DRV_FR = 160, DRV_QCAP = DRV_DESC - 1, DRV_READ = 256 };
#define DRV_NS_PER_FRAME 62500ll   /* 16 kHz */
typedef struct {
    int64_t t_ns, next_frame;
    int64_t buf[DRV_DESC][DRV_FR];   /* index of the frame each slot holds */
    int q[DRV_QCAP], qh, qn, cur, rw;
    bool abandon_held;
} drv_t;

static void drv_dma(drv_t *d, int64_t until_ns)
{
    while ((d->next_frame + 1) * DRV_NS_PER_FRAME <= until_ns) {
        int64_t n = d->next_frame++;
        int b = (int)((n / DRV_FR) % DRV_DESC);
        d->buf[b][n % DRV_FR] = n;
        if (n % DRV_FR == DRV_FR - 1) {
            if (d->qn == DRV_QCAP) { d->qh = (d->qh + 1) % DRV_QCAP; d->qn--; }
            d->q[(d->qh + d->qn) % DRV_QCAP] = b;
            d->qn++;
        }
    }
    if (until_ns > d->t_ns) d->t_ns = until_ns;
}

static void drv_read(drv_t *d, int64_t *out, int n)
{
    while (n > 0) {
        drv_dma(d, d->t_ns);
        if (d->rw == DRV_FR || d->cur < 0 || (d->abandon_held && DRV_QCAP - d->qn <= 1)) {
            while (d->qn == 0) drv_dma(d, (d->next_frame + 1) * DRV_NS_PER_FRAME);   /* blocks */
            d->cur = d->q[d->qh];
            d->qh = (d->qh + 1) % DRV_QCAP;
            d->qn--;
            d->rw = 0;
        }
        int k = DRV_FR - d->rw;
        if (k > n) k = n;
        for (int i = 0; i < k; i++) *out++ = d->buf[d->cur][d->rw + i];
        d->rw += k;
        n -= k;
    }
}

/* Reads with random gaps (mostly short, some stalls up to 150 ms) against the
 * driver model; every sample's stamp (anchor + offset) is compared with when
 * it was heard. Returns the number of late samples; *backward counts reads
 * where audio went back in time. */
static long drv_late_samples(bool abandon_held, int64_t dma_us, long *backward)
{
    uint32_t lcg = 12345;
    long late = 0;
    *backward = 0;
    for (int run = 0; run < 24; run++) {
        drv_t d;
        memset(&d, 0, sizeof(d));
        for (int b = 0; b < DRV_DESC; b++)
            for (int i = 0; i < DRV_FR; i++) d.buf[b][i] = -1000000;
        d.cur = -1;
        d.abandon_held = abandon_held;
        drv_dma(&d, (int64_t)run * 1300000);
        int64_t prev = INT64_MIN, out[DRV_READ];
        for (int k = 0; k < 1500; k++) {
            int64_t read_start_us = d.t_ns / 1000;
            drv_read(&d, out, DRV_READ);
            prev = muse_epc1_anchor(prev, read_start_us, dma_us,
                                    (int64_t)DRV_READ * 1000000 / RATE);
            if (k > 2) {
                for (int j = 0; j < DRV_READ; j++) {
                    if (prev * 1000 + j * DRV_NS_PER_FRAME > out[j] * DRV_NS_PER_FRAME) late++;
                    if (j && out[j] < out[j - 1]) (*backward)++;
                }
            }
            lcg = lcg * 1103515245u + 12345u;
            uint32_t r = (lcg >> 8) % 100, v = lcg >> 4;
            int64_t gap_us = r < 70 ? v % 3000 : r < 90 ? v % 30000 : v % 150000;
            d.t_ns += gap_us * 1000;
        }
    }
    return late;
}

/* T-6895: the held-tail reorder never happens on 6.0.1, so the 45 ms bound
 * holds with its margin to spare; without the abandon rule it does happen and
 * the margin does not absorb it. */
static void anchor_vs_idf_rx_driver(void)
{
    long back;
    CHECK(drv_late_samples(true, 45000, &back) == 0);
    CHECK(back == 0);
    CHECK(drv_late_samples(true, 40000, &back) == 0);   /* the margin is unused */
    CHECK(drv_late_samples(false, 45000, &back) > 0);   /* why the rule matters */
    CHECK(back > 0);
}

static void clock_rules(void)
{
    muse_epc1_clock_t c;
    muse_epc1_clock_init(&c);
    /* source stamps pass through */
    CHECK(muse_epc1_clock_step(&c, (int64_t)(100 * MS), CHUNK_NS, 300 * MS) == 100 * MS);
    /* never after arrival - chunk */
    CHECK(muse_epc1_clock_step(&c, (int64_t)(400 * MS), CHUNK_NS, 300 * MS) == 280 * MS);
    /* strictly increasing even if a source stamp jitters backwards */
    CHECK(muse_epc1_clock_step(&c, (int64_t)(270 * MS), CHUNK_NS, 400 * MS) == 280 * MS + 1);
    /* unknown: previous + chunk, capped, and counted */
    uint64_t prev = 280 * MS + 1;
    CHECK(muse_epc1_clock_step(&c, -1, CHUNK_NS, 500 * MS) == prev + CHUNK_NS);
    CHECK(muse_epc1_clock_step(&c, -1, CHUNK_NS, 320 * MS) == prev + CHUNK_NS + 1);
    CHECK(c.unknown == 2);
    /* first frame unknown: arrival - chunk */
    muse_epc1_clock_init(&c);
    CHECK(muse_epc1_clock_step(&c, -1, CHUNK_NS, 50 * MS) == 30 * MS);
    muse_epc1_clock_init(&c);
    CHECK(muse_epc1_clock_step(&c, -1, CHUNK_NS, 5 * MS) == 0);
}

/* T-7375: a frame whose stamp is lifted above its known source stamp counts
 * as lifted (late); a capped or exact one does not. */
static void clock_counts_lifts(void)
{
    muse_epc1_clock_t c;
    muse_epc1_clock_init(&c);
    uint64_t chunk = 20 * MS;
    CHECK(muse_epc1_clock_step(&c, (int64_t)(100 * MS), chunk, 1000 * MS) == 100 * MS);
    CHECK(c.lifted == 0);
    /* Source at or before the previous stamp (a backwards step): the clock
     * lifts it to prev + 1, later than its source stamp. */
    CHECK(muse_epc1_clock_step(&c, (int64_t)(95 * MS), chunk, 1000 * MS) == 100 * MS + 1);
    CHECK(c.lifted == 1);
    /* A normal forward step, and a forward jump, are not lifts. */
    CHECK(muse_epc1_clock_step(&c, (int64_t)(140 * MS), chunk, 1000 * MS) == 140 * MS);
    CHECK(muse_epc1_clock_step(&c, (int64_t)(192 * MS), chunk, 1000 * MS) == 192 * MS);
    CHECK(c.lifted == 1);
    /* Capped by arrival (earlier than src) is not a lift. */
    CHECK(muse_epc1_clock_step(&c, (int64_t)(900 * MS), chunk, 500 * MS) == 480 * MS);
    CHECK(c.lifted == 1);
    /* Unknown source is never counted as a lift. */
    muse_epc1_clock_step(&c, -1, chunk, 1000 * MS);
    CHECK(c.lifted == 1 && c.unknown == 1);
}

/* T-7375: the drop range [from, to) against fetched results. */
static void cut_at_aec_on(void)
{
    size_t at, n;
    /* Inside one result. */
    CHECK(muse_epc1_cut(1000, 1024, 1200, 1712, &at, &n) == 1712 && at == 200 && n == 512);
    /* At the start of a result. */
    CHECK(muse_epc1_cut(1200, 1024, 1200, 1712, &at, &n) == 1712 && at == 0 && n == 512);
    /* Runs past the end: drop the tail now, carry the rest. */
    CHECK(muse_epc1_cut(1000, 512, 1200, 1712, &at, &n) == 1512 && at == 200 && n == 312);
    CHECK(muse_epc1_cut(1512, 512, 1512, 1712, &at, &n) == 1712 && at == 0 && n == 200);
    /* Range wholly after this result: nothing now, keep it. */
    CHECK(muse_epc1_cut(0, 512, 1200, 1712, &at, &n) == 1200 && n == 0);
    /* Range wholly before (expired, e.g. after a reset): nothing, used up. */
    CHECK(muse_epc1_cut(4096, 512, 1200, 1712, &at, &n) == 1712 && n == 0);
    /* Empty range. */
    CHECK(muse_epc1_cut(0, 512, 300, 300, &at, &n) == 300 && n == 0);
    /* Stamp index after the cut: position p maps to idx0 + p + (p >= at ? n : 0),
     * so the first kept sample after the cut carries index 'to'. */
    muse_epc1_cut(1000, 1024, 1200, 1712, &at, &n);
    size_t p = at;   /* first sample left at the cut position */
    CHECK(1000 + p + (p >= at ? n : 0) == 1712);
    CHECK(1000 + (at - 1) + ((at - 1) >= at ? n : 0) == 1199);
}

/* T-7375 review: the whole turn-on path with the real helpers. A modelled
 * AFE stream with the measured behaviour (bypassed: output k carries input
 * k + 512; after the turn-on at input b_in: output k carries input k) is
 * fetched in chunks, cut with muse_epc1_aec_on_range + muse_epc1_cut and
 * stamped with muse_epc1_out_index. What is sent must carry consecutive
 * inputs (no repeat, no gap) and no stamp index may exceed its content
 * (never late); after the switch stamps are exact. The pre-review anchor
 * [b_in, b_in + 512) must fail this. */
static uint64_t afe_content(uint64_t k, uint64_t b_in)
{
    return k < b_in - 512 ? k + 512 : k;   /* repeat: outputs [b_in-512, b_in) */
}

static unsigned s_pipeline_emptied;   /* chunks the cut removed entirely */

static int run_pipeline(uint64_t b_in, size_t chunk, bool old_anchor, uint64_t *sent_n)
{
    s_pipeline_emptied = 0;
    uint64_t from, to;
    muse_epc1_aec_on_range(b_in, &from, &to);
    if (old_anchor) {
        from = b_in;
        to = b_in + 512;
    }
    int bad = 0;
    uint64_t prev_content = UINT64_MAX;
    uint64_t sent = 0;
    for (uint64_t idx0 = 0; idx0 < b_in + 8192; idx0 += chunk) {
        size_t at, n;
        from = muse_epc1_cut(idx0, chunk, from, to, &at, &n);
        if (!n) at = SIZE_MAX;
        if (n == chunk) s_pipeline_emptied++;
        for (size_t pos = 0; pos + n < chunk; pos++) {
            /* buffer position pos after the cut: original position */
            size_t orig = pos >= at ? pos + n : pos;
            uint64_t k = idx0 + orig;
            uint64_t content = afe_content(k, b_in);
            uint64_t stamp_idx = muse_epc1_out_index(idx0, pos, at, n);
            if (stamp_idx != k) bad++;                         /* lookup sees the right index */
            if (stamp_idx > content) bad++;                    /* never late */
            if (k >= b_in && stamp_idx != content) bad++;      /* exact after the switch */
            if (prev_content != UINT64_MAX && content != prev_content + 1) bad++;   /* no repeat/gap */
            prev_content = content;
            sent++;
        }
    }
    *sent_n = sent;
    return bad;
}

/* T-7375 bench + HO ruling: the READ PATH. muse_aec_take fetches a result,
 * applies the cut and returns what is left; muse_audio_read loops over takes
 * and returns ESP_FAIL on a 0 take ('if (!ready) return ESP_FAIL'). On the
 * device a cut that emptied a whole result (fetch 512) returned 0 and failed
 * the read at every AEC turn-on. This models both, with the fix (an emptied
 * result is refetched, never returned) switchable so the no-refetch take
 * must fail here rather than on a bench. */
typedef struct {
    uint64_t next_idx0;   /* output index of the next AFE result */
    size_t fetch;         /* AFE result size */
    uint64_t from, to;    /* pending drop range */
    bool refetch;         /* the fix */
    unsigned fetched;
} take_model_t;

static size_t model_take(take_model_t *m, uint64_t *first_idx, size_t *at_out, size_t *n_out)
{
    for (;;) {
        uint64_t idx0 = m->next_idx0;
        m->next_idx0 += m->fetch;
        m->fetched++;
        size_t at, n;
        m->from = muse_epc1_cut(idx0, m->fetch, m->from, m->to, &at, &n);
        size_t count = m->fetch - n;
        *first_idx = idx0;
        *at_out = n ? at : SIZE_MAX;
        *n_out = n;
        if (!count && m->refetch) continue;   /* muse_aec_take: goto refetch */
        return count;
    }
}

/* muse_audio_read(frames): 0 = ESP_OK, -1 = ESP_FAIL. What is delivered must
 * carry consecutive output indices except for the dropped [drop_from,
 * drop_to), which never appears. */
static int model_read(take_model_t *m, size_t frames, uint64_t drop_from, uint64_t drop_to,
                      uint64_t *expect, int *bad)
{
    while (frames) {
        uint64_t idx0;
        size_t at, n;
        size_t ready = model_take(m, &idx0, &at, &n);
        if (!ready) return -1;   /* muse_audio_read: if (!ready) return ESP_FAIL */
        for (size_t pos = 0; pos < ready; pos++) {
            if (*expect == drop_from) *expect = drop_to;
            if (muse_epc1_out_index(idx0, pos, at, n) != *expect) (*bad)++;
            (*expect)++;
        }
        frames -= ready < frames ? ready : frames;
    }
    return 0;
}

/* Sweep the 512-sample drop against result boundaries: exactly one whole
 * result, one sample short of it on either side, and spanning two results,
 * at fetch 512 and other sizes. Reads come in 320-sample chunks (20 ms, the
 * voice task's size). With the refetch no read fails and nothing repeats or
 * goes missing; without it the whole-result case must fail. */
static void aec_on_read_path(void)
{
    static const size_t fetches[] = {512, 480, 1024, 256};
    unsigned failed_without = 0;
    for (size_t f = 0; f < sizeof fetches / sizeof *fetches; f++) {
        size_t fetch = fetches[f];
        uint64_t base = 8 * fetch;   /* a result boundary well past the start */
        const int64_t offs[] = {0, 1, -1, (int64_t)fetch / 2, (int64_t)fetch - 1};
        for (size_t o = 0; o < sizeof offs / sizeof *offs; o++) {
            uint64_t drop_from = (uint64_t)((int64_t)base + offs[o]);
            uint64_t drop_to = drop_from + MUSE_EPC1_AEC_ON_REPEAT;
            for (int fix = 1; fix >= 0; fix--) {
                take_model_t m = {0, fetch, drop_from, drop_to, fix != 0, 0};
                uint64_t expect = 0;
                int bad = 0, read_fails = 0;
                for (int r = 0; r < 64; r++) read_fails += model_read(&m, 320, drop_from, drop_to, &expect, &bad) != 0;
                if (fix) {
                    if (read_fails || bad) printf("read path fetch %zu drop %llu: %d fails %d bad\n", fetch,
                                             (unsigned long long)drop_from, read_fails, bad);
                    CHECK(read_fails == 0 && bad == 0);
                } else if (read_fails) {
                    failed_without++;
                    /* only a drop that contains a whole result can empty one */
                    uint64_t first_whole = (drop_from + fetch - 1) / fetch * fetch;
                    CHECK(first_whole + fetch <= drop_to);
                }
            }
        }
    }
    /* the device case (fetch 512, drop on a result boundary) and fetch 256
     * (two whole results) fail without the refetch */
    CHECK(failed_without >= 2);
}

static void aec_on_pipeline(void)
{
    static const size_t chunks[] = {512, 1024, 480, 333};
    static const uint64_t bs[] = {4096, 5120, 4000 + 1024};
    for (size_t c = 0; c < sizeof chunks / sizeof *chunks; c++) {
        for (size_t b = 0; b < sizeof bs / sizeof *bs; b++) {
            uint64_t sent;
            int bad = run_pipeline(bs[b], chunks[c], false, &sent);
            if (bad) printf("pipeline chunk %zu b_in %llu: %d bad\n", chunks[c],
                            (unsigned long long)bs[b], bad);
            CHECK(bad == 0);
            /* exactly the 512 repeated samples were removed */
            uint64_t total = ((bs[b] + 8192 + chunks[c] - 1) / chunks[c]) * chunks[c];
            CHECK(sent == total - 512);
            /* T-7375 bench: at the device's fetch of 512 with B on the feed
             * grid the cut removes one WHOLE result. The taker must then
             * fetch again (muse_aec_take: goto refetch), never return 0,
             * which muse_audio_read treats as a failed read; returning 0
             * stopped capture at every turn-on on the device. */
            if (chunks[c] == 512 && bs[b] % 512 == 0) CHECK(s_pipeline_emptied == 1);
            CHECK(run_pipeline(bs[b], chunks[c], true, &sent) > 0);   /* old anchor is wrong */
        }
    }
    CHECK(muse_epc1_out_index(1000, 10, SIZE_MAX, 0) == 1010);
    CHECK(muse_epc1_out_index(1000, 10, 5, 512) == 1522);
    uint64_t from, to;
    muse_epc1_aec_on_range(8192, &from, &to);
    CHECK(from == 7680 && to == 8192);
}

int main(void)
{
    golden_header();
    map_survives_any_backlog();
    map_capture_gap();
    map_afe_loss_is_early();
    map_unknown_cases();
    anchor_settles_and_never_late();
    anchor_vs_idf_rx_driver();
    clock_rules();
    clock_counts_lifts();
    cut_at_aec_on();
    aec_on_pipeline();
    aec_on_read_path();
    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("test_epc1: all passed\n");
    return 0;
}
