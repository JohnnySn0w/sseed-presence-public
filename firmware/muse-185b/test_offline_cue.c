/* Host unit test for muse_offline_cue.h (T-7416). cc -std=c11 -Wall -Werror -lm */
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include "muse_offline_cue.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* Mirrors the firmware: due, then mark only if the cue was queued. */
static bool play(muse_offline_cue_t *c, bool connected, uint32_t now, bool queued)
{
    if (!muse_offline_cue_due(c, connected, now)) return false;
    if (queued) muse_offline_cue_mark(c, now);
    return queued;
}

static void connected_never_cues(void)
{
    muse_offline_cue_t c = {0};
    CHECK(!play(&c, true, 0, true));
    CHECK(!play(&c, true, 100000, true));
    CHECK(!c.played);   /* a connected press must not use up the first cue */
}

static void first_offline_press_cues_then_rate_limits(void)
{
    muse_offline_cue_t c = {0};
    CHECK(play(&c, false, 5000, true));
    CHECK(!play(&c, false, 5001, true));
    CHECK(!play(&c, false, 5000 + MUSE_OFFLINE_CUE_MIN_MS - 1, true));
    CHECK(play(&c, false, 5000 + MUSE_OFFLINE_CUE_MIN_MS, true));
}

static void first_press_at_time_zero_cues(void)
{
    muse_offline_cue_t c = {0};
    CHECK(play(&c, false, 0, true));
}

static void interval_survives_ms_wrap(void)
{
    muse_offline_cue_t c = {0};
    uint32_t t = UINT32_MAX - 1000u;
    CHECK(play(&c, false, t, true));
    CHECK(!play(&c, false, t + 2000u, true));            /* wrapped, 2 s later */
    CHECK(play(&c, false, t + MUSE_OFFLINE_CUE_MIN_MS, true));
}

static void reconnect_press_between_does_not_reset_limit(void)
{
    muse_offline_cue_t c = {0};
    CHECK(play(&c, false, 1000, true));
    CHECK(!play(&c, true, 2000, true));
    CHECK(!play(&c, false, 3000, true));
}

/* Review REBOUND (agent_a, 2026-12-06): a cue that was not queued must not
 * spend the 8 s limit; the next offline press still cues. */
static void unqueued_cue_does_not_spend_limit(void)
{
    muse_offline_cue_t c = {0};
    CHECK(muse_offline_cue_due(&c, false, 1000));
    CHECK(!play(&c, false, 1000, false));   /* ring busy: skipped */
    CHECK(!c.played);
    CHECK(play(&c, false, 1500, true));     /* next press cues */
}

/* A press over a playing reply bumps the flush counter to want; the cue must
 * wait until the playback task has processed that flush (seen == want). */
static void cue_waits_for_the_flush_it_caused(void)
{
    unsigned seen = 7, want = 8;            /* press bumped 7 -> 8, not yet drained */
    CHECK(!muse_offline_cue_after_flush(seen, want));
    seen = 8;                               /* drain_playback ran */
    CHECK(muse_offline_cue_after_flush(seen, want));
    CHECK(muse_offline_cue_after_flush(9, want));       /* a later flush also passed it */
    CHECK(muse_offline_cue_after_flush(5, 5));          /* no flush caused: ready at once */
    CHECK(!muse_offline_cue_after_flush(UINT_MAX, 0));  /* wrap: 0 is one past UINT_MAX */
    CHECK(muse_offline_cue_after_flush(0, UINT_MAX));
}

static void synth_is_bounded_and_click_free(void)
{
    const uint32_t rate = 16000;
    size_t n = muse_offline_cue_frames(rate);
    CHECK(n == 2u * MUSE_OFFLINE_CUE_NOTE_MS * rate / 1000u);
    int16_t *pcm = calloc(n, sizeof *pcm);
    muse_offline_cue_synth(pcm, rate);
    int peak = 0;
    for (size_t i = 0; i < n; i++) {
        int a = abs(pcm[i]);
        if (a > peak) peak = a;
    }
    CHECK(peak > MUSE_OFFLINE_CUE_PEAK * 0.8f);   /* audible */
    CHECK(peak <= MUSE_OFFLINE_CUE_PEAK);         /* never louder than the cap */
    size_t note = n / 2;
    CHECK(abs(pcm[0]) <= 1);                      /* both notes start and end at zero */
    CHECK(abs(pcm[note - 1]) <= 1);
    CHECK(abs(pcm[note]) <= 1);
    CHECK(abs(pcm[n - 1]) <= 1);
    free(pcm);
}

int main(void)
{
    connected_never_cues();
    first_offline_press_cues_then_rate_limits();
    first_press_at_time_zero_cues();
    interval_survives_ms_wrap();
    reconnect_press_between_does_not_reset_limit();
    unqueued_cue_does_not_spend_limit();
    cue_waits_for_the_flush_it_caused();
    synth_is_bounded_and_click_free();
    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("test_offline_cue: all passed\n");
    return 0;
}
