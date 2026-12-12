/*
 * Fail-safe reply ducking (T-7581; the operator; Echo ADR-239).
 * Design: firmware/muse-185b/docs/T-7581-fail-safe-ducking.md.
 *
 * The contract: the fallback is main, byte for byte, triggered exactly where
 * main triggers (MUSE_GATE_OPEN while a reply plays). At that point the Mote
 * ducks instead of stopping only when it can attribute the playing audio
 * unambiguously to the open reply (muse_reply_attributable). Leaving a duck
 * because attribution was lost only releases the gain; it never adds a stop
 * main would not have issued. When speech continues past
 * MUSE_DUCK_CONFIRM_MS during an attributable duck, the capture task runs
 * main's own stop block verbatim, under main's own condition (still
 * replying): a real interruption gets main's exact stop, receipt and flush
 * handling, only later. Nothing in playback decides a stop (agent_a smaller
 * cut, mail 01796990116435706734).
 *
 * Who runs what:
 *   - capture (audio) task: muse_duck_step, on a view it reads without the
 *     lock (muse_play_view_t, a seqlock the playback task writes);
 *   - playback task: tagging (muse_reply_tags_*), attribution and gain,
 *     under s_play_mux;
 *   - MQTT task: admission (recent-cid ring, admission sequence), resumes.
 *
 * Header-only so test_reply_duck.c can drive it, including a differential
 * model against main.
 */
#ifndef MUSE_REPLY_DUCK_H
#define MUSE_REPLY_DUCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Echo demo-app placeholders (DUCK_GAIN_FLOOR 0.2, DUCK_RAMP_MS and
 * RESUME_RAMP_MS 30). The confirmed stop sits past Echo's 800 ms decision
 * window (echo-core barge_in.rs DUCK_DECISION_WINDOW_MAX_MS, echo-prismatic
 * 4328b079) plus the kill's trip: a margin, not a clock synchronization. */
#define MUSE_DUCK_GAIN_FLOOR 0.2f
#define MUSE_DUCK_RAMP_MS 30u
#define MUSE_RESUME_RAMP_MS 30u
#define MUSE_DUCK_CONFIRM_MS 1500u
#define MUSE_DUCK_RESTORE_SILENCE_MS 300u

/* ---- Reply generations and per-chunk tags ------------------------------ */

#define MUSE_REPLY_GEN_NONE 0u          /* chime, offline cue, or unknown */
#define MUSE_REPLY_GEN_MASK 0x7fffffffu

static inline uint32_t muse_reply_gen_next(uint32_t gen)
{
    gen = (gen + 1u) & MUSE_REPLY_GEN_MASK;
    return gen ? gen : 1u;
}

#define MUSE_REPLY_SEG_MAX 16

typedef struct {
    uint32_t gen;
    uint64_t frames;
} muse_reply_seg_t;

/*
 * The queue record: {gen, frames} segments in the byte order of the playback
 * ring plus its spill (consecutive frames of one gen merge). It is advisory:
 * the audio path never reads it. When it cannot track the queue (a push with
 * no room, a chunk queued out of order, a short frame) it is marked desync and
 * every chunk is "unknown" until the queue is empty again; the reset records
 * the admission sequence at that moment, and only a reply admitted later can
 * be attributed (agent_a ruling, MUST 3).
 */
typedef struct {
    muse_reply_seg_t seg[MUSE_REPLY_SEG_MAX];
    size_t head, count;
    bool desync;
    uint32_t reset_admit_seq;   /* admission seq at the last desync reset */
} muse_reply_tags_t;

static inline void muse_reply_tags_desync(muse_reply_tags_t *t)
{
    t->desync = true;
}

/* The queue is empty (drain or idle): the record is exact again. A desync
 * being cleared fences attribution to replies admitted after now. */
static inline void muse_reply_tags_reset(muse_reply_tags_t *t, uint32_t admit_seq)
{
    if (t->desync) t->reset_admit_seq = admit_seq;
    t->head = t->count = 0;
    t->desync = false;
}

/* Records frames of gen just queued, in queue order. A push the record
 * cannot hold desyncs it (the audio is queued regardless, as on main). */
