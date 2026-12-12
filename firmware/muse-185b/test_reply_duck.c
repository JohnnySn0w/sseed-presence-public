/* Host tests for muse_reply_duck.h (T-7581): unit tests, then a differential
 * model that runs MAIN's playback logic and this branch side by side on the
 * same event script (stop posts, receipts, receipt absence compared; receipts
 * checked against each world's actual successful writes).
 * Build from the repo root: cc -std=c11 -Wall -Wextra -Werror -I firmware/muse-185b ... -lm
 * The wiring check reads firmware/muse-185b/muse_sseed_voice.c. */
#include <stdio.h>
#include <string.h>
#include "muse_reply_duck.h"
#include "muse_tts_progress.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define CHUNK 20u
#define FR 320u        /* frames per chunk */
#define RATE 16000u

/* ===================== unit tests ===================== */

static void tags_unit(void)
{
    muse_reply_tags_t t = {0};
    muse_reply_tags_push(&t, 1, FR);
    muse_reply_tags_push(&t, 1, FR);          /* merges */
    muse_reply_tags_push(&t, 2, FR);
    CHECK(t.count == 2 && t.seg[0].frames == 2 * FR && t.seg[1].gen == 2);
    CHECK(muse_reply_tags_take(&t, FR) == 1);
    CHECK(muse_reply_tags_take(&t, FR) == 1);
    CHECK(muse_reply_tags_take(&t, FR) == 2);
    CHECK(!t.desync);
    CHECK(muse_reply_tags_take(&t, FR) == MUSE_REPLY_GEN_NONE && t.desync);   /* audio, no record */
    muse_reply_tags_push(&t, 3, FR);                                           /* ignored while desync */
    CHECK(t.count == 0 && muse_reply_tags_take(&t, FR) == MUSE_REPLY_GEN_NONE);
    muse_reply_tags_reset(&t, 7);
    CHECK(!t.desync && t.reset_admit_seq == 7);
    muse_reply_tags_reset(&t, 9);                                              /* no desync: fence kept */
    CHECK(t.reset_admit_seq == 7);
    for (uint32_t g = 1; g <= MUSE_REPLY_SEG_MAX; g++) muse_reply_tags_push(&t, g, FR);
    CHECK(!t.desync);
    muse_reply_tags_push(&t, 99, FR);                                          /* saturation */
    CHECK(t.desync);
    muse_reply_tags_t u = {0};
    muse_reply_tags_push(&u, 4, FR);
    CHECK(muse_reply_tags_take(&u, 2 * FR) == MUSE_REPLY_GEN_NONE && u.desync); /* took more */
    CHECK(muse_reply_gen_next(0) == 1 && muse_reply_gen_next(MUSE_REPLY_GEN_MASK) == 1);
}

static void recent_unit(void)
{
    muse_recent_cids_t r = {0};
    CHECK(!muse_recent_cids_seen_then_add(&r, "a"));
    CHECK(muse_recent_cids_seen_then_add(&r, "a"));            /* checked before insertion */
    for (int i = 0; i < MUSE_RECENT_CIDS; i++) {
        char c[8];
        snprintf(c, sizeof(c), "x%d", i);
        (void)muse_recent_cids_seen_then_add(&r, c);
    }
    CHECK(!muse_recent_cids_seen_then_add(&r, "a"));           /* evicted: protocol scope */

    /* A repeat that is not the immediately previous cid is still caught
     * (the ring advances; it is not a one-slot latch). */
    muse_recent_cids_t s = {0};
    CHECK(!muse_recent_cids_seen_then_add(&s, "p"));
    CHECK(!muse_recent_cids_seen_then_add(&s, "q"));
    CHECK(muse_recent_cids_seen_then_add(&s, "p"));

    /* A slot reused by a shorter cid holds exactly that cid: the copy
     * terminates it, so no tail of the longer evictee survives. */
    muse_recent_cids_t t = {0};
    (void)muse_recent_cids_seen_then_add(&t, "long-cid-0123456789");
    for (int i = 1; i < MUSE_RECENT_CIDS; i++) {
        char c[8];
        snprintf(c, sizeof(c), "y%d", i);
        (void)muse_recent_cids_seen_then_add(&t, c);
    }
    CHECK(!muse_recent_cids_seen_then_add(&t, "sh"));          /* reuses slot 0 */
    CHECK(muse_recent_cids_seen_then_add(&t, "sh"));

    /* A cid at the 36-byte UUID length is stored whole and terminated. */
    muse_recent_cids_t u = {0};
    const char *uuid = "0123abcd-0123-4567-89ab-0123456789ab";
    CHECK(strlen(uuid) == MUSE_RECENT_CID_CAP - 1);
    CHECK(!muse_recent_cids_seen_then_add(&u, uuid));
    CHECK(muse_recent_cids_seen_then_add(&u, uuid));
}

static muse_reply_attr_t good_attr(void)
{
    return (muse_reply_attr_t){ .gen = 5, .admit_seq = 3, .epoch = 2, .fresh = true };
}

static muse_attr_in_t good_in(const muse_reply_attr_t *a)
{
    return (muse_attr_in_t){ .chunk_gen = 5, .reset_admit_seq = 1, .session_active = true,
                             .epoch = 2, .attr = a };
}

/* Every clause of A(G) has a case that must make it false. */
static void attributable_clauses(void)
{
    muse_reply_attr_t a = good_attr();
    muse_attr_in_t in = good_in(&a);
    CHECK(muse_reply_attributable(&in));
#define FLIP(stmt) do { muse_reply_attr_t a2 = good_attr(); muse_attr_in_t i2 = good_in(&a2); stmt; \
                        CHECK(!muse_reply_attributable(&i2)); } while (0)
    FLIP(i2.chunk_gen = MUSE_REPLY_GEN_NONE);
    FLIP(a2.gen = MUSE_REPLY_GEN_NONE; i2.chunk_gen = MUSE_REPLY_GEN_NONE);   /* gen 0 never, even "matching" */
    FLIP(i2.tags_desync = true);
    FLIP(i2.session_active = false);
    FLIP(i2.chunk_gen = 6);
    FLIP(i2.kill_pending = true);
    FLIP(i2.muted = true);
    FLIP(i2.ptt_pending = true);
    FLIP(a2.fresh = false);
    FLIP(a2.seen_before = true);
    FLIP(i2.epoch = 3);
    FLIP(a2.overlap = true);
    FLIP(i2.reset_admit_seq = 3);   /* admitted at or before the desync reset */
#undef FLIP
}

