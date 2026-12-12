/* Host unit test for muse_caption.h (T-6908). cc -std=c11 -Wall -Werror */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int frees;
static void counted_free(void *p) { if (p) frees++; free(p); }
#define MUSE_CAP_FREE(p) counted_free(p)
#include "muse_caption.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static char *dup(const char *s) { char *p = malloc(strlen(s) + 1); strcpy(p, s); return p; }

static const char *at(muse_cap_t *c, uint64_t played)
{
    uint64_t s, e;
    return muse_cap_at(c, played, &s, &e, NULL);
}

/* Streaming: segment, its chunks, started, next segment, its chunks. */
static void segments_follow_playback(void)
{
    muse_cap_t c = {0};
    uint64_t q = 1000;   /* stream already holds the boot chime */
    muse_cap_segment(&c, "A", 0, dup("Hello there."));
    CHECK(at(&c, 0) == NULL);   /* pending until its chunk is queued */
    muse_cap_chunk(&c, "A", 0, 3200, q);
    muse_cap_started(&c, "A", dup("Hello there. How are you?"));   /* segmented: ignored */
    muse_cap_chunk(&c, "A", 3200, 3200, q + 3200);
    muse_cap_segment(&c, "A", 6400, dup("How are you?"));
    /* Echo's chunk was 3000 samples; the queue padded the previous one. */
    muse_cap_chunk(&c, "A", 6400, 3000, q + 6400 + 160);

    CHECK(at(&c, q - 1) == NULL);
    CHECK(!strcmp(at(&c, q), "Hello there."));
    uint64_t s, e;
    CHECK(!strcmp(muse_cap_at(&c, q + 6000, &s, &e, NULL), "Hello there."));
    CHECK(s == q && e == q + 6560);   /* until the next caption's queued start */
    bool open = true;
    (void)muse_cap_at(&c, q + 6000, &s, &e, &open);
    CHECK(!open);   /* the next caption's pin is exact */
    CHECK(!strcmp(muse_cap_at(&c, q + 6560, &s, &e, NULL), "How are you?"));
    CHECK(s == q + 6560 && e == q + 6560 + 3000);   /* the reply's queued end */
    (void)muse_cap_at(&c, q + 6560, &s, &e, &open);
    CHECK(open);   /* the reply may still be streaming in */
    CHECK(frees == 2);   /* the passed caption and the ignored whole reply */
    muse_cap_flush(&c);
    CHECK(frees == 3);
    CHECK(at(&c, q + 99999) == NULL);
}

/* No segments (an older Echo): the whole reply on started, either order. */
static void whole_reply_fallback(void)
{
    muse_cap_t c = {0};
    frees = 0;
    /* Batch: raw first, then started. */
    muse_cap_chunk(&c, "B", 0, 16000, 500);
    muse_cap_started(&c, "B", dup("Whole reply."));
    CHECK(at(&c, 499) == NULL);
    CHECK(!strcmp(at(&c, 500), "Whole reply."));
    muse_cap_flush(&c);
    /* started before any audio. */
    muse_cap_started(&c, "C", dup("Early text."));
    CHECK(at(&c, 0) == NULL);
    muse_cap_chunk(&c, "C", 0, 320, 40);
    CHECK(!strcmp(at(&c, 40), "Early text."));
    muse_cap_started(&c, "C", dup("Duplicate."));   /* once per reply */
    muse_cap_flush(&c);
    CHECK(frees == 3);
}

/* A new reply drops the old one's pending captions; a dropped chunk doesn't
 * strand its caption. */
static void reply_switch_and_drops(void)
{
    muse_cap_t c = {0};
    frees = 0;
    muse_cap_segment(&c, "D", 0, dup("muted reply"));
    muse_cap_segment(&c, "E", 0, dup("next reply"));
    CHECK(frees == 1);
    /* E's first chunk (0..3200) was dropped; the next one carries it. */
    muse_cap_chunk(&c, "E", 3200, 3200, 7000);
    CHECK(!strcmp(at(&c, 7000), "next reply"));
    /* A segment whose start lies inside a chunk starts at its offset. */
    muse_cap_segment(&c, "E", 7000, dup("mid"));
    muse_cap_chunk(&c, "E", 6400, 3200, 10200);
    CHECK(at(&c, 10200 + 599) && !strcmp(at(&c, 10200 + 599), "next reply"));
    CHECK(!strcmp(at(&c, 10200 + 600), "mid"));
    muse_cap_flush(&c);
}

