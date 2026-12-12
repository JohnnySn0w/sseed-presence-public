/*
 * Offline cue (T-7416). When the Echo voice link is down, a push-to-talk
 * press used to vanish without a sign: the uplink drops the audio and no
 * reply ever comes. Confirming a press while disconnected now plays a short
 * falling two-note cue through the normal playback path (queued by the
 * playback task after any flush the press caused), at most once per
 * MUSE_OFFLINE_CUE_MIN_MS so repeated presses don't nag. Hands-free speech
 * gets no cue: VAD false positives would make the device beep at the room.
 *
 * Header-only so the host test (test_offline_cue.c) can drive it.
 */
#ifndef MUSE_OFFLINE_CUE_H
#define MUSE_OFFLINE_CUE_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MUSE_OFFLINE_CUE_MIN_MS 8000u
#define MUSE_OFFLINE_CUE_NOTE_MS 120u          /* each of the two notes */
#define MUSE_OFFLINE_CUE_PEAK 2400.0f          /* quieter than a reply */

typedef struct {
    bool played;        /* a cue has played since boot */
    uint32_t last_ms;   /* when it played (wrapping ms clock) */
} muse_offline_cue_t;

/* True if a cue may play now. Does not record anything: call
 * muse_offline_cue_mark() only once the cue is actually queued, so a cue that
 * never reached the speaker does not spend the rate limit. A connected link
 * never cues. Unsigned subtraction keeps the interval correct across the
 * 32-bit ms wrap. */
static inline bool muse_offline_cue_due(const muse_offline_cue_t *c, bool connected,
                                        uint32_t now_ms)
{
    if (connected) return false;
    return !c->played || (uint32_t)(now_ms - c->last_ms) >= MUSE_OFFLINE_CUE_MIN_MS;
}

static inline void muse_offline_cue_mark(muse_offline_cue_t *c, uint32_t now_ms)
{
    c->played = true;
    c->last_ms = now_ms;
}

/* Ordering against the playback flush. A press that talks over a reply bumps
 * the flush counter, and the playback task's drain empties the ring; a cue
 * queued before that drain would be erased with it. The press records the
 * flush generation it produced (`want`); the playback task queues the cue only
 * once it has processed that flush (`seen` caught up). Wrap-safe. */
static inline bool muse_offline_cue_after_flush(unsigned seen, unsigned want)
{
    return (int)(seen - want) >= 0;
}

/* Frames the cue occupies at `rate` Hz. */
static inline size_t muse_offline_cue_frames(uint32_t rate)
{
    return (size_t)(2u * MUSE_OFFLINE_CUE_NOTE_MS * rate / 1000u);
}

/* Synthesizes the cue into pcm (muse_offline_cue_frames(rate) samples):
 * E5 then A4, each with a raised-cosine envelope so neither edge clicks. */
static inline void muse_offline_cue_synth(int16_t *pcm, uint32_t rate)
{
    static const float freqs[2] = { 659.25f, 440.0f };
    const size_t note = (size_t)(MUSE_OFFLINE_CUE_NOTE_MS * rate / 1000u);
    const float pi = 3.14159265358979f;
    for (size_t k = 0; k < 2 * note; k++) {
        size_t j = k % note;
        float env = 0.5f - 0.5f * cosf(2.0f * pi * (float)j / (float)(note - 1));
        float v = sinf(2.0f * pi * freqs[k / note] * (float)j / (float)rate);
        pcm[k] = (int16_t)(v * env * MUSE_OFFLINE_CUE_PEAK);
    }
}

#endif /* MUSE_OFFLINE_CUE_H */
