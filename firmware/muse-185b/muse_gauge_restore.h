#pragma once

/*
 * Host-testable decision logic for restoring the BQ27220 cell capacity after a
 * gauge power-on reset (T-6232). The board adapter owns the I2C reads and the
 * CFG_UPDATE write; this helper decides WHEN to write, so a restore can no
 * longer be lost by firing once, too early, with no retry.
 *
 * Why: after a POR the gauge spends about 1.5 s initializing (TRM SLUUBD4A
 * Table 4-6) and only then sets OperationStatus[INITCOMP]. The old boot check
 * ran once on the first gauge sample, before INITCOMP, logged a failure to
 * serial only, and never retried, so Full Charge Capacity stayed at the ROM
 * default 3000 mAh (seen 2026-11-06 after an overnight cell collapse).
 */
#include <stdbool.h>
#include <stdint.h>

#define MUSE_GAUGE_OPSTATUS_INITCOMP 0x0020u   /* OperationStatus bit 5 */
#define MUSE_GAUGE_RESTORE_MAX_ATTEMPTS 5
#define MUSE_GAUGE_RESTORE_RETRY_US (30LL * 1000000)
#define MUSE_GAUGE_RESTORE_INIT_WAIT_US (30LL * 1000000)

typedef enum {
    MUSE_GAUGE_RESTORE_PENDING = 0,  /* not yet decided this boot */
    MUSE_GAUGE_RESTORE_WAIT,         /* waiting: INITCOMP, a read, or the retry spacing */
    MUSE_GAUGE_RESTORE_APPLY,        /* caller should write the capacity now */
    MUSE_GAUGE_RESTORE_DONE,         /* nothing stored, or the gauge already matches */
    MUSE_GAUGE_RESTORE_GAVE_UP,      /* attempts exhausted; stays visible in gauge.cap */
} muse_gauge_restore_state_t;

typedef struct {
    muse_gauge_restore_state_t state;
    uint8_t attempts;
    int64_t first_seen_us;   /* first tick, for the INITCOMP wait bound */
    int64_t next_try_us;
    int last_err;            /* 0 = ok; caller's error code from the last attempt */
} muse_gauge_restore_t;

/*
 * One decision per tick. `want` is the stored nominal (0 = none stored);
 * `read_ok` is whether FCC and OperationStatus were read this tick.
 * Returns the new state; APPLY means "write now, then call _result()".
 */
static inline muse_gauge_restore_state_t
muse_gauge_restore_tick(muse_gauge_restore_t *r, uint16_t want, bool read_ok,
                        uint16_t fcc, uint16_t opstatus, int64_t now_us)
{
    if (r->state == MUSE_GAUGE_RESTORE_DONE || r->state == MUSE_GAUGE_RESTORE_GAVE_UP) {
        return r->state;
    }
    if (r->state == MUSE_GAUGE_RESTORE_PENDING) r->first_seen_us = now_us;
    if (!want) return r->state = MUSE_GAUGE_RESTORE_DONE;
    if (!read_ok) return r->state = MUSE_GAUGE_RESTORE_WAIT;
    if (fcc == want) return r->state = MUSE_GAUGE_RESTORE_DONE;
    if (!(opstatus & MUSE_GAUGE_OPSTATUS_INITCOMP) &&
        now_us - r->first_seen_us < MUSE_GAUGE_RESTORE_INIT_WAIT_US) {
        return r->state = MUSE_GAUGE_RESTORE_WAIT;
    }
    if (r->attempts >= MUSE_GAUGE_RESTORE_MAX_ATTEMPTS) {
        return r->state = MUSE_GAUGE_RESTORE_GAVE_UP;
    }
    if (r->attempts > 0 && now_us < r->next_try_us) {
        return r->state = MUSE_GAUGE_RESTORE_WAIT;
    }
    return r->state = MUSE_GAUGE_RESTORE_APPLY;
}

/* Record the outcome of an APPLY. Success is decided by the next tick's FCC
 * readback (the caller's own verify may also report it), so a write the gauge
 * ignored is retried rather than trusted. */
static inline void muse_gauge_restore_result(muse_gauge_restore_t *r, int err, int64_t now_us)
{
    r->attempts++;
    r->last_err = err;
    r->next_try_us = now_us + MUSE_GAUGE_RESTORE_RETRY_US;
    r->state = MUSE_GAUGE_RESTORE_WAIT;
}

static inline const char *muse_gauge_restore_name(muse_gauge_restore_state_t s)
{
    switch (s) {
    case MUSE_GAUGE_RESTORE_PENDING: return "pending";
    case MUSE_GAUGE_RESTORE_WAIT:    return "waiting";
    case MUSE_GAUGE_RESTORE_APPLY:   return "applying";
    case MUSE_GAUGE_RESTORE_DONE:    return "ok";
    case MUSE_GAUGE_RESTORE_GAVE_UP: return "gave-up";
    }
    return "?";
}
