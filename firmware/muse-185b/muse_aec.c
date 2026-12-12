/*
 * ESP-SR AFE bridge for the Waveshare ESP32-S3-Touch-LCD-1.85B.
 *
 * The codec exposes four 16-bit logical slots in this order:
 *   MIC3 (wired DAC/playback reference), MIC1, unused, MIC2.
 * ESP-SR's MMR contract is MIC1, MIC2, reference.
 */
#include "muse_aec.h"

#include <limits.h>
#include <math.h>
#include <string.h>

#include "esp_afe_config.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "model_path.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "esp_timer.h"

#include "muse_epc1.h"

#include "muse_mem.h"
#include "muse_near_lag.h"   /* T-7223 */
#include "muse_aec_probe.h"  /* T-7375 */

static const char *TAG = "muse_aec";

enum {
    AFE_CHANNELS = 3, TDM_CHANNELS = 4, FEED_STACK = 4096,
    ACTIVE_HOLD_MS = 100, REFERENCE_GAIN = 10,
    /* Capture is decoupled from AFE feed (T-5800). feed() takes ~40 ms per
     * 64 ms block, and the I2S RX DMA holds only 10 ms, so reading in the
     * feed loop silently dropped ~38% of the input (measured 9.2-10.8 kHz
     * of 16 kHz). A higher-priority task now drains the codec in 16 ms reads
     * into a PSRAM ring that the feed task consumes block by block. */
    CAPTURE_FRAMES = 256, CAPTURE_STACK = 3072, RING_BLOCKS = 8,
    FAR_TAIL_BLOCKS = 8 /* ~0.5 s of 64 ms feed blocks: let the echo tail drain */
};

/* EPC1 source stamps (T-6391, muse_epc1.h). The capture task stamps each
 * codec read: its first sample was heard no earlier than read-start minus
 * what the I2S RX DMA can hold (4 x 160 frames = 40 ms, both channels, from
 * board_waveshare_s3_185b.c, plus 5 ms margin); the stamp sits at that bound. Sample-index maps carry the
 * stamp through the capture ring and the AFE (or the raw MIC1 ring), so a
 * backlog anywhere downstream cannot make a stamp late. */
#define AEC_RATE_HZ 16000u
#define CAPTURE_DMA_US 45000
static portMUX_TYPE s_stamp_mux = portMUX_INITIALIZER_UNLOCKED;
static muse_epc1_map_t *s_map_ring, *s_map_afe, *s_map_raw;   /* PSRAM */
static uint64_t s_cap_idx;                       /* capture task */
static int64_t s_cap_anchor = INT64_MIN;         /* capture task: last read's stamp */
static uint64_t s_ring_out_idx;                  /* feed task */
static uint64_t s_afe_in_idx, s_raw_in_idx;      /* feed task, under s_stamp_mux */
static uint32_t s_afe_gen;                       /* bumped on every AFE buffer reset */
static uint64_t s_afe_out_idx, s_raw_out_idx, s_output_idx0;   /* taker */
static uint32_t s_afe_gen_seen;                  /* taker */
/* T-7375: when the AEC turns on mid-stream the AFE re-emits the last 512
 * samples it emitted bypassed, at output indices [B - 512, B) for a turn-on
 * at input block B (muse_epc1_aec_on_range; T-7374 measured D -512 -> 0).
 * The feed task marks that range for the AFE generation it happened in; the
 * taker drops it so the stream neither repeats audio nor stamps it twice.
 * Safeguards (PR #32 review): it marks only when this generation already
 * fed >= 512 bypassed samples (no bypassed output, no repeat: e.g. a turn-on
 * right after a reset or the raw->AFE swap), only on the measured AFE
 * configuration, and only while enabled. It is OFF by default until the
 * anchor is measured on the device (>aec.cut=on, >test.afe_toggle). */
enum { MUSE_AEC_CUT_FEED_FRAMES = 1024 };        /* the configuration T-7374 measured */
static uint64_t s_drop_from, s_drop_to;          /* under s_stamp_mux */
static uint32_t s_drop_gen;
static volatile bool s_cut_enabled;              /* >aec.cut=on|off (default off) */
static bool s_cut_cfg_ok;                        /* set once at init */
static int s_cut_feed_frames, s_cut_fetch_frames;
static volatile unsigned s_cut_marks, s_cut_skipped_no_bypass;
static size_t s_output_cut_at = SIZE_MAX, s_output_cut_n;   /* taker: current result */
/* T-7375 probe (>aec.probe=on, default off, not saved): the logic is the
 * pure state machine in muse_aec_probe.h (how to read it is there). The feed
 * task posts each AEC turn-on; the taker owns the state machine. */
enum { PROBE_RING = 4096, PROBE_MIN_RMS = 100 };
static volatile bool s_probe_enabled;
static int16_t *s_probe_ring, *s_probe_scratch;   /* PSRAM, allocated on first enable */
static muse_aec_probe_sm_t s_probe;               /* taker */
static bool s_probe_seen_on;                      /* taker: enable edge detection */
static bool s_probe_pending;                      /* under s_stamp_mux: a turn-on to arm */
static uint64_t s_probe_b;                        /* under s_stamp_mux */
static uint32_t s_probe_gen;
static size_t s_probe_bypass;
static bool s_probe_cut;
static uint32_t s_probe_armed_gen;                /* taker */
static uint64_t s_probe_armed_b;
static size_t s_probe_armed_bypass;
static bool s_probe_armed_cut;
static unsigned s_probe_count;
static muse_aec_probe_result_t s_probe_last = {{false, NAN, 0, 0}, {false, NAN, 0, 0}};
static inline uint64_t output_index(size_t pos)
{
    return muse_epc1_out_index(s_output_idx0, pos, s_output_cut_at, s_output_cut_n);
}

