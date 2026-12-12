#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "muse_tts_progress.h"

static const char *CID_A = "11111111-1111-4111-8111-111111111111";
static const char *CID_B = "22222222-2222-4222-8222-222222222222";
static const char *CTX = "mobile";

static void bounded_topic_suffix_is_fail_closed(void)
{
    struct {
        unsigned char before;
        char out[13];
        unsigned char after;
    } exact = {0xa5, "unchanged", 0x5a};

    assert(muse_tts_progress_topic_suffix(exact.out, sizeof(exact.out),
                                          "abc", sizeof("abc"),
                                          "_progress", sizeof("_progress")));
    assert(strcmp(exact.out, "abc_progress") == 0);
    assert(exact.before == 0xa5 && exact.after == 0x5a);

    memcpy(exact.out, "unchanged", sizeof("unchanged"));
    assert(!muse_tts_progress_topic_suffix(exact.out, sizeof(exact.out) - 1,
                                           "abc", sizeof("abc"),
                                           "_progress", sizeof("_progress")));
    assert(exact.out[0] == '\0');
    assert(exact.before == 0xa5 && exact.after == 0x5a);

    char unterminated[4] = {'a', 'b', 'c', 'd'};
    char out[16] = "sentinel";
    assert(!muse_tts_progress_topic_suffix(out, sizeof(out),
                                           unterminated, sizeof(unterminated),
                                           "_eos", sizeof("_eos")));
    assert(out[0] == '\0');
    memcpy(out, "sentinel", sizeof("sentinel"));
    assert(!muse_tts_progress_topic_suffix(out, sizeof(out),
                                           NULL, 1, "_eos", sizeof("_eos")));
    assert(out[0] == '\0');
    memcpy(out, "sentinel", sizeof("sentinel"));
    assert(!muse_tts_progress_topic_suffix(out, sizeof(out),
                                           "abc", sizeof("abc"), NULL, 1));
    assert(out[0] == '\0');
    memcpy(out, "sentinel", sizeof("sentinel"));
    assert(!muse_tts_progress_topic_suffix(NULL, sizeof(out),
                                           "abc", sizeof("abc"),
                                           "_eos", sizeof("_eos")));
    assert(!muse_tts_progress_topic_suffix(out, 0,
                                           "abc", sizeof("abc"),
                                           "_eos", sizeof("_eos")));
    assert(!muse_tts_progress_topic_suffix(out, 1,
                                           "abc", sizeof("abc"),
                                           "_eos", sizeof("_eos")));
    assert(out[0] == '\0');

    char base_overlap[16] = "abc";
    assert(!muse_tts_progress_topic_suffix(base_overlap, sizeof(base_overlap),
                                           base_overlap, sizeof(base_overlap),
                                           "_eos", sizeof("_eos")));
    assert(strcmp(base_overlap, "abc") == 0);
    char suffix_overlap[16] = "_eos";
    assert(!muse_tts_progress_topic_suffix(suffix_overlap, sizeof(suffix_overlap),
                                           "abc", sizeof("abc"),
                                           suffix_overlap, sizeof(suffix_overlap)));
    assert(strcmp(suffix_overlap, "_eos") == 0);

    struct {
        unsigned char before;
        char out[96];
        unsigned char after;
    } topic = {0x3c, "stale", 0xc3};
    char eos_max[92];
    memset(eos_max, 'e', sizeof(eos_max) - 1);
    eos_max[sizeof(eos_max) - 1] = '\0';
    assert(muse_tts_progress_topic_suffix(topic.out, sizeof(topic.out),
                                          eos_max, sizeof(eos_max),
                                          "_eos", sizeof("_eos")));
    assert(strlen(topic.out) == 95);
    assert(topic.before == 0x3c && topic.after == 0xc3);

    char eos_too_long[93];
    memset(eos_too_long, 'e', sizeof(eos_too_long) - 1);
    eos_too_long[sizeof(eos_too_long) - 1] = '\0';
    memcpy(topic.out, "stale", sizeof("stale"));
    assert(!muse_tts_progress_topic_suffix(topic.out, sizeof(topic.out),
                                           eos_too_long, sizeof(eos_too_long),
                                           "_eos", sizeof("_eos")));
    assert(topic.out[0] == '\0');
    assert(topic.before == 0x3c && topic.after == 0xc3);

    char progress_max[87];
    memset(progress_max, 'p', sizeof(progress_max) - 1);
    progress_max[sizeof(progress_max) - 1] = '\0';
    assert(muse_tts_progress_topic_suffix(topic.out, sizeof(topic.out),
                                          progress_max, sizeof(progress_max),
                                          "_progress", sizeof("_progress")));
    assert(strlen(topic.out) == 95);
    assert(topic.before == 0x3c && topic.after == 0xc3);

    char progress_too_long[88];
    memset(progress_too_long, 'p', sizeof(progress_too_long) - 1);
    progress_too_long[sizeof(progress_too_long) - 1] = '\0';
    memcpy(topic.out, "stale", sizeof("stale"));
    assert(!muse_tts_progress_topic_suffix(topic.out, sizeof(topic.out),
                                           progress_too_long, sizeof(progress_too_long),
                                           "_progress", sizeof("_progress")));
    assert(topic.out[0] == '\0');
    assert(topic.before == 0x3c && topic.after == 0xc3);
}

