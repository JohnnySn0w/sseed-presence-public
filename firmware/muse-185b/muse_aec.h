/* ESP-SR AFE adapter for the Waveshare 1.85B packed capture stream. */
#pragma once

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/* ES7210 gain while the continuous AFE runs (T-5800). At 0 dB a talker at
 * conversational distance reached the AFE output at only -50 dBFS and WebRTC
 * VAD rarely fired. The board raises MIC3 (the DAC reference) with MIC1/MIC2
 * up to this level, so the mic/reference ratio the AEC was characterized at
 * is unchanged; loud replies on the x10 reference stay below clipping. */
#define MUSE_AEC_MIC_GAIN_DB 12

esp_err_t muse_aec_init(void);
bool muse_aec_ready(void);
bool muse_aec_vad_speech(void);

/* The capture callback returns packed [MIC3/reference, MIC1, unused, MIC2].
 * Feed runs on its own task because ESP-SR requires feed and fetch to make
 * progress concurrently. */
typedef esp_err_t (*muse_aec_capture_fn)(int16_t *tdm, size_t frames);
esp_err_t muse_aec_start(muse_aec_capture_fn capture);
size_t muse_aec_take(int16_t *mono, size_t frames);
/* EPC1 (T-6391): call muse_aec_stamp_begin() before the takes that make up
 * one chunk; muse_aec_stamp_us() then returns the esp_timer time (us) at or
 * before which the chunk's first sample was heard, or INT64_MIN if unknown.
 * Same task as muse_aec_take(). */
void muse_aec_stamp_begin(void);
int64_t muse_aec_stamp_us(void);
bool muse_aec_pause(int timeout_ms);
/* Far-end (reply) playback state from the SSEED bridge. ESP-SR's AEC loses
 * its converged filter while it processes input with a silent reference
 * (T-5800: onset residual peaked 27 after a 0.5 s gap, 244 after 2 s, 935
 * after 8 s), so once the bridge reports playback the AEC is bypassed from
 * a short tail after each reply until the next one. Without calls the AEC
 * stays on. */
void muse_aec_far_active(bool active);
void muse_aec_resume(void);
void muse_aec_idle_block(bool block);   /* T-5782: block instead of polling when idle */
void muse_aec_reset(void);
/* Capture mode (T-5856): skip the AFE (AEC, BSS, VADNet) and hand back raw
 * MIC1 instead, to save the AFE's compute. Applied block by block in the feed
 * task; VAD reads false while raw. */
void muse_aec_set_raw(bool raw);
/* T-5856 raw recording tap: every captured TDM block (TDM slots: MIC1 = 1,
 * MIC2 = 3, MIC3 reference = 0) goes to the sink before the AFE or the raw
 * MIC1 path sees it, from the feed task, whatever mode the AFE is in. The sink
 * must not block. */
#define MUSE_AEC_TDM_CHANNELS 4
#define MUSE_AEC_SLOT_MIC1 1
#define MUSE_AEC_SLOT_MIC2 3
typedef void (*muse_aec_raw_sink_fn)(const int16_t *tdm, size_t frames);
void muse_aec_set_raw_sink(muse_aec_raw_sink_fn sink);
bool muse_aec_raw(void);

/* Bench-only steady-state echo measurement used by test.loopback. */
void muse_aec_test_start(size_t settle_frames, const int16_t *near_pcm, size_t near_frames);
bool muse_aec_test_result(float *raw_dbfs, float *processed_dbfs, float *erle_db,
                          size_t *frames, size_t *vad_frames, float *near_corr,
                          float *near_gain_db, int *near_lag);
/* T-6895: the AFE's internal delay D in samples, measured by the last
 * near-end injection (speech-doubletalk-test): where the injected speech
 * came out of the AFE, in output-index terms, minus where it went in.
 * EPC1 maps output index k to input index k, so D is how far AFE-path
 * stamps run late without a margin. INT_MIN when the last test had no
 * near-end measurement. Valid after muse_aec_test_result(). */
int muse_aec_test_afe_delay(void);
/* T-7373: call before muse_aec_test_start to hold the AEC bypassed for that
 * test (the between-replies mode); cleared by muse_aec_test_result. */
void muse_aec_test_hold_bypass(bool on);
/* Blocks carrying injected near-end that were fed with the AEC on (0 proves
 * a bypassed test really ran bypassed). */
size_t muse_aec_test_aec_on_blocks(void);
/* T-7374: call before muse_aec_test_start to flip the AEC mode once, halfway
 * through the injection, with no reset (start bypassed via
 * muse_aec_test_hold_bypass(true) for off->on, or not for on->off). After
 * muse_aec_test_result, muse_aec_test_toggle_result gives D (INT_MIN if no
 * estimate) and corr in steady state before the switch [0] and after it [2];
 * around it [1] it gives the MAX D and the MIN non-straddling corr over
 * 2048-sample windows sliding from switch - 2048 to switch + 4096
 * (muse_near_lag_scan); plus the injected blocks fed with the AEC on
 * before/after it; false if the switch never happened. */
void muse_aec_test_toggle(bool on);
bool muse_aec_test_toggle_result(int d[3], float corr[3], size_t on_blocks[2]);
/* T-7375: during a toggle test, each read's source stamp went through a real
 * EPC1 clock: the number of steps, the min/max deviation of a step from the
 * nominal chunk length (a backwards step or a forward jump shows here), and
 * how many frames the clock lifted LATER than their source stamp. */
void muse_aec_test_stamp_stats(unsigned *steps, int64_t *step_min_us, int64_t *step_max_us,
                               unsigned *lifted);
/* T-7375: after a toggle test whose before/after alignments differ, the
 * output-stream change point minus the switch's input index (INT64_MIN if
 * not measured). With the cut off, off2on measures where the AFE starts
 * re-emitting (the cut assumes -512); with the cut on the emitted stream has
 * one alignment, so it is not measured. */
int64_t muse_aec_test_repeat_at(void);
/* T-7375: the AEC-on repeat cut (default off): enable, and its state. */
void muse_aec_set_cut(bool on);
/* T-7375: the AEC turn-on repeat probe (default off, not saved): false if
 * its buffers could not be allocated. State: on, probes run, last result. */
bool muse_aec_set_probe(bool on);
void muse_aec_probe_state(bool *on, unsigned *count, bool *estimate, float *dup, float *ctl);
void muse_aec_cut_state(bool *enabled, bool *cfg_ok, int *feed, int *fetch, unsigned *marks,
                        unsigned *skipped);
