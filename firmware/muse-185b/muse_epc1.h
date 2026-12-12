/*
 * EPC1 stamped-audio frames for the Mote uplink (ADR-251 B4, ADR-253
 * Amendment 1; T-6391). Pure C, no ESP-IDF: host-tested by test_epc1.c
 * against echo-prismatic test-data/audio-frame/v1.hex.
 *
 * Layout v1, little-endian, 40 bytes, then the PCM unchanged:
 *   0 magic "EPC1" | 4 version 1 | 5 hdr_len 40 | 6 flags u16 |
 *   8 epoch u64 | 16 seq u64 | 24 mono_ns u64 | 32 wall_unix_ns i64 (0 = unknown)
 *
 * Capture clock. mono_ns must be the time of the frame's FIRST sample and
 * never later than it. Stamps are taken at the source: the codec read (the
 * only place where latency is bounded, by the I2S DMA) stamps each block,
 * and sample-index maps (muse_epc1_map_t) carry those stamps through the
 * capture ring and the AFE, however long the audio waits there. A sample's
 * stamp is its block's stamp plus its offset at the nominal rate. Two
 * assumptions remain, both stated where they are used:
 *   - the I2S sample clock and esp_timer share the 40 MHz crystal (ESP32-S3),
 *     so offsets at the nominal rate do not drift late;
 *   - the AFE emits its output in input order, one output sample per input
 *     sample, and only ever loses input (never invents it). A loss makes the
 *     output index run behind the input index, which maps a sample to an
 *     EARLIER stamp: early is allowed, late is not. One measured exception
 *     on the Mote's ESP-SR AFE: turning the AEC on mid-stream re-emits the
 *     last 512 samples (T-7374); the firmware drops those output indices
 *     (muse_epc1_cut, T-7375) so the assumption holds for what is sent.
 *     Turning it off skips 512 input samples, a loss of the allowed kind (a
 *     known 32 ms audio splice at reply end).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MUSE_EPC1_HEADER_LEN 40u
#define MUSE_EPC1_FLAG_SYNTHETIC 0x0001u
#define MUSE_EPC1_UNKNOWN INT64_MIN
#define MUSE_EPC1_MAP_DEPTH 64u

/* ---- header ---------------------------------------------------------- */