static inline void muse_reply_tags_push(muse_reply_tags_t *t, uint32_t gen, uint64_t frames)
{
    if (t->desync || !frames) return;
    if (t->count) {
        muse_reply_seg_t *tail = &t->seg[(t->head + t->count - 1) % MUSE_REPLY_SEG_MAX];
        if (tail->gen == gen) {
            tail->frames += frames;
            return;
        }
    }
    if (t->count == MUSE_REPLY_SEG_MAX) {
        muse_reply_tags_desync(t);
        return;
    }
    t->seg[(t->head + t->count) % MUSE_REPLY_SEG_MAX] = (muse_reply_seg_t){ gen, frames };
    t->count++;
}

/* Frames just taken (or discarded) from the head. Returns the gen of the
 * first frame, or MUSE_REPLY_GEN_NONE when unknown: on desync, or when the
 * record holds less than was taken (then it no longer matches the ring and
 * is desynced). */
static inline uint32_t muse_reply_tags_take(muse_reply_tags_t *t, uint64_t frames)
{
    if (t->desync) return MUSE_REPLY_GEN_NONE;
    if (!t->count) {
        if (frames) muse_reply_tags_desync(t);   /* audio with no record */
        return MUSE_REPLY_GEN_NONE;
    }
    uint32_t gen = t->seg[t->head].gen;
    while (frames && t->count) {
        muse_reply_seg_t *h = &t->seg[t->head];
        uint64_t n = frames < h->frames ? frames : h->frames;
        h->frames -= n;
        frames -= n;
        if (!h->frames) {
            t->head = (t->head + 1) % MUSE_REPLY_SEG_MAX;
            t->count--;
        }
    }
    if (frames) {
        muse_reply_tags_desync(t);   /* took more than recorded */
        return MUSE_REPLY_GEN_NONE;
    }
    return gen;
}

/* ---- Recent correlation ids (MQTT task, under s_play_mux) -------------- */

#define MUSE_RECENT_CIDS 8
#define MUSE_RECENT_CID_CAP 37

typedef struct {
    char cid[MUSE_RECENT_CIDS][MUSE_RECENT_CID_CAP];
    size_t next, count;
} muse_recent_cids_t;

/* Latches whether cid was seen before, THEN records it (agent_a ruling,
 * MUST 2: checked before insertion, so a repeat still in the ring is always
 * caught). A repeat already evicted from the ring is protocol scope. */
static inline bool muse_recent_cids_seen_then_add(muse_recent_cids_t *r, const char *cid)
{
    bool seen = false;
    for (size_t i = 0; i < r->count; i++) {
        if (strncmp(r->cid[i], cid, MUSE_RECENT_CID_CAP) == 0) seen = true;
    }
    /* Bounded copy (not strncpy: GCC's -Wstringop-truncation rejects it
     * under -Werror on the ESP-IDF build). Same result: at most CAP-1
     * bytes, always NUL-terminated. */
    size_t n = 0;
    while (n < MUSE_RECENT_CID_CAP - 1 && cid[n] != 0) n++;
    memcpy(r->cid[r->next], cid, n);
    r->cid[r->next][n] = 0;
    r->next = (r->next + 1) % MUSE_RECENT_CIDS;
    if (r->count < MUSE_RECENT_CIDS) r->count++;
    return seen;
}

/* ---- Attribution ------------------------------------------------------- */

/* Facts about the open reply, set by the MQTT task when it opens and
 * updated under s_play_mux. */
typedef struct {
    uint32_t gen;            /* the open reply's generation */
    uint32_t admit_seq;      /* admission sequence when it opened */
    uint32_t epoch;          /* MQTT connection epoch when it opened */
    bool fresh;              /* opened on chunk_index 0 at start_sample 0 */
    bool seen_before;        /* its cid had opened a session before */
    bool overlap;            /* another reply's chunk was refused meanwhile */
    uint32_t resumes;        /* Echo resumes accepted for it */
} muse_reply_attr_t;

typedef struct {
    uint32_t chunk_gen;      /* gen of the chunk being judged (tags) */
    bool tags_desync;
    uint32_t reset_admit_seq;
    bool session_active;     /* main's s_tts_progress.active */
    bool kill_pending;       /* main's s_tts_progress.kill_pending */
    bool muted;              /* main's s_reply_muted */
    bool ptt_pending;        /* s_flush_req != s_flush_seen */
    uint32_t epoch;          /* current MQTT connection epoch */
    const muse_reply_attr_t *attr;
} muse_attr_in_t;