static void successful_frames_and_exact_eos_make_the_receipt(void)
{
    muse_tts_progress_t state;
    muse_tts_progress_receipt_t receipt;
    char json[256];

    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    muse_tts_progress_note_rendered(&state, 320);
    /* A failed speaker write never calls note_rendered. */
    muse_tts_progress_note_rendered(&state, 160);
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 16000));
    assert(muse_tts_progress_mark_killed(&state, CID_A, CTX));
    assert(muse_tts_progress_take_after_silence(&state, &receipt));
    assert(receipt.rendered_frames == 480);
    assert(receipt.total_frames == 16000);
    assert(muse_tts_progress_format_json(&receipt, 16000, json, sizeof(json)) > 0);
    assert(strcmp(json,
        "{\"correlation_id\":\"11111111-1111-4111-8111-111111111111\","
        "\"capture_context_id\":\"mobile\",\"duration_ms_rendered\":30,"
        "\"total_duration_ms\":1000}") == 0);
}

static void final_raw_chunk_establishes_exact_total(void)
{
    uint64_t total = 0;
    assert(muse_tts_progress_final_total(16000, 320, 320, &total));
    assert(total == 16320);
    assert(!muse_tts_progress_final_total(16000, 319, 320, &total));
    assert(!muse_tts_progress_final_total(UINT64_MAX - 10, 20, 20, &total));
}

static void local_flush_preserves_state_until_matching_kill(void)
{
    muse_tts_progress_t state;
    muse_tts_progress_receipt_t receipt;

    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    muse_tts_progress_note_rendered(&state, 640);
    assert(!muse_tts_progress_take_after_silence(&state, &receipt));
    assert(state.active);
    assert(state.rendered_frames == 640);
    assert(!muse_tts_progress_mark_killed(&state, CID_B, CTX));
    assert(!muse_tts_progress_mark_killed(&state, CID_A, "other"));
    assert(state.active && state.rendered_frames == 640);
    assert(muse_tts_progress_mark_killed(&state, CID_A, CTX));
    assert(muse_tts_progress_take_after_silence(&state, &receipt));
    assert(receipt.rendered_frames == 640);
    assert(receipt.total_frames == 0); /* killed before a matching EOS */
    assert(!muse_tts_progress_take_after_silence(&state, &receipt));
    assert(!muse_tts_progress_mark_killed(&state, CID_A, CTX));
}