/* T-7375 bench: source vs wire stamp per read during a toggle test. */
static muse_epc1_clock_t s_test_clock;
static int64_t s_test_src_prev_ns = -1, s_test_step_min_ns, s_test_step_max_ns;
static uint64_t s_test_prev_chunk_ns;
static unsigned s_test_src_steps;
static bool s_stamp_mark;                        /* taker */
static int64_t s_stamp_us = MUSE_EPC1_UNKNOWN;   /* taker */
/* The AFE's internal delay D (output k carrying input k - D, in the EPC1 index
 * terms the stamps use) was measured on the bench in both AEC modes:
 * - AEC on (>test.voice, doubletalk): D = 0 samples, three resolved runs
 *   (2026-11-30, lags 1024, 1024 and 0) and one bounded run (2026-11-24,
 *   the old 0..4096 search: D <= 0), corr +0.976 (T-7223).
 * - AEC bypassed, the between-replies mode (>test.afe_delay, silent):
 *   D = -512 samples (-32 ms), three runs including the first after boot,
 *   corr +1.000 (T-7373). Output k then carries input k + 512, so its stamp
 *   is 32 ms EARLY, never late.
 * - Mid-stream switch with no reset (>test.afe_toggle, silent, T-7374),
 *   three runs each way: bypassed->on steps D -512 -> 0 and on->bypassed
 *   0 -> -512, both in steady state and in a 4096-sample window starting at
 *   the switch. So the output repeats 32 ms of input when the AEC turns on
 *   (reply start) and skips 32 ms when it turns off (reply end). What the
 *   windows resolve: a lag only moves when a stretch fills most of a window,
 *   so a short late transient shows only as a corr dent. Those runs logged
 *   corr 0.999/1.000/1.000 in the off->on at-switch window and 1.000 before
 *   it (on->off: 1.000 at the switch, 0.991 before), the steady level, which
 *   by the host model leaves room for a late stretch of at most a few tens
 *   of samples (a 256-sample one gives 0.94). The test now slides 2048-sample
 *   windows across the switch and reports max D and min corr; that scan has
 *   not yet run on the device (the runs above used the fixed windows), so
 *   re-run >test.afe_toggle both ways before relying on it.
 * - Reply start (bypassed->on): the AFE re-emits the last 512 samples at
 *   output indices [B - 512, B) for a turn-on at input B
 *   (muse_epc1_aec_on_range, T-7375). With the cut enabled (>aec.cut=on;
 *   OFF by default until the anchor is confirmed on the device) they are
 *   dropped, so the sent stream does not repeat audio, the dropped indices
 *   are never stamped, and the stamps step 32 ms forward once (from 32 ms
 *   early to exact), which the EPC1 contract allows.
 *   Expected bench readings (all in the emitted stream's terms): cut off,
 *   off2on reads D -512 before and 0 after, with the output change point at
 *   B-512; cut on, off2on reads D -512 throughout (one alignment, no change
 *   point), and >test.voice started right after a mid-stream turn-on reads
 *   -512, not 0, for the same reason. on2off is unchanged by the cut.
 * - Reply end (on->bypassed): 32 ms of input is skipped by the AFE and can't
 *   be recovered from its output. Accepted as a known property (T-7375
 *   ruling): a 32 ms splice in the audio, stamps stepping back to 32 ms
 *   early, never late.
 * No stamp is late in either steady mode, and within that resolution none is
 * late across a switch, which is the EPC1
 * contract (early allowed, late not), so AFE output stamps keep only a small
 * early slack, down from a full fetch chunk: it covers the 1-sample
 * resolution of the measurement and run-to-run variance a few runs can't
 * rule out. Bypass-mode stamps stay 32 ms early (accurate-but-early, not
 * corrected here). Re-measure with >test.voice, >test.afe_delay and
 * >test.afe_toggle=off2on|on2off if the AFE config, ESP-SR version, fetch
 * size or AEC mode handling changes. */
enum { MUSE_AFE_STAMP_SLACK_US = 1000 };
static int64_t s_afe_margin_us;

static void stamp_afe_reset(void)
{
    if (!s_map_afe) return;
    portENTER_CRITICAL(&s_stamp_mux);
    muse_epc1_map_clear(s_map_afe);
    s_afe_gen++;
    portEXIT_CRITICAL(&s_stamp_mux);
}

static const esp_afe_sr_iface_t *s_iface;
static esp_afe_sr_data_t *s_afe;
static int16_t *s_feed;
static int16_t *s_tdm;
static int16_t *s_output;
static size_t s_feed_frames;
static size_t s_output_capacity;
static size_t s_output_frames;
static size_t s_output_at;
static muse_aec_capture_fn s_capture;
static TaskHandle_t s_feed_task;
static TaskHandle_t s_capture_task;
static StreamBufferHandle_t s_ring;
static int16_t *s_cap;
static volatile uint32_t s_ring_dropped; /* frames lost to a full ring */
static volatile bool s_far_managed;      /* bridge reports reply playback */
static volatile bool s_far_active;
static volatile TickType_t s_fetch_deadline;
static volatile bool s_pause_requested;
/* T-5782: while nothing fetches, the capture task polled every 10 ms and the
 * feed task every 20 ms, waking the audio core ~150 times a second in rest.
 * With s_idle_block the capture task sleeps until muse_aec_take() notifies
 * it, and the feed task's empty-ring wait stretches to 100 ms (still well
 * inside muse_aec_pause()'s 500 ms budget). Bench switch: >aecidle=block|poll. */
static volatile bool s_idle_block;
static volatile bool s_cap_idle;
static volatile bool s_paused;      /* capture task idle: codec is free */
static volatile bool s_feed_paused; /* feed task idle: AFE may be reset */
static bool s_vad;
static volatile bool s_raw_req;
static volatile bool s_raw_on;
static volatile muse_aec_raw_sink_fn s_raw_sink;   /* T-5856 raw recording tap */
static StreamBufferHandle_t s_raw_ring;   /* raw MIC1 while the AFE is idle */
#if CONFIG_MUSE_SSEED_DEBUG_TAP
/* Bench tap (T-5800): is the AFE keeping real time? */
static volatile uint32_t s_rate_fetched;
static volatile uint32_t s_rate_captured;
static volatile int s_raw_peak[3];       /* MIC1, MIC2, MIC3 reference */
static volatile uint32_t s_raw_clips[3]; /* samples at or beyond +-32000 */
#endif
static volatile bool s_test;
static size_t s_test_skip;
static size_t s_test_raw_n;
static size_t s_test_output_n;
static size_t s_test_vad_n;
static double s_test_raw_sq;
static double s_test_output_sq;
static const int16_t *s_test_near_pcm;
static size_t s_test_near_frames;
static size_t s_test_near_at;
static int16_t *s_test_near_output;
static size_t s_test_near_output_n;
static size_t s_test_near_output_capacity;
static uint64_t s_test_in_idx0, s_test_out_idx0;   /* T-6895: first injected / first saved */
static int s_test_afe_delay = INT_MIN;
static volatile bool s_test_bypass;         /* T-7373: test holds the AEC bypassed */
static volatile bool s_test_switched;       /* T-7374: feed task flipped the mode */
static size_t s_test_aec_on_blocks;         /* injected blocks fed with the AEC on */
/* T-7374: flip the AEC mode once, mid-injection, with no reset. */
static volatile bool s_test_toggle;
static size_t s_test_switch_j = SIZE_MAX;   /* injected index the switch applies from */
static size_t s_test_aec_on_before, s_test_aec_on_after;
static int s_test_toggle_d[3] = {INT_MIN, INT_MIN, INT_MIN};   /* before, at switch, after */
static int64_t s_test_repeat_at = INT64_MIN;   /* T-7375: repeat start (output) - B (input) */
static float s_test_toggle_corr[3];
static bool s_test_near_rejected;   /* a block carrying injected samples was rejected */