static inline void muse_epc1_put_le(uint8_t *p, uint64_t v, size_t n)
{
    for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static inline void muse_epc1_header(uint8_t out[MUSE_EPC1_HEADER_LEN], uint16_t flags,
                                    uint64_t epoch, uint64_t seq, uint64_t mono_ns,
                                    int64_t wall_unix_ns)
{
    out[0] = 'E';
    out[1] = 'P';
    out[2] = 'C';
    out[3] = '1';
    out[4] = 1;
    out[5] = (uint8_t)MUSE_EPC1_HEADER_LEN;
    muse_epc1_put_le(out + 6, flags, 2);
    muse_epc1_put_le(out + 8, epoch, 8);
    muse_epc1_put_le(out + 16, seq, 8);
    muse_epc1_put_le(out + 24, mono_ns, 8);
    muse_epc1_put_le(out + 32, (uint64_t)wall_unix_ns, 8);
}

/* ---- sample-index map ------------------------------------------------ */

/* Anchors (first sample index of a block, its capture time in us), in index
 * order. One producer pushes, one consumer looks up; the caller serializes. */
typedef struct {
    uint64_t start[MUSE_EPC1_MAP_DEPTH];
    int64_t t_us[MUSE_EPC1_MAP_DEPTH];
    size_t head, count;
    uint32_t rate_hz;
} muse_epc1_map_t;

static inline void muse_epc1_map_init(muse_epc1_map_t *m, uint32_t rate_hz)
{
    m->head = m->count = 0;
    m->rate_hz = rate_hz;
}

static inline void muse_epc1_map_clear(muse_epc1_map_t *m) { m->head = m->count = 0; }

static inline void muse_epc1_map_push(muse_epc1_map_t *m, uint64_t start, int64_t t_us)
{
    if (m->count == MUSE_EPC1_MAP_DEPTH) {   /* oldest is long gone downstream */
        m->head = (m->head + 1) % MUSE_EPC1_MAP_DEPTH;
        m->count--;
    }
    size_t i = (m->head + m->count) % MUSE_EPC1_MAP_DEPTH;
    m->start[i] = start;
    m->t_us[i] = t_us;
    m->count++;
}

/* Oldest anchored index, or UINT64_MAX when empty. */
static inline uint64_t muse_epc1_map_first(const muse_epc1_map_t *m)
{
    return m->count ? m->start[m->head] : UINT64_MAX;
}

/* Capture time of sample idx; indices must be looked up in increasing order
 * (anchors before the one covering idx are released). MUSE_EPC1_UNKNOWN when
 * idx precedes every anchor (its anchor was overwritten) or none exists. A
 * sample past the newest anchor belongs to that anchor's block. */
static inline int64_t muse_epc1_map_lookup(muse_epc1_map_t *m, uint64_t idx)
{
    while (m->count > 1) {
        size_t next = (m->head + 1) % MUSE_EPC1_MAP_DEPTH;
        if (m->start[next] > idx) break;
        m->head = next;
        m->count--;
    }
    if (!m->count || idx < m->start[m->head]) return MUSE_EPC1_UNKNOWN;
    uint64_t off = idx - m->start[m->head];
    return m->t_us[m->head] + (int64_t)(off * 1000000ull / m->rate_hz);
}

/* ---- source anchor ----------------------------------------------------- */

/* Stamp for a codec read that started at read_start_us. Its first sample was
 * heard no earlier than read_start - dma_us (it was in the RX DMA, at most
 * that deep, or arrived later). Successive reads return successive audio, so
 * it was also heard at least block_us after the previous read's first sample,
 * whatever was lost in between. The larger of the two bounds is still never
 * late, and it settles onto the tightest one instead of jittering within the
 * DMA window. prev_us: the previous read's anchor, or INT64_MIN for none.
 *
 * "Successive audio" is a property of the ESP-IDF RX driver, not of I2S in
 * general. A read that ends mid-descriptor keeps that buffer for the next
 * read; after a stall the DMA can wrap onto it, and the next read would then
 * return its newest audio ahead of older queued descriptors. The DMA margin
 * does NOT absorb that: a settled anchor is tight, so a backward jump is late
 * (up to ~3 ms in test_epc1's driver model, with the 5 ms margin in place).
 * What prevents it is ESP-IDF 6.0.1 i2s_channel_read, which drops the held
 * buffer whenever at most one queue slot is free (queue depth desc_num - 1),
 * before the DMA can reach it. Re-check that rule on any ESP-IDF upgrade. */
static inline int64_t muse_epc1_anchor(int64_t prev_us, int64_t read_start_us,
                                       int64_t dma_us, int64_t block_us)
{
    int64_t a = read_start_us - dma_us;
    if (prev_us != INT64_MIN && prev_us + block_us > a) a = prev_us + block_us;
    return a;
}

/* ---- per-frame clock --------------------------------------------------- */

typedef struct {
    uint64_t prev_ns;   /* last stamp issued */
    bool any;
    uint32_t unknown;   /* frames stamped without a source stamp */
    uint32_t lifted;    /* frames whose stamp went out LATER than a known source
                         * stamp (the strictly-increasing lift; T-7375) */
} muse_epc1_clock_t;

static inline void muse_epc1_clock_init(muse_epc1_clock_t *c)
{
    c->prev_ns = 0;
    c->any = false;
    c->unknown = 0;
    c->lifted = 0;
}

/* src_ns: the source stamp of the frame's first sample (ns since the epoch),
 * or a negative value when unknown. chunk_ns: the frame length; arrival_ns:
 * when the frame reached the uplink. Strictly increasing. With no source
 * stamp the frame follows the previous one by chunk_ns, capped at arrival -
 * chunk_ns (it cannot have started later than that). */
static inline uint64_t muse_epc1_clock_step(muse_epc1_clock_t *c, int64_t src_ns,
                                            uint64_t chunk_ns, uint64_t arrival_ns)
{
    uint64_t upper = arrival_ns > chunk_ns ? arrival_ns - chunk_ns : 0;
    uint64_t est;
    if (src_ns >= 0) {
        est = (uint64_t)src_ns;
        if (est > upper) est = upper;
    } else {
        c->unknown++;
        est = c->any ? c->prev_ns + chunk_ns : upper;
        if (est > upper) est = upper;
    }
    /* Strictly after the previous frame. prev_ns was at or before the
     * previous frame's first sample, which lies a whole frame before this
     * one's, so prev + 1 ns is still not late. */
    if (c->any && est <= c->prev_ns) est = c->prev_ns + 1;
    if (src_ns >= 0 && est > (uint64_t)src_ns) c->lifted++;
    c->prev_ns = est;
    c->any = true;
    return est;
}

/* ---- output cut at an AEC switch (T-7375) ------------------------------ */

/* When the AEC turns on mid-stream the AFE re-emits the last 512 samples it
 * already emitted bypassed (measured, T-7374: D -512 -> 0), which breaks the
 * "never invents input" assumption above. The firmware drops output indices
 * [from, to) instead. For one fetched result covering output indices
 * [idx0, idx0 + count), this gives the overlap to remove as an offset *at
 * and length *n (both 0 if none). Samples after the cut keep their own
 * output index, so a stamp lookup at buffer position p uses
 * idx0 + p + (p >= at ? n : 0). Returns the first index still to drop
 * (== to once the range is used up), for a range that spans results. */
static inline uint64_t muse_epc1_cut(uint64_t idx0, size_t count, uint64_t from, uint64_t to,
                                     size_t *at, size_t *n)
{
    *at = 0;
    *n = 0;
    uint64_t end = idx0 + count;
    uint64_t a = from > idx0 ? from : idx0;
    uint64_t b = to < end ? to : end;
    if (from >= to || a >= b) return from >= to || to <= idx0 ? to : from;
    *at = (size_t)(a - idx0);
    *n = (size_t)(b - a);
    return b;
}

/* Output index of buffer position pos in a result whose output indices
 * start at idx0, after muse_epc1_cut removed n samples at offset at (at ==
 * SIZE_MAX or n == 0: no cut). Samples after the cut keep their own index. */
static inline uint64_t muse_epc1_out_index(uint64_t idx0, size_t pos, size_t at, size_t n)
{
    return idx0 + pos + (pos >= at ? n : 0);
}

/* T-7375: where the AFE re-emits at an AEC turn-on, relative to the input
 * index B of the block the AEC turned on for. Bypassed, output k carries
 * input k + 512 (T-7373); AEC on, output k carries input k (T-7223). The
 * last bypassed input B - 1 went out at output B - 513, so outputs
 * [B - 512, B) re-emit inputs B - 512 .. B - 1 and outputs >= B are fresh.
 * Derived from the two measured steady states; >test.afe_toggle=off2on with
 * the cut off measures it directly (the change point in the output stream). */
enum { MUSE_EPC1_AEC_ON_REPEAT = 512, MUSE_EPC1_AEC_ON_REPEAT_AT = -512 };

/* The drop range for a turn-on at input index b_in: [b_in + AT, + REPEAT). */
static inline void muse_epc1_aec_on_range(uint64_t b_in, uint64_t *from, uint64_t *to)
{
    uint64_t back = (uint64_t)(-MUSE_EPC1_AEC_ON_REPEAT_AT);
    *from = b_in > back ? b_in - back : 0;
    *to = *from + MUSE_EPC1_AEC_ON_REPEAT;
}
