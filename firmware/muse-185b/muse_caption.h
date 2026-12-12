/*
 * Echo reply captions, timed to playback (T-6908).
 *
 * Echo's TTS tap (T-6907) publishes, per reply correlation_id:
 *  - tts.segment {text, start_sample}: one per synthesized segment, published
 *    just before that segment's first tts_raw chunk; start_sample is the
 *    chunk's cumulative 16 kHz offset within the reply.
 *  - tts.started {text}: the whole reply (after the first segment).
 *  - tts_raw chunks {start_sample, pcm}, the audio itself.
 * The Mote plays every queued chunk through one byte stream, and counts its
 * position in frames on both sides: the MQTT task when it queues a chunk, the
 * playback task as it takes frames out. A caption is pinned to the stream
 * position where its first sample was queued, so it shows when playback
 * reaches that point. Chunks are padded to whole 20 ms frames, so positions
 * come from the queue, not from Echo's offsets. Playback writes silence at
 * the same pace with the speaker off, so captions keep time either way.
 *
 * A segment waits (pending) until the chunk carrying its start_sample is
 * queued. With no segment for a reply, tts.started's whole text is pinned to
 * the reply's first chunk. A new correlation_id drops the previous reply's
 * pending captions; a flush (tts.killed, barge-in) drops everything.
 *
 * Header-only and free of ESP-IDF so it can be unit-tested on the host. The
 * caller owns locking: the MQTT task feeds it and the playback task reads it,
 * both under one mutex. Caption text is heap memory handed over to the
 * scheduler and released with MUSE_CAP_FREE. Only muse_cap_at and
 * muse_cap_flush release pinned entries, so the text muse_cap_at returns
 * stays valid for its caller until that caller's next call.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef MUSE_CAP_FREE
#define MUSE_CAP_FREE(p) free(p)
#endif

#define MUSE_CAP_ENTRIES 128  /* pinned, in stream order: a long reply queues far ahead */
#define MUSE_CAP_PENDING 8    /* segments waiting for their chunk */
#define MUSE_CAP_CID_MAX 64

typedef struct {
    uint64_t pos;   /* stream frame where the caption starts */
    char *text;
} muse_cap_entry_t;

typedef struct {
    uint64_t start_sample;   /* Echo's offset within the reply */
    char *text;
} muse_cap_pending_t;

typedef struct {
    char cid[MUSE_CAP_CID_MAX];
    bool segmented;            /* a tts.segment arrived for cid */
    bool first_known;          /* cid's first chunk has been queued */
    uint64_t first_pos;        /* ...at this stream frame */
    uint64_t reply_end;        /* stream frame after cid's last queued chunk */
    bool last_known;           /* cid's latest queued chunk: */
    uint64_t last_start, last_frames, last_pos;   /* its start_sample, length, stream frame */
    muse_cap_pending_t pend[MUSE_CAP_PENDING];
    size_t npend;
    muse_cap_entry_t ent[MUSE_CAP_ENTRIES];
    size_t head, count;
    unsigned dropped;          /* captions dropped for lack of room */
} muse_cap_t;

static inline void muse_cap_drop_pending(muse_cap_t *c)
{
    for (size_t i = 0; i < c->npend; i++) MUSE_CAP_FREE(c->pend[i].text);
    c->npend = 0;
}

/* Switches to `cid` if it is a new reply. */
static inline void muse_cap_reply(muse_cap_t *c, const char *cid)
{
    if (!strncmp(c->cid, cid, sizeof(c->cid) - 1) && c->cid[0]) return;
    muse_cap_drop_pending(c);
    strncpy(c->cid, cid, sizeof(c->cid) - 1);
    c->cid[sizeof(c->cid) - 1] = 0;
    c->segmented = false;
    c->first_known = c->last_known = false;
    c->first_pos = c->reply_end = 0;
}

static inline void muse_cap_pin(muse_cap_t *c, uint64_t pos, char *text)
{
    if (c->count == MUSE_CAP_ENTRIES) {
        c->dropped++;
        MUSE_CAP_FREE(text);
        return;
    }
    /* Positions only grow: a caption can't start before the one queued ahead. */
    if (c->count) {
        uint64_t last = c->ent[(c->head + c->count - 1) % MUSE_CAP_ENTRIES].pos;
        if (pos < last) pos = last;
    }
    muse_cap_entry_t *e = &c->ent[(c->head + c->count) % MUSE_CAP_ENTRIES];
    e->pos = pos;
    e->text = text;
    c->count++;
}

static inline void muse_cap_pend(muse_cap_t *c, uint64_t start_sample, char *text)
{
    if (c->npend == MUSE_CAP_PENDING) {
        c->dropped++;
        MUSE_CAP_FREE(c->pend[0].text);
        memmove(&c->pend[0], &c->pend[1], (MUSE_CAP_PENDING - 1) * sizeof(c->pend[0]));
        c->npend--;
    }
    c->pend[c->npend].start_sample = start_sample;
    c->pend[c->npend].text = text;
    c->npend++;
}

