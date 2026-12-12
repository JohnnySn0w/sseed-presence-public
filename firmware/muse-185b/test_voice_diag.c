/* Host unit test for muse_voice_diag.h (T-7019). cc -std=c11 -Wall -Wextra -Werror */
#include <stdio.h>
#include <string.h>

#include "muse_voice_diag.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void snapshot_round_trips(void)
{
    muse_voice_diag_t in = {
        .mode = 2,
        .resolved_live = true,
        .mqtt_connected = true,
        .wifi_on = true,
        .wifi_state = MUSE_VOICE_DIAG_WIFI_CONNECTED,
        .upload_want = true,
        .upload_hold = true,
        .replying = true,
        .raw = true,
        .vad = true,
        .warming = true,
        .tainted = true,
        .speech = true,
        .settle = 75,
        .action = MUSE_VOICE_DIAG_FORCED,
        .valid = true,
    };
    muse_voice_diag_t out = muse_voice_diag_unpack(muse_voice_diag_pack(&in));
    CHECK(out.mode == in.mode);
    CHECK(out.resolved_live == in.resolved_live);
    CHECK(out.mqtt_connected == in.mqtt_connected);
    CHECK(out.wifi_on == in.wifi_on);
    CHECK(out.wifi_state == in.wifi_state);
    CHECK(out.upload_want == in.upload_want);
    CHECK(out.upload_hold == in.upload_hold);
    CHECK(out.replying == in.replying);
    CHECK(out.raw == in.raw);
    CHECK(out.vad == in.vad);
    CHECK(out.warming == in.warming);
    CHECK(out.tainted == in.tainted);
    CHECK(out.speech == in.speech);
    CHECK(out.settle == in.settle);
    CHECK(out.action == in.action);
    CHECK(out.valid == in.valid);
}

static void contradictory_wifi_states_remain_visible(void)
{
    /* Connected with the switch off and no upload request is the stale state
     * the wet-test evidence requires the trace to expose, not normalize. */
    muse_voice_diag_t stale = {
        .mqtt_connected = true,
        .wifi_on = false,
        .wifi_state = MUSE_VOICE_DIAG_WIFI_CONNECTED,
        .upload_want = false,
        .upload_hold = false,
        .valid = true,
    };
    muse_voice_diag_t out = muse_voice_diag_unpack(muse_voice_diag_pack(&stale));
    CHECK(out.mqtt_connected && out.wifi_state == MUSE_VOICE_DIAG_WIFI_CONNECTED);
    CHECK(!out.wifi_on && !out.upload_want && !out.upload_hold);

    stale.upload_want = true;
    stale.upload_hold = true;
    out = muse_voice_diag_unpack(muse_voice_diag_pack(&stale));
    CHECK(out.mqtt_connected && !out.wifi_on && out.upload_want && out.upload_hold);

    stale.wifi_on = true;
    stale.upload_hold = false;
    out = muse_voice_diag_unpack(muse_voice_diag_pack(&stale));
    CHECK(out.mqtt_connected && out.wifi_on && out.upload_want && !out.upload_hold);
}

static void fields_do_not_overlap(void)
{
    muse_voice_diag_t zero = {0};
    uint32_t base = muse_voice_diag_pack(&zero);
    CHECK(base == 0);
    zero.settle = 127;
    CHECK(muse_voice_diag_unpack(muse_voice_diag_pack(&zero)).settle == 127);
    zero.settle = 255; /* packing is deliberately bounded to seven bits */
    CHECK(muse_voice_diag_unpack(muse_voice_diag_pack(&zero)).settle == 127);
    zero.mode = 3;
    zero.action = (muse_voice_diag_action_t)7;
    CHECK(muse_voice_diag_unpack(muse_voice_diag_pack(&zero)).mode == 3);
    CHECK(muse_voice_diag_unpack(muse_voice_diag_pack(&zero)).action == 7);
}

static void labels_and_bounds_are_stable(void)
{
    CHECK(!strcmp(muse_voice_diag_mode_name(0), "auto"));
    CHECK(!strcmp(muse_voice_diag_mode_name(1), "live"));
    CHECK(!strcmp(muse_voice_diag_mode_name(2), "capture"));
    CHECK(!strcmp(muse_voice_diag_mode_name(3), "invalid"));
    CHECK(!strcmp(muse_voice_diag_action_name(MUSE_VOICE_DIAG_BLOCKED), "blocked"));
    CHECK(!strcmp(muse_voice_diag_action_name(MUSE_VOICE_DIAG_HOLD), "hold"));
    CHECK(!strcmp(muse_voice_diag_action_name(MUSE_VOICE_DIAG_OPEN), "open"));
    CHECK(!strcmp(muse_voice_diag_action_name(MUSE_VOICE_DIAG_SEND), "send"));
    CHECK(!strcmp(muse_voice_diag_action_name(MUSE_VOICE_DIAG_PTT), "ptt"));
    CHECK(!strcmp(muse_voice_diag_action_name(MUSE_VOICE_DIAG_FORCED), "forced"));
    CHECK(!strcmp(muse_voice_diag_action_name((muse_voice_diag_action_t)6), "invalid"));
    CHECK(!strcmp(muse_voice_diag_wifi_name(MUSE_VOICE_DIAG_WIFI_OFF), "off"));
    CHECK(!strcmp(muse_voice_diag_wifi_name(MUSE_VOICE_DIAG_WIFI_NO_NETWORK), "no_network"));
    CHECK(!strcmp(muse_voice_diag_wifi_name(MUSE_VOICE_DIAG_WIFI_CONNECTING), "connecting"));
    CHECK(!strcmp(muse_voice_diag_wifi_name(MUSE_VOICE_DIAG_WIFI_CONNECTED), "connected"));
    CHECK(!strcmp(muse_voice_diag_wifi_name(MUSE_VOICE_DIAG_WIFI_FAILED), "failed"));
    CHECK(!strcmp(muse_voice_diag_wifi_name(MUSE_VOICE_DIAG_WIFI_NOT_NEARBY), "not_nearby"));
    CHECK(!strcmp(muse_voice_diag_wifi_name((muse_voice_diag_wifi_t)6), "invalid"));
    CHECK(!muse_voice_diag_trace_seconds_valid(0));
    CHECK(muse_voice_diag_trace_seconds_valid(1));
    CHECK(muse_voice_diag_trace_seconds_valid(MUSE_VOICE_DIAG_TRACE_MAX_S));
    CHECK(!muse_voice_diag_trace_seconds_valid(MUSE_VOICE_DIAG_TRACE_MAX_S + 1));
}

int main(void)
{
    snapshot_round_trips();
    contradictory_wifi_states_remain_visible();
    fields_do_not_overlap();
    labels_and_bounds_are_stable();
    if (fails) printf("%d failures\n", fails);
    return fails ? 1 : 0;
}
