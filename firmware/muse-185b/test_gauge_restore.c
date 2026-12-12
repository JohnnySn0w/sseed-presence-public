/* Host unit test for muse_gauge_restore.h (T-6232). cc -std=c11 -Wall -Werror */
#include <stdio.h>

#include "muse_gauge_restore.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define S(x) ((int64_t)(x) * 1000000)
#define INIT MUSE_GAUGE_OPSTATUS_INITCOMP

static void test_nothing_stored_is_done(void)
{
    muse_gauge_restore_t r = {0};
    CHECK(muse_gauge_restore_tick(&r, 0, true, 3000, INIT, S(1)) == MUSE_GAUGE_RESTORE_DONE);
}

static void test_matching_fcc_is_done(void)
{
    muse_gauge_restore_t r = {0};
    CHECK(muse_gauge_restore_tick(&r, 500, true, 500, INIT, S(1)) == MUSE_GAUGE_RESTORE_DONE);
    CHECK(r.attempts == 0);
}

/* The 2026-11-06 failure: first sample before INITCOMP must wait, not write. */
static void test_waits_for_initcomp_after_por(void)
{
    muse_gauge_restore_t r = {0};
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, 0, S(0)) == MUSE_GAUGE_RESTORE_WAIT);
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, 0, S(10)) == MUSE_GAUGE_RESTORE_WAIT);
    CHECK(r.attempts == 0);
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, INIT, S(20)) == MUSE_GAUGE_RESTORE_APPLY);
}

static void test_initcomp_wait_is_bounded(void)
{
    muse_gauge_restore_t r = {0};
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, 0, S(0)) == MUSE_GAUGE_RESTORE_WAIT);
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, 0, S(31)) == MUSE_GAUGE_RESTORE_APPLY);
}

static void test_read_failure_waits_without_consuming_an_attempt(void)
{
    muse_gauge_restore_t r = {0};
    CHECK(muse_gauge_restore_tick(&r, 500, false, 0, 0, S(1)) == MUSE_GAUGE_RESTORE_WAIT);
    CHECK(r.attempts == 0);
}

/* An ignored write is retried, spaced, then succeeds on readback. */
static void test_failed_write_retries_with_spacing(void)
{
    muse_gauge_restore_t r = {0};
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, INIT, S(0)) == MUSE_GAUGE_RESTORE_APPLY);
    muse_gauge_restore_result(&r, -1, S(0));
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, INIT, S(10)) == MUSE_GAUGE_RESTORE_WAIT);
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, INIT, S(30)) == MUSE_GAUGE_RESTORE_APPLY);
    muse_gauge_restore_result(&r, 0, S(30));
    CHECK(muse_gauge_restore_tick(&r, 500, true, 500, INIT, S(40)) == MUSE_GAUGE_RESTORE_DONE);
    CHECK(r.attempts == 2);
}

static void test_gives_up_after_max_attempts_and_stays(void)
{
    muse_gauge_restore_t r = {0};
    int64_t t = 0;
    for (int i = 0; i < MUSE_GAUGE_RESTORE_MAX_ATTEMPTS; i++) {
        CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, INIT, t) == MUSE_GAUGE_RESTORE_APPLY);
        muse_gauge_restore_result(&r, -1, t);
        t += MUSE_GAUGE_RESTORE_RETRY_US;
    }
    CHECK(muse_gauge_restore_tick(&r, 500, true, 3000, INIT, t) == MUSE_GAUGE_RESTORE_GAVE_UP);
    CHECK(muse_gauge_restore_tick(&r, 500, true, 500, INIT, t + S(1)) == MUSE_GAUGE_RESTORE_GAVE_UP);
}

int main(void)
{
    test_nothing_stored_is_done();
    test_matching_fcc_is_done();
    test_waits_for_initcomp_after_por();
    test_initcomp_wait_is_bounded();
    test_read_failure_waits_without_consuming_an_attempt();
    test_failed_write_retries_with_spacing();
    test_gives_up_after_max_attempts_and_stays();
    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
