/*
 * Read-only voice-path diagnostic snapshot (T-7019).
 *
 * The audio task packs one coherent voice/gate word after every 20 ms chunk;
 * the console task publishes the slower Wi-Fi field subset with the same
 * schema and combines them when reporting. Neither reads muse_voice_gate_t
 * while the audio task mutates it. This header has no ESP-IDF dependencies so
 * the bit contract and labels can be host-tested.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MUSE_VOICE_DIAG_TRACE_MAX_S 30u

typedef enum {
    MUSE_VOICE_DIAG_BLOCKED = 0,
    MUSE_VOICE_DIAG_HOLD,
    MUSE_VOICE_DIAG_OPEN,
    MUSE_VOICE_DIAG_SEND,
    MUSE_VOICE_DIAG_PTT,
    MUSE_VOICE_DIAG_FORCED,
} muse_voice_diag_action_t;

typedef enum {
    MUSE_VOICE_DIAG_WIFI_OFF = 0,
    MUSE_VOICE_DIAG_WIFI_NO_NETWORK,
    MUSE_VOICE_DIAG_WIFI_CONNECTING,
    MUSE_VOICE_DIAG_WIFI_CONNECTED,
    MUSE_VOICE_DIAG_WIFI_FAILED,
    MUSE_VOICE_DIAG_WIFI_NOT_NEARBY,
} muse_voice_diag_wifi_t;

typedef struct {
    unsigned mode;             /* muse_sseed_mode_t: auto/live/capture */
    bool resolved_live;        /* AUTO resolved for the current power source */
    bool mqtt_connected;
    bool wifi_on;
    muse_voice_diag_wifi_t wifi_state;
    bool upload_want;
    bool upload_hold;
    bool replying;
    bool raw;
    bool vad;
    bool warming;
    bool tainted;
    bool speech;
    unsigned settle;
    muse_voice_diag_action_t action;
    bool valid;
} muse_voice_diag_t;

/* mode 2b, eleven booleans, settle 7b, action 3b, valid 1b, Wi-Fi state 3b. */
static inline uint32_t muse_voice_diag_pack(const muse_voice_diag_t *d)
{
    return (d->mode & 3u) |
           ((uint32_t)d->resolved_live << 2) |
           ((uint32_t)d->mqtt_connected << 3) |
           ((uint32_t)d->upload_hold << 4) |
           ((uint32_t)d->replying << 5) |
           ((uint32_t)d->raw << 6) |
           ((uint32_t)d->vad << 7) |
           ((uint32_t)d->warming << 8) |
           ((uint32_t)d->tainted << 9) |
           ((uint32_t)d->speech << 10) |
           ((uint32_t)(d->settle & 0x7fu) << 11) |
           ((uint32_t)(d->action & 7u) << 18) |
           ((uint32_t)d->valid << 21) |
           ((uint32_t)d->wifi_on << 22) |
           ((uint32_t)d->upload_want << 23) |
           ((uint32_t)(d->wifi_state & 7u) << 24);
}

static inline muse_voice_diag_t muse_voice_diag_unpack(uint32_t v)
{
    muse_voice_diag_t d = {
        .mode = v & 3u,
        .resolved_live = (v >> 2) & 1u,
        .mqtt_connected = (v >> 3) & 1u,
        .upload_hold = (v >> 4) & 1u,
        .replying = (v >> 5) & 1u,
        .raw = (v >> 6) & 1u,
        .vad = (v >> 7) & 1u,
        .warming = (v >> 8) & 1u,
        .tainted = (v >> 9) & 1u,
        .speech = (v >> 10) & 1u,
        .settle = (v >> 11) & 0x7fu,
        .action = (muse_voice_diag_action_t)((v >> 18) & 7u),
        .valid = (v >> 21) & 1u,
        .wifi_on = (v >> 22) & 1u,
        .upload_want = (v >> 23) & 1u,
        .wifi_state = (muse_voice_diag_wifi_t)((v >> 24) & 7u),
    };
    return d;
}

static inline const char *muse_voice_diag_mode_name(unsigned mode)
{
    static const char *const names[] = {"auto", "live", "capture"};
    return mode < 3u ? names[mode] : "invalid";
}

static inline const char *muse_voice_diag_action_name(muse_voice_diag_action_t action)
{
    static const char *const names[] = {"blocked", "hold", "open", "send", "ptt", "forced"};
    return (unsigned)action < sizeof(names) / sizeof(names[0]) ? names[action] : "invalid";
}

static inline const char *muse_voice_diag_wifi_name(muse_voice_diag_wifi_t state)
{
    static const char *const names[] = {
        "off", "no_network", "connecting", "connected", "failed", "not_nearby"
    };
    return (unsigned)state < sizeof(names) / sizeof(names[0]) ? names[state] : "invalid";
}

static inline bool muse_voice_diag_trace_seconds_valid(unsigned seconds)
{
    return seconds >= 1u && seconds <= MUSE_VOICE_DIAG_TRACE_MAX_S;
}
