/*
 * Mote uplink transport gate: AFE VAD plus pre-roll/tail, with AEC hold
 * windows where VAD is known to fire on residual echo or startup noise.
 *
 * Why the warm-up exists: after boot the ESP-SR full-duplex AEC's adaptive
 * filter is untrained. On the first reply it leaves enough speaker residual
 * for VAD to open after about 0.4 s (measured on hardware, T-5800); once it
 * has heard roughly 0.4-0.8 s of reference it converges and speaker-only
 * playback stays closed. So while playback is running and fewer than
 * MUSE_VOICE_WARMUP_FRAMES of reference have been played since boot, the
 * gate refuses to open and discards pre-roll (it holds echo, not speech).
 * Two more holds were found on hardware the same day:
 *  - Reply onset: even with a converged filter, every reply leaves a short
 *    residual burst (~0.1 s after onset, gone by ~0.4 s, peak ~650-810) that
 *    opens VAD. ESP-SR reports VAD's rising edge up to vad_delay_ms +
 *    vad_min_speech_ms (128 + 128 ms) after the audio, so a 0.5 s hold let
 *    the burst's late edge open the gate at ~0.6 s on a near-silent chunk.
 *    The first MUSE_VOICE_ONSET_FRAMES of each reply (burst end plus VAD
 *    latency plus margin) are held.
 *  - Connect settle: right after (re)connect the AFE VAD opened on the noise
 *    floor (peak 3-6). The first MUSE_VOICE_SETTLE_CHUNKS after connect hold.
 *  - VAD hangover: ESP-SR keeps VAD at SPEECH for vad_min_noise_ms (1000 ms
 *    by default) after the audio goes quiet, so a burst that trips VAD inside
 *    a hold still reads as SPEECH after the hold ends. Speaker-only passes
 *    leaked exactly that way. VAD that is high while a hold ends therefore
 *    counts as echo: the gate opens only on a fresh rising edge, after VAD has
 *    fallen at least once outside the hold.
 *  - Underrun re-onset: the I2S DMA queues only 40 ms. If the next reply frame
 *    arrives later than that, the restart leaves the same residual burst as a
 *    reply onset (seen 2.5 s into a reply), so the playback side restarts the
 *    onset hold (muse_voice_gap_is_onset).
 * Outside these windows VAD drives the gate normally, including real
 * barge-in during playback. Cost: talk-over in the first 0.8 s of a reply
 * (1 s on the first reply after boot) is heard at the speaker's first pause
 * once the hold ends. No amplitude threshold and no
 * vad_mute_playback are involved.
 *
 * Header-only and free of ESP-IDF so it can be unit-tested on the host.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MUSE_VOICE_PREROLL_CHUNKS 13   /* 260 ms */
#define MUSE_VOICE_TAIL_CHUNKS 25      /* 500 ms */
#ifndef MUSE_VOICE_WARMUP_FRAMES
#define MUSE_VOICE_WARMUP_FRAMES 48000u /* 3.0 s of reference since boot (T-5863) */
#endif
#ifndef MUSE_VOICE_ONSET_FRAMES
#define MUSE_VOICE_ONSET_FRAMES 12800u  /* 0.8 s into every reply */
#endif
#ifndef MUSE_VOICE_SETTLE_CHUNKS
#define MUSE_VOICE_SETTLE_CHUNKS 75     /* 1.5 s after (re)connect */
#endif
#ifndef MUSE_VOICE_UNDERRUN_MS
#define MUSE_VOICE_UNDERRUN_MS 40u      /* I2S TX DMA depth: 4 x 160 frames */
#endif

typedef struct {
    size_t pre_next, pre_fill;
    int tail;
    int settle;      /* chunks left in the post-connect hold */
    bool tainted;    /* VAD has stayed high since it was seen inside a hold */
    bool speech;
} muse_voice_gate_t;

typedef enum {
    MUSE_GATE_HOLD = 0,   /* buffer into pre-roll, send nothing */
    MUSE_GATE_OPEN,       /* flush pre-roll (current chunk included) */
    MUSE_GATE_SEND,       /* send the current chunk */
} muse_gate_action_t;

static inline void muse_voice_gate_reset(muse_voice_gate_t *g)
{
    g->pre_fill = 0;
    g->tail = 0;
    g->settle = MUSE_VOICE_SETTLE_CHUNKS;
    g->tainted = false;
    g->speech = false;
}

/* Playback side: a wait longer than the DMA depth starved the speaker. */
static inline bool muse_voice_gap_is_onset(uint32_t waited_ms)
{
    return waited_ms > MUSE_VOICE_UNDERRUN_MS;
}

/* ref_frames: reference played since boot; reply_frames: since this reply began. */
static inline bool muse_voice_warming(bool playing, uint32_t ref_frames,
                                      uint32_t reply_frames)
{
    return playing && (ref_frames < MUSE_VOICE_WARMUP_FRAMES ||
                       reply_frames < MUSE_VOICE_ONSET_FRAMES);
}

/*
 * Advances the gate for one chunk. For HOLD/OPEN the caller has already
 * stored the chunk at slot pre_next before calling (see muse_voice_gate_slot).
 * On OPEN, first and count describe the ring slots to send, oldest first.
 */
static inline muse_gate_action_t muse_voice_gate_step(muse_voice_gate_t *g,
                                                      bool vad_speech, bool warming,
                                                      size_t *first, size_t *count)
{
    if (!g->speech) {
        g->pre_next = (g->pre_next + 1) % MUSE_VOICE_PREROLL_CHUNKS;
        if (g->pre_fill < MUSE_VOICE_PREROLL_CHUNKS) g->pre_fill++;
        if (g->settle > 0) g->settle--;
        if (warming || g->settle > 0) {
            g->tainted = vad_speech;
            g->pre_fill = 0; /* echo-contaminated; never ship it */
            return MUSE_GATE_HOLD;
        }
        if (g->tainted) {
            if (vad_speech) {
                g->pre_fill = 0; /* hangover from held echo */
                return MUSE_GATE_HOLD;
            }
            g->tainted = false;
        }
        if (!vad_speech) return MUSE_GATE_HOLD;
        *first = (g->pre_next + MUSE_VOICE_PREROLL_CHUNKS - g->pre_fill) %
                 MUSE_VOICE_PREROLL_CHUNKS;
        *count = g->pre_fill;
        g->pre_fill = 0;
        g->speech = true;
        g->tail = MUSE_VOICE_TAIL_CHUNKS;
        return MUSE_GATE_OPEN;
    }
    /* Already open (speech began before the reply): keep the utterance. */
    if (vad_speech) {
        g->tail = MUSE_VOICE_TAIL_CHUNKS;
    } else if (g->tail > 0 && --g->tail == 0) {
        g->speech = false;
    }
    return MUSE_GATE_SEND;
}

/* Ring slot where the caller stores the current chunk before stepping. */
static inline size_t muse_voice_gate_slot(const muse_voice_gate_t *g)
{
    return g->pre_next;
}
