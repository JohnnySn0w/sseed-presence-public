#pragma once

/*
 * Host-testable helpers for the nightly capture upload (T-6396). The device
 * adapter (muse_upload.c) owns Wi-Fi, HTTP and the SD card; everything that
 * decides names, parses the receiver's replies or rewrites RECORDS.CSV lives
 * here so it runs under test_upload.c on the host.
 *
 * Receiver: sseed-presence tools/mote/mote_receiver.py (protocol in its
 * docstring). A file leaves the SD card only after the night it belongs to
 * is sealed and its sha256 matched on the receiver.
 */
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUSE_UPL_CHUNK_BYTES (1024u * 1024u)   /* per PUT; receiver allows 16 MiB */
#define MUSE_UPL_MAX_FILES 256                 /* per session; the rest wait a night */
#define MUSE_UPL_NIGHT_LEN 15                  /* "YYYY-MM-DD-NNN" + NUL */

typedef enum {
    MUSE_UPL_RESUME_INVALID,
    MUSE_UPL_RESUME_VERIFY_COMPLETE,
    MUSE_UPL_RESUME_TRANSFER,
    MUSE_UPL_RESUME_FINALIZE,
} muse_upl_resume_t;

/* A receiver may have every byte in .part but still report complete=false:
 * the last body landed without its final hash, or the finalizing reply was
 * lost before the rename. That state needs a zero-byte PUT at offset=total
 * carrying the whole-file hash; treating it as "nothing left to send" loops
 * on GET forever. */
static inline muse_upl_resume_t muse_upl_resume_action(uint64_t received,
                                                        uint32_t total,
                                                        bool complete)
{
    if (received > total) return MUSE_UPL_RESUME_INVALID;
    if (complete) return received == total ? MUSE_UPL_RESUME_VERIFY_COMPLETE
                                           : MUSE_UPL_RESUME_INVALID;
    return received == total ? MUSE_UPL_RESUME_FINALIZE : MUSE_UPL_RESUME_TRANSFER;
}

/* S#####.RAW (stereo) or C#####.RAW (older mono), exactly as the recorder names them. */
static inline bool muse_upl_is_capture_name(const char *n)
{
    if (!n || strlen(n) != 10 || (n[0] != 'S' && n[0] != 'C')) return false;
    for (int i = 1; i <= 5; i++) {
        if (!isdigit((unsigned char)n[i])) return false;
    }
    return !strcmp(n + 6, ".RAW");
}

/* YYYY-MM-DD with an optional -N suffix, the receiver's night id. */
static inline bool muse_upl_night_valid(const char *s)
{
    size_t len = s ? strlen(s) : 0;
    if (len < 10 || len >= MUSE_UPL_NIGHT_LEN) return false;
    for (int i = 0; i < 10; i++) {
        bool dash = i == 4 || i == 7;
        if (dash ? s[i] != '-' : !isdigit((unsigned char)s[i])) return false;
    }
    if (len == 10) return true;
    if (s[10] != '-' || len == 11) return false;
    for (size_t i = 11; i < len; i++) {
        if (!isdigit((unsigned char)s[i])) return false;
    }
    return true;
}

/* Find `"key":` in a flat JSON object; returns the first char of the value or NULL. */
static inline const char *muse_upl_json_find(const char *json, const char *key)
{
    if (!json || !key) return NULL;
    size_t klen = strlen(key);
    for (const char *p = json; (p = strchr(p, '"')) != NULL; p++) {
        if (!strncmp(p + 1, key, klen) && p[1 + klen] == '"') {
            const char *v = p + 2 + klen;
            while (*v == ' ') v++;
            if (*v != ':') continue;
            v++;
            while (*v == ' ') v++;
            return v;
        }
    }
    return NULL;
}

static inline bool muse_upl_json_u64(const char *json, const char *key, uint64_t *out)
{
    const char *v = muse_upl_json_find(json, key);
    if (!v || !isdigit((unsigned char)*v)) return false;
    *out = strtoull(v, NULL, 10);
    return true;
}

static inline bool muse_upl_json_bool(const char *json, const char *key, bool *out)
{
    const char *v = muse_upl_json_find(json, key);
    if (!v) return false;
    if (!strncmp(v, "true", 4)) { *out = true; return true; }
    if (!strncmp(v, "false", 5)) { *out = false; return true; }
    return false;
}