static void duck_step_unit(void)
{
    muse_play_view_t v = { .valid = true, .gen = 5, .attributable = true, .resumes = 0 };
    muse_duck_t d = {0};
    CHECK(muse_duck_step(&d, &v, true, true, CHUNK) == MUSE_DUCK_DOWN);
    unsigned n = 0;
    muse_duck_action_t a = MUSE_DUCK_NONE;
    while (a == MUSE_DUCK_NONE && n < 500) { a = muse_duck_step(&d, &v, false, true, CHUNK); n++; }
    CHECK(a == MUSE_DUCK_DEADLINE && (n + 1) * CHUNK == MUSE_DUCK_CONFIRM_MS);
    CHECK(!d.ducked);                                          /* the duck ends at the deadline */
    CHECK(muse_duck_step(&d, &v, false, true, CHUNK) == MUSE_DUCK_NONE);   /* fires once */
    /* silence restores */
    muse_duck_t e = {0};
    (void)muse_duck_step(&e, &v, true, true, CHUNK);
    a = MUSE_DUCK_NONE;
    for (unsigned i = 0; i < MUSE_DUCK_RESTORE_SILENCE_MS / CHUNK && a == MUSE_DUCK_NONE; i++)
        a = muse_duck_step(&e, &v, false, false, CHUNK);
    CHECK(a == MUSE_DUCK_RESTORE && !e.ducked);
    /* no onset, no duck: speech alone never ducks (main's trigger only) */
    muse_duck_t f = {0};
    for (int i = 0; i < 100; i++) CHECK(muse_duck_step(&f, &v, false, true, CHUNK) == MUSE_DUCK_NONE);
    /* onset not attributable: main's stop */
    muse_play_view_t bad = v;
    bad.attributable = false;
    CHECK(muse_duck_step(&f, &bad, true, true, CHUNK) == MUSE_DUCK_MAIN_STOP);
    bad = v;
    bad.valid = false;                                         /* torn read at onset */
    CHECK(muse_duck_step(&f, &bad, true, true, CHUNK) == MUSE_DUCK_MAIN_STOP);
    bad = v;
    bad.gen = MUSE_REPLY_GEN_NONE;                             /* chime/cue: main's stop */
    CHECK(muse_duck_step(&f, &bad, true, true, CHUNK) == MUSE_DUCK_MAIN_STOP);
    /* mid-duck: torn read changes nothing; lost attribution releases */
    muse_duck_t g = {0};
    (void)muse_duck_step(&g, &v, true, true, CHUNK);
    bad = v;
    bad.valid = false;
    CHECK(muse_duck_step(&g, &bad, false, true, CHUNK) == MUSE_DUCK_NONE && g.ducked);
    bad = v;
    bad.gen = 6;
    CHECK(muse_duck_step(&g, &bad, false, true, CHUNK) == MUSE_DUCK_RELEASE && !g.ducked);
    /* resume rises: restore */
    muse_duck_t h = {0};
    (void)muse_duck_step(&h, &v, true, true, CHUNK);
    muse_play_view_t r = v;
    r.resumes = 1;
    CHECK(muse_duck_step(&h, &r, false, true, CHUNK) == MUSE_DUCK_RESTORE);
    CHECK(muse_duck_request_make(0) == 0 && !muse_duck_request_for(1u, 0));
    CHECK(muse_duck_request_for(muse_duck_request_make(5), 5) &&
          !muse_duck_request_for(muse_duck_request_make(5), 6));
    CHECK(muse_seq_stable(4, 4) && !muse_seq_stable(3, 3) && !muse_seq_stable(4, 6));
}

/* REBOUND 1, MUST 5: each onset decides from its own view. */
static void onset_own_view_unit(void)
{
    muse_play_view_t v = { .valid = true, .gen = 5, .attributable = true, .resumes = 0 };
    muse_duck_t d = {0};
    CHECK(muse_duck_step(&d, &v, true, true, CHUNK) == MUSE_DUCK_DOWN);
    muse_play_view_t torn = v;
    torn.valid = false;
    CHECK(muse_duck_step(&d, &torn, true, true, CHUNK) == MUSE_DUCK_MAIN_STOP && !d.ducked);
    CHECK(muse_duck_step(&d, &v, true, true, CHUNK) == MUSE_DUCK_DOWN);
    muse_play_view_t stale = v;
    stale.attributable = false;
    CHECK(muse_duck_step(&d, &stale, true, true, CHUNK) == MUSE_DUCK_MAIN_STOP && !d.ducked);
    /* same talk-over, same reply: the hold continues, not restarted */
    CHECK(muse_duck_step(&d, &v, true, true, CHUNK) == MUSE_DUCK_DOWN);
    (void)muse_duck_step(&d, &v, false, true, CHUNK);
    uint32_t held = d.speech_ms;
    CHECK(muse_duck_step(&d, &v, true, true, CHUNK) == MUSE_DUCK_NONE && d.ducked &&
          d.speech_ms == held + CHUNK);
    /* an onset after Echo resumed is a new talk-over: a fresh duck */
    muse_play_view_t r = v;
    r.resumes = 1;
    CHECK(muse_duck_step(&d, &r, true, true, CHUNK) == MUSE_DUCK_DOWN && d.speech_ms == CHUNK);
    /* another reply at the speaker: a fresh duck on it */
    muse_play_view_t o = r;                  /* same resumes count, other gen */
    o.gen = 6;
    CHECK(muse_duck_step(&d, &o, true, true, CHUNK) == MUSE_DUCK_DOWN && d.gen == 6);
}

static void stamp_unit(void)
{
    muse_view_stamp_t a = { .epoch = 1, .inval = 2, .flush = 3 };
    muse_view_stamp_t b = a;
    CHECK(muse_view_current(&a, &b, false));
    CHECK(!muse_view_current(&a, &b, true));
    b.epoch++;
    CHECK(!muse_view_current(&a, &b, false));
    b = a;
    b.inval++;
    CHECK(!muse_view_current(&a, &b, false));
    b = a;
    b.flush++;
    CHECK(!muse_view_current(&a, &b, false));
}

static void gain_unit(void)
{
    int16_t pcm[960];
    for (int i = 0; i < 960; i++) pcm[i] = 10000;
    float g = 1.0f, s = muse_duck_ramp_step(MUSE_DUCK_RAMP_MS, RATE);
    muse_duck_gain_apply(&g, false, s, s, pcm, 960);
    CHECK(pcm[0] == 10000 && g == 1.0f);
    muse_duck_gain_apply(&g, true, s, s, pcm, 960);
    CHECK(pcm[0] < 10000 && pcm[0] > 9900);
    for (int i = 1; i < 960; i++) CHECK(pcm[i] <= pcm[i - 1]);
    CHECK(pcm[MUSE_DUCK_RAMP_MS * RATE / 1000 + 1] == 2000 && pcm[959] == 2000);
}

/* ===================== differential model ===================== */

#define CTX "ctx"
static const char *CIDS[] = {
    "11111111-1111-4111-8111-111111111111", "22222222-2222-4222-8222-222222222222",
    "33333333-3333-4333-8333-333333333333",
};
#define RING_CAP 30    /* 600 ms, the firmware ring (PLAYBACK_BYTES 6 s) scaled */
#define SPILL_CAP 512
#define NO_CID (-1)

typedef struct { int cid; uint32_t gen; } chunk_t;   /* truth: whose audio */

typedef struct world {
    bool branch;
    /* main's state */
    muse_tts_progress_t prog;
    muse_tts_progress_closed_t closed;
    bool muted;
    unsigned flush_req, flush_seen;
    bool active;
    uint32_t now, last_tts;
    chunk_t ring[RING_CAP]; size_t rn;
    chunk_t spill[SPILL_CAP]; size_t sn;
    bool fail_next_write;
    bool fail_silence_next;         /* the flush pass's silence write fails */
    /* branch state */
    muse_reply_tags_t tags;
    muse_reply_attr_t attr;
    muse_recent_cids_t recent;
    uint32_t gen_last, admit_seq, epoch, inval;
    uint32_t resume_events;         /* MQTT-side accepted resumes (atomic in firmware) */
    muse_play_view_t view;
    void (*hook_idle)(struct world *);      /* MQTT between the empty receive and the lock */
    void (*hook_publish)(struct world *);   /* between the verdict and its publication */
    bool torn_next_read;
    bool resume_after_count_sample, resume_before_deadline_stop, overlap_after_view_sample;
    muse_duck_t duck;
    uint32_t duck_req;
    float gain;
    uint32_t last_gen;
    /* outputs */
    int main_stops;                 /* main's capture stop posts (mute+flush) */
    int deadline_stops;             /* branch: main's stop block run at the deadline */
    int16_t level;                  /* last written sample of a 10000-level chunk: the gain, observed */
    int ducked_writes;
    uint64_t written[3];            /* frames actually written, per cid */
    muse_tts_progress_receipt_t receipts[16];
    int nreceipts;
    int cid_of_receipt[16];
} world_t;

static void w_init(world_t *w, bool branch)
{
    memset(w, 0, sizeof(*w));
    w->branch = branch;
    muse_tts_progress_init(&w->prog);
    w->gain = 1.0f;
    w->level = 10000;
    w->last_tts = (uint32_t)-100000;
}

static int cid_index(const char *cid)
{
    for (int i = 0; i < 3; i++) if (!strcmp(CIDS[i], cid)) return i;
    return NO_CID;
}

static void push_receipt(world_t *w, const muse_tts_progress_receipt_t *r)
{
    if (w->nreceipts < 16) {
        w->cid_of_receipt[w->nreceipts] = cid_index(r->correlation_id);
        w->receipts[w->nreceipts++] = *r;
    }
}