/* A(G): the chunk can be attributed unambiguously to the open reply. Every
 * clause failing is a reason to fall back to main. */
static inline bool muse_reply_attributable(const muse_attr_in_t *in)
{
    const muse_reply_attr_t *a = in->attr;
    return in->chunk_gen != MUSE_REPLY_GEN_NONE && !in->tags_desync &&   /* 1 */
           in->session_active && a->gen == in->chunk_gen &&               /* 2 */
           !in->kill_pending && !in->muted &&                             /* 3 */
           !in->ptt_pending &&                                            /* 4 */
           a->fresh && !a->seen_before &&                                 /* 5 */
           a->epoch == in->epoch &&                                       /* 6 */
           !a->overlap &&                                                 /* 7 */
           a->admit_seq > in->reset_admit_seq;                            /* 8 */
}

/* ---- The playback-published view (seqlock, playback sole writer) ------- */

/*
 * The snapshot an attributable verdict was computed from (agent_a REBOUND 1,
 * MUST 3 and MUST 5): read under s_play_mux BEFORE A(G) is evaluated, and
 * published with the verdict. The capture task trusts a verdict only while
 * every stamp is still current; any change that can turn A(G) false off the
 * playback task bumps inval (under s_play_mux), so a stale "attributable"
 * can never suppress main's stop.
 */
typedef struct {
    uint32_t epoch;      /* MQTT connection epoch the verdict used */
    uint32_t inval;      /* attribution-invalidation count it was read at */
    uint32_t flush;      /* s_flush_req it was read at (ptt/kill pending) */
} muse_view_stamp_t;

typedef struct {
    bool valid;          /* a stable (untorn) read */
    uint32_t gen;        /* gen of the chunk last written successfully */
    bool attributable;   /* A(gen) at the stamp; false after invalidation */
    uint32_t resumes;    /* Echo resumes accepted for gen */
    muse_view_stamp_t stamp;
    /* Not published by playback: the MQTT task's count of accepted resumes,
     * read directly by the capture task (an atomic, no lock), so a resume
     * vetoes the deadline before playback's next publication. Resumes are
     * accepted only for the open reply. */
    uint32_t resume_events;
} muse_play_view_t;

static inline bool muse_seq_stable(uint32_t before, uint32_t after)
{
    return before == after && !(before & 1u);
}

/* The verdict is provably current: no stamp moved since it was taken and
 * main has not muted. Anything else is the fallback (main's stop). */
static inline bool muse_view_current(const muse_view_stamp_t *was, const muse_view_stamp_t *now,
                                     bool muted)
{
    return was->epoch == now->epoch && was->inval == now->inval &&
           was->flush == now->flush && !muted;
}

/* ---- Capture-side decision ---------------------------------------------- */

typedef struct {
    bool ducked;
    uint32_t gen;
    uint32_t speech_ms, silence_ms;
    uint32_t seen_resumes;
    uint32_t seen_resume_events;   /* v->resume_events when the duck began */
} muse_duck_t;

typedef enum {
    MUSE_DUCK_NONE = 0,
    MUSE_DUCK_DOWN,           /* onset, attributable: duck instead of main's stop */
    MUSE_DUCK_MAIN_STOP,      /* onset, not attributable: main's stop, unchanged */
    MUSE_DUCK_RESTORE,        /* silence, or Echo resumed: gain back, duck over */
    MUSE_DUCK_RELEASE,        /* attribution lost: gain back, no stop */
    MUSE_DUCK_DEADLINE,       /* speech held past the confirm window: the duck ends;
                                 the caller runs main's stop block if still replying */
} muse_duck_action_t;

static inline void muse_duck_reset(muse_duck_t *d)
{
    memset(d, 0, sizeof(*d));
}

/*
 * One capture chunk. onset: main's trigger (gate OPEN while a reply plays).
 * speech: VAD speech outside the AEC warm-up. v: the latest playback view
 * (v->valid false for an unstable or stale read).
 */