/* tts.segment: takes ownership of `text`. Normally it precedes its chunk; one
 * that arrives after it (the two topics are separate QoS 0 streams) is pinned
 * into the chunk already queued. */
static inline void muse_cap_segment(muse_cap_t *c, const char *cid, uint64_t start_sample, char *text)
{
    muse_cap_reply(c, cid);
    c->segmented = true;
    if (c->last_known && start_sample < c->last_start + c->last_frames) {
        uint64_t off = start_sample > c->last_start ? start_sample - c->last_start : 0;
        muse_cap_pin(c, c->last_pos + off, text);
        return;
    }
    muse_cap_pend(c, start_sample, text);
}

/* tts.started: the whole reply, used only when the reply has no segments.
 * Takes ownership of `text`. */
static inline void muse_cap_started(muse_cap_t *c, const char *cid, char *text)
{
    muse_cap_reply(c, cid);
    if (c->segmented) {
        MUSE_CAP_FREE(text);
        return;
    }
    c->segmented = true;   /* one whole-reply caption, not one per event */
    if (c->first_known) {
        muse_cap_pin(c, c->first_pos, text);
    } else {
        muse_cap_pend(c, 0, text);
    }
}

/* A tts_raw chunk of `frames` was queued at stream frame `pos`. */
static inline void muse_cap_chunk(muse_cap_t *c, const char *cid, uint64_t start_sample,
                                  uint64_t frames, uint64_t pos)
{
    muse_cap_reply(c, cid);
    if (!c->first_known) {
        c->first_known = true;
        c->first_pos = pos;
    }
    c->reply_end = pos + frames;
    c->last_known = true;
    c->last_start = start_sample;
    c->last_frames = frames;
    c->last_pos = pos;
    size_t keep = 0;
    for (size_t i = 0; i < c->npend; i++) {
        muse_cap_pending_t p = c->pend[i];
        if (p.start_sample < start_sample + frames) {
            /* Its start is in this chunk, or its own chunk never arrived
             * (dropped): it starts here. */
            uint64_t off = p.start_sample > start_sample ? p.start_sample - start_sample : 0;
            muse_cap_pin(c, pos + off, p.text);
        } else {
            c->pend[keep++] = p;
        }
    }
    c->npend = keep;
}

/* Drops every caption, pinned or pending (the queued audio was flushed). */
static inline void muse_cap_flush(muse_cap_t *c)
{
    muse_cap_drop_pending(c);
    for (size_t i = 0; i < c->count; i++) {
        MUSE_CAP_FREE(c->ent[(c->head + i) % MUSE_CAP_ENTRIES].text);
    }
    c->head = c->count = 0;
    c->cid[0] = 0;
    c->segmented = c->first_known = c->last_known = false;
}

/* Drops pinned captions that playback has passed (some of their audio has
 * been taken); captions still ahead and pending ones stay. Strictly before
 * `played`: once the queue drains, the next reply's first caption is pinned
 * exactly at `played`, and it hasn't been heard. */
static inline void muse_cap_drop_heard(muse_cap_t *c, uint64_t played)
{
    while (c->count && c->ent[c->head].pos < played) {
        MUSE_CAP_FREE(c->ent[c->head].text);
        c->head = (c->head + 1) % MUSE_CAP_ENTRIES;
        c->count--;
    }
}

/*
 * The caption being heard at stream frame `played`, or NULL before the first
 * one. Releases captions that playback has passed. *start and *end bound the
 * caption's audio: *end is the next caption's start (exact), or the end of
 * what is queued for the reply so far, which may still grow: then *open_end
 * is set (it may be NULL).
 */
static inline const char *muse_cap_at(muse_cap_t *c, uint64_t played, uint64_t *start, uint64_t *end,
                                      bool *open_end)
{
    while (c->count >= 2 && c->ent[(c->head + 1) % MUSE_CAP_ENTRIES].pos <= played) {
        MUSE_CAP_FREE(c->ent[c->head].text);
        c->head = (c->head + 1) % MUSE_CAP_ENTRIES;
        c->count--;
    }
    if (!c->count || c->ent[c->head].pos > played) return NULL;
    muse_cap_entry_t *e = &c->ent[c->head];
    *start = e->pos;
    bool open = c->count < 2;
    if (!open) {
        *end = c->ent[(c->head + 1) % MUSE_CAP_ENTRIES].pos;
    } else {
        *end = c->reply_end > e->pos ? c->reply_end : e->pos;
    }
    if (open_end) *open_end = open;
    return e->text;
}

/* Frames a caption of `len` bytes takes to say at least: ~15 characters a
 * second. While a segment is still streaming in (open_end), its queued end
 * understates its length; this floor keeps the paging from racing ahead of
 * the voice. A known end (the next caption's start) is exact and used as is. */