static void bounded(void)
{
    muse_cap_t c = {0};
    frees = 0;
    for (int i = 0; i < MUSE_CAP_PENDING + 3; i++) muse_cap_segment(&c, "F", 100000 + i, dup("p"));
    CHECK(c.npend == MUSE_CAP_PENDING && frees == 3);
    muse_cap_flush(&c);
    frees = 0;
    for (int i = 0; i < MUSE_CAP_ENTRIES + 2; i++) {
        muse_cap_segment(&c, "G", (uint64_t)i * 320, dup("e"));
        muse_cap_chunk(&c, "G", (uint64_t)i * 320, 320, (uint64_t)i * 320);
    }
    CHECK(c.count == MUSE_CAP_ENTRIES && frees == 2 && c.dropped == 3 + 2);   /* cumulative */
    muse_cap_flush(&c);
    CHECK(frees == MUSE_CAP_ENTRIES + 2);
}

/* The post-reply hold drops what was heard but keeps the next reply's captions. */
static void drop_heard_keeps_next_reply(void)
{
    muse_cap_t c = {0};
    frees = 0;
    muse_cap_segment(&c, "H", 0, dup("old"));
    muse_cap_chunk(&c, "H", 0, 320, 0);
    muse_cap_segment(&c, "I", 0, dup("new"));
    muse_cap_chunk(&c, "I", 0, 320, 320);
    muse_cap_segment(&c, "I", 99999, dup("pending"));
    CHECK(!strcmp(at(&c, 100), "old"));
    muse_cap_drop_heard(&c, 100);
    CHECK(frees == 1 && c.count == 1 && c.npend == 1);
    CHECK(at(&c, 100) == NULL);
    CHECK(!strcmp(at(&c, 320), "new"));
    /* Drained queue: the next reply's caption sits exactly at the playback
     * position and must survive the previous reply's hold expiring. */
    muse_cap_drop_heard(&c, 320);
    CHECK(c.count == 1 && frees == 1);
    muse_cap_flush(&c);
    CHECK(frees == 3);
}

/* A segment that arrives after its own chunk (separate QoS 0 topics) pins
 * into that chunk instead of waiting forever. */
static void late_segment_pins_into_queued_chunk(void)
{
    muse_cap_t c = {0};
    frees = 0;
    muse_cap_chunk(&c, "J", 0, 3200, 100);
    muse_cap_segment(&c, "J", 0, dup("late first"));
    CHECK(c.npend == 0 && !strcmp(at(&c, 100), "late first"));
    muse_cap_chunk(&c, "J", 3200, 3200, 3300);
    muse_cap_segment(&c, "J", 4000, dup("late mid"));
    CHECK(c.npend == 0 && !strcmp(at(&c, 3300 + 800), "late mid"));
    muse_cap_segment(&c, "J", 9000, dup("future"));   /* beyond what's queued: waits */
    CHECK(c.npend == 1);
    muse_cap_flush(&c);
    CHECK(frees == 3);
}

/* Batch Echo: segment, one blob, then started (ignored), as one sequence. */
static void batch_order(void)
{
    muse_cap_t c = {0};
    muse_cap_segment(&c, "K", 0, dup("Batch reply."));
    muse_cap_chunk(&c, "K", 0, 40000, 0);
    muse_cap_started(&c, "K", dup("Batch reply."));
    CHECK(c.count == 1 && c.npend == 0);
    CHECK(!strcmp(at(&c, 39999), "Batch reply."));
    muse_cap_flush(&c);
}

