#pragma once

/*
 * Host-testable ordering for the 1.85B's deep-sleep shutdown. The board
 * adapter owns the register writes, the 200 ms settle and the BOOT wake pin;
 * this helper makes codec failure a hard stop before deep sleep.
 */
typedef int (*muse_power_off_step_fn)(void *ctx);
typedef void (*muse_power_off_action_fn)(void *ctx);

typedef struct {
    muse_power_off_step_fn es8311_off;
    muse_power_off_step_fn es7210_off;
    muse_power_off_step_fn display_off;
    muse_power_off_action_fn settle;
    muse_power_off_step_fn arm_boot_wake;
    muse_power_off_action_fn enter_sleep;
} muse_power_off_ops_t;

enum {
    MUSE_POWER_OFF_SLEEP_RETURNED = -1,
};

static inline int muse_power_off_run(const muse_power_off_ops_t *ops, void *ctx)
{
    int es8311_err = ops->es8311_off(ctx);
    int es7210_err = ops->es7210_off(ctx);
    if (es8311_err) return es8311_err;
    if (es7210_err) return es7210_err;

    ops->settle(ctx);
    int wake_err = ops->arm_boot_wake(ctx);
    if (wake_err) return wake_err;
    /* Keep the UI visible until codec shutdown and BOOT wake arming succeed. A
     * codec/wake abort behind a black panel is indistinguishable from Power Off
     * to the user and drains the cell at the ordinary-rest floor. */
    int display_err = ops->display_off(ctx);
    if (display_err) return display_err;

    ops->enter_sleep(ctx);
    return MUSE_POWER_OFF_SLEEP_RETURNED;
}