static inline muse_duck_action_t muse_duck_step(muse_duck_t *d, const muse_play_view_t *v,
                                                bool onset, bool speech, uint32_t chunk_ms)
{
    if (onset) {
        /* Every onset decides from its own view (agent_a REBOUND 1, MUST 5):
         * an old ducked=true never carries an onset past main's stop. */
        if (!(v->valid && v->attributable && v->gen != MUSE_REPLY_GEN_NONE)) {
            muse_duck_reset(d);
            return MUSE_DUCK_MAIN_STOP;
        }
        if (!(d->ducked && d->gen == v->gen && d->seen_resumes == v->resumes)) {
            d->ducked = true;
            d->gen = v->gen;
            d->speech_ms = chunk_ms;
            d->silence_ms = 0;
            d->seen_resumes = v->resumes;
            d->seen_resume_events = v->resume_events;
            return MUSE_DUCK_DOWN;
        }
        /* The same talk-over, still ducked on the same reply: the hold
         * continues below. */
    }
    if (!d->ducked) return MUSE_DUCK_NONE;
    /* An unstable read mid-duck changes nothing; a stable one decides. */
    if (v->valid) {
        if (v->gen != d->gen || !v->attributable) {
            muse_duck_reset(d);
            return MUSE_DUCK_RELEASE;
        }
        if (v->resumes != d->seen_resumes) {
            muse_duck_reset(d);
            return MUSE_DUCK_RESTORE;   /* Echo ruled the talk-over brief */
        }
    }
    if (speech) {
        d->speech_ms += chunk_ms;
        d->silence_ms = 0;
        if (d->speech_ms >= MUSE_DUCK_CONFIRM_MS) {
            /* Main stops only at an onset, so the deadline's stop must be
             * justified by the duck it ends (agent_a, smaller-cut REBOUND):
             * 1. the view is coherent and current and still attributes the
             *    same gen the duck began on (a torn read is not);
             * 2. no resume has been accepted since the duck began (read
             *    from the MQTT side, not playback's publication).
             * Either failing: no stop, the duck is released. */
            bool coherent = v->valid && v->attributable && v->gen == d->gen;
            bool resumed = v->resume_events != d->seen_resume_events;
            muse_duck_reset(d);
            return coherent && !resumed ? MUSE_DUCK_DEADLINE : MUSE_DUCK_RELEASE;
        }
        return MUSE_DUCK_NONE;
    }
    d->silence_ms += chunk_ms;
    if (d->silence_ms >= MUSE_DUCK_RESTORE_SILENCE_MS) {
        muse_duck_reset(d);
        return MUSE_DUCK_RESTORE;
    }
    return MUSE_DUCK_NONE;
}

/* Gain request word: gen << 1 | 1; 0 is no request. Generation 0 never. */
static inline uint32_t muse_duck_request_make(uint32_t gen)
{
    return gen == MUSE_REPLY_GEN_NONE ? 0u : ((gen << 1) | 1u);
}

static inline bool muse_duck_request_for(uint32_t req, uint32_t gen)
{
    return gen != MUSE_REPLY_GEN_NONE && (req & 1u) && (req >> 1) == (gen & MUSE_REPLY_GEN_MASK);
}

/* ---- Gain ---------------------------------------------------------------- */

static inline float muse_duck_ramp_step(uint32_t ramp_ms, uint32_t rate)
{
    uint32_t frames = ramp_ms * rate / 1000u;
    return frames ? (1.0f - MUSE_DUCK_GAIN_FLOOR) / (float)frames : 1.0f;
}

/* Applies the gain in place, ramping *gain linearly toward the floor (ducked)
 * or unity; at unity with nothing to ramp the samples are untouched. */
static inline void muse_duck_gain_apply(float *gain, bool ducked, float down_step,
                                        float up_step, int16_t *pcm, size_t n)
{
    const float target = ducked ? MUSE_DUCK_GAIN_FLOOR : 1.0f;
    if (*gain == 1.0f && target == 1.0f) return;
    for (size_t i = 0; i < n; i++) {
        if (*gain > target) {
            *gain -= down_step;
            if (*gain < target) *gain = target;
        } else if (*gain < target) {
            *gain += up_step;
            if (*gain > target) *gain = target;
        }
        float v = (float)pcm[i] * *gain;
        pcm[i] = (int16_t)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
    }
}

#endif /* MUSE_REPLY_DUCK_H */
