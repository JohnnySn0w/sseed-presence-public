#ifndef MUSE_TTS_PROGRESS_H
#define MUSE_TTS_PROGRESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MUSE_TTS_PROGRESS_CID_CAP 37
#define MUSE_TTS_PROGRESS_CONTEXT_CAP 64

static inline bool muse_tts_progress_bounded_len(const char *value, size_t bound,
                                                  size_t *length)
{
    if (!value || !bound || !length) return false;
    const char *end = memchr(value, '\0', bound);
    if (!end) return false;
    *length = (size_t)(end - value);
    return true;
}

static inline bool muse_tts_progress_ranges_overlap(const void *left, size_t left_size,
                                                     const void *right, size_t right_size)
{
    if (!left_size || !right_size) return false;
    const uintptr_t left_start = (uintptr_t)left;
    const uintptr_t right_start = (uintptr_t)right;
    if (left_start > UINTPTR_MAX - left_size || right_start > UINTPTR_MAX - right_size) {
        return true;
    }
    return left_start < right_start + right_size && right_start < left_start + left_size;
}

static inline bool muse_tts_progress_topic_suffix(char *out, size_t capacity,
                                                   const char *base, size_t base_capacity,
                                                   const char *suffix, size_t suffix_capacity)
{
    if (!out || !capacity) return false;
    /* Overlap is rejected without writing: clearing out[0] could corrupt the
     * input whose storage the caller must retain after refusal. */
    if ((base && base_capacity &&
         muse_tts_progress_ranges_overlap(out, capacity, base, base_capacity)) ||
        (suffix && suffix_capacity &&
         muse_tts_progress_ranges_overlap(out, capacity, suffix, suffix_capacity))) {
        return false;
    }
    size_t base_len;
    size_t suffix_len;
    if (!muse_tts_progress_bounded_len(base, base_capacity, &base_len) ||
        !muse_tts_progress_bounded_len(suffix, suffix_capacity, &suffix_len) ||
        base_len > SIZE_MAX - suffix_len - 1) {
        out[0] = '\0';
        return false;
    }
    const size_t needed = base_len + suffix_len + 1;
    if (needed > capacity) {
        out[0] = '\0';
        return false;
    }
    memcpy(out, base, base_len);
    memcpy(out + base_len, suffix, suffix_len + 1);
    return true;
}

typedef struct {
    bool active;
    bool kill_pending;
    bool completed_pending;
    char correlation_id[MUSE_TTS_PROGRESS_CID_CAP];
    char capture_context_id[MUSE_TTS_PROGRESS_CONTEXT_CAP];
    uint64_t rendered_frames;
    uint64_t total_frames;
    uint64_t base_frames;   /* T-7585: reply sample where this session started */
} muse_tts_progress_t;

typedef struct {
    char correlation_id[MUSE_TTS_PROGRESS_CID_CAP];
    char capture_context_id[MUSE_TTS_PROGRESS_CONTEXT_CAP];
    uint64_t rendered_frames;
    uint64_t total_frames;
} muse_tts_progress_receipt_t;

static inline void muse_tts_progress_init(muse_tts_progress_t *state)
{
    memset(state, 0, sizeof(*state));
}

static inline bool muse_tts_progress_uuid_ok(const char *value)
{
    if (!value || strlen(value) != 36) return false;
    for (size_t i = 0; i < 36; ++i) {
        const char c = value[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                     (c >= 'A' && c <= 'F'))) {
            return false;
        }
    }
    return true;
}