static bool w_attributable_st(world_t *w, uint32_t gen, muse_view_stamp_t *st)
{
    *st = (muse_view_stamp_t){ .epoch = w->epoch, .inval = w->inval, .flush = w->flush_req };
    muse_attr_in_t in = {
        .chunk_gen = gen, .tags_desync = w->tags.desync, .reset_admit_seq = w->tags.reset_admit_seq,
        .session_active = w->prog.active, .kill_pending = w->prog.kill_pending, .muted = w->muted,
        .ptt_pending = st->flush != w->flush_seen, .epoch = st->epoch, .attr = &w->attr,
    };
    return muse_reply_attributable(&in);
}

static bool w_attributable(world_t *w, uint32_t gen)
{
    muse_view_stamp_t st;
    return w_attributable_st(w, gen, &st);
}

static void w_bump(world_t *w) { if (w->branch) w->inval++; }

static void w_invalidate(world_t *w)
{
    w->view = (muse_play_view_t){ .valid = true, .gen = 0, .attributable = false, .resumes = 0 };
}

/* Discards the whole queue (main's drain_playback). */
static void drain_all(world_t *w);

/* MQTT: receive_tts, mirrored. Returns whether the chunk was queued. */
static bool ev_chunk(world_t *w, int c, uint64_t chunk_index, uint64_t start_sample)
{
    const char *cid = CIDS[c];
    bool gap = (uint32_t)(w->now - w->last_tts) >= 1500u;
    w->last_tts = w->now;
    bool replace = w->muted && gap;
    if (w->muted && !gap) return false;
    bool had_active = w->prog.active;
    bool continuing = had_active && !replace && muse_tts_progress_matches(&w->prog, cid, CTX);
    bool matching = muse_tts_progress_accept_chunk_at(&w->prog, cid, CTX, start_sample, replace);
    if (w->branch && matching && !continuing) {
        w->admit_seq++;
        w->gen_last = muse_reply_gen_next(w->gen_last);
        w->attr = (muse_reply_attr_t){ .gen = w->gen_last, .admit_seq = w->admit_seq,
                                       .epoch = w->epoch,
                                       .fresh = chunk_index == 0 && start_sample == 0,
                                       .seen_before = muse_recent_cids_seen_then_add(&w->recent, cid) };
        w_bump(w);
    }
    if (w->branch && !matching && had_active) { w->attr.overlap = true; w_bump(w); }
    if (!matching) return false;
    bool queued = false;
    if (!w->sn && w->rn < RING_CAP) {
        w->ring[w->rn++] = (chunk_t){ c, w->attr.gen };
        queued = true;
    } else if (w->sn < SPILL_CAP) {
        w->spill[w->sn++] = (chunk_t){ c, w->attr.gen };
        queued = true;
    }
    if (queued) {
        if (w->branch) {
            muse_reply_tags_push(&w->tags, w->attr.gen, FR);
            if (w->tags.desync) w_bump(w);
        }
        if (replace) w->muted = false;
    } else if (!had_active || replace) {
        muse_tts_progress_abandon(&w->prog);
        w_bump(w);
    }
    return queued;
}

static void ev_chunks(world_t *w, int c, unsigned n, uint64_t first_index)
{
    for (unsigned i = 0; i < n; i++) (void)ev_chunk(w, c, first_index + i, (first_index + i) * FR);
}

static void ev_eos(world_t *w, int c, uint64_t total)
{
    (void)muse_tts_progress_note_eos(&w->prog, CIDS[c], CTX, true, total);
}

static void ev_kill(world_t *w, int c)
{
    if (muse_tts_progress_mark_killed(&w->prog, CIDS[c], CTX)) {
        w_bump(w);
        w->flush_req++;
    } else {
        muse_tts_progress_receipt_t r;
        if (muse_tts_progress_late_kill_receipt(&w->closed, CIDS[c], CTX, &r)) push_receipt(w, &r);
    }
}

static void ev_resume(world_t *w, int c)
{
    if (!w->branch) return;   /* main ignores tts.resumed */
    if (muse_tts_progress_matches(&w->prog, CIDS[c], CTX) && !w->prog.kill_pending &&
        !w->muted) { w->attr.resumes++; w->resume_events++; }
}

static void ev_reconnect(world_t *w)
{
    w->epoch++;
    if (muse_tts_progress_end_on_reconnect(&w->prog)) w_bump(w);
}

static void ev_ptt(world_t *w)
{
    if (w->active) {
        w->muted = true;
        w->flush_req++;
    }
}

static void ev_cue(world_t *w)   /* gen 0, straight into the ring as main */
{
    if (w->rn < RING_CAP) {
        w->ring[w->rn++] = (chunk_t){ NO_CID, MUSE_REPLY_GEN_NONE };
        if (w->branch) {
            if (w->sn) muse_reply_tags_desync(&w->tags);
            else muse_reply_tags_push(&w->tags, MUSE_REPLY_GEN_NONE, FR);
            if (w->tags.desync) w_bump(w);
        }
    }
}

static void drain_all(world_t *w)
{
    w->rn = w->sn = 0;
    if (w->branch) muse_reply_tags_reset(&w->tags, w->admit_seq);
}

/* Capture task: main's trigger, mirrored. */
static void ev_capture(world_t *w, bool onset, bool speech)
{
    if (!w->branch) {
        if (onset) { w->main_stops++; w->muted = true; w->flush_req++; }
        return;
    }
    muse_play_view_t v = w->view;
    if (w->torn_next_read) { v.valid = false; w->torn_next_read = false; }
    muse_view_stamp_t now = { .epoch = w->epoch, .inval = w->inval, .flush = w->flush_req };
    v.attributable = v.attributable && muse_view_current(&v.stamp, &now, w->muted);
    v.resume_events = w->resume_events;   /* read directly, not from the publication */
    if (w->resume_after_count_sample) ev_resume(w, 0);
    if (w->overlap_after_view_sample) (void)ev_chunk(w, 1, 0, 0);
    muse_duck_action_t a = muse_duck_step(&w->duck, &v, onset, speech, CHUNK);
    if (a == MUSE_DUCK_DEADLINE && w->active) {   /* main's block, main's condition (replying) */
        if (w->resume_before_deadline_stop) ev_resume(w, 0);
        w->deadline_stops++;
        w->muted = true;
        w->flush_req++;
    }
    w->duck_req = w->duck.ducked ? muse_duck_request_make(w->duck.gen) : 0;
    if (onset && !w->duck.ducked) { w->main_stops++; w->muted = true; w->flush_req++; }
}

/* Capture task: the hands-free gate bypassed or reset (PTT, forced uplink,
 * link down): reply_duck_idle. */
static void ev_capture_bypassed(world_t *w)
{
    if (!w->branch) return;
    muse_duck_reset(&w->duck);
    w->duck_req = 0;
}