#define MUSE_CAP_FRAMES_PER_BYTE 1000u

/* Byte of `len` being said at `played` within [start, end), for paging. */
static inline size_t muse_cap_byte_at(size_t len, uint64_t played, uint64_t start, uint64_t end,
                                      bool open_end)
{
    if (!len) return 0;
    if (open_end && end < start + (uint64_t)len * MUSE_CAP_FRAMES_PER_BYTE) {
        end = start + (uint64_t)len * MUSE_CAP_FRAMES_PER_BYTE;
    }
    if (end <= start || played <= start) return 0;
    if (played >= end) return len - 1;
    size_t at = (size_t)((played - start) * len / (end - start));
    return at < len ? at : len - 1;
}

/* ---- Minimal JSON reading for the tap's flat events ---- */

/* Finds `"key"` used as a key (followed by ':'); returns the value start. */
static inline const char *muse_json_value(const char *json, const char *key)
{
    size_t klen = strlen(key);
    for (const char *p = json; (p = strstr(p, key)); p += klen) {
        if (p == json || p[-1] != '"' || p[klen] != '"') continue;
        const char *v = p + klen + 1;
        while (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n') v++;
        if (*v != ':') continue;
        v++;
        while (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n') v++;
        return v;
    }
    return NULL;
}

static inline int muse_json_hex4(const char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char ch = p[i];
        v <<= 4;
        if (ch >= '0' && ch <= '9') v |= ch - '0';
        else if (ch >= 'a' && ch <= 'f') v |= ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') v |= ch - 'A' + 10;
        else return -1;
    }
    return v;
}

static inline size_t muse_json_put_utf8(char *out, size_t o, size_t cap, uint32_t cp)
{
    char b[4];
    size_t n;
    if (cp < 0x80) { b[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { b[0] = (char)(0xC0 | cp >> 6); b[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else if (cp < 0x10000) {
        b[0] = (char)(0xE0 | cp >> 12); b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
    } else {
        b[0] = (char)(0xF0 | cp >> 18); b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
    }
    if (o + n >= cap) return o;   /* whole characters only */
    memcpy(out + o, b, n);
    return o + n;
}

/*
 * Length of the raw (still escaped) string value of `key`, or -1 when the key
 * is missing or not a string. Unescaped it is never longer, so raw + 1 bytes
 * hold muse_json_string's output.
 */
static inline long muse_json_string_span(const char *json, const char *key)
{
    const char *v = muse_json_value(json, key);
    if (!v || *v != '"') return -1;
    const char *p = v + 1;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) p++;
        p++;
    }
    if (*p != '"') return -1;
    return (long)(p - (v + 1));
}

/* Copies the unescaped string value of `key` into out (NUL-terminated,
 * truncated to whole characters). Returns false when missing. */
static inline bool muse_json_string(const char *json, const char *key, char *out, size_t cap)
{
    const char *v = muse_json_value(json, key);
    if (!v || *v != '"' || !cap) return false;
    size_t o = 0;
    const char *p = v + 1;
    for (; *p && *p != '"'; p++) {
        uint32_t cp = (unsigned char)*p;
        if (*p == '\\') {
            p++;
            switch (*p) {
            case 'n': cp = '\n'; break;
            case 't': cp = ' '; break;
            case 'r': cp = ' '; break;
            case 'b': case 'f': cp = ' '; break;
            case 'u': {
                int hi = muse_json_hex4(p + 1);
                if (hi < 0) return false;
                p += 4;
                cp = (uint32_t)hi;
                if (hi >= 0xD800 && hi < 0xDC00 && p[1] == '\\' && p[2] == 'u') {
                    int lo = muse_json_hex4(p + 3);
                    if (lo >= 0xDC00 && lo < 0xE000) {
                        cp = 0x10000 + (((uint32_t)hi - 0xD800) << 10) + ((uint32_t)lo - 0xDC00);
                        p += 6;
                    }
                }
                if (cp >= 0xD800 && cp < 0xE000) cp = '?';   /* lone surrogate */
                break;
            }
            case 0: out[o] = 0; return false;
            default: cp = (unsigned char)*p; break;   /* \" \\ \/ */
            }
            o = muse_json_put_utf8(out, o, cap, cp);
        } else if (o + 1 < cap) {
            out[o++] = *p;
        }
    }
    out[o] = 0;
    return *p == '"';   /* an unterminated string is not a value */
}

/* Reads a non-negative integer value of `key`. */
static inline bool muse_json_u64(const char *json, const char *key, uint64_t *out)
{
    const char *v = muse_json_value(json, key);
    if (!v || *v < '0' || *v > '9') return false;
    uint64_t n = 0;
    while (*v >= '0' && *v <= '9') n = n * 10 + (uint64_t)(*v++ - '0');
    *out = n;
    return true;
}