static void malformed_stale_and_overlapping_sessions_fail_closed(void)
{
    muse_tts_progress_t state;
    muse_tts_progress_receipt_t receipt;

    muse_tts_progress_init(&state);
    assert(!muse_tts_progress_accept_chunk(&state, "", CTX));
    assert(!muse_tts_progress_accept_chunk(&state, "not a uuid", CTX));
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    assert(!muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    assert(!muse_tts_progress_note_eos(&state, CID_B, CTX, true, 32000));
    assert(!muse_tts_progress_note_eos(&state, CID_A, CTX, false, 32000));
    assert(!muse_tts_progress_mark_completed(&state, CID_B, CTX));
    assert(!muse_tts_progress_close_natural_after_silence(&state));
    assert(state.active && strcmp(state.correlation_id, CID_A) == 0);
    assert(!muse_tts_progress_take_after_silence(&state, &receipt));
}

static void natural_completion_is_the_new_correlation_boundary(void)
{
    muse_tts_progress_t state;

    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(muse_tts_progress_mark_completed(&state, CID_A, CTX));
    assert(!muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    assert(muse_tts_progress_close_natural_after_silence(&state));
    assert(!state.active);
    assert(muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    assert(state.rendered_frames == 0);
    assert(state.total_frames == 0);
    assert(strcmp(state.correlation_id, CID_B) == 0);
    assert(!muse_tts_progress_mark_completed(&state, CID_A, CTX));
}

/* T-7375 bench 2026-12-03: Echo sends no tts.completed to the device for a
 * Mote context. A reply that played to the end must still free the session,
 * or every later reply is dropped as stale (device bug seen live). */
static void fully_played_reply_closes_without_tts_completed(void)
{
    muse_tts_progress_t state;

    /* Idle-tick path: EOS total known, every frame rendered, no kill. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 4000));
    muse_tts_progress_note_rendered(&state, 3840);
    assert(!muse_tts_progress_close_natural_local(&state));   /* not all played */
    assert(!muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    muse_tts_progress_note_rendered(&state, 320);              /* padded last chunk */
    assert(!muse_tts_progress_close_natural_after_silence(&state)); /* no tts.completed */
    assert(muse_tts_progress_close_natural_local(&state));
    assert(!state.active);
    assert(muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    assert(strcmp(state.correlation_id, CID_B) == 0 && state.rendered_frames == 0);

    /* Accept path: the next reply arrives before the idle tick. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 1600));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    assert(strcmp(state.correlation_id, CID_B) == 0 && state.total_frames == 0);
    assert(muse_tts_progress_accept_chunk(&state, CID_B, CTX));   /* B's later chunks */

    /* No total yet (EOS not received): the session stays (an underrun is not an end). */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    muse_tts_progress_note_rendered(&state, 8000);
    assert(!muse_tts_progress_close_natural_local(&state));
    assert(!muse_tts_progress_accept_chunk(&state, CID_B, CTX));

    /* A killed reply is never closed locally: its ack still goes out. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 1600));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(muse_tts_progress_mark_killed(&state, CID_A, CTX));
    assert(!muse_tts_progress_close_natural_local(&state));
    assert(!muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    muse_tts_progress_receipt_t receipt;
    assert(muse_tts_progress_take_after_silence(&state, &receipt));
    assert(receipt.rendered_frames == 1600 && receipt.total_frames == 1600);
}

static void terminal_failure_and_lost_kill_cannot_poison_the_next_reply(void)
{
    muse_tts_progress_t state;
    muse_tts_progress_receipt_t receipt;

    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    muse_tts_progress_note_rendered(&state, 320);
    muse_tts_progress_abandon(&state); /* speaker write failure: no receipt */
    assert(!muse_tts_progress_take_after_silence(&state, &receipt));
    assert(muse_tts_progress_accept_chunk(&state, CID_B, CTX));

    muse_tts_progress_abandon(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    muse_tts_progress_note_rendered(&state, 640);
    assert(!muse_tts_progress_take_after_silence(&state, &receipt)); /* local flush */
    assert(muse_tts_progress_replace_after_gap(&state, CID_B, CTX));
    assert(state.active && state.rendered_frames == 0);
    assert(strcmp(state.correlation_id, CID_B) == 0);
    assert(!muse_tts_progress_take_after_silence(&state, &receipt));
}

static void rejected_first_queue_attempt_cannot_pin_a_session(void)
{
    muse_tts_progress_t state;
    muse_tts_progress_init(&state);
    /* receive_tts commits only after decode; a full playback queue uses this
     * explicit rollback before returning. */
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    muse_tts_progress_abandon(&state);
    assert(!state.active);
    assert(muse_tts_progress_accept_chunk(&state, CID_B, CTX));
}

static void production_call_sites_and_prepare_copy_exist(void)
{
    FILE *f = fopen("firmware/muse-185b/muse_sseed_voice.c", "rb");
    assert(f);
    char source[256 * 1024];
    size_t n = fread(source, 1, sizeof(source) - 1, f);
    fclose(f);
    source[n] = 0;
    for (const char *needle[] = {
            "muse_tts_progress_topic_suffix(s_topic_tts_eos",
            "muse_tts_progress_topic_suffix(s_topic_progress",
            "if (!mq_load_config()) return ESP_ERR_INVALID_SIZE;",
            "muse_tts_progress_accept_chunk",
            "muse_tts_progress_accept_chunk_at(&s_tts_progress, cid, ctx,",
            "muse_tts_progress_abandon",
            "muse_tts_progress_note_rendered",
             "muse_tts_progress_final_total",
             "muse_tts_progress_note_eos",
             "muse_tts_progress_mark_killed",
             "muse_tts_progress_mark_completed",
             "muse_tts_progress_take_after_silence",
             "muse_tts_progress_close_natural_remember(&s_tts_progress, &s_tts_closed)",
             "muse_tts_progress_late_kill_receipt(&s_tts_closed, cid, ctx, &late)",
             "muse_tts_progress_end_on_reconnect(&s_tts_progress)",
             "muse_tts_progress_format_json",
         }, **p = needle; p != needle + sizeof(needle) / sizeof(needle[0]); ++p) {
        assert(strstr(source, *p));
    }
    {   /* T-7579: the late-kill lookup sits inside the s_play_mux region it uses. */
        const char *late = strstr(source, "muse_tts_progress_late_kill_receipt(&s_tts_closed");
        assert(late);
        const char *p = late, *take = NULL;
        while (p > source && !take) {
            p--;
            if (!strncmp(p, "xSemaphoreTake(s_play_mux", 25)) take = p;
            else if (!strncmp(p, "xSemaphoreGive(s_play_mux", 25)) break;
        }
        assert(take);
        const char *give = strstr(late, "xSemaphoreGive(s_play_mux");
        const char *next_take = strstr(late, "xSemaphoreTake(s_play_mux");
        assert(give && (!next_take || give < next_take));
    }
    assert(!strstr(source,
                   "snprintf(s_topic_tts_eos, sizeof(s_topic_tts_eos), \"%s_eos\""));
    assert(!strstr(source,
                   "snprintf(s_topic_progress, sizeof(s_topic_progress), \"%s_progress\""));
    const char *load = strstr(source, "if (!mq_load_config()) return ESP_ERR_INVALID_SIZE;");
    const char *client = strstr(source, "esp_mqtt_client_init(&cfg)");
    const char *task = strstr(source, "xTaskCreatePinnedToCoreWithCaps(playback_task");
    assert(load && client && task && load < client && load < task);
    const char *load_call = strstr(load, "mq_load_config()");
    assert(load_call && !strstr(load_call + sizeof("mq_load_config()") - 1,
                                "mq_load_config()"));

    const char *loader = strstr(source, "static bool mq_load_config(void)");
    assert(loader);
    const char *loader_end = strstr(loader, "static bool mq_user_ok(const char *u)");
    const char *nvs_open_call = strstr(loader, "nvs_open(MQ_NS, NVS_READONLY");
    const char *first_ca_free = strstr(loader, "free(s_mq_ca);");
    const char *first_ca_null = strstr(loader, "s_mq_ca = NULL;");
    assert(loader_end && nvs_open_call && first_ca_free && first_ca_null);
    assert(first_ca_free < nvs_open_call && first_ca_null < nvs_open_call);
    size_t ca_frees = 0;
    size_t ca_nulls = 0;
    for (const char *p = loader;
         (p = strstr(p, "free(s_mq_ca);")) && p < loader_end;
         p += sizeof("free(s_mq_ca);") - 1) ca_frees++;
    for (const char *p = loader;
         (p = strstr(p, "s_mq_ca = NULL;")) && p < loader_end;
         p += sizeof("s_mq_ca = NULL;") - 1) ca_nulls++;
    assert(ca_frees >= 3 && ca_frees == ca_nulls);

    f = fopen("firmware/muse-185b/prepare.py", "rb");
    assert(f);
    char prepare[128 * 1024];
    n = fread(prepare, 1, sizeof(prepare) - 1, f);
    fclose(f);
    prepare[n] = 0;
    assert(strstr(prepare, "muse_tts_progress.h"));
}

/* T-7583 bench 2026-12-03: the link dropped while a reply was streaming (no
 * EOS yet). Without a reset on reconnect, every later reply was rejected. */
static void reconnect_frees_a_reply_cut_mid_stream(void)
{
    muse_tts_progress_t state;

    /* Cut mid-stream: no total, so nothing else would ever close it. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    muse_tts_progress_note_rendered(&state, 4800);
    assert(!muse_tts_progress_close_natural_local(&state));
    assert(!muse_tts_progress_accept_chunk(&state, CID_B, CTX));   /* the bug */
    assert(muse_tts_progress_end_on_reconnect(&state));
    assert(!state.active);
    muse_tts_progress_note_rendered(&state, 320);   /* old audio draining */
    assert(state.rendered_frames == 0);
    assert(muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    assert(strcmp(state.correlation_id, CID_B) == 0);

    /* A killed reply whose ack never went out is freed too. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk(&state, CID_A, CTX));
    assert(muse_tts_progress_mark_killed(&state, CID_A, CTX));
    assert(!muse_tts_progress_accept_chunk(&state, CID_B, CTX));
    assert(muse_tts_progress_end_on_reconnect(&state));
    assert(muse_tts_progress_accept_chunk(&state, CID_B, CTX));

    /* Nothing open: a no-op that reports nothing dropped. */
    muse_tts_progress_init(&state);
    assert(!muse_tts_progress_end_on_reconnect(&state));
    assert(!state.active);
}

/* T-7585 (PR #40 review): after a reconnect Echo keeps streaming the same
 * reply, so the session reopens mid-reply. Its EOS total is a position in the
 * whole reply; without the base the end is never reached and it sticks. */
static void session_reopened_mid_reply_still_closes(void)
{
    muse_tts_progress_t state;

    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 48000, false));
    assert(state.base_frames == 48000);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 51200, false));
    assert(state.base_frames == 48000);   /* later chunks keep the base */
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 52800));
    muse_tts_progress_note_rendered(&state, 4480);
    assert(!muse_tts_progress_close_natural_local(&state));
    muse_tts_progress_note_rendered(&state, 320);   /* 4800 = 52800 - 48000 */
    assert(muse_tts_progress_close_natural_local(&state));
    assert(muse_tts_progress_accept_chunk_at(&state, CID_B, CTX, 0, false));
    assert(state.base_frames == 0);

    /* Accept path: a new reply replaces the played-out reopened session. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 16000, false));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 17600));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_B, CTX, 0, false));
    assert(strcmp(state.correlation_id, CID_B) == 0 && state.base_frames == 0);

    /* Talk-over replacement opens at its own start. */
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 3200, true));
    assert(state.base_frames == 3200 && strcmp(state.correlation_id, CID_A) == 0);

    /* A session from the start is unchanged: base 0. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 0, false));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 1600));
    muse_tts_progress_note_rendered(&state, 1280);
    assert(!muse_tts_progress_close_natural_local(&state));

    /* A killed reopened session is still never closed locally. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 48000, false));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 49600));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(muse_tts_progress_mark_killed(&state, CID_A, CTX));
    assert(!muse_tts_progress_close_natural_local(&state));
}

/* T-7586: a killed reply whose session reopened mid-reply (T-7585) reports its
 * position in the WHOLE reply, base + rendered, so Echo keeps the true
 * interruption point. A session from sample 0 is unchanged. */