static inline bool muse_tts_progress_context_ok(const char *value)
{
    if (!value || !value[0] || strlen(value) >= MUSE_TTS_PROGRESS_CONTEXT_CAP) return false;
    for (const char *p = value; *p; ++p) {
        if (!( (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
               (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) return false;
    }
    return true;
}

static inline bool muse_tts_progress_matches(const muse_tts_progress_t *state,
                                             const char *correlation_id,
                                             const char *capture_context_id)
{
    return state->active && correlation_id && capture_context_id &&
           strcmp(state->correlation_id, correlation_id) == 0 &&
           strcmp(state->capture_context_id, capture_context_id) == 0;
}

/* T-7375 bench (2026-12-03): a reply that played to the end is over once
 * every frame of its declared total (from the final chunk or EOS) has been
 * rendered and no kill is pending. Echo sends no tts.completed to the device
 * topic for a Mote context, so waiting for one (completed_pending) left the
 * session open after every natural reply and the device dropped every later
 * reply as "stale or overlapping" until a talk-over or reboot. */
static inline bool muse_tts_progress_fully_rendered(const muse_tts_progress_t *state)
{
    /* T-7585: total_frames is a position in the whole reply; a session that
     * opened mid-reply (after a reconnect) rendered only total - base. */
    if (!state->active || state->kill_pending || !state->total_frames) return false;
    if (state->total_frames <= state->base_frames) return true;
    return state->rendered_frames >= state->total_frames - state->base_frames;
}

static inline bool muse_tts_progress_accept_chunk(muse_tts_progress_t *state,
                                                  const char *correlation_id,
                                                  const char *capture_context_id)
{
    if (!muse_tts_progress_uuid_ok(correlation_id) ||
        !muse_tts_progress_context_ok(capture_context_id)) return false;
    if (state->active) {
        bool same = muse_tts_progress_matches(state, correlation_id, capture_context_id);
        /* A new reply may replace one that already played to the end, even
         * before the playback task's idle tick closes it. */
        if (!same && muse_tts_progress_fully_rendered(state)) {
            muse_tts_progress_init(state);
        } else {
            return !state->kill_pending && !state->completed_pending && same;
        }
    }
    muse_tts_progress_init(state);
    state->active = true;
    memcpy(state->correlation_id, correlation_id, MUSE_TTS_PROGRESS_CID_CAP);
    memcpy(state->capture_context_id, capture_context_id,
           strlen(capture_context_id) + 1);
    return true;
}

/* The existing REPLY_GAP_MS + muted boundary is the device's proof that a
 * later chunk is a new reply after a local talk-over whose server kill was
 * lost. It abandons the stale session without fabricating an ack. */
/* T-7585: accept_chunk / replace_after_gap that also records where in the
 * reply a NEW session starts. After a reconnect Echo keeps streaming the same
 * reply, so the session reopens mid-reply at start_frame; without the base its
 * end (an absolute total) is never reached and every later reply is dropped. */
static inline bool muse_tts_progress_accept_chunk_at(muse_tts_progress_t *state,
                                                     const char *correlation_id,
                                                     const char *capture_context_id,
                                                     uint64_t start_frame,
                                                     bool replace_after_gap);

static inline bool muse_tts_progress_replace_after_gap(muse_tts_progress_t *state,
                                                       const char *correlation_id,
                                                       const char *capture_context_id)
{
    if (!muse_tts_progress_uuid_ok(correlation_id) ||
        !muse_tts_progress_context_ok(capture_context_id)) return false;
    muse_tts_progress_init(state);
    return muse_tts_progress_accept_chunk(state, correlation_id, capture_context_id);
}

static inline bool muse_tts_progress_accept_chunk_at(muse_tts_progress_t *state,
                                                     const char *correlation_id,
                                                     const char *capture_context_id,
                                                     uint64_t start_frame,
                                                     bool replace_after_gap)
{
    bool continuing = !replace_after_gap &&
        muse_tts_progress_matches(state, correlation_id, capture_context_id);
    bool ok = replace_after_gap
        ? muse_tts_progress_replace_after_gap(state, correlation_id, capture_context_id)
        : muse_tts_progress_accept_chunk(state, correlation_id, capture_context_id);
    if (ok && !continuing) state->base_frames = start_frame;
    return ok;
}

static inline void muse_tts_progress_abandon(muse_tts_progress_t *state)
{
    muse_tts_progress_init(state);
}

static inline void muse_tts_progress_note_rendered(muse_tts_progress_t *state,
                                                   uint64_t frames)
{
    if (!state->active) return;
    if (UINT64_MAX - state->rendered_frames < frames) {
        state->rendered_frames = UINT64_MAX;
    } else {
        state->rendered_frames += frames;
    }
}

static inline bool muse_tts_progress_final_total(uint64_t start_frame,
                                                 uint64_t declared_frames,
                                                 uint64_t decoded_frames,
                                                 uint64_t *total_frames)
{
    if (!total_frames || declared_frames != decoded_frames ||
        UINT64_MAX - start_frame < declared_frames) return false;
    *total_frames = start_frame + declared_frames;
    return true;
}

static inline bool muse_tts_progress_note_eos(muse_tts_progress_t *state,
                                              const char *correlation_id,
                                              const char *capture_context_id,
                                              bool is_final,
                                              uint64_t total_frames)
{
    if (!is_final || !muse_tts_progress_matches(state, correlation_id, capture_context_id)) {
        return false;
    }
    state->total_frames = total_frames;
    return true;
}

static inline bool muse_tts_progress_mark_killed(muse_tts_progress_t *state,
                                                 const char *correlation_id,
                                                 const char *capture_context_id)
{
    if (!muse_tts_progress_matches(state, correlation_id, capture_context_id) ||
        state->kill_pending) return false;
    state->kill_pending = true;
    state->completed_pending = false;
    return true;
}

static inline bool muse_tts_progress_mark_completed(muse_tts_progress_t *state,
                                                    const char *correlation_id,
                                                    const char *capture_context_id)
{
    if (!muse_tts_progress_matches(state, correlation_id, capture_context_id) ||
        state->kill_pending || state->completed_pending) return false;
    state->completed_pending = true;
    return true;
}

static inline bool muse_tts_progress_take_after_silence(muse_tts_progress_t *state,
                                                        muse_tts_progress_receipt_t *receipt)
{
    if (!state->active || !state->kill_pending || !receipt) return false;
    memcpy(receipt->correlation_id, state->correlation_id, sizeof(receipt->correlation_id));
    memcpy(receipt->capture_context_id, state->capture_context_id,
           sizeof(receipt->capture_context_id));
    /* T-7586: the position in the whole reply. A session reopened mid-reply
     * after a reconnect (T-7585) rendered from base_frames onward. */
    receipt->rendered_frames = UINT64_MAX - state->base_frames < state->rendered_frames
        ? UINT64_MAX : state->base_frames + state->rendered_frames;
    receipt->total_frames = state->total_frames;
    muse_tts_progress_init(state);
    return true;
}

static inline bool muse_tts_progress_close_natural_after_silence(muse_tts_progress_t *state)
{
    if (!state->active || state->kill_pending || !state->completed_pending) return false;
    muse_tts_progress_init(state);
    return true;
}

/* Close a reply that played to the end without waiting for tts.completed
 * (see muse_tts_progress_fully_rendered). Sends nothing: a natural reply has
 * no device ack. Called from the playback task's idle tick. */
static inline bool muse_tts_progress_close_natural_local(muse_tts_progress_t *state)
{
    if (!muse_tts_progress_fully_rendered(state)) return false;
    muse_tts_progress_init(state);
    return true;
}

/* T-7583: a reconnect ends any open reply. The rest of a reply cut by a
 * disconnect never arrives (raw chunks are QoS 0 and the EOS can be lost with
 * the session), so a session with no total would stay open for good and
 * accept_chunk would drop every later reply as stale until a reboot (seen on
 * the 2026-12-03 bench: a route switch mid-reply, then no reply was heard).
 * A killed reply's pending ack goes too: Echo has already given up on it
 * (kill-ack timeout). Audio still buffered from the old reply plays out;
 * note_rendered ignores it once the session is closed. Returns whether an
 * open session was dropped. */
static inline bool muse_tts_progress_end_on_reconnect(muse_tts_progress_t *state)
{
    bool was_active = state->active;
    muse_tts_progress_init(state);
    return was_active;
}

/* T-7579 (2): the reply the device last closed naturally, so a tts.killed
 * that arrives after the local close can still be acked (Echo otherwise logs
 * 'kill ack never arrived' and loses the interruption position). Kept outside
 * muse_tts_progress_t because opening a new session re-inits that state. */
typedef struct {
    bool valid;
    char correlation_id[MUSE_TTS_PROGRESS_CID_CAP];
    char capture_context_id[MUSE_TTS_PROGRESS_CONTEXT_CAP];
    uint64_t total_frames;
} muse_tts_progress_closed_t;

/* Close a naturally finished reply (the tts.completed path first, else the
 * fully-rendered local close) and remember it in *closed when its total is
 * known. Returns whether it closed; nothing is remembered when it didn't. */
static inline bool muse_tts_progress_close_natural_remember(muse_tts_progress_t *state,
                                                            muse_tts_progress_closed_t *closed)
{
    muse_tts_progress_closed_t snap = {true, {0}, {0}, state->total_frames};
    memcpy(snap.correlation_id, state->correlation_id, sizeof(snap.correlation_id));
    memcpy(snap.capture_context_id, state->capture_context_id, sizeof(snap.capture_context_id));
    if (!muse_tts_progress_close_natural_after_silence(state) &&
        !muse_tts_progress_close_natural_local(state)) return false;
    /* A tts.completed close can come before the EOS (total 0). Acking a later
     * kill as 0/0 would make Echo record an empty spoken prefix for a reply
     * that played (ADR-230 §5: never a fabricated prefix), so only a reply
     * with a known total is remembered. */
    if (closed && snap.total_frames) *closed = snap;
    return true;
}

/* A tts.killed for the reply last closed naturally: fill a receipt saying it
 * played to the end (rendered = total; total is already a whole-reply
 * position) and forget it, so it is acked once. */
static inline bool muse_tts_progress_late_kill_receipt(muse_tts_progress_closed_t *closed,
                                                       const char *correlation_id,
                                                       const char *capture_context_id,
                                                       muse_tts_progress_receipt_t *receipt)
{
    if (!closed || !closed->valid || !receipt || !correlation_id || !capture_context_id ||
        strcmp(closed->correlation_id, correlation_id) != 0 ||
        strcmp(closed->capture_context_id, capture_context_id) != 0) return false;
    memcpy(receipt->correlation_id, closed->correlation_id, sizeof(receipt->correlation_id));
    memcpy(receipt->capture_context_id, closed->capture_context_id,
           sizeof(receipt->capture_context_id));
    receipt->rendered_frames = closed->total_frames;
    receipt->total_frames = closed->total_frames;
    closed->valid = false;
    return true;
}

static inline uint64_t muse_tts_progress_frames_to_ms(uint64_t frames, uint32_t sample_rate)
{
    if (!sample_rate) return 0;
    const uint64_t whole = frames / sample_rate;
    if (whole > UINT64_MAX / 1000) return UINT64_MAX;
    return whole * 1000 + (frames % sample_rate) * 1000 / sample_rate;
}

static inline bool muse_tts_progress_format_json(const muse_tts_progress_receipt_t *receipt,
                                                 uint32_t sample_rate,
                                                 char *out,
                                                 size_t capacity)
{
    if (!receipt || !out || !capacity || !sample_rate) return false;
    const uint64_t rendered_ms = muse_tts_progress_frames_to_ms(receipt->rendered_frames,
                                                                sample_rate);
    const uint64_t total_ms = muse_tts_progress_frames_to_ms(receipt->total_frames,
                                                             sample_rate);
    const int n = snprintf(out, capacity,
        "{\"correlation_id\":\"%s\",\"capture_context_id\":\"%s\","
        "\"duration_ms_rendered\":%llu,\"total_duration_ms\":%llu}",
        receipt->correlation_id, receipt->capture_context_id,
        (unsigned long long)rendered_ms, (unsigned long long)total_ms);
    return n > 0 && (size_t)n < capacity;
}

#endif
