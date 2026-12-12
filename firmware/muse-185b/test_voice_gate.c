/* Host unit test for muse_voice_gate.h (T-5800). cc -std=c11 -Wall -Werror */
#include <stdio.h>
#include "muse_voice_gate.h"

#define CHUNK 320u
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* Drives one chunk; returns action, writes the chunk id into a ring mirror. */
static size_t ring[MUSE_VOICE_PREROLL_CHUNKS];
#define DEEP MUSE_VOICE_ONSET_FRAMES /* reply_frames well past the onset hold */
static muse_gate_action_t step_r(muse_voice_gate_t *g, int id, bool vad, bool playing,
                                 uint32_t ref, uint32_t reply, size_t *first, size_t *count)
{
    if (!g->speech) ring[muse_voice_gate_slot(g)] = (size_t)id;
    return muse_voice_gate_step(g, vad, muse_voice_warming(playing, ref, reply), first, count);
}
static muse_gate_action_t step(muse_voice_gate_t *g, int id, bool vad, bool playing,
                               uint32_t ref, size_t *first, size_t *count)
{
    return step_r(g, id, vad, playing, ref, DEEP, first, count);
}

static void cold_start_echo_never_opens(void)
{
    muse_voice_gate_t g = {0}; size_t f, n; uint32_t ref = 0;
    /* First reply after boot: measured residual opens VAD from ~0.4 s (chunk 20)
     * and the filter needs up to ~0.8 s (40 chunks) of reference to converge. */
    for (int i = 0; i < 40; i++, ref += CHUNK) {
        CHECK(step_r(&g, i, i >= 20, true, ref, ref, &f, &n) == MUSE_GATE_HOLD);
        CHECK(g.pre_fill == 0 && !g.speech);
    }
}

static void converged_speaker_only_stays_closed(void)
{
    muse_voice_gate_t g = {0}; size_t f, n;
    for (int i = 0; i < 500; i++)
        CHECK(step(&g, i, false, true, MUSE_VOICE_WARMUP_FRAMES, &f, &n) == MUSE_GATE_HOLD);
    CHECK(!g.speech);
}

static void talk_over_after_warmup_opens_with_clean_preroll(void)
{
    muse_voice_gate_t g = {0}; size_t f = 99, n = 99; uint32_t ref = 0; int id = 0;
    for (; ref < MUSE_VOICE_WARMUP_FRAMES; id++, ref += CHUNK) step_r(&g, id, true, true, ref, ref, &f, &n);
    int armed = id;
    for (int k = 0; k < 5; k++, id++) CHECK(step(&g, id, false, true, ref, &f, &n) == MUSE_GATE_HOLD);
    CHECK(step(&g, id, true, true, ref, &f, &n) == MUSE_GATE_OPEN);
    /* Pre-roll holds only post-warm-up chunks, oldest first, current included. */
    CHECK(n == 6);
    for (size_t i = 0; i < n; i++) CHECK(ring[(f + i) % MUSE_VOICE_PREROLL_CHUNKS] == (size_t)(armed + (int)i));
    CHECK(g.speech);
    id++;
    /* Speech continues, then a 500 ms tail before closing. */
    CHECK(step(&g, id++, true, true, ref, &f, &n) == MUSE_GATE_SEND);
    int sent = 0;
    while (g.speech) { CHECK(step(&g, id++, false, true, ref, &f, &n) == MUSE_GATE_SEND); sent++; }
    CHECK(sent == MUSE_VOICE_TAIL_CHUNKS);
}

static void full_preroll_is_capped_and_ordered(void)
{
    muse_voice_gate_t g = {0}; size_t f, n; int id = 0;
    for (; id < 40; id++) step(&g, id, false, false, MUSE_VOICE_WARMUP_FRAMES, &f, &n);
    CHECK(step(&g, id, true, false, MUSE_VOICE_WARMUP_FRAMES, &f, &n) == MUSE_GATE_OPEN);
    CHECK(n == MUSE_VOICE_PREROLL_CHUNKS);
    for (size_t i = 0; i < n; i++)
        CHECK(ring[(f + i) % MUSE_VOICE_PREROLL_CHUNKS] == (size_t)(id - (int)n + 1 + (int)i));
}

static void speech_before_any_reply_is_not_delayed(void)
{
    muse_voice_gate_t g = {0}; size_t f, n;
    step(&g, 0, false, false, 0, &f, &n);
    CHECK(step(&g, 1, true, false, 0, &f, &n) == MUSE_GATE_OPEN);
}

static void open_utterance_survives_reply_starting(void)
{
    muse_voice_gate_t g = {0}; size_t f, n;
    CHECK(step(&g, 0, true, false, 0, &f, &n) == MUSE_GATE_OPEN);
    /* Reply begins while the user is still talking: keep sending. */
    CHECK(step(&g, 1, true, true, 0, &f, &n) == MUSE_GATE_SEND);
}

static void reset_clears_state(void)
{
    muse_voice_gate_t g = {0}; size_t f, n;
    step(&g, 0, true, false, 0, &f, &n);
    muse_voice_gate_reset(&g);
    CHECK(!g.speech && g.pre_fill == 0 && g.tail == 0 && g.settle == MUSE_VOICE_SETTLE_CHUNKS);
}