static void kill_receipt_reports_position_in_whole_reply(void)
{
    muse_tts_progress_t state;
    muse_tts_progress_receipt_t receipt;

    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 48000, false));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 64000));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(muse_tts_progress_mark_killed(&state, CID_A, CTX));
    assert(muse_tts_progress_take_after_silence(&state, &receipt));
    assert(receipt.rendered_frames == 49600);
    assert(receipt.total_frames == 64000);

    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 0, false));
    muse_tts_progress_note_rendered(&state, 3200);
    assert(muse_tts_progress_mark_killed(&state, CID_A, CTX));
    assert(muse_tts_progress_take_after_silence(&state, &receipt));
    assert(receipt.rendered_frames == 3200);

    /* Saturates rather than wrapping. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, UINT64_MAX - 10, false));
    muse_tts_progress_note_rendered(&state, 320);
    assert(muse_tts_progress_mark_killed(&state, CID_A, CTX));
    assert(muse_tts_progress_take_after_silence(&state, &receipt));
    assert(receipt.rendered_frames == UINT64_MAX);
}

/* T-7579 (2): a tts.killed that arrives after the device closed the reply
 * locally (it played to the end first) is answered with rendered = total, so
 * Echo keeps the interruption position instead of 'kill ack never arrived'
 * (seen 2026-12-03, 13de3cc8). */
