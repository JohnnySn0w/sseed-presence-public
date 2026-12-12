/* Host unit test for muse_voice_ptt.h (T-5855). cc -std=c11 -Wall -Werror */
#include <stdio.h>
#include "muse_voice_ptt.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void short_press_is_a_tap_and_never_streams(void)
{
    muse_ptt_t p = {0};
    muse_ptt_press(&p, 1000);
    for (uint32_t t = 1000; t < 1000 + MUSE_PTT_TAP_MS - 20; t += 20)
        CHECK(muse_ptt_step(&p, t) == MUSE_PTT_BUFFER);
    CHECK(muse_ptt_release(&p, 1000 + MUSE_PTT_TAP_MS - 1));
    CHECK(muse_ptt_step(&p, 2000) == MUSE_PTT_IDLE);
}

static void hold_flushes_once_then_streams(void)
{
    muse_ptt_t p = {0};
    int flushes = 0, sends = 0;
    muse_ptt_press(&p, 0);
    for (uint32_t t = 0; t <= 2000; t += 20) {
        muse_ptt_action_t a = muse_ptt_step(&p, t);
        if (t < MUSE_PTT_TAP_MS) CHECK(a == MUSE_PTT_BUFFER);
        if (a == MUSE_PTT_FLUSH) flushes++;
        if (a == MUSE_PTT_SEND) sends++;
    }
    CHECK(flushes == 1);
    CHECK(sends > 0);
    CHECK(!muse_ptt_release(&p, 2000)); /* a hold, not a tap */
}

static void hold_release_streams_tail_then_idle(void)
{
    muse_ptt_t p = {0};
    muse_ptt_press(&p, 0);
    for (uint32_t t = 0; t <= 1000; t += 20) (void)muse_ptt_step(&p, t);
    CHECK(!muse_ptt_release(&p, 1000));
    int tails = 0;
    for (uint32_t t = 1000; t < 1000 + MUSE_PTT_TAIL_MS; t += 20) {
        if (muse_ptt_step(&p, t) == MUSE_PTT_TAIL) tails++;
    }
    CHECK(tails == (int)(MUSE_PTT_TAIL_MS / 20));      /* 800 ms = 40 chunks */
    CHECK(muse_ptt_step(&p, 1000 + MUSE_PTT_TAIL_MS) == MUSE_PTT_IDLE);
    CHECK(muse_ptt_step(&p, 5000) == MUSE_PTT_IDLE);
    CHECK(MUSE_PTT_TAIL_MS >= MUSE_PTT_ECHO_MIN_SILENCE_MS + 300u);
}

static void tap_has_no_tail(void)
{
    muse_ptt_t p = {0};
    muse_ptt_press(&p, 0);
    (void)muse_ptt_step(&p, 0);
    CHECK(muse_ptt_release(&p, 100));                     /* a tap */
    CHECK(muse_ptt_step(&p, 120) == MUSE_PTT_IDLE);       /* never reaches Echo */
}

static void press_during_tail_continues_the_turn(void)
{
    muse_ptt_t p = {0};
    muse_ptt_press(&p, 0);
    for (uint32_t t = 0; t <= 1000; t += 20) (void)muse_ptt_step(&p, t);
    (void)muse_ptt_release(&p, 1000);
    CHECK(muse_ptt_step(&p, 1100) == MUSE_PTT_TAIL);
    muse_ptt_press(&p, 1200);
    CHECK(muse_ptt_step(&p, 1220) == MUSE_PTT_BUFFER);   /* tail cancelled, classifying anew */
    CHECK(!p.tailing);
}

static void tail_survives_clock_wrap(void)
{
    muse_ptt_t p = {0};
    uint32_t t0 = 0xFFFFFF00u;
    muse_ptt_press(&p, t0);
    (void)muse_ptt_step(&p, t0 + MUSE_PTT_TAP_MS);        /* confirmed */
    (void)muse_ptt_release(&p, t0 + 600);
    CHECK(muse_ptt_step(&p, t0 + 600 + 400) == MUSE_PTT_TAIL);   /* wrapped past 0 */
    CHECK(muse_ptt_step(&p, t0 + 600 + MUSE_PTT_TAIL_MS) == MUSE_PTT_IDLE);
}

static void long_hold_without_audio_is_never_a_tap(void)
{
    /* No capture ticks at all (AFE idle or link down): elapsed time alone decides. */
    muse_ptt_t p = {0};
    muse_ptt_press(&p, 0);
    CHECK(!muse_ptt_release(&p, MUSE_PTT_TAP_MS + 300));
}

static void release_without_press_is_not_a_tap(void)
{
    muse_ptt_t p = {0};
    CHECK(!muse_ptt_release(&p, 50));
    CHECK(muse_ptt_step(&p, 60) == MUSE_PTT_IDLE);
}

static void tick_wraparound_is_handled(void)
{
    muse_ptt_t p = {0};
    uint32_t t0 = 0xFFFFFF00u;
    muse_ptt_press(&p, t0);
    CHECK(muse_ptt_step(&p, t0 + 100) == MUSE_PTT_BUFFER);
    CHECK(!muse_ptt_release(&p, t0 + MUSE_PTT_TAP_MS + 100)); /* wraps past zero */
}

static void second_press_restarts_timing(void)
{
    muse_ptt_t p = {0};
    muse_ptt_press(&p, 0);
    muse_ptt_step(&p, MUSE_PTT_TAP_MS);          /* confirmed */
    muse_ptt_release(&p, MUSE_PTT_TAP_MS + 100);
    muse_ptt_press(&p, 5000);
    CHECK(muse_ptt_step(&p, 5020) == MUSE_PTT_BUFFER);
    CHECK(muse_ptt_release(&p, 5100));          /* a fresh tap */
}

int main(void)
{
    hold_release_streams_tail_then_idle();
    tap_has_no_tail();
    press_during_tail_continues_the_turn();
    tail_survives_clock_wrap();
    short_press_is_a_tap_and_never_streams();
    hold_flushes_once_then_streams();
    long_hold_without_audio_is_never_a_tap();
    release_without_press_is_not_a_tap();
    tick_wraparound_is_handled();
    second_press_restarts_timing();
    printf(fails ? "voice ptt: %d failures\n" : "voice ptt: ok\n", fails);
    return fails != 0;
}