/* Playback task: one pass, mirrored. */
static void ev_playback(world_t *w)
{
    if (w->flush_req != w->flush_seen) {   /* main's flush pass */
        drain_all(w);
        w->flush_seen = w->flush_req;
        bool silent = !w->active || !w->fail_silence_next;
        w->fail_silence_next = false;
        w->active = false;
        muse_tts_progress_receipt_t r;
        if (silent && muse_tts_progress_take_after_silence(&w->prog, &r)) push_receipt(w, &r);
        if (!silent && w->prog.kill_pending) muse_tts_progress_init(&w->prog);
        if (w->branch) w_invalidate(w);
        return;
    }
    while (w->sn && w->rn < RING_CAP) {
        w->ring[w->rn++] = w->spill[0];
        memmove(w->spill, w->spill + 1, --w->sn * sizeof(chunk_t));
    }
    if (!w->rn) {
        bool was_active = w->active;
        w->active = false;
        if (w->hook_idle) { void (*h)(world_t *) = w->hook_idle; w->hook_idle = NULL; h(w); }
        bool closed = muse_tts_progress_close_natural_remember(&w->prog, &w->closed);
        if (closed) w_bump(w);
        if (w->branch) {
            if (!w->sn && !w->rn) muse_reply_tags_reset(&w->tags, w->admit_seq);   /* recheck */
            muse_view_stamp_t st;
            bool attr = (was_active || closed) && w_attributable_st(w, w->last_gen, &st);
            if (attr) w->view = (muse_play_view_t){ .valid = true, .gen = w->last_gen, .attributable = true,
                                                    .resumes = w->attr.gen == w->last_gen ? w->attr.resumes : 0,
                                                    .stamp = st };
            else if (was_active || closed) w_invalidate(w);
        }
        return;
    }
    chunk_t ch = w->ring[0];
    memmove(w->ring, w->ring + 1, --w->rn * sizeof(chunk_t));
    uint32_t gen = 0;
    bool duck_ok = false;
    if (w->branch) {
        gen = muse_reply_tags_take(&w->tags, FR);
        duck_ok = w_attributable(w, gen);
        if (gen != w->last_gen) w->gain = 1.0f;
        w->last_gen = gen;
        bool duck = duck_ok && muse_duck_request_for(w->duck_req, gen);
        if (duck) w->ducked_writes++;
        static int16_t pcm[FR];
        for (size_t i = 0; i < FR; i++) pcm[i] = 10000;
        float step = muse_duck_ramp_step(MUSE_DUCK_RAMP_MS, RATE);
        muse_duck_gain_apply(&w->gain, duck, step, muse_duck_ramp_step(MUSE_RESUME_RAMP_MS, RATE),
                             pcm, FR);
        w->level = pcm[FR - 1];
        if (gen != MUSE_REPLY_GEN_NONE) CHECK(gen == ch.gen);   /* the tag is the truth */
    }
    w->active = true;
    if (w->fail_next_write) {
        w->fail_next_write = false;
        w->active = false;
        drain_all(w);
        muse_tts_progress_abandon(&w->prog);
        if (w->branch) w_invalidate(w);
        return;
    }
    muse_tts_progress_note_rendered(&w->prog, FR);
    if (ch.cid != NO_CID) w->written[ch.cid] += FR;
    if (w->branch) {
        muse_view_stamp_t st;
        bool attr = w_attributable_st(w, gen, &st);
        uint32_t resumes = w->attr.gen == gen ? w->attr.resumes : 0;
        if (w->hook_publish) { void (*h)(world_t *) = w->hook_publish; w->hook_publish = NULL; h(w); }
        w->view = (muse_play_view_t){ .valid = true, .gen = gen, .attributable = attr,
                                      .resumes = resumes, .stamp = st };
    }
}

static void tick(world_t *w, bool onset, bool speech)
{
    ev_capture(w, onset, speech);
    ev_playback(w);
    w->now += CHUNK;
}

static void ticks(world_t *w, unsigned n, bool speech)
{
    for (unsigned i = 0; i < n; i++) tick(w, false, speech);
}

/* Both worlds, the same script. */
typedef struct { world_t m, b; } pair_t;
static void p_init(pair_t *p) { w_init(&p->m, false); w_init(&p->b, true); }
#define BOTH(p, call) do { world_t *W = &(p)->m; call; W = &(p)->b; call; } while (0)

/* Receipt truth: every receipt reports exactly what that world wrote. */
static void receipts_truthful(const world_t *w)
{
    for (int i = 0; i < w->nreceipts; i++) {
        int c = w->cid_of_receipt[i];
        CHECK(c != NO_CID);
        if (c != NO_CID) CHECK(w->receipts[i].rendered_frames == w->written[c] ||
                               w->receipts[i].rendered_frames == w->receipts[i].total_frames);
    }
}

/* Fallback scenarios: identical stop posts, receipts and receipt absence. */
static void same_as_main(const pair_t *p)
{
    CHECK(p->m.main_stops == p->b.main_stops);
    CHECK(p->m.nreceipts == p->b.nreceipts);
    for (int i = 0; i < p->m.nreceipts && i < p->b.nreceipts; i++) {
        CHECK(p->m.cid_of_receipt[i] == p->b.cid_of_receipt[i]);
        CHECK(p->m.receipts[i].rendered_frames == p->b.receipts[i].rendered_frames);
        CHECK(p->m.receipts[i].total_frames == p->b.receipts[i].total_frames);
    }
    for (int c = 0; c < 3; c++) CHECK(p->m.written[c] == p->b.written[c]);
    CHECK(p->b.deadline_stops == 0 && p->b.ducked_writes == 0);
    receipts_truthful(&p->m);
    receipts_truthful(&p->b);
}

/* Start reply A with n chunks and play a few so it is at the speaker. */
static void start_reply(world_t *W, int c, unsigned n)
{
    ev_chunks(W, c, n, 0);
    ticks(W, 3, false);
}

/* --- attributable duck cases --- */

static void d1_false_trigger_ducks_then_restores(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, start_reply(W, 0, 25));
    BOTH(&p, tick(W, true, true));          /* onset */
    BOTH(&p, ticks(W, 4, true));
    CHECK(p.b.level >= 2000 && p.b.level < 2100);   /* ducked to the floor, in the samples */
    BOTH(&p, ticks(W, 20, false));
    CHECK(p.b.level == 10000 && p.b.gain == 1.0f);  /* restored to unity */
    CHECK(p.m.main_stops == 1 && p.b.main_stops == 0);
    CHECK(p.b.ducked_writes > 0 && p.b.deadline_stops == 0);
    CHECK(p.b.written[0] > p.m.written[0]);   /* the reply went on */
    CHECK(p.b.nreceipts == 0 && p.m.nreceipts == 0);
    receipts_truthful(&p.b);
}

/* The deadline runs main's stop block: both worlds see the same events; the
 * branch's onset ducks at t0, and main gets its onset at the tick where the
 * branch's deadline fires (main's stop, shifted in time). */
static void feed_stream(world_t *w, unsigned i)
{
    if (i % 25 == 0) (void)ev_chunk(w, 0, 125 + i / 25, (125 + i / 25) * FR);
}

static void feed_ring(world_t *w, unsigned i)
{
    (void)ev_chunk(w, 0, 25 + i, (25 + i) * FR);
    if (i == MUSE_DUCK_CONFIRM_MS / CHUNK - 5) ev_cue(w);   /* a cue queued behind A */
}

static void shifted_talkover(pair_t *p, void (*feed)(world_t *, unsigned))
{
    tick(&p->b, true, true);
    tick(&p->m, false, true);
    for (unsigned i = 1; i < 400 && !p->b.deadline_stops; i++) {
        if (feed) { feed(&p->m, i); feed(&p->b, i); }
        int before = p->b.deadline_stops;
        tick(&p->b, false, true);
        tick(&p->m, p->b.deadline_stops != before, true);
    }
}

static void same_stop_shifted(const pair_t *p)
{
    CHECK(p->m.main_stops == 1 && p->b.deadline_stops == 1 && p->b.main_stops == 0);
    CHECK(p->m.muted == p->b.muted && p->m.flush_req == p->b.flush_req &&
          p->m.flush_seen == p->b.flush_seen);
    CHECK(p->m.rn == p->b.rn && p->m.sn == p->b.sn);
    CHECK(p->m.nreceipts == p->b.nreceipts);
    for (int i = 0; i < p->m.nreceipts && i < p->b.nreceipts; i++) {
        CHECK(p->m.cid_of_receipt[i] == p->b.cid_of_receipt[i]);
        CHECK(p->m.receipts[i].rendered_frames == p->b.receipts[i].rendered_frames);
        CHECK(p->m.receipts[i].total_frames == p->b.receipts[i].total_frames);
    }
    for (int c = 0; c < 3; c++) CHECK(p->m.written[c] == p->b.written[c]);
    receipts_truthful(&p->m);
    receipts_truthful(&p->b);
}

static void d2_deadline_is_main_stop_shifted(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, start_reply(W, 0, 25));
    BOTH(&p, ev_chunks(W, 0, 100, 25));      /* the rest streams, spills */
    shifted_talkover(&p, feed_stream);
    CHECK(p.b.deadline_stops == 1);
    same_stop_shifted(&p);
    BOTH(&p, CHECK(!ev_chunk(W, 0, 200, 200 * FR)));   /* A's later chunk inside main's gap: dropped */
    BOTH(&p, ticks(W, 5, false));
    BOTH(&p, ev_kill(W, 0));                 /* Echo kills A: main's receipt in both */
    BOTH(&p, ticks(W, 2, false));
    CHECK(p.b.nreceipts == 1);
    same_stop_shifted(&p);
}