static void late_kill_after_natural_close_is_acked(void)
{
    muse_tts_progress_t state;
    muse_tts_progress_closed_t closed = {0};
    muse_tts_progress_receipt_t receipt;

    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 0, false));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 1600));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(muse_tts_progress_close_natural_remember(&state, &closed));
    assert(!state.active && closed.valid);
    assert(!muse_tts_progress_mark_killed(&state, CID_A, CTX));     /* the old path: stale */
    assert(!muse_tts_progress_late_kill_receipt(&closed, CID_B, CTX, &receipt)); /* other cid */
    assert(muse_tts_progress_late_kill_receipt(&closed, CID_A, CTX, &receipt));
    assert(strcmp(receipt.correlation_id, CID_A) == 0);
    assert(receipt.rendered_frames == 1600 && receipt.total_frames == 1600);
    assert(!muse_tts_progress_late_kill_receipt(&closed, CID_A, CTX, &receipt)); /* once */

    /* A reopened session (T-7585): total is a whole-reply position already. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 48000, false));
    assert(muse_tts_progress_note_eos(&state, CID_A, CTX, true, 49600));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(muse_tts_progress_close_natural_remember(&state, &closed));
    assert(muse_tts_progress_late_kill_receipt(&closed, CID_A, CTX, &receipt));
    assert(receipt.rendered_frames == 49600);

    /* Not closable (no total yet / killed): nothing remembered, nothing closed. */
    closed.valid = false;
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_A, CTX, 0, false));
    muse_tts_progress_note_rendered(&state, 1600);
    assert(!muse_tts_progress_close_natural_remember(&state, &closed));
    assert(state.active && !closed.valid);

    /* The tts.completed path closes; it is remembered only with a known total. */
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_B, CTX, 0, false));
    assert(muse_tts_progress_mark_completed(&state, CID_B, CTX));   /* before any EOS */
    assert(muse_tts_progress_close_natural_remember(&state, &closed));
    assert(!state.active && !closed.valid);                          /* no 0/0 ack later */
    assert(!muse_tts_progress_late_kill_receipt(&closed, CID_B, CTX, &receipt));
    muse_tts_progress_init(&state);
    assert(muse_tts_progress_accept_chunk_at(&state, CID_B, CTX, 0, false));
    assert(muse_tts_progress_note_eos(&state, CID_B, CTX, true, 3200));
    assert(muse_tts_progress_mark_completed(&state, CID_B, CTX));
    assert(muse_tts_progress_close_natural_remember(&state, &closed));
    assert(closed.valid && strcmp(closed.correlation_id, CID_B) == 0);

    /* The capture context must match too. */
    assert(!muse_tts_progress_late_kill_receipt(&closed, CID_B, "other-ctx", &receipt));
    assert(closed.valid);
    assert(muse_tts_progress_late_kill_receipt(&closed, CID_B, CTX, &receipt));
    assert(receipt.rendered_frames == 3200);
}

int main(void)
{
    kill_receipt_reports_position_in_whole_reply();
    late_kill_after_natural_close_is_acked();
    session_reopened_mid_reply_still_closes();
    reconnect_frees_a_reply_cut_mid_stream();
    fully_played_reply_closes_without_tts_completed();
    bounded_topic_suffix_is_fail_closed();
    successful_frames_and_exact_eos_make_the_receipt();
    final_raw_chunk_establishes_exact_total();
    local_flush_preserves_state_until_matching_kill();
    malformed_stale_and_overlapping_sessions_fail_closed();
    natural_completion_is_the_new_correlation_boundary();
    terminal_failure_and_lost_kill_cannot_poison_the_next_reply();
    rejected_first_queue_attempt_cannot_pin_a_session();
    production_call_sites_and_prepare_copy_exist();
    puts("tts progress: ok");
    return 0;
}