/* Copies a JSON string value without escapes (the receiver only sends hex,
 * night ids and short ASCII errors). Returns false if absent, null or too long. */
static inline bool muse_upl_json_str(const char *json, const char *key, char *out, size_t outlen)
{
    const char *v = muse_upl_json_find(json, key);
    if (!v || *v != '"' || !outlen) return false;
    v++;
    size_t n = 0;
    while (v[n] && v[n] != '"' && v[n] != '\\') n++;
    if (v[n] != '"' || n >= outlen) return false;
    memcpy(out, v, n);
    out[n] = '\0';
    return true;
}

static inline void muse_upl_hex(const uint8_t digest[32], char out[65])
{
    static const char hx[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[2 * i] = hx[digest[i] >> 4];
        out[2 * i + 1] = hx[digest[i] & 15];
    }
    out[64] = '\0';
}

static inline bool muse_upl_name_in(const char *name, size_t len, const char (*names)[11], int n)
{
    if (len != 10) return false;
    for (int i = 0; i < n; i++) {
        if (!strncmp(names[i], name, 10)) return true;
    }
    return false;
}

/*
 * Walk RECORDS.CSV ("file,start_utc" rows). keep_listed=true copies only the
 * rows for `names` (what goes up with the night); false copies the header and
 * every other row (what stays on the card). Rows are newline-terminated.
 * Returns the bytes written, or -1 if `out` is too small.
 */
static inline int muse_upl_records_select(const char *csv, const char (*names)[11], int n,
                                          bool keep_listed, char *out, size_t outlen)
{
    size_t w = 0;
    const char *p = csv ? csv : "";
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        size_t row = len;
        if (row && p[row - 1] == '\r') row--;
        const char *comma = memchr(p, ',', row);
        bool header = comma && (size_t)(comma - p) == 4 && !strncmp(p, "file", 4);
        bool listed = comma && muse_upl_name_in(p, (size_t)(comma - p), names, n);
        bool keep = row && (keep_listed ? listed : (header || !listed));
        if (keep) {
            if (w + row + 1 >= outlen) return -1;
            memcpy(out + w, p, row);
            w += row;
            out[w++] = '\n';
        }
        p += len + (eol ? 1 : 0);
    }
    if (outlen) out[w < outlen ? w : outlen - 1] = '\0';
    return (int)w;
}

/*
 * The /complete body: {"files":["S00001.RAW",...],"records":"<rows with \n
 * escaped>"}. Rows are the recorder's own ASCII (names, ISO timestamps), so
 * newline is the only character that needs escaping; anything else outside
 * printable ASCII, a quote or a backslash makes the row unsafe and it is
 * dropped. Returns the length, or -1 if `out` is too small.
 */
static inline int muse_upl_complete_body(const char (*names)[11], int n, const char *rows,
                                         char *out, size_t outlen)
{
    size_t w = 0;
#define MUSE_UPL_PUT(s)                                   \
    do {                                                  \
        size_t _l = strlen(s);                            \
        if (w + _l >= outlen) return -1;                  \
        memcpy(out + w, (s), _l);                         \
        w += _l;                                          \
    } while (0)
    MUSE_UPL_PUT("{\"files\":[");
    for (int i = 0; i < n; i++) {
        if (i) MUSE_UPL_PUT(",");
        MUSE_UPL_PUT("\"");
        MUSE_UPL_PUT(names[i]);
        MUSE_UPL_PUT("\"");
    }
    MUSE_UPL_PUT("],\"records\":\"");
    for (const char *p = rows ? rows : ""; *p;) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        bool safe = true;
        for (size_t i = 0; i < len; i++) {
            unsigned char c = (unsigned char)p[i];
            if (c < 0x20 || c > 0x7e || c == '"' || c == '\\') safe = false;
        }
        if (safe && len) {
            if (w + len + 2 >= outlen) return -1;
            memcpy(out + w, p, len);
            w += len;
            MUSE_UPL_PUT("\\n");
        }
        p += len + (eol ? 1 : 0);
    }
    MUSE_UPL_PUT("\"}");
#undef MUSE_UPL_PUT
    out[w] = '\0';
    return (int)w;
}

static inline int muse_upl_name_cmp(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}