static int16_t add_s16(int16_t a, int16_t b)
{
    int value = (int)a + b;
    return value > INT16_MAX ? INT16_MAX : value < INT16_MIN ? INT16_MIN : (int16_t)value;
}

static int16_t scale_s16(int16_t sample, int gain)
{
    int value = (int)sample * gain;
    return value > INT16_MAX ? INT16_MAX : value < INT16_MIN ? INT16_MIN : (int16_t)value;
}

/* Sole codec reader while the AFE runs; owns pause and idle. */
static void capture_task(void *arg)
{
    (void)arg;
    const size_t bytes = (size_t)CAPTURE_FRAMES * TDM_CHANNELS * sizeof(*s_cap);
    for (;;) {
        if (s_pause_requested) {
            s_paused = true;
            while (s_pause_requested) vTaskDelay(pdMS_TO_TICKS(1));
            s_paused = false;
        }
        if ((int32_t)(xTaskGetTickCount() - s_fetch_deadline) >= 0) {
            if (s_idle_block) {
                s_cap_idle = true;
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
                s_cap_idle = false;
            } else {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
            continue;
        }
        /* EPC1: taken BEFORE the read. The first sample returned was either
         * already in the RX DMA (at most its 40 ms deep) or arrived later, so
         * read_start - DMA depth holds whatever delays the read or follows it
         * (preemption, a cache-disabled flash write). */
        int64_t read_start = esp_timer_get_time();
        if (!s_capture || s_capture(s_cap, CAPTURE_FRAMES) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
#if CONFIG_MUSE_SSEED_DEBUG_TAP
        s_rate_captured += CAPTURE_FRAMES;
        static const int slot[3] = { 1, 3, 0 };
        for (size_t i = 0; i < CAPTURE_FRAMES; i++) {
            for (int c = 0; c < 3; c++) {
                int v = s_cap[i * TDM_CHANNELS + slot[c]];
                if (v < 0) v = -v;
                if (v > s_raw_peak[c]) s_raw_peak[c] = v;
                if (v >= 32000) s_raw_clips[c]++;
            }
        }
#endif
        if (xStreamBufferSpacesAvailable(s_ring) < bytes) {
            s_ring_dropped += CAPTURE_FRAMES;
            continue;
        }
        /* Anchor first, so the feed task never sees samples without one. */
        portENTER_CRITICAL(&s_stamp_mux);
        s_cap_anchor = muse_epc1_anchor(s_cap_anchor, read_start, CAPTURE_DMA_US,
                                        (int64_t)CAPTURE_FRAMES * 1000000 / AEC_RATE_HZ);
        muse_epc1_map_push(s_map_ring, s_cap_idx, s_cap_anchor);
        portEXIT_CRITICAL(&s_stamp_mux);
        s_cap_idx += CAPTURE_FRAMES;
        xStreamBufferSend(s_ring, s_cap, bytes, 0);
    }
}

static void feed_task(void *arg)
{
    (void)arg;
    const size_t block = s_feed_frames * TDM_CHANNELS * sizeof(*s_tdm);
    uint32_t dropped_seen = 0;
    bool aec_on = true;
    int far_tail = FAR_TAIL_BLOCKS;
    uint32_t bypass_gen = UINT32_MAX;   /* T-7375: generation the count below is for */
    size_t bypass_fed = 0;              /* bypassed samples fed in that generation */
#if CONFIG_MUSE_SSEED_DEBUG_TAP
    int64_t rate_from = esp_timer_get_time();
    uint32_t rate_rejected = 0;
    int64_t max_feed = 0;
#endif
    size_t got = 0;
    for (;;) {
        if (s_pause_requested && s_paused) {
            /* Capture has stopped; everything still queued predates the
             * pause (and the AFE reset that usually follows), so drop it. */
            size_t drained = got;
            got = 0;
            size_t n;
            while ((n = xStreamBufferReceive(s_ring, s_tdm, block, 0))) drained += n;
            s_ring_out_idx += drained / (TDM_CHANNELS * sizeof(*s_tdm));
            s_feed_paused = true;
            while (s_pause_requested) vTaskDelay(pdMS_TO_TICKS(1));
            s_feed_paused = false;
            continue;
        }
        got += xStreamBufferReceive(s_ring, (uint8_t *)s_tdm + got, block - got,
                                    pdMS_TO_TICKS(s_idle_block ? 100 : 20));
        if (got < block) continue;
        got = 0;
        portENTER_CRITICAL(&s_stamp_mux);
        int64_t block_us = muse_epc1_map_lookup(s_map_ring, s_ring_out_idx);
        portEXIT_CRITICAL(&s_stamp_mux);
        s_ring_out_idx += s_feed_frames;
        muse_aec_raw_sink_fn sink = s_raw_sink;
        if (sink) sink(s_tdm, s_feed_frames);
        uint32_t dropped = s_ring_dropped;
        if (dropped != dropped_seen) {
            ESP_LOGW(TAG, "capture ring full: %u frames dropped so far", (unsigned)dropped);
            dropped_seen = dropped;
        }
        bool raw = s_raw_req && !s_test && s_raw_ring;
        if (raw != s_raw_on) {
            if (!raw) {
                s_iface->reset_buffer(s_afe);   /* stale AFE input predates the gap */
                stamp_afe_reset();
            }
            s_raw_on = raw;
            if (raw) ESP_LOGI(TAG, "capture: raw MIC1, AFE idle");
            else ESP_LOGI(TAG, "AFE resumed");
        }
        if (raw) {
            for (size_t i = 0; i < s_feed_frames; i++) s_feed[i] = s_tdm[i * TDM_CHANNELS + 1];
            size_t bytes = s_feed_frames * sizeof(*s_feed);
            if (xStreamBufferSpacesAvailable(s_raw_ring) >= bytes) {
                portENTER_CRITICAL(&s_stamp_mux);
                if (block_us != MUSE_EPC1_UNKNOWN) muse_epc1_map_push(s_map_raw, s_raw_in_idx, block_us);
                s_raw_in_idx += s_feed_frames;
                portEXIT_CRITICAL(&s_stamp_mux);
                xStreamBufferSend(s_raw_ring, s_feed, bytes, 0);
            }
            continue;
        }
#if CONFIG_MUSE_SSEED_DEBUG_TAP
        int64_t t1 = esp_timer_get_time();
#endif
        bool injected = false;
        size_t block_at = s_test_near_at;   /* T-7374: injected index of this block */
        for (size_t i = 0; i < s_feed_frames; i++) {
            size_t out = i * AFE_CHANNELS;
            int16_t mic1 = s_tdm[i * TDM_CHANNELS + 1];
            int16_t mic2 = s_tdm[i * TDM_CHANNELS + 3];
            if (s_test && s_test_near_pcm && s_test_near_at < s_test_near_frames) {
                /* Reversing the embedded utterance makes the injected near-end
                 * speech decorrelated from the simultaneous loudspeaker copy. */
                int16_t near = s_test_near_pcm[s_test_near_frames - 1 - s_test_near_at] / 4;
                /* This block goes in at s_afe_in_idx (feed task only). */
                if (!s_test_near_at) s_test_in_idx0 = s_afe_in_idx + i;
                injected = true;
                mic1 = add_s16(mic1, near);
                mic2 = add_s16(mic2, near);
                s_test_near_at++;
            }
            s_feed[out] = mic1;
            s_feed[out + 1] = mic2;
            /* The wired MIC3 DAC reference measured about 20 dB below the
             * acoustic pickup at volume 60. Match their operating levels so
             * the adaptive filter is not trying to learn from a 10x-smaller
             * reference. Saturation is preferable to integer wrap. */
            s_feed[out + 2] = scale_s16(s_tdm[i * TDM_CHANNELS], REFERENCE_GAIN);
            if (s_test) {
                if (s_test_skip) {
                    s_test_skip--;
                } else {
                    double sample = s_tdm[i * TDM_CHANNELS + 1];
                    s_test_raw_sq += sample * sample;
                    s_test_raw_n++;
                }
            }
        }
        if (s_test && s_test_toggle && s_test_switch_j == SIZE_MAX && injected &&
            s_test_near_at >= s_test_near_frames / 2) {
            /* T-7374: the switch applies to this block onward, mid-stream. The
             * feed task only sets s_test_switched; the hold stays the API's. */
            s_test_switched = true;
            s_test_switch_j = block_at;
        }
        bool want;
        if (s_test && (s_test_bypass != s_test_switched)) {
            /* T-7373: measure the between-replies mode, AEC bypassed. */
            want = false;
            far_tail = 0;
        } else {
            want = !s_far_managed || s_test || s_far_active;
            if (want) {
                far_tail = FAR_TAIL_BLOCKS;
            } else if (far_tail > 0) {
                far_tail--;
                want = true;
            }
        }
        bool aec_turned_on = want && !aec_on;
        if (want != aec_on) {
            if (want) s_iface->enable_aec(s_afe);
            else s_iface->disable_aec(s_afe);
            aec_on = want;
#if CONFIG_MUSE_SSEED_DEBUG_TAP
            ESP_LOGI(TAG, "AEC %s", want ? "enabled" : "bypassed (no far end)");
#endif
        }
        if (injected && aec_on) {
            s_test_aec_on_blocks++;
            if (s_test_switch_j == SIZE_MAX) s_test_aec_on_before++;
            else s_test_aec_on_after++;
        }
        /* Anchor the block before the AFE can emit it; a rejected block is
         * un-counted again (the AFE never took it). */
        portENTER_CRITICAL(&s_stamp_mux);
        uint64_t afe_at = s_afe_in_idx;
        if (bypass_gen != s_afe_gen) {
            bypass_gen = s_afe_gen;
            bypass_fed = 0;
        }
        if (aec_turned_on && s_cut_enabled && s_cut_cfg_ok) {
            if (bypass_fed >= MUSE_EPC1_AEC_ON_REPEAT) {
                /* T-7375: outputs [B - 512, B) re-emit audio already sent
                 * bypassed; mark them for the taker to drop. */
                muse_epc1_aec_on_range(afe_at, &s_drop_from, &s_drop_to);
                s_drop_gen = s_afe_gen;
                s_cut_marks++;
            } else {
                s_cut_skipped_no_bypass++;   /* nothing bypassed in this generation */
            }
        }
        if (aec_turned_on && s_probe_enabled) {
            s_probe_b = afe_at;
            s_probe_gen = s_afe_gen;
            s_probe_bypass = bypass_fed;
            s_probe_cut = s_cut_enabled && s_cut_cfg_ok && bypass_fed >= MUSE_EPC1_AEC_ON_REPEAT;
            s_probe_pending = true;
        }
        if (!aec_on) bypass_fed += s_feed_frames;
        if (block_us != MUSE_EPC1_UNKNOWN) muse_epc1_map_push(s_map_afe, afe_at, block_us);
        s_afe_in_idx += s_feed_frames;
        portEXIT_CRITICAL(&s_stamp_mux);
        if (s_iface->feed(s_afe, s_feed) <= 0) {
            portENTER_CRITICAL(&s_stamp_mux);
            if (s_afe_in_idx == afe_at + s_feed_frames) s_afe_in_idx = afe_at;
            portEXIT_CRITICAL(&s_stamp_mux);
            if (!aec_on && bypass_fed >= s_feed_frames) bypass_fed -= s_feed_frames;
            ESP_LOGW(TAG, "AFE feed rejected");
            /* Its injected samples are lost while the input index rolls back,
             * so a D measured across it would read low by up to a block. */
            if (injected) s_test_near_rejected = true;
#if CONFIG_MUSE_SSEED_DEBUG_TAP
            rate_rejected++;
#endif
            vTaskDelay(pdMS_TO_TICKS(10));
        }
#if CONFIG_MUSE_SSEED_DEBUG_TAP
        int64_t t2 = esp_timer_get_time();
        if (t2 - t1 > max_feed) max_feed = t2 - t1;
        if (t2 - rate_from >= 5000000) {
            double secs = (t2 - rate_from) / 1e6;
            ESP_LOGI(TAG, "rate: captured %.0f Hz, fetched %.0f Hz, rejected %u, "
                     "ring dropped %u, max deinterleave+feed %lld us; raw peak/clips "
                     "mic1 %d/%u mic2 %d/%u ref %d/%u",
                     s_rate_captured / secs, s_rate_fetched / secs, (unsigned)rate_rejected,
                     (unsigned)s_ring_dropped, max_feed,
                     s_raw_peak[0], (unsigned)s_raw_clips[0], s_raw_peak[1],
                     (unsigned)s_raw_clips[1], s_raw_peak[2], (unsigned)s_raw_clips[2]);
            for (int c = 0; c < 3; c++) {
                s_raw_peak[c] = 0;
                s_raw_clips[c] = 0;
            }
            rate_from = t2;
            rate_rejected = 0;
            s_rate_captured = s_rate_fetched = 0;
            max_feed = 0;
        }
#endif
    }
}

esp_err_t muse_aec_init(void)
{
    /* VADNet from the model partition (T-5800). WebRTC VAD is level-blind:
     * at the 12 dB AFE gain it called -50 dBFS speech-shaped AEC residual
     * speech. afe_config_init picks VADNet when the model list holds it. */
    srmodel_list_t *models = esp_srmodel_init("model");
    if (!models) ESP_LOGW(TAG, "no model partition; WebRTC VAD fallback");
    afe_config_t *config = afe_config_init("MMR", models, AFE_TYPE_FD, AFE_MODE_HIGH_PERF);
    ESP_RETURN_ON_FALSE(config, ESP_ERR_NO_MEM, TAG, "AFE config");
    config->aec_init = true;
    config->aec_mode = AEC_MODE_FD_HIGH_PERF;
    config->vad_init = true;
    config->vad_mute_playback = false;
    config->wakenet_init = false;
    config->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
    config->afe_ringbuf_size = 8;
    afe_config_print(config);

    s_iface = esp_afe_handle_from_config(config);
    s_afe = s_iface ? s_iface->create_from_config(config) : NULL;
    afe_config_free(config);
    ESP_RETURN_ON_FALSE(s_iface && s_afe, ESP_FAIL, TAG, "AFE create");

    int feed_frames = s_iface->get_feed_chunksize(s_afe);
    int feed_channels = s_iface->get_feed_channel_num(s_afe);
    int output_frames = s_iface->get_fetch_chunksize(s_afe);
    ESP_RETURN_ON_FALSE(feed_frames > 0 && feed_channels == AFE_CHANNELS && output_frames > 0,
                        ESP_FAIL, TAG, "AFE geometry %d x %d -> %d",
                        feed_frames, feed_channels, output_frames);
    s_feed = heap_caps_calloc((size_t)feed_frames * AFE_CHANNELS, sizeof(*s_feed), MUSE_BIG_CAPS);
    s_tdm = heap_caps_calloc((size_t)feed_frames * TDM_CHANNELS, sizeof(*s_tdm), MUSE_BIG_CAPS);
    s_output = heap_caps_calloc((size_t)output_frames, sizeof(*s_output), MUSE_BIG_CAPS);
    s_cap = heap_caps_calloc((size_t)CAPTURE_FRAMES * TDM_CHANNELS, sizeof(*s_cap), MUSE_BIG_CAPS);
    s_raw_ring = xStreamBufferCreateWithCaps(16000 * sizeof(int16_t), 1,
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_ring = xStreamBufferCreateWithCaps((size_t)RING_BLOCKS * feed_frames * TDM_CHANNELS * sizeof(int16_t),
                                         (size_t)feed_frames * TDM_CHANNELS * sizeof(int16_t),
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(s_feed && s_tdm && s_output && s_cap && s_ring, ESP_ERR_NO_MEM, TAG,
                        "AFE buffers");
    s_feed_frames = (size_t)feed_frames;
    s_output_capacity = (size_t)output_frames;
    s_cut_feed_frames = feed_frames;
    s_cut_fetch_frames = output_frames;
    s_cut_cfg_ok = feed_frames == MUSE_AEC_CUT_FEED_FRAMES;
    ESP_LOGI(TAG, "AEC-on repeat cut: feed %d fetch %d -> %s (measured config feed %d), %s",
             feed_frames, output_frames, s_cut_cfg_ok ? "config ok" : "UNMEASURED config, never cuts",
             MUSE_AEC_CUT_FEED_FRAMES, s_cut_enabled ? "enabled" : "off until >aec.cut=on");
    s_afe_margin_us = MUSE_AFE_STAMP_SLACK_US;   /* T-7223: D = 0 measured */
    s_map_ring = heap_caps_calloc(1, sizeof(*s_map_ring), MUSE_BIG_CAPS);
    s_map_afe = heap_caps_calloc(1, sizeof(*s_map_afe), MUSE_BIG_CAPS);
    s_map_raw = heap_caps_calloc(1, sizeof(*s_map_raw), MUSE_BIG_CAPS);
    ESP_RETURN_ON_FALSE(s_map_ring && s_map_afe && s_map_raw, ESP_ERR_NO_MEM, TAG, "EPC1 maps");
    muse_epc1_map_init(s_map_ring, AEC_RATE_HZ);
    muse_epc1_map_init(s_map_afe, AEC_RATE_HZ);
    muse_epc1_map_init(s_map_raw, AEC_RATE_HZ);
    if ((size_t)RING_BLOCKS * s_feed_frames / CAPTURE_FRAMES + 2 > MUSE_EPC1_MAP_DEPTH) {
        ESP_LOGE(TAG, "EPC1 ring map too shallow for %u-sample feed blocks", (unsigned)s_feed_frames);
    }
    ESP_LOGI(TAG, "ready: MMR %d samples/feed, %d samples/fetch, AEC full-duplex high-perf + VAD, ref x%d",
             feed_frames, output_frames, REFERENCE_GAIN);
    s_iface->print_pipeline(s_afe);
    return ESP_OK;
}

bool muse_aec_ready(void) { return s_afe && s_feed && s_tdm && s_output; }
bool muse_aec_vad_speech(void) { return s_vad; }

esp_err_t muse_aec_start(muse_aec_capture_fn capture)
{
    ESP_RETURN_ON_FALSE(muse_aec_ready() && capture, ESP_ERR_INVALID_STATE, TAG, "AFE not ready");
    if (s_feed_task) return ESP_OK;
    s_capture = capture;
    BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(feed_task, "muse_aec_feed", FEED_STACK,
                                                    NULL, 6, &s_feed_task, MUSE_AUDIO_CORE,
                                                    MUSE_BIG_CAPS);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "AFE feed task");
    ok = xTaskCreatePinnedToCoreWithCaps(capture_task, "muse_aec_cap", CAPTURE_STACK,
                                         NULL, 7, &s_capture_task, MUSE_AUDIO_CORE,
                                         MUSE_BIG_CAPS);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "AFE capture task");
    return ESP_OK;
}

/* T-7375 probe, taker side, with the current (post-cut) result in s_output.
 * Called every result while the flag is on; probe_off() on a fall. */
static void probe_off(void)
{
    s_probe_seen_on = false;
    s_probe.armed = false;   /* a re-enable restarts from scratch */
}

static void probe_take(size_t count)
{
    if (!s_probe_seen_on) {   /* rising edge: nothing older may be used */
        s_probe_seen_on = true;
        muse_aec_probe_restart(&s_probe);
    }
    portENTER_CRITICAL(&s_stamp_mux);
    bool pending = s_probe_pending;
    s_probe_pending = false;
    uint64_t b = s_probe_b;
    uint32_t gen = s_probe_gen;
    size_t bypass = s_probe_bypass;
    bool cut = s_probe_cut;
    portEXIT_CRITICAL(&s_stamp_mux);
    if (pending) {
        muse_aec_probe_arm(&s_probe, b);
        s_probe_armed_gen = gen;
        s_probe_armed_b = b;
        s_probe_armed_bypass = bypass;
        s_probe_armed_cut = cut;
    }
    if (s_probe.armed && s_probe_armed_gen != s_afe_gen_seen) {
        ESP_LOGW(TAG, "aec probe: AFE reset before the re-emit point; no estimate");
        s_probe.armed = false;
    }
    muse_aec_probe_result_t r;
    muse_aec_probe_status_t st = muse_aec_probe_take(&s_probe, s_output, count, s_output_idx0,
                                                     s_output_cut_at, s_output_cut_n, &r);
    if (st == MUSE_AEC_PROBE_INVALID) {
        ESP_LOGW(TAG, "aec probe: turn-on B=%llu: window predates the enable or left the ring; "
                 "no estimate", (unsigned long long)s_probe_armed_b);
        return;
    }
    if (st != MUSE_AEC_PROBE_DONE) return;
    s_probe_last = r;
    s_probe_count++;
    ESP_LOGI(TAG, "aec probe #%u: turn-on B=%llu cut %s bypass_fed %u: dup %s%+.3f (rms %.0f/%.0f) "
             "ctl %s%+.3f (rms %.0f/%.0f)", s_probe_count, (unsigned long long)s_probe_armed_b,
             s_probe_armed_cut ? "ON" : "off", (unsigned)s_probe_armed_bypass,
             r.dup.estimate ? "" : "no-estimate ", r.dup.estimate ? r.dup.corr : 0.0f,
             r.dup.rms_a, r.dup.rms_b, r.ctl.estimate ? "" : "no-estimate ",
             r.ctl.estimate ? r.ctl.corr : 0.0f, r.ctl.rms_a, r.ctl.rms_b);
}

size_t muse_aec_take(int16_t *mono, size_t frames)
{
    if (!muse_aec_ready() || !s_feed_task || s_pause_requested) return 0;
    s_fetch_deadline = xTaskGetTickCount() + pdMS_TO_TICKS(ACTIVE_HOLD_MS);
    if (s_cap_idle && s_capture_task) xTaskNotifyGive(s_capture_task);
    if (s_raw_on) {
        s_output_at = s_output_frames = 0;
        s_vad = false;
        size_t got = xStreamBufferReceive(s_raw_ring, mono, frames * sizeof(*mono),
                                          pdMS_TO_TICKS(200));
        size_t n = got / sizeof(*mono);
        if (n) {
            portENTER_CRITICAL(&s_stamp_mux);
            int64_t t = muse_epc1_map_lookup(s_map_raw, s_raw_out_idx);
            portEXIT_CRITICAL(&s_stamp_mux);
            s_raw_out_idx += n;
            if (s_stamp_mark) {
                s_stamp_us = t;
                s_stamp_mark = false;
            }
        }
        return n;
    }
    if (s_output_at == s_output_frames) {
        afe_fetch_result_t *result;
    refetch:
        result = s_iface->fetch_with_delay(s_afe, pdMS_TO_TICKS(1000));
        if (!result || !result->data || result->data_size <= 0) return 0;
        size_t count = (size_t)result->data_size / sizeof(*result->data);
        /* EPC1: after an AFE reset, restart the output index at the first
         * post-reset input. The first result after the reset may still hold
         * pre-reset audio, which that index would stamp late, so drop it
         * (audio from a reset boundary, which the reset discards anyway). */
        portENTER_CRITICAL(&s_stamp_mux);
        bool reset = s_afe_gen != s_afe_gen_seen;
        if (reset) {
            s_afe_gen_seen = s_afe_gen;
            uint64_t first = muse_epc1_map_first(s_map_afe);
            s_afe_out_idx = first != UINT64_MAX ? first : s_afe_in_idx;
        }
        portEXIT_CRITICAL(&s_stamp_mux);
        if (reset) goto refetch;   /* not a failed read: callers treat 0 as one */
        s_output_idx0 = s_afe_out_idx;
        s_afe_out_idx += count;   /* the whole result, even if truncated below */
        if (count > s_output_capacity) count = s_output_capacity;
        memcpy(s_output, result->data, count * sizeof(*s_output));
        /* T-7375: drop the re-emitted samples after a mid-stream AEC turn-on. */
        s_output_cut_at = SIZE_MAX;
        s_output_cut_n = 0;
        portENTER_CRITICAL(&s_stamp_mux);
        if (s_drop_gen == s_afe_gen_seen && s_drop_to > s_drop_from) {
            size_t at, n;
            s_drop_from = muse_epc1_cut(s_output_idx0, count, s_drop_from, s_drop_to, &at, &n);
            if (n) {
                s_output_cut_at = at;
                s_output_cut_n = n;
            }
        }
        portEXIT_CRITICAL(&s_stamp_mux);
        if (s_output_cut_n) {
            memmove(s_output + s_output_cut_at, s_output + s_output_cut_at + s_output_cut_n,
                    (count - s_output_cut_at - s_output_cut_n) * sizeof(*s_output));
            count -= s_output_cut_n;
#if CONFIG_MUSE_SSEED_DEBUG_TAP
            ESP_LOGI(TAG, "AEC on: dropped %u re-emitted samples", (unsigned)s_output_cut_n);
#endif
            /* T-7375 bench: with fetch 512 the drop range [B - 512, B) can
             * be one whole result. Returning 0 here would read as a failed
             * take (muse_audio_read: !ready -> ESP_FAIL) and stop capture at
             * the turn-on, so fetch the next result instead. Nothing is lost
             * for the probe: the next result starts at output index B, where
             * muse_aec_probe_locate finds the first kept sample, the same
             * position a partial cut gives. */
            if (!count) goto refetch;
        }
        if (s_probe_enabled && s_probe_ring) probe_take(count);
        else if (s_probe_seen_on) probe_off();
        s_output_at = 0;
        s_output_frames = count;
        s_vad = result->vad_state == VAD_SPEECH;
#if CONFIG_MUSE_SSEED_DEBUG_TAP
        s_rate_fetched += count;
#endif
        if (s_test && !s_test_skip) {
            for (size_t i = 0; i < count; i++) {
                double sample = s_output[i];
                s_test_output_sq += sample * sample;
            }
            s_test_output_n += count;
            if (s_vad) s_test_vad_n += count;
        }
        if (s_test && s_test_near_output && s_test_near_output_n < s_test_near_output_capacity) {
            if (!s_test_near_output_n) s_test_out_idx0 = s_output_idx0;
            size_t room = s_test_near_output_capacity - s_test_near_output_n;
            size_t save = count < room ? count : room;
            memcpy(s_test_near_output + s_test_near_output_n, s_output,
                   save * sizeof(*s_test_near_output));
            s_test_near_output_n += save;
        }
    }
    size_t available = s_output_frames - s_output_at;
    size_t count = frames < available ? frames : available;
    if (s_stamp_mark && count) {
        portENTER_CRITICAL(&s_stamp_mux);
        int64_t t = muse_epc1_map_lookup(s_map_afe, output_index(s_output_at));
        s_stamp_us = t == MUSE_EPC1_UNKNOWN ? t : t - s_afe_margin_us;
        portEXIT_CRITICAL(&s_stamp_mux);
        s_stamp_mark = false;
    }
    if (s_test && s_test_toggle && count) {
        /* T-7375: put this read's source stamp through the real EPC1 clock and
         * record how far each step strays from the nominal chunk length. */
        portENTER_CRITICAL(&s_stamp_mux);
        int64_t t_us = muse_epc1_map_lookup(s_map_afe, output_index(s_output_at));
        portEXIT_CRITICAL(&s_stamp_mux);
        uint64_t chunk_ns = (uint64_t)count * 1000000000ull / AEC_RATE_HZ;
        if (t_us != MUSE_EPC1_UNKNOWN) {
            int64_t src_ns = t_us * 1000;
            muse_epc1_clock_step(&s_test_clock, src_ns, chunk_ns,
                                 (uint64_t)esp_timer_get_time() * 1000ull);
            if (s_test_src_prev_ns >= 0) {
                int64_t dev = src_ns - s_test_src_prev_ns - (int64_t)s_test_prev_chunk_ns;
                if (!s_test_src_steps || dev < s_test_step_min_ns) s_test_step_min_ns = dev;
                if (!s_test_src_steps || dev > s_test_step_max_ns) s_test_step_max_ns = dev;
                s_test_src_steps++;
            }
            s_test_src_prev_ns = src_ns;
            s_test_prev_chunk_ns = chunk_ns;
        }
    }
    memcpy(mono, s_output + s_output_at, count * sizeof(*mono));
    s_output_at += count;
    return count;
}

bool muse_aec_pause(int timeout_ms)
{
    if (!s_feed_task) return true;
    s_pause_requested = true;
    TickType_t until = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    while (!(s_paused && s_feed_paused) && xTaskGetTickCount() < until) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return s_paused && s_feed_paused;
}

void muse_aec_resume(void) { s_pause_requested = false; }

void muse_aec_idle_block(bool block)
{
    s_idle_block = block;
    if (!block && s_cap_idle && s_capture_task) xTaskNotifyGive(s_capture_task);
}

void muse_aec_far_active(bool active)
{
    s_far_active = active;
    s_far_managed = true;
}

void muse_aec_reset(void)
{
    s_output_at = s_output_frames = 0;
    s_vad = false;
    if (s_iface && s_afe) {
        s_iface->reset_buffer(s_afe);
        stamp_afe_reset();
    }
}

void muse_aec_stamp_begin(void)
{
    s_stamp_mark = true;
    s_stamp_us = MUSE_EPC1_UNKNOWN;
}

int64_t muse_aec_stamp_us(void) { return s_stamp_us; }

void muse_aec_test_start(size_t settle_frames, const int16_t *near_pcm, size_t near_frames)
{
    free(s_test_near_output);
    s_test_near_output = NULL;
    s_test_near_output_n = s_test_near_output_capacity = 0;
    s_test_near_pcm = near_pcm;
    s_test_near_frames = near_pcm ? near_frames : 0;
    s_test_near_at = 0;
    s_test_afe_delay = INT_MIN;
    s_test_near_rejected = false;
    s_test_aec_on_blocks = 0;
    s_test_switch_j = SIZE_MAX;
    s_test_switched = false;   /* a flip that raced the last result can't leak in */
    s_test_repeat_at = INT64_MIN;
    muse_epc1_clock_init(&s_test_clock);
    s_test_src_prev_ns = -1;
    s_test_step_min_ns = s_test_step_max_ns = 0;
    s_test_src_steps = 0;
    s_test_aec_on_before = s_test_aec_on_after = 0;
    for (int k = 0; k < 3; k++) {
        s_test_toggle_d[k] = INT_MIN;
        s_test_toggle_corr[k] = NAN;
    }
    s_test_in_idx0 = s_test_out_idx0 = 0;
    if (s_test_near_frames) {
        s_test_near_output_capacity = s_test_near_frames + MUSE_NEAR_MAX_LAG;
        s_test_near_output = heap_caps_calloc(s_test_near_output_capacity,
                                               sizeof(*s_test_near_output), MUSE_BIG_CAPS);
        if (!s_test_near_output) {
            ESP_LOGE(TAG, "near-end bench buffer");
            s_test_near_pcm = NULL;
            s_test_near_frames = s_test_near_output_capacity = 0;
        }
    }
    s_test_skip = settle_frames;
    s_test_raw_n = s_test_output_n = s_test_vad_n = 0;
    s_test_raw_sq = s_test_output_sq = 0;
    s_test = true;
}

static float mean_sq_dbfs(double sum, size_t frames)
{
    return frames ? 10.0f * log10f((float)(sum / frames / (32768.0 * 32768.0)) + 1e-10f) : -100.0f;
}

bool muse_aec_test_result(float *raw_dbfs, float *processed_dbfs, float *erle_db,
                          size_t *frames, size_t *vad_frames, float *near_corr,
                          float *near_gain_db, int *near_lag)
{
    s_test = false;
    s_test_bypass = false;
    s_test_switched = false;
    s_test_toggle = false;
    bool valid = s_test_raw_n && s_test_output_n;
    *near_corr = NAN;
    *near_gain_db = NAN;
    *near_lag = 0;
    if (s_test_near_pcm && s_test_near_output && s_test_near_at > 8000) {
        muse_near_lag_in_t lag_in = {
            .near = s_test_near_pcm, .near_frames = s_test_near_frames,
            .injected = s_test_near_at, .out = s_test_near_output,
            .out_n = s_test_near_output_n,
        };
        int best_lag = muse_near_lag_search(&lag_in, near_corr, near_gain_db);
        *near_lag = best_lag;
        /* Saved output i holds injected input i - lag: output index
         * out0 + i carries input index in0 + i - lag. */
        if (!isfinite(*near_corr)) {
            ESP_LOGW(TAG, "AFE delay D invalid: no lag had enough overlap to score");
        } else if (s_test_near_rejected) {
            ESP_LOGW(TAG, "AFE delay D invalid: a feed carrying injected samples was rejected");
        } else {
            s_test_afe_delay = (int)((int64_t)(s_test_out_idx0 - s_test_in_idx0) + best_lag);
        }
        if (s_test_switch_j != SIZE_MAX && !s_test_near_rejected) {
            /* T-7374: D in steady state before [0] and after [2] the switch,
             * and around it [1]: 2048-sample windows sliding in 256-sample
             * steps from switch - 2048 to switch + 4096, reporting the MAX D
             * (a late stretch of >= ~1536 samples moves it) and the MIN corr
             * of windows that don't straddle the switch (a shorter stretch
             * only dents corr). */
            int64_t base = (int64_t)(s_test_out_idx0 - s_test_in_idx0);
            size_t sw = s_test_switch_j;
            size_t from[3] = {MUSE_NEAR_SKIP, 0, sw + 1024};
            size_t to[3] = {sw, 0, s_test_near_at};
            for (int k = 0; k < 3; k += 2) {
                float gain;
                int lag = muse_near_lag_search_window(&lag_in, from[k], to[k],
                                                      &s_test_toggle_corr[k], &gain);
                if (isfinite(s_test_toggle_corr[k])) s_test_toggle_d[k] = (int)(base + lag);
            }
            size_t scan_from = sw >= MUSE_NEAR_SKIP + 2048 ? sw - 2048 : MUSE_NEAR_SKIP;
            muse_near_lag_scan_t r = muse_near_lag_scan(&lag_in, scan_from, sw + 4096 + 2048,
                                                        2048, 256, sw);
            if (r.max_lag != INT_MIN) s_test_toggle_d[1] = (int)(base + r.max_lag);
            s_test_toggle_corr[1] = r.min_corr;
            ESP_LOGI(TAG, "afe-toggle-test: scan %d windows, %d below |corr| %.1f (no max-D vote)",
                     r.windows, r.unaligned, (double)MUSE_NEAR_SCAN_ALIGNED);
            if (s_test_toggle_d[0] != INT_MIN && s_test_toggle_d[2] != INT_MIN &&
                s_test_toggle_d[0] != s_test_toggle_d[2]) {
                /* T-7375: where the alignment changes in the OUTPUT stream (the
                 * saved buffer is the emitted stream; with the cut off it is
                 * the AFE's own). Expressed as output index - B, the switch's
                 * input index: -512 is where the cut drops, 0 would mean the
                 * repeat starts at B. */
                int l1 = (int)(s_test_toggle_d[0] - base), l2 = (int)(s_test_toggle_d[2] - base);
                size_t lo = sw > 4096 ? sw - 4096 : 0;
                size_t cp = muse_near_lag_change_point(&lag_in, l1, l2, lo, sw + 4096);
                s_test_repeat_at = (int64_t)(s_test_out_idx0 + cp) - (int64_t)(s_test_in_idx0 + sw);
            }
        }
    }
    s_test_near_pcm = NULL;
    s_test_near_frames = s_test_near_at = 0;
    free(s_test_near_output);
    s_test_near_output = NULL;
    s_test_near_output_n = s_test_near_output_capacity = 0;
    if (!valid) return false;
    *raw_dbfs = mean_sq_dbfs(s_test_raw_sq, s_test_raw_n);
    *processed_dbfs = mean_sq_dbfs(s_test_output_sq, s_test_output_n);
    *erle_db = *raw_dbfs - *processed_dbfs;
    *frames = s_test_output_n;
    *vad_frames = s_test_vad_n;
    return true;
}

void muse_aec_set_raw(bool raw) { s_raw_req = raw; }
void muse_aec_set_raw_sink(muse_aec_raw_sink_fn sink) { s_raw_sink = sink; }
bool muse_aec_raw(void) { return s_raw_on; }

int muse_aec_test_afe_delay(void) { return s_test_afe_delay; }
void muse_aec_test_hold_bypass(bool on) { s_test_bypass = on; }
size_t muse_aec_test_aec_on_blocks(void) { return s_test_aec_on_blocks; }
void muse_aec_test_toggle(bool on) { s_test_toggle = on; }
int64_t muse_aec_test_repeat_at(void) { return s_test_repeat_at; }
void muse_aec_set_cut(bool on) { s_cut_enabled = on; }
bool muse_aec_set_probe(bool on)
{
    if (on && !s_probe_ring) {
        int16_t *ring = heap_caps_calloc(PROBE_RING, sizeof(*ring), MUSE_BIG_CAPS);
        int16_t *scratch = heap_caps_calloc(2 * MUSE_AEC_PROBE_N, sizeof(*scratch), MUSE_BIG_CAPS);
        if (!ring || !scratch) {
            free(ring);
            free(scratch);
            return false;
        }
        s_probe_scratch = scratch;
        s_probe.ring = ring;
        s_probe.scratch = scratch;
        s_probe.ring_n = PROBE_RING;
        s_probe.min_rms = PROBE_MIN_RMS;
        s_probe.q = UINT64_MAX;
        s_probe_ring = ring;   /* published before the flag below */
    }
    s_probe_enabled = on;
    return true;
}
void muse_aec_probe_state(bool *on, unsigned *count, bool *estimate, float *dup, float *ctl)
{
    *on = s_probe_enabled;
    *count = s_probe_count;
    *estimate = s_probe_last.dup.estimate;
    *dup = s_probe_last.dup.corr;
    *ctl = s_probe_last.ctl.corr;
}
void muse_aec_cut_state(bool *enabled, bool *cfg_ok, int *feed, int *fetch, unsigned *marks,
                        unsigned *skipped)
{
    *enabled = s_cut_enabled;
    *cfg_ok = s_cut_cfg_ok;
    *feed = s_cut_feed_frames;
    *fetch = s_cut_fetch_frames;
    *marks = s_cut_marks;
    *skipped = s_cut_skipped_no_bypass;
}
void muse_aec_test_stamp_stats(unsigned *steps, int64_t *step_min_us, int64_t *step_max_us,
                               unsigned *lifted)
{
    *steps = s_test_src_steps;
    *step_min_us = s_test_step_min_ns / 1000;
    *step_max_us = s_test_step_max_ns / 1000;
    *lifted = s_test_clock.lifted;
}
bool muse_aec_test_toggle_result(int d[3], float corr[3], size_t on_blocks[2])
{
    for (int k = 0; k < 3; k++) {
        d[k] = s_test_toggle_d[k];
        corr[k] = s_test_toggle_corr[k];
    }
    on_blocks[0] = s_test_aec_on_before;
    on_blocks[1] = s_test_aec_on_after;
    return s_test_switch_j != SIZE_MAX;
}