/* A cue queued behind A is no special case: main's block behaves as main. */
static void d2_cue_queued_no_special_case(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, start_reply(W, 0, 25));
    shifted_talkover(&p, feed_ring);
    CHECK(p.b.deadline_stops == 1);
    same_stop_shifted(&p);
}

static void d3_resume_restores_and_holds(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 120);
    tick(&w, true, true);
    ticks(&w, 10, true);
    ev_resume(&w, 0);
    ticks(&w, 2, true);
    CHECK(!w.duck.ducked);                  /* restored */
    unsigned before = (unsigned)w.ducked_writes;
    ticks(&w, 80, true);                    /* continuing SEND: no re-duck, no stop */
    CHECK((unsigned)w.ducked_writes == before && w.deadline_stops == 0 && w.main_stops == 0);
    tick(&w, true, true);                   /* the next OPEN ducks again */
    CHECK(w.duck.ducked);
}

/* A matching resume just before the deadline: restore, no stop. */
static void probe_resume_before_deadline(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 200);
    tick(&w, true, true);
    CHECK(w.duck.ducked);
    for (int guard = 0; w.duck.ducked && w.duck.speech_ms + 2 * CHUNK < MUSE_DUCK_CONFIRM_MS && guard < 200; guard++)
        tick(&w, false, true);
    ev_resume(&w, 0);                        /* Echo rules the talk-over brief */
    ticks(&w, 80, true);
    CHECK(w.deadline_stops == 0 && w.main_stops == 0 && !w.duck.ducked);
}

/* Reviewer witnesses (Agent_d, t7361_status), adopted verbatim: the deadline's
 * two orderings at 914f4d3a. */
static void torn_view_on_deadline_chunk_cannot_stop(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 40);
    tick(&w, true, true);
    CHECK(w.active && w.duck.ducked && w.view.attributable);
    w.duck.speech_ms = MUSE_DUCK_CONFIRM_MS - CHUNK;
    w.torn_next_read = true;
    ev_capture(&w, false, true);
    CHECK(w.deadline_stops == 0 && !w.muted);
}

static void accepted_resume_before_view_publish_cannot_stop(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 40);
    tick(&w, true, true);
    CHECK(w.active && w.duck.ducked && w.view.attributable);
    w.duck.speech_ms = MUSE_DUCK_CONFIRM_MS - CHUNK;
    ev_resume(&w, 0);
    CHECK(w.attr.resumes == w.view.resumes + 1);
    ev_capture(&w, false, true);
    CHECK(w.deadline_stops == 0 && !w.muted);
}

/* Residual: the sample-to-stop window (agent_a disposition at 5734dbb3,
 * mail 01796992232938939073). Agent_d's orderings (resume accepted just after
 * the count sample, or just before the stop effects) and the overlap
 * ordering (another cid refused after the stamp sample) lose the race, and
 * the outcome is main's onset stop on the same still-playing reply: same
 * stop, mute, flush, queue, writes and receipts. Never worse than main. */
static void residual_sample_to_stop_is_main_stop(void)
{
    for (int phase = 0; phase < 3; phase++) {
        pair_t p;
        p_init(&p);
        BOTH(&p, start_reply(W, 0, 40));
        tick(&p.b, true, true);              /* branch: the onset ducks */
        tick(&p.m, false, true);             /* main: no onset yet */
        CHECK(p.b.active && p.b.duck.ducked && p.b.view.attributable);
        p.b.duck.speech_ms = MUSE_DUCK_CONFIRM_MS - CHUNK;
        p.b.resume_after_count_sample = phase == 0;
        p.b.resume_before_deadline_stop = phase == 1;
        p.b.overlap_after_view_sample = phase == 2;
        if (phase == 2) (void)ev_chunk(&p.m, 1, 0, 0);   /* the same refused chunk in main */
        ev_capture(&p.b, false, true);       /* the deadline: the race is lost */
        ev_capture(&p.m, true, true);        /* main's onset stop at the same instant */
        CHECK(p.b.deadline_stops == 1);
        if (phase < 2) CHECK(p.b.resume_events == 1 && p.b.attr.resumes == 1);
        else CHECK(p.b.attr.overlap && p.b.view.stamp.inval != p.b.inval);
        BOTH(&p, ev_playback(W));            /* main's flush pass in both */
        BOTH(&p, ticks(W, 3, false));
        BOTH(&p, ev_kill(W, 0));             /* Echo's kill: main's receipt in both */
        BOTH(&p, ticks(W, 2, false));
        CHECK(p.m.nreceipts == 1);
        same_stop_shifted(&p);
    }
}

/* Deadline guard 1 (agent_a, smaller-cut REBOUND): a torn view on the
 * threshold chunk is not coherent: release, no stop. */
static void deadline_torn_view_releases_no_stop(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 200);
    tick(&w, true, true);
    for (int guard = 0; w.duck.speech_ms + CHUNK < MUSE_DUCK_CONFIRM_MS && guard < 200; guard++)
        tick(&w, false, true);
    CHECK(w.duck.ducked && w.duck.speech_ms + CHUNK == MUSE_DUCK_CONFIRM_MS);
    w.torn_next_read = true;
    tick(&w, false, true);                   /* the threshold chunk, torn */
    CHECK(w.deadline_stops == 0 && w.main_stops == 0 && !w.muted && !w.duck.ducked);
    ticks(&w, 3, true);
    CHECK(w.level == 10000 && w.deadline_stops == 0);   /* unity, and no late stop */
    /* control: a stale (not current) view at the threshold releases too */
    world_t x;
    w_init(&x, true);
    start_reply(&x, 0, 200);
    tick(&x, true, true);
    for (int guard = 0; x.duck.speech_ms + CHUNK < MUSE_DUCK_CONFIRM_MS && guard < 200; guard++)
        tick(&x, false, true);
    (void)ev_chunk(&x, 1, 0, 0);             /* overlap: inval bump, view stale */
    ev_capture(&x, false, true);
    CHECK(x.deadline_stops == 0 && !x.muted && !x.duck.ducked);
}

/* Deadline guard 2: a matching resume accepted on the MQTT side just before
 * the threshold chunk, before playback publishes it, vetoes the stop. */
static void deadline_resume_veto_before_publication(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 200);
    tick(&w, true, true);
    for (int guard = 0; w.duck.speech_ms + CHUNK < MUSE_DUCK_CONFIRM_MS && guard < 200; guard++)
        tick(&w, false, true);
    ev_resume(&w, 0);                        /* accepted; the view still shows the old count */
    CHECK(w.view.resumes + 1 == w.attr.resumes);
    ev_capture(&w, false, true);             /* the threshold chunk, before any publication */
    CHECK(w.deadline_stops == 0 && w.main_stops == 0 && !w.muted && !w.duck.ducked);
    ticks(&w, 5, true);
    CHECK(w.deadline_stops == 0 && w.level == 10000);
}

/* Control: coherent and no resume: the deadline stop fires (shifted main). */
static void deadline_coherent_control(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, start_reply(W, 0, 25));
    BOTH(&p, ev_chunks(W, 0, 100, 25));
    shifted_talkover(&p, feed_stream);
    same_stop_shifted(&p);
    /* a resume BEFORE this duck began does not veto its deadline */
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 200);
    tick(&w, true, true);
    ticks(&w, 5, true);
    ev_resume(&w, 0);                        /* the first talk-over: ruled brief */
    ticks(&w, 3, true);
    CHECK(!w.duck.ducked && w.resume_events == 1);
    tick(&w, true, true);                    /* a new onset ducks again */
    CHECK(w.duck.ducked);
    for (int i = 0; i < 200 && !w.deadline_stops; i++) tick(&w, false, true);
    CHECK(w.deadline_stops == 1 && w.main_stops == 0);
}

