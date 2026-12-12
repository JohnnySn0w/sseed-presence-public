/* Pure policy/helpers for the bounded Mote voice-state journal (T-7020). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "muse_voice_diag.h"

#define MUSE_VOICE_LOG_VERSION 1u
#define MUSE_VOICE_LOG_POLL_MS 20u
#define MUSE_VOICE_LOG_WIFI_POLL_MS 1000u
#define MUSE_VOICE_LOG_FLUSH_MS 1000u
#define MUSE_VOICE_LOG_HEARTBEAT_MS 60000u
#define MUSE_VOICE_LOG_MAX_TRANSITIONS_PER_S 5u
#define MUSE_VOICE_LOG_FILE_MAX_BYTES (1024u * 1024u)
#define MUSE_VOICE_LOG_TOTAL_MAX_BYTES (2u * MUSE_VOICE_LOG_FILE_MAX_BYTES)
#define MUSE_VOICE_LOG_MIN_FREE_BYTES (8u * 1024u * 1024u)

typedef enum {
    MUSE_VOICE_LOG_BOOT = 0,
    MUSE_VOICE_LOG_VOICE = 1,
    MUSE_VOICE_LOG_WIFI = 2,
    MUSE_VOICE_LOG_HEARTBEAT = 3,
    MUSE_VOICE_LOG_COALESCED = 4,
    MUSE_VOICE_LOG_STORAGE_RECOVERED = 5,
} muse_voice_log_reason_t;

typedef struct {
    uint32_t voice;
    uint32_t wifi;
} muse_voice_log_key_t;

typedef struct {
    uint32_t window_ms;
    unsigned admitted;
    unsigned suppressed;
} muse_voice_log_rate_t;

/* Settle counts down every 20 ms. For event detection its on/off edge is the
 * decision; the actual remaining count is still preserved in the record. */
static inline muse_voice_log_key_t muse_voice_log_key(uint32_t voice, uint32_t wifi)
{
    muse_voice_diag_t d = muse_voice_diag_unpack(voice);
    if (d.settle) d.settle = 1;
    muse_voice_log_key_t key = { .voice = muse_voice_diag_pack(&d), .wifi = wifi };
    return key;
}

static inline bool muse_voice_log_key_equal(muse_voice_log_key_t a,
                                             muse_voice_log_key_t b)
{
    return a.voice == b.voice && a.wifi == b.wifi;
}

static inline bool muse_voice_log_admit(muse_voice_log_rate_t *rate, uint32_t now_ms)
{
    if ((uint32_t)(now_ms - rate->window_ms) >= 1000u) {
        rate->window_ms = now_ms;
        rate->admitted = 0;
    }
    if (rate->admitted >= MUSE_VOICE_LOG_MAX_TRANSITIONS_PER_S) {
        rate->suppressed++;
        return false;
    }
    rate->admitted++;
    return true;
}

static inline unsigned muse_voice_log_take_suppressed(muse_voice_log_rate_t *rate)
{
    unsigned n = rate->suppressed;
    rate->suppressed = 0;
    return n;
}

static inline bool muse_voice_log_should_rotate(size_t current_bytes, size_t append_bytes)
{
    return current_bytes > MUSE_VOICE_LOG_FILE_MAX_BYTES ||
           append_bytes > MUSE_VOICE_LOG_FILE_MAX_BYTES - current_bytes;
}

/* The reserve is a floor after the pending append, not merely before it. */
static inline bool muse_voice_log_has_space(uint64_t free_bytes, size_t append_bytes)
{
    return free_bytes >= MUSE_VOICE_LOG_MIN_FREE_BYTES &&
           (uint64_t)append_bytes <= free_bytes - MUSE_VOICE_LOG_MIN_FREE_BYTES;
}

/* Journal writes are deferred while raw Capture owns the card. If a mode
 * transition races an already-started write, the maintenance scope below
 * keeps the recorder watchdog from turning optional evidence into a reboot. */
static inline bool muse_voice_log_should_flush(size_t used, bool exporting,
                                                bool recording, uint32_t elapsed_ms)
{
    return used != 0 && !exporting && !recording &&
           elapsed_ms >= MUSE_VOICE_LOG_FLUSH_MS;
}

static inline bool muse_voice_log_watchdog_paused(int board_maintenance,
                                                   unsigned journal_guard_owners)
{
    return board_maintenance > 0 || journal_guard_owners > 0;
}

/* Return the safe append offset after a crash-shortened tail. `base` is the
 * file offset of tail[0]. A complete file already ending in LF is unchanged;
 * no LF in the bounded tail is treated as an invalid file and repaired to 0. */
static inline size_t muse_voice_log_recover_size(const char *tail, size_t len, size_t base)
{
    for (size_t i = len; i > 0; i--) {
        if (tail[i - 1] == '\n') return base + i;
    }
    return 0;
}

static inline uint32_t muse_voice_log_crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t crc = UINT32_MAX;
    while (len--) {
        crc ^= *p++;
        for (unsigned i = 0; i < 8; i++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
        }
    }
    return ~crc;
}

static inline const char *muse_voice_log_reason_name(muse_voice_log_reason_t reason)
{
    static const char *const names[] = {
        "boot", "voice", "wifi", "heartbeat", "coalesced", "storage_recovered",
    };
    return (unsigned)reason < sizeof(names) / sizeof(names[0]) ? names[reason] : "invalid";
}
