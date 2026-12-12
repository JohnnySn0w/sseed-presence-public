/* Host unit test for muse_power_off.h (T-6223). cc -std=c11 -Wall -Werror */
#include <stdio.h>
#include <string.h>

#include "muse_power_off.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct {
    char calls[32];
    int es8311_result;
    int es7210_result;
    int wake_result;
    int display_result;
} fixture_t;

static void note(fixture_t *f, char call)
{
    size_t n = strlen(f->calls);
    f->calls[n] = call;
    f->calls[n + 1] = '\0';
}

static int es8311_off(void *ctx)
{
    fixture_t *f = ctx;
    note(f, 'S');
    return f->es8311_result;
}

static int es7210_off(void *ctx)
{
    fixture_t *f = ctx;
    note(f, 'M');
    return f->es7210_result;
}

static void settle(void *ctx)
{
    note(ctx, 'D');
}

static int display_off(void *ctx)
{
    fixture_t *f = ctx;
    note(f, 'P');
    return f->display_result;
}

static int arm_boot_wake(void *ctx)
{
    fixture_t *f = ctx;
    note(f, 'W');
    return f->wake_result;
}

static void enter_sleep(void *ctx)
{
    note(ctx, 'Z');
}

static const muse_power_off_ops_t ops = {
    .es8311_off = es8311_off,
    .es7210_off = es7210_off,
    .display_off = display_off,
    .settle = settle,
    .arm_boot_wake = arm_boot_wake,
    .enter_sleep = enter_sleep,
};

static void success_uses_proven_order_then_sleeps(void)
{
    fixture_t f = {0};
    CHECK(muse_power_off_run(&ops, &f) == MUSE_POWER_OFF_SLEEP_RETURNED);
    CHECK(!strcmp(f.calls, "SMDWPZ"));
}

static void codec_failure_attempts_both_and_never_sleeps(void)
{
    fixture_t speaker_fail = {.es8311_result = 17};
    CHECK(muse_power_off_run(&ops, &speaker_fail) == 17);
    CHECK(!strcmp(speaker_fail.calls, "SM"));

    fixture_t mic_fail = {.es7210_result = 23};
    CHECK(muse_power_off_run(&ops, &mic_fail) == 23);
    CHECK(!strcmp(mic_fail.calls, "SM"));
}

static void wake_failure_never_enters_sleep(void)
{
    fixture_t f = {.wake_result = 31};
    CHECK(muse_power_off_run(&ops, &f) == 31);
    CHECK(!strcmp(f.calls, "SMDW"));
}

static void display_failure_never_enters_sleep(void)
{
    fixture_t f = {.display_result = 47};
    CHECK(muse_power_off_run(&ops, &f) == 47);
    CHECK(!strcmp(f.calls, "SMDWP"));
}

int main(void)
{
    success_uses_proven_order_then_sleeps();
    codec_failure_attempts_both_and_never_sleeps();
    wake_failure_never_enters_sleep();
    display_failure_never_enters_sleep();
    printf(fails ? "power off: %d failures\n" : "power off: ok\n", fails);
    return fails != 0;
}