/* A gate bypass (PTT) before the deadline releases the duck; no deadline
 * outlives it, so continuing speech never stops the reply. */
static void deadline_after_ptt_bypass_no_stop(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 200);
    tick(&w, true, true);
    for (int guard = 0; w.duck.speech_ms + 2 * CHUNK < MUSE_DUCK_CONFIRM_MS && guard < 200; guard++)
        tick(&w, false, true);
    ev_capture_bypassed(&w);
    CHECK(!w.duck.ducked && w.duck_req == 0);
    ticks(&w, 100, true);
    CHECK(w.deadline_stops == 0 && w.main_stops == 0 && !w.muted);
    CHECK(w.level == 10000);                 /* gain back at unity */
}

/* The reply ended before the deadline: no stop (main's replying is false). */
static void deadline_after_reply_ended_no_stop(void)
{
    world_t w;
    w_init(&w, true);
    ev_chunks(&w, 0, 4, 0);
    ev_eos(&w, 0, 4 * FR);
    ticks(&w, 1, false);
    tick(&w, true, true);
    ticks(&w, MUSE_DUCK_CONFIRM_MS / CHUNK + 5, true);
    CHECK(w.deadline_stops == 0 && w.main_stops == 0 && !w.muted);
}

/* The deadline falls inside an underrun (A open, nothing at the speaker):
 * main's condition is false, so no stop; the duck ends. */
static void deadline_during_underrun_no_stop(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 6);                   /* no EOS: A stays open */
    tick(&w, true, true);
    ticks(&w, MUSE_DUCK_CONFIRM_MS / CHUNK + 5, true);
    CHECK(w.prog.active && !w.active);
    CHECK(w.deadline_stops == 0 && w.main_stops == 0 && !w.muted && !w.duck.ducked);
    ev_chunks(&w, 0, 5, 6);                  /* A's later audio plays at unity */
    ticks(&w, 6, false);
    CHECK(w.written[0] == 11 * FR && w.level == 10000);
}

/* --- fallback scenarios: identical to main --- */

static void f_successor_without_fresh_open(void)
{
    world_t w;
    w_init(&w, true);
    ev_chunks(&w, 0, 3, 0);
    ev_eos(&w, 0, 3 * FR);
    ticks(&w, 1, false);
    tick(&w, true, true);                   /* ducked A */
    ticks(&w, 3, true);                     /* A ends */
    ev_chunks(&w, 1, 30, 0);                /* B starts, the gate stays in SEND */
    ticks(&w, 40, true);
    CHECK(w.main_stops == 0 && w.deadline_stops == 0);
    CHECK(w.written[1] == 30 * FR);         /* B neither ducked-and-stopped nor stopped */
}

static void f_invalidation_releases_only(void)
{
    /* kill during a duck: main's path, identical receipts; no extra stop */
    pair_t p;
    p_init(&p);
    BOTH(&p, start_reply(W, 0, 60));
    world_t *b = &p.b;
    tick(b, true, true);
    ticks(b, 5, true);
    ev_kill(b, 0);
    ticks(b, 5, true);
    CHECK(b->main_stops == 0 && b->deadline_stops == 0 && !b->duck.ducked);
    CHECK(b->nreceipts == 1 && b->receipts[0].rendered_frames == b->written[0]);
    /* disconnect during silence */
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 60);
    tick(&w, true, true);
    ticks(&w, 3, false);
    ev_reconnect(&w);
    ticks(&w, 3, false);
    CHECK(!w.duck.ducked && w.main_stops == 0 && w.deadline_stops == 0);
    /* PTT during SEND */
    world_t x;
    w_init(&x, true);
    start_reply(&x, 0, 60);
    tick(&x, true, true);
    ticks(&x, 3, true);
    ev_ptt(&x);
    ticks(&x, 3, true);
    CHECK(!x.duck.ducked && x.main_stops == 0 && x.deadline_stops == 0);
}

static void f_write_failure_and_drain(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, start_reply(W, 0, 60));
    BOTH(&p, W->fail_next_write = true);
    BOTH(&p, ticks(W, 2, false));
    BOTH(&p, ev_chunks(W, 0, 5, 60));        /* the dead reply's rest */
    BOTH(&p, ticks(W, 3, false));
    BOTH(&p, tick(W, true, true));
    same_as_main(&p);
}

static void f_known_cid_reopen(void)
{
    /* immediate CID replay: X opens, ends, X opens again on chunk 0 */
    pair_t p;
    p_init(&p);
    BOTH(&p, ev_chunks(W, 0, 3, 0));
    BOTH(&p, ev_eos(W, 0, 3 * FR));
    BOTH(&p, ticks(W, 6, false));
    BOTH(&p, ev_chunks(W, 0, 30, 0));        /* resynthesis of the same cid */
    BOTH(&p, ticks(W, 2, false));
    BOTH(&p, tick(W, true, true));
    BOTH(&p, ticks(W, 5, true));
    same_as_main(&p);
    /* mid-reply reopen after a reconnect */
    pair_t q;
    p_init(&q);
    BOTH(&q, start_reply(W, 1, 10));
    BOTH(&q, ev_reconnect(W));
    BOTH(&q, ev_chunk(W, 1, 10, 10 * FR));
    BOTH(&q, ticks(W, 9, false));
    BOTH(&q, tick(W, true, true));
    same_as_main(&q);
}

static void f_cue_spill_desync_and_fence(void)
{
    /* cue jumps the spill: desync; onset falls back; a same-session underrun
     * never re-enables; a new admission after the reset does */
    pair_t p;
    p_init(&p);
    BOTH(&p, ev_chunks(W, 0, RING_CAP + 10, 0));   /* ring full, spill holds 10 */
    BOTH(&p, ticks(W, 1, false));
    BOTH(&p, ev_cue(W));
    CHECK(p.b.tags.desync);
    BOTH(&p, ticks(W, 2, false));
    BOTH(&p, tick(W, true, true));                 /* onset while desynced */
    same_as_main(&p);
    world_t w;
    w_init(&w, true);
    ev_chunks(&w, 0, RING_CAP + 5, 0);
    ticks(&w, 1, false);
    ev_cue(&w);
    ticks(&w, RING_CAP + 10, false);               /* drains: underrun, tags reset */
    CHECK(!w.tags.desync);
    ev_chunks(&w, 0, 10, RING_CAP + 5);            /* same session continues */
    ticks(&w, 2, false);
    tick(&w, true, true);
    CHECK(w.main_stops == 1 && !w.duck.ducked);    /* fenced: not re-enabled */
    world_t z;
    w_init(&z, true);
    ev_chunks(&z, 0, RING_CAP + 5, 0);
    ev_eos(&z, 0, (RING_CAP + 5) * FR);
    ticks(&z, 1, false);
    ev_cue(&z);
    ticks(&z, RING_CAP + 10, false);
    ev_chunks(&z, 1, 30, 0);                       /* a NEW reply after the reset */
    ticks(&z, 2, false);
    tick(&z, true, true);
    CHECK(z.duck.ducked && z.main_stops == 0);
    /* cue + spill + flush (Echo kill): tags resync after the flush */
    pair_t f;
    p_init(&f);
    BOTH(&f, ev_chunks(W, 0, RING_CAP + 10, 0));
    BOTH(&f, ticks(W, 1, false));
    BOTH(&f, ev_cue(W));
    BOTH(&f, ev_kill(W, 0));
    BOTH(&f, ticks(W, 2, false));
    same_as_main(&f);
    CHECK(!f.b.tags.desync);
}

static void f_saturation(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, ev_chunks(W, 0, 4, 0));
    for (int i = 0; i < MUSE_REPLY_SEG_MAX + 1; i++) {
        BOTH(&p, ev_cue(W));
        BOTH(&p, ev_chunks(W, 0, 1, 4 + (uint64_t)i));
    }
    CHECK(p.b.tags.desync);
    BOTH(&p, ticks(W, 3, false));
    BOTH(&p, tick(W, true, true));
    BOTH(&p, ticks(W, 4, true));
    same_as_main(&p);
}