static void every_reply_onset_burst_is_held(void)
{
    /* Converged filter, later reply: measured residual burst opens VAD at
     * ~0.1-0.4 s (chunks 5-20) after onset. It must never ship. */
    muse_voice_gate_t g = {0}; size_t f, n; uint32_t reply = 0;
    for (int i = 0; i < 25; i++, reply += CHUNK) {
        CHECK(step_r(&g, i, i >= 5 && i < 20, true, 10 * MUSE_VOICE_WARMUP_FRAMES, reply, &f, &n)
              == MUSE_GATE_HOLD);
        CHECK(!g.speech && g.pre_fill == 0);
    }
}

static void late_vad_edge_from_onset_burst_is_held(void)
{
    /* Hardware: burst gone by 0.4 s, but VAD's rising edge arrived ~0.6 s
     * into the reply (128 ms delay + 128 ms min-speech) on a quiet chunk. */
    muse_voice_gate_t g = {0}; size_t f, n; uint32_t reply = 0;
    for (int i = 0; i < 40; i++, reply += CHUNK)
        CHECK(step_r(&g, i, i >= 30, true, 10 * MUSE_VOICE_WARMUP_FRAMES, reply, &f, &n)
              == MUSE_GATE_HOLD);
    CHECK(!g.speech);
}

static void talk_over_after_onset_hold_opens(void)
{
    muse_voice_gate_t g = {0}; size_t f, n; uint32_t reply = 0; int i = 0;
    for (; reply < MUSE_VOICE_ONSET_FRAMES; i++, reply += CHUNK)
        step_r(&g, i, false, true, 10 * MUSE_VOICE_WARMUP_FRAMES, reply, &f, &n);
    CHECK(step_r(&g, i, true, true, 10 * MUSE_VOICE_WARMUP_FRAMES, reply, &f, &n) == MUSE_GATE_OPEN);
    CHECK(n == 1); /* onset chunks never enter pre-roll */
}

static void connect_settle_holds_then_releases(void)
{
    muse_voice_gate_t g = {0}; size_t f, n; int i = 0;
    muse_voice_gate_reset(&g); /* what a (re)connect looks like */
    /* Measured: VAD opened on the noise floor right after connect. */
    for (; i < 60; i++) CHECK(step(&g, i, true, false, 0, &f, &n) == MUSE_GATE_HOLD);
    CHECK(!g.speech);
    for (; i < MUSE_VOICE_SETTLE_CHUNKS; i++) step(&g, i, false, false, 0, &f, &n);
    CHECK(step(&g, i, true, false, 0, &f, &n) == MUSE_GATE_OPEN);
}

static void vad_hangover_from_hold_must_fall_before_open(void)
{
    /* Measured on hardware (T-5800): the onset burst trips VAD inside the
     * 0.5 s hold and ESP-SR's 1000 ms vad_min_noise_ms keeps it SPEECH well
     * past the hold. That SPEECH is echo; the gate may only open on a fresh
     * rising edge after VAD has fallen. */
    muse_voice_gate_t g = {0}; size_t f, n; uint32_t reply = 0; int i = 0;
    const uint32_t ref = 10 * MUSE_VOICE_WARMUP_FRAMES;
    for (; i < 70; i++, reply += CHUNK) {
        bool vad = i >= 8 && i < 70;    /* rises at 0.16 s, hangs over to 1.4 s */
        CHECK(step_r(&g, i, vad, true, ref, reply, &f, &n) == MUSE_GATE_HOLD);
        CHECK(!g.speech && g.pre_fill == 0);
    }
    /* VAD falls: clean chunks start filling pre-roll again. */
    for (int k = 0; k < 4; k++, i++, reply += CHUNK)
        CHECK(step_r(&g, i, false, true, ref, reply, &f, &n) == MUSE_GATE_HOLD);
    CHECK(step_r(&g, i, true, true, ref, reply, &f, &n) == MUSE_GATE_OPEN);
    CHECK(n == 5);
    for (size_t k = 0; k < n; k++) CHECK(ring[(f + k) % MUSE_VOICE_PREROLL_CHUNKS] == (size_t)(70 + (int)k));
}

static void hangover_taint_clears_on_reset(void)
{
    muse_voice_gate_t g = {0}; size_t f, n;
    step_r(&g, 0, true, true, 0, 0, &f, &n);   /* VAD high inside the warm-up hold */
    muse_voice_gate_reset(&g);
    g.settle = 0;
    CHECK(step(&g, 1, true, false, MUSE_VOICE_WARMUP_FRAMES, &f, &n) == MUSE_GATE_OPEN);
}

static void underrun_gap_is_a_new_onset(void)
{
    /* TX DMA holds 40 ms; a longer wait for the next reply frame starved it and
     * the restart produces the same residual burst as a reply onset. */
    CHECK(!muse_voice_gap_is_onset(0));
    CHECK(!muse_voice_gap_is_onset(MUSE_VOICE_UNDERRUN_MS));
    CHECK(muse_voice_gap_is_onset(MUSE_VOICE_UNDERRUN_MS + 1));
}

int main(void)
{
    vad_hangover_from_hold_must_fall_before_open();
    hangover_taint_clears_on_reset();
    underrun_gap_is_a_new_onset();
    cold_start_echo_never_opens();
    converged_speaker_only_stays_closed();
    talk_over_after_warmup_opens_with_clean_preroll();
    full_preroll_is_capped_and_ordered();
    speech_before_any_reply_is_not_delayed();
    open_utterance_survives_reply_starting();
    reset_clears_state();
    every_reply_onset_burst_is_held();
    late_vad_edge_from_onset_burst_is_held();
    talk_over_after_onset_hold_opens();
    connect_settle_holds_then_releases();
    printf(fails ? "voice gate: %d failures\n" : "voice gate: ok\n", fails);
    return fails != 0;
}