/* A long reply queued far ahead keeps every caption (the old 24 cap lost the tail). */
static void long_reply_keeps_all(void)
{
    muse_cap_t c = {0};
    frees = 0;
    c.dropped = 0;
    char buf[16];
    for (int i = 0; i < 100; i++) {
        snprintf(buf, sizeof buf, "s%d", i);
        muse_cap_segment(&c, "L", (uint64_t)i * 3200, dup(buf));
        muse_cap_chunk(&c, "L", (uint64_t)i * 3200, 3200, (uint64_t)i * 3200);
    }
    CHECK(c.dropped == 0 && c.count == 100);
    CHECK(!strcmp(at(&c, 99 * 3200 + 5), "s99"));
    muse_cap_flush(&c);
    CHECK(frees == 100);
}

static void paging(void)
{
    /* A short queued end (the segment still streaming in) is floored by the
     * text's speaking time, so paging can't race ahead and jump back. */
    size_t early = muse_cap_byte_at(200, 3200, 0, 3200, true);   /* only 200 ms queued */
    CHECK(early < 200 / 10);
    CHECK(muse_cap_byte_at(200, 3200, 0, 6400, true) == early);   /* more queued: same byte */
    CHECK(muse_cap_byte_at(100, 0, 10, 20, true) == 0);
    CHECK(muse_cap_byte_at(100, 50000, 0, 200000, true) == 25);   /* a longer queued end wins */
    /* A known end (the next caption's pin) is exact even when shorter than the
     * floor: a fast 100-byte line over 80000 frames reaches its last byte. */
    CHECK(muse_cap_byte_at(100, 79999, 0, 80000, false) == 99);
    CHECK(muse_cap_byte_at(100, 40000, 0, 80000, false) == 50);
    CHECK(muse_cap_byte_at(100, 300000, 0, 200000, true) == 99);
    CHECK(muse_cap_byte_at(100, 15, 10, 10, true) == 0);
    CHECK(muse_cap_byte_at(0, 15, 10, 20, true) == 0);
}

static void json(void)
{
    const char *seg =
        "{\"data\":{\"start_sample\":48000,\"text\":\"It's \\\"fine\\\" \\u2014 caf\\u00e9 \\ud83d\\ude00\\\\ok\","
        "\"voice\":\"sarah\"},\"envelope\":{\"correlation_id\":\"4b1f-uuid\","
        "\"event_type\":\"tts.segment\",\"producer\":\"text\"}}";
    char out[128];
    uint64_t n = 0;
    CHECK(muse_json_u64(seg, "start_sample", &n) && n == 48000);
    CHECK(muse_json_string(seg, "event_type", out, sizeof out) && !strcmp(out, "tts.segment"));
    CHECK(muse_json_string(seg, "correlation_id", out, sizeof out) && !strcmp(out, "4b1f-uuid"));
    /* "text" as a value (producer) must not match the key. */
    CHECK(muse_json_string(seg, "text", out, sizeof out));
    CHECK(!strcmp(out, "It's \"fine\" \xe2\x80\x94 caf\xc3\xa9 \xf0\x9f\x98\x80\\ok"));
    long span = muse_json_string_span(seg, "text");
    CHECK(span > 0 && (size_t)span >= strlen(out));
    CHECK(!muse_json_string(seg, "missing", out, sizeof out));
    CHECK(muse_json_string_span(seg, "start_sample") == -1);   /* not a string */
    /* Truncation keeps whole characters. */
    char small[6];
    CHECK(muse_json_string("{\"t\":\"ab\\u00e9\\u00e9\"}", "t", small, sizeof small));
    CHECK(!strcmp(small, "ab\xc3\xa9"));
    CHECK(!muse_json_string("{\"t\":\"bad\\u00zz\"}", "t", out, sizeof out));
    CHECK(!muse_json_string("{\"t\":\"unterminated", "t", out, sizeof out));
}

int main(void)
{
    segments_follow_playback();
    whole_reply_fallback();
    reply_switch_and_drops();
    bounded();
    drop_heard_keeps_next_reply();
    late_segment_pins_into_queued_chunk();
    batch_order();
    long_reply_keeps_all();
    paging();
    json();
    if (fails) { printf("%d failure(s)\n", fails); return 1; }
    printf("test_caption: all passed\n");
    return 0;
}