static void f_chime_onset_is_main(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, for (int i = 0; i < 10; i++) ev_cue(W));
    BOTH(&p, ticks(W, 2, false));
    BOTH(&p, tick(W, true, true));
    same_as_main(&p);
}

static void f_torn_view_at_onset(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, start_reply(W, 0, 25));
    p.b.torn_next_read = true;
    BOTH(&p, tick(W, true, true));
    same_as_main(&p);
}

/* ===================== REBOUND 1 probes (one per interleaving) ===================== */

static void hook_b_chunk(world_t *w) { (void)ev_chunk(w, 1, 0, 0); }

/* MUST 1: B's first chunk lands between the empty receive and the record
 * reset; its tag survives and B is attributable. */
static void r1_m1_queue_between_empty_and_reset(void)
{
    world_t w;
    w_init(&w, true);
    ev_chunks(&w, 0, 2, 0);
    ev_eos(&w, 0, 2 * FR);
    ticks(&w, 4, false);                     /* A plays out and closes */
    CHECK(!w.prog.active);
    w.hook_idle = hook_b_chunk;
    ev_playback(&w);                         /* empty receive, then B queues */
    CHECK(w.rn == 1 && w.tags.count == 1 && !w.tags.desync);
    ev_chunks(&w, 1, 20, 1);
    ticks(&w, 2, false);
    tick(&w, true, true);
    CHECK(w.duck.ducked && w.main_stops == 0);
}

/* MUST 3a: an overlap refused after A's verdict was published, before the
 * next write: the onset takes main's stop. */
static void r1_m3_overlap_before_republish(void)
{
    pair_t p;
    p_init(&p);
    BOTH(&p, start_reply(W, 0, 25));
    BOTH(&p, (void)ev_chunk(W, 1, 0, 0));    /* another reply's chunk, refused */
    CHECK(p.b.attr.overlap && p.b.view.attributable);   /* published flag is stale */
    BOTH(&p, ev_capture(W, true, true));     /* onset before playback republishes */
    CHECK(p.b.main_stops == 1 && !p.b.duck.ducked);
    BOTH(&p, ticks(W, 5, true));
    same_as_main(&p);
}

static void hook_disconnect(world_t *w) { ev_reconnect(w); }

/* MUST 3b: a disconnect between the verdict and its publication: the view
 * carries the verdict's own epoch, so it is not current. */
static void r1_m3_epoch_between_verdict_and_publish(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 25);
    w.hook_publish = hook_disconnect;
    ev_playback(&w);
    CHECK(w.view.attributable && w.view.stamp.epoch + 1 == w.epoch);
    ev_capture(&w, true, true);
    CHECK(w.main_stops == 1 && !w.duck.ducked);
}

/* MUST 5: ducked on A, the gate is bypassed (PTT) and reset; the next onset
 * meets a torn view and takes main's stop. Also without the bypass reset. */
static void r1_m5_onset_after_gate_reset(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 60);
    tick(&w, true, true);
    CHECK(w.duck.ducked);
    ev_capture_bypassed(&w);
    CHECK(!w.duck.ducked && w.duck_req == 0);
    w.torn_next_read = true;
    tick(&w, true, true);
    CHECK(w.main_stops == 1 && !w.duck.ducked);
    world_t x;                               /* stale ducked=true, no bypass reset */
    w_init(&x, true);
    start_reply(&x, 0, 60);
    tick(&x, true, true);
    CHECK(x.duck.ducked);
    x.torn_next_read = true;
    tick(&x, true, true);
    CHECK(x.main_stops == 1 && !x.duck.ducked);
}

/* MUST 6: A underruns mid-talk-over (same gen, session open, record exact):
 * the duck, its hold and the confirm carry across and the stop confirms. */
static void r1_m6_same_gen_underrun_keeps_hold(void)
{
    world_t w;
    w_init(&w, true);
    start_reply(&w, 0, 6);                   /* 3 played, 3 queued */
    tick(&w, true, true);
    uint32_t g = w.duck.gen;
    ticks(&w, 6, true);                      /* ring runs dry: underrun */
    CHECK(w.rn == 0 && w.prog.active && w.duck.ducked && w.view.gen == g && w.view.attributable);
    ev_chunks(&w, 0, 200, 6);                /* the stream resumes */
    for (int i = 0; i < 200 && !w.deadline_stops; i++) {
        CHECK(w.duck.ducked);
        tick(&w, false, true);
    }
    CHECK(w.deadline_stops == 1 && w.main_stops == 0);
    /* control: a natural close (EOS, played out) ends attribution */
    world_t c;
    w_init(&c, true);
    ev_chunks(&c, 0, 4, 0);
    ev_eos(&c, 0, 4 * FR);
    ticks(&c, 1, false);
    tick(&c, true, true);
    ticks(&c, 6, true);
    CHECK(!c.prog.active && !c.duck.ducked && c.deadline_stops == 0 && c.main_stops == 0);
}

/* ===================== firmware wiring ===================== */

static bool locked_at(const char *source, const char *at)
{
    for (const char *p = at; p > source; p--) {
        if (!strncmp(p, "xSemaphoreTake(s_play_mux", 25)) return true;
        if (!strncmp(p, "xSemaphoreGive(s_play_mux", 25)) {
            const char *semi = strchr(p, ';'), *ret = semi ? strstr(semi, "return") : NULL;
            const char *brace = semi ? strchr(semi, '}') : NULL;
            if (!(ret && brace && ret < brace && ret - semi < 120)) return false;
        }
    }
    return false;
}

