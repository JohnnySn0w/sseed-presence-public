/*
 * BOOT-button press classification for the Mote (T-5855).
 *
 * A short press toggles sleep and must never reach Echo; a hold is
 * push-to-talk. Both start the same way, so audio is buffered from the
 * press and only released once the hold passes MUSE_PTT_TAP_MS (then the
 * buffer is flushed and later chunks stream live). The decision is made on
 * elapsed time, not on audio chunks, so a long hold with no audio flowing
 * (link down, AFE idle) is still a hold and never puts the device to sleep.
 *
 * Header-only and free of ESP-IDF so it can be unit-tested on the host.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifndef MUSE_PTT_TAP_MS
#define MUSE_PTT_TAP_MS 500u   /* shorter presses are taps (sleep/wake) */
#endif

/* T-6918: after a hold is released, keep streaming real captured audio this
 * long, so Echo's VAD hears the end of speech and closes the turn. Sized from
 * the daemon's Silero min_silence_duration_ms (500 ms, the default in
 * echo-prismatic crates/echo-adapter-silero-vad/src/config.rs) plus 300 ms of
 * margin. If min_silence is raised, raise this with it. */
#define MUSE_PTT_ECHO_MIN_SILENCE_MS 500u
#ifndef MUSE_PTT_TAIL_MS
#define MUSE_PTT_TAIL_MS (MUSE_PTT_ECHO_MIN_SILENCE_MS + 300u)
#endif

typedef struct {
    bool held;
    bool confirmed;   /* the hold passed MUSE_PTT_TAP_MS: streaming */
    uint32_t since;   /* press time, ms (wraps) */
    bool tailing;     /* a hold was released: streaming the tail */
    uint32_t tail_from;   /* release time, ms (wraps) */
} muse_ptt_t;

typedef enum {
    MUSE_PTT_IDLE = 0,  /* no press: normal mode behavior */
    MUSE_PTT_BUFFER,    /* pressed, still possibly a tap: keep the chunk */
    MUSE_PTT_FLUSH,     /* just became a hold: send the buffer, then this chunk */
    MUSE_PTT_SEND,      /* holding: send this chunk */
    MUSE_PTT_TAIL,      /* released after a hold: send this chunk (end-of-turn tail) */
} muse_ptt_action_t;

static inline void muse_ptt_press(muse_ptt_t *p, uint32_t now_ms)
{
    p->held = true;
    p->confirmed = false;
    p->since = now_ms;
    p->tailing = false;   /* a new press during the tail: the turn goes on */
}

/* Called for every 20 ms capture chunk. */
static inline muse_ptt_action_t muse_ptt_step(muse_ptt_t *p, uint32_t now_ms)
{
    if (!p->held) {
        if (p->tailing && (uint32_t)(now_ms - p->tail_from) < MUSE_PTT_TAIL_MS) {
            return MUSE_PTT_TAIL;
        }
        p->tailing = false;
        return MUSE_PTT_IDLE;
    }
    if (p->confirmed) return MUSE_PTT_SEND;
    if ((uint32_t)(now_ms - p->since) >= MUSE_PTT_TAP_MS) {
        p->confirmed = true;
        return MUSE_PTT_FLUSH;
    }
    return MUSE_PTT_BUFFER;
}

/* Returns true when the press was a tap: released before it became a hold. */
static inline bool muse_ptt_release(muse_ptt_t *p, uint32_t now_ms)
{
    bool tap = p->held && !p->confirmed &&
               (uint32_t)(now_ms - p->since) < MUSE_PTT_TAP_MS;
    if (p->held && p->confirmed) {   /* end of a hold: stream the tail */
        p->tailing = true;
        p->tail_from = now_ms;
    }
    p->held = false;
    p->confirmed = false;
    return tap;
}