static void firmware_wiring(void)
{
    FILE *f = fopen("firmware/muse-185b/muse_sseed_voice.c", "rb");
    CHECK(f != NULL);
    if (!f) return;
    static char src[300 * 1024];
    size_t n = fread(src, 1, sizeof(src) - 1, f);
    fclose(f);
    src[n] = 0;
    static const char *const needles[] = {
        /* main's trigger block, verbatim, behind the attributable branch */
        "        if (replying && ducked_onset) {\n"
        "            s_barge = true;   /* keep sending until this utterance ends */\n"
        "        } else if (replying) {\n"
        "            s_barge = true;   /* keep sending until this utterance ends */\n"
        "            /* Barge-in: stop the reply here, without waiting for Echo's\n"
        "             * tts.killed, and drop the rest of its stream. */\n"
        "            ESP_LOGI(TAG, \"speech over reply: stopping playback\");\n"
        "            atomic_store(&s_reply_muted, true);\n"
        "            atomic_fetch_add(&s_flush_req, 1);\n",
        "return onset && s_duck.ducked;",
        /* playback: pre-write gain eligibility, post-success publication */
        "bool duck_ok = reply_attributable_locked(chunk_gen, &duck_st);",
        "duck_ok && muse_duck_request_for(atomic_load(&s_duck_req), chunk_gen),",
        "if (chunk_gen != last_gen) duck_gain = 1.0f;",
        "reply_view_publish(chunk_gen, view_attr, view_resumes, &view_st);",
        "reply_view_invalidate();   /* T-7581: a flush ends attribution */",
        "reply_view_invalidate();   /* T-7581: a failed write ends attribution */",
        /* idle: natural close invalidates, underrun keeps, recheck before reset */
        "if (closed) reply_attr_invalidate();",
        "if (!uxQueueMessagesWaiting(s_spill) && xStreamBufferIsEmpty(s_playback) == pdTRUE) {",
        "if (idle_attr) reply_view_publish(last_gen, true, idle_resumes, &idle_st);",
        "bool idle_attr = (was_active || closed) &&\n"
        "                             reply_attributable_locked(last_gen, &idle_st);",
        /* a resume counts only for the open, unkilled, unmuted reply */
        "if (muse_tts_progress_matches(&s_tts_progress, cid, ctx) &&\n"
        "                    !s_tts_progress.kill_pending &&\n"
        "                    !atomic_load(&s_reply_muted)) {",
        /* verdict stamp read first, trusted only while current */
        "    st->inval = atomic_load(&s_attr_inval);\n"
        "    st->flush = atomic_load(&s_flush_req);\n"
        "    st->epoch = atomic_load(&s_mq_epoch);\n"
        "    muse_attr_in_t in = {",
        "muse_view_current(&v.stamp, &now, atomic_load(&s_reply_muted));",
        "atomic_store(&s_view_epoch, st->epoch);",
        /* the confirm deadline: main's stop block verbatim, main's condition */
        "    case MUSE_DUCK_DEADLINE:\n"
        "        ESP_LOGI(TAG, \"speech over reply held %u ms: duck ends; main's stop if still replying\",\n"
        "                 (unsigned)MUSE_DUCK_CONFIRM_MS);\n"
        "        *deadline = true;\n",
        "v.resume_events = atomic_load(&s_resume_events);   /* direct, not published */",
        "                    s_attr.resumes++;\n"
        "                    atomic_fetch_add(&s_resume_events, 1);   /* T-7581 deadline veto */\n",
        "    bool deadline = false;\n"
        "    bool ducked_onset = reply_duck_capture(action == MUSE_GATE_OPEN && replying,\n"
        "                                           vad_speech && !warming, &deadline);\n"
        "    if (deadline && replying) {\n",
        "        s_barge = true;   /* keep sending until this utterance ends */\n"
        "        /* Barge-in: stop the reply here, without waiting for Echo's\n"
        "         * tts.killed, and drop the rest of its stream. */\n"
        "        ESP_LOGI(TAG, \"speech over reply: stopping playback\");\n"
        "        atomic_store(&s_reply_muted, true);\n"
        "        atomic_fetch_add(&s_flush_req, 1);\n"
        "    }\n",
        /* invalidation bumps off the playback task */
        "        s_attr.overlap = true;\n        reply_attr_invalidate();",
        "if (accepted) reply_attr_invalidate();   /* T-7581 */",
        "MUSE_REPLY_GEN_NONE, CHUNK_FRAMES);\n                if (s_tags.desync) reply_attr_invalidate();",
        "MUSE_REPLY_GEN_NONE, frames);\n        if (s_tags.desync) reply_attr_invalidate();",
        "queued_len / sizeof(int16_t));   /* T-7581 */\n        if (s_tags.desync) reply_attr_invalidate();",
        "muse_recent_cids_seen_then_add(&s_recent, cid),\n        };\n        reply_attr_invalidate();",
        "muse_tts_progress_abandon(&s_tts_progress);\n        reply_attr_invalidate();   /* T-7581 */",
        "if (dropped) reply_attr_invalidate();   /* T-7581 */",
        /* admission, fence, seen-before, epoch, tags */
        ".seen_before = muse_recent_cids_seen_then_add(&s_recent, cid),",
        ".fresh = has_chunk_index && chunk_index == 0 && start_sample == 0,",
        "muse_reply_tags_push(&s_tags, s_attr.gen, queued_len / sizeof(int16_t));",
        "muse_reply_tags_reset(&s_tags, s_admit_seq);   /* T-7581: queue empty */",
        "if (got != CHUNK_BYTES) muse_reply_tags_desync(&s_tags);",
        "atomic_fetch_add(&s_mq_epoch, 1);",
        "s_attr.resumes++;",
    };
    for (size_t i = 0; i < sizeof(needles) / sizeof(needles[0]); i++) {
        if (!strstr(src, needles[i])) { printf("FAIL wiring: missing '%.70s'\n", needles[i]); fails++; }
    }
    /* no scoped-stop residue: receive_tts and resumes are main's again */
    CHECK(strstr(src, "s_attr.stopped") == NULL);
    CHECK(strstr(src, "discard_head_locked") == NULL);
    /* the smaller cut: nothing in playback decides a stop */
    CHECK(strstr(src, "s_cstop") == NULL);
    CHECK(strstr(src, "drain_playback_locked") == NULL);
    CHECK(strstr(src, "muse_cstop") == NULL);
    /* every hands-free bypass releases the duck */
    int idles = 0;
    for (const char *p = strstr(src, "reply_duck_idle();                /* T-7581 */"); p;
         p = strstr(p + 1, "reply_duck_idle();                /* T-7581 */")) idles++;
    CHECK(idles == 3);
    int bumps = 0;
    for (const char *p = strstr(src, "reply_attr_invalidate();"); p; p = strstr(p + 1, "reply_attr_invalidate();")) bumps++;
    CHECK(bumps == 9);    /* open, overlap, push desync, abandon, kill/complete, reconnect,
                             natural close, chime, cue */
    /* capture code takes no lock */
    const char *cap = strstr(src, "static bool reply_duck_capture(bool onset, bool speech, bool *deadline)");
    const char *cap_end = cap ? strstr(cap, "\n}\n") : NULL;
    CHECK(cap && cap_end);
    for (const char *p = cap; cap && cap_end && p < cap_end; p++) CHECK(strncmp(p, "xSemaphore", 10) != 0);
    /* main's receipt, kill and PTT code untouched: s_flush_req posted only by
     * main's sites (PTT x2 and the talk-over block) */
    int posts = 0;
    for (const char *p = strstr(src, "atomic_fetch_add(&s_flush_req"); p; p = strstr(p + 1, "atomic_fetch_add(&s_flush_req")) posts++;
    CHECK(posts == 5);   /* PTT tap build, PTT, talk-over (main), Echo kill (main), the deadline's copy */
    static const char *const locked[] = {
        "bool duck_ok = reply_attributable_locked(chunk_gen, &duck_st);",
        "bool view_attr = reply_attributable_locked(chunk_gen, &view_st);",
        "if (closed) reply_attr_invalidate();",
        "if (accepted) reply_attr_invalidate();   /* T-7581 */",
        "MUSE_REPLY_GEN_NONE, CHUNK_FRAMES);\n                if (s_tags.desync) reply_attr_invalidate();",
        "MUSE_REPLY_GEN_NONE, frames);\n        if (s_tags.desync) reply_attr_invalidate();",
        "queued_len / sizeof(int16_t));   /* T-7581 */\n        if (s_tags.desync) reply_attr_invalidate();",
        "muse_recent_cids_seen_then_add(&s_recent, cid),\n        };\n        reply_attr_invalidate();",
        "muse_tts_progress_abandon(&s_tts_progress);\n        reply_attr_invalidate();   /* T-7581 */",
        "if (dropped) reply_attr_invalidate();   /* T-7581 */",
        ".seen_before = muse_recent_cids_seen_then_add(&s_recent, cid),",
        "muse_reply_tags_push(&s_tags, s_attr.gen,",
        "s_attr.resumes++;",
    };
    for (size_t i = 0; i < sizeof(locked) / sizeof(locked[0]); i++) {
        const char *at = strstr(src, locked[i]);
        CHECK(at != NULL);
        if (at && !locked_at(src, at)) { printf("FAIL lock: '%s'\n", locked[i]); fails++; }
    }
}

int main(void)
{
    tags_unit();
    recent_unit();
    attributable_clauses();
    duck_step_unit();
    onset_own_view_unit();
    stamp_unit();
    gain_unit();
    d1_false_trigger_ducks_then_restores();
    d2_deadline_is_main_stop_shifted();
    d2_cue_queued_no_special_case();
    d3_resume_restores_and_holds();
    probe_resume_before_deadline();
    torn_view_on_deadline_chunk_cannot_stop();
    accepted_resume_before_view_publish_cannot_stop();
    residual_sample_to_stop_is_main_stop();
    deadline_torn_view_releases_no_stop();
    deadline_resume_veto_before_publication();
    deadline_coherent_control();
    deadline_after_ptt_bypass_no_stop();
    deadline_after_reply_ended_no_stop();
    deadline_during_underrun_no_stop();
    f_successor_without_fresh_open();
    f_invalidation_releases_only();
    f_write_failure_and_drain();
    f_known_cid_reopen();
    f_cue_spill_desync_and_fence();
    f_saturation();
    f_chime_onset_is_main();
    f_torn_view_at_onset();
    r1_m1_queue_between_empty_and_reset();
    r1_m3_overlap_before_republish();
    r1_m3_epoch_between_verdict_and_publish();
    r1_m5_onset_after_gate_reset();
    r1_m6_same_gen_underrun_keeps_hold();
    firmware_wiring();
    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("test_reply_duck: all passed\n");
    return 0;
}
