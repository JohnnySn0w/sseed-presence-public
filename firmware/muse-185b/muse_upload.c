/*
 * Nightly capture upload (T-6396). When the Mote is on external power with
 * Wi-Fi, a clock and no recording in progress, it uploads every closed
 * S#####.RAW / C#####.RAW on the card to the LAN receiver
 * (sseed-presence tools/mote/mote_receiver.py, the database container on the hypervisor), resumably:
 * the receiver reports how much of a file it has, the Mote re-hashes that
 * prefix from its own copy and sends the rest in 1 MiB PUTs, the last one
 * carrying the sha256. Once every file is verified the night is sealed
 * (POST /complete with the files' RECORDS.CSV rows) and only then are the
 * files deleted from the card and their rows pruned. An interrupted session
 * keeps its night id in /sdcard/UPLOAD.NIG and resumes into the same night.
 *
 * Config lives in NVS namespace "mote" (upl_url, upl_tok, upl_dev, upl_off)
 * and is set from the console: >upload.url=, >upload.token=, >upload.dev=,
 * >upload=on|off|now, >upload (status). The token is never printed.
 */
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_sntp.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "nvs.h"
#include "psa/crypto.h"

#include "muse_settings.h"
#include "muse_state.h"
#include "muse_upload.h"
#include "muse_wifi.h"

#define TAG "mote_upload"
#define UPL_POLL_MS 30000
#define UPL_SETTLE_POLLS 2               /* eligible for ~60 s before starting */
#define UPL_BLOCK 4096
#define UPL_NIGHT_FILE "/sdcard/UPLOAD.NIG"
#define UPL_RECORDS "/sdcard/RECORDS.CSV"
#define UPL_RECORDS_NEW "/sdcard/RECORDS.NEW"
#define UPL_CLOCK_MIN 1704067200         /* 2024-01-01: RTC never set below this */
#define UPL_DEFAULT_URL "http://203.0.113.148:8790"
#define UPL_DEFAULT_DEV "mote1"

extern void muse_board_iomux_guard(bool take);
extern bool muse_185b_sd_mounted(void);
extern void muse_185b_sd_note(const char *note);
extern bool muse_sseed_voice_recording(void);
extern void muse_185b_rtc_set(const char *iso);

typedef struct {
    char name[11];
    uint32_t size;
} upl_file_t;

typedef struct {
    int status;
    char body[256];
} upl_resp_t;

typedef enum { UPL_OK, UPL_FAIL, UPL_RESYNC } upl_rc_t;

/* Internal RAM is nearly exhausted on this image (heartbeat int min ~1 KB),
 * so the strings live in PSRAM .bss and defaults are applied at start. */
static EXT_RAM_BSS_ATTR char s_url[96];
static EXT_RAM_BSS_ATTR char s_dev[33];
static EXT_RAM_BSS_ATTR char s_tok[80];
static atomic_bool s_enabled = true;
static atomic_bool s_force;
static atomic_bool s_running;
static atomic_bool s_want_wifi;   /* files waiting on the charger: hold Wi-Fi up */
typedef enum { UPL_PHASE_IDLE, UPL_PHASE_PROBING, UPL_PHASE_TRANSFERRING, UPL_PHASE_STALLED } upl_phase_t;
static atomic_int s_phase = UPL_PHASE_IDLE;
static EXT_RAM_BSS_ATTR char s_last[128];
static const char *s_why = "starting";

static const char *upl_phase_name(void)
{
    switch ((upl_phase_t)atomic_load(&s_phase)) {
    case UPL_PHASE_PROBING: return "probing";
    case UPL_PHASE_TRANSFERRING: return "transferring";
    case UPL_PHASE_STALLED: return "stalled";
    default: return "idle";
    }
}

/* Outcome of a session: kept for >upload and noted to GAUGE.CSV. */
static void __attribute__((format(printf, 1, 2))) upl_set_last(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_last, sizeof(s_last), fmt, ap);
    va_end(ap);
    ESP_LOGW(TAG, "%s", s_last);
    muse_185b_sd_note(s_last);
}

static bool upl_eligible(void)
{
    const char *why = NULL;
    if (!atomic_load(&s_enabled)) why = "off";
    else if (!s_url[0] || !s_dev[0] || !s_tok[0]) why = "not configured (>upload.token=)";
    else if (muse_state_on_battery() && !atomic_load(&s_force)) why = "on battery";
    else if (!muse_wifi_connected()) why = "no Wi-Fi";
    else if (!muse_185b_sd_mounted()) why = "no SD";
    else if (muse_sseed_voice_recording()) why = "recording";
    else if (time(NULL) < UPL_CLOCK_MIN) why = "clock not set";
    s_why = why ? why : "ready";
    return why == NULL;
}

/* One HTTP exchange. The request body is either `body` (in memory) or `f_len`
 * bytes streamed from `f` (read under the io-mux guard, a block at a time,
 * never holding it across the network). `hash`, when given, absorbs the
 * streamed bytes. */
static esp_err_t upl_http(esp_http_client_method_t method, const char *url,
                          const char *body, int body_len, FILE *f, uint32_t f_len,
                          uint8_t *buf, psa_hash_operation_t *hash, upl_resp_t *r)
{
    r->status = 0;
    r->body[0] = '\0';
    esp_http_client_config_t cfg = {
        .url = url,
        .method = method,
        .timeout_ms = 20000,
        .buffer_size = 1024,
        .buffer_size_tx = 1024,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return ESP_ERR_NO_MEM;
    char auth[96];
    snprintf(auth, sizeof(auth), "Bearer %s", s_tok);
    esp_http_client_set_header(c, "Authorization", auth);
    if (body) esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_err_t err = esp_http_client_open(c, body ? body_len : (int)f_len);
    if (err == ESP_OK && body && body_len &&
        esp_http_client_write(c, body, body_len) != body_len) {
        err = ESP_FAIL;
    }
    for (uint32_t sent = 0; err == ESP_OK && f && sent < f_len;) {
        size_t want = f_len - sent < UPL_BLOCK ? f_len - sent : UPL_BLOCK;
        muse_board_iomux_guard(true);
        size_t got = fread(buf, 1, want, f);
        muse_board_iomux_guard(false);
        if (got != want) {
            err = ESP_ERR_INVALID_SIZE;
            break;
        }
        if (hash && psa_hash_update(hash, buf, got) != PSA_SUCCESS) {
            err = ESP_FAIL;
            break;
        }
        for (size_t w = 0; w < got;) {
            int k = esp_http_client_write(c, (const char *)buf + w, (int)(got - w));
            if (k <= 0) {
                err = ESP_FAIL;
                break;
            }
            w += (size_t)k;
        }
        sent += got;
    }
    if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0) err = ESP_FAIL;
    if (err == ESP_OK) {
        r->status = esp_http_client_get_status_code(c);
        int n = esp_http_client_read_response(c, r->body, sizeof(r->body) - 1);
        r->body[n > 0 ? n : 0] = '\0';
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return err;
}

/* Absorb `len` bytes from the current position of `f` into `hash`. */
static bool upl_hash_range(FILE *f, uint32_t len, uint8_t *buf, psa_hash_operation_t *hash)
{
    while (len) {
        size_t want = len < UPL_BLOCK ? len : UPL_BLOCK;
        muse_board_iomux_guard(true);
        size_t got = fread(buf, 1, want, f);
        muse_board_iomux_guard(false);
        if (got != want) return false;
        if (psa_hash_update(hash, buf, got) != PSA_SUCCESS) return false;
        len -= (uint32_t)got;
    }
    return true;
}

static bool upl_hash_hex(psa_hash_operation_t *hash, char hex[65])
{
    uint8_t digest[32];
    size_t n = 0;
    if (psa_hash_finish(hash, digest, sizeof(digest), &n) != PSA_SUCCESS || n != 32) return false;
    muse_upl_hex(digest, hex);
    return true;
}

static upl_rc_t upl_file(const char *night, const upl_file_t *file, uint8_t *buf)
{
    char url[320], hex[65], remote[65] = "";
    upl_resp_t r;
    atomic_store(&s_phase, UPL_PHASE_PROBING);
    snprintf(url, sizeof(url), "%s/v1/%s/%s/%s", s_url, s_dev, night, file->name);
    if (upl_http(HTTP_METHOD_GET, url, NULL, 0, NULL, 0, buf, NULL, &r) != ESP_OK || r.status != 200) {
        ESP_LOGW(TAG, "%s: status query failed (HTTP %d)", file->name, r.status);
        return UPL_FAIL;
    }
    uint64_t received = 0;
    bool complete = false;
    if (!muse_upl_json_u64(r.body, "received", &received) ||
        !muse_upl_json_bool(r.body, "complete", &complete)) {
        ESP_LOGW(TAG, "%s: malformed status response: %s", file->name, r.body);
        return UPL_FAIL;
    }
    if (complete) muse_upl_json_str(r.body, "sha256", remote, sizeof(remote));
    muse_upl_resume_t action = muse_upl_resume_action(received, file->size, complete);
    if (action == MUSE_UPL_RESUME_INVALID) {
        ESP_LOGW(TAG, "%s: receiver has %llu bytes, card %lu", file->name,
                 (unsigned long long)received, (unsigned long)file->size);
        return UPL_FAIL;
    }

    char path[32];
    snprintf(path, sizeof(path), "/sdcard/%s", file->name);
    muse_board_iomux_guard(true);
    FILE *f = fopen(path, "rb");
    muse_board_iomux_guard(false);
    if (!f) {
        ESP_LOGW(TAG, "%s: cannot open card copy (%d)", file->name, errno);
        return UPL_FAIL;
    }
    upl_rc_t rc = UPL_FAIL;
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
    psa_status_t hash_status = psa_hash_setup(&hash, PSA_ALG_SHA_256);
    if (hash_status != PSA_SUCCESS) {
        ESP_LOGW(TAG, "%s: hash setup failed (%ld)", file->name, (long)hash_status);
        goto out;
    }
    /* Re-hash what the receiver already holds from the card's own copy. */
    if (!upl_hash_range(f, complete ? file->size : (uint32_t)received, buf, &hash)) {
        ESP_LOGW(TAG, "%s: failed hashing card prefix through %llu bytes (ferror=%d)",
                 file->name, (unsigned long long)(complete ? file->size : received), ferror(f));
        goto out;
    }
    if (action == MUSE_UPL_RESUME_VERIFY_COMPLETE) {
        rc = upl_hash_hex(&hash, hex) && !strcmp(hex, remote) ? UPL_OK : UPL_FAIL;
        if (rc != UPL_OK) ESP_LOGW(TAG, "%s: receiver copy differs from the card", file->name);
        goto out;
    }
    if (action == MUSE_UPL_RESUME_FINALIZE) {
        /* The receiver has all bytes in .part but has not verified/renamed it.
         * Finalize with the whole-file hash and no retransmitted bytes. */
        if (!upl_hash_hex(&hash, hex)) goto out;
        snprintf(url, sizeof(url), "%s/v1/%s/%s/%s?offset=%lu&total=%lu&sha256=%s",
                 s_url, s_dev, night, file->name, (unsigned long)file->size,
                 (unsigned long)file->size, hex);
        atomic_store(&s_phase, UPL_PHASE_TRANSFERRING);
        esp_err_t err = upl_http(HTTP_METHOD_PUT, url, NULL, 0, f, 0, buf, NULL, &r);
        bool done = false;
        uint64_t now = 0;
        rc = err == ESP_OK && (r.status == 200 || r.status == 201) &&
             muse_upl_json_u64(r.body, "received", &now) && now == file->size &&
             muse_upl_json_bool(r.body, "complete", &done) && done &&
             muse_upl_json_str(r.body, "sha256", remote, sizeof(remote)) &&
             !strcmp(remote, hex) ? UPL_OK : UPL_FAIL;
        if (rc != UPL_OK) {
            ESP_LOGW(TAG, "%s: finalize-only PUT failed (HTTP %d %s)",
                     file->name, r.status, r.body);
        }
        goto out;
    }
    for (uint32_t pos = (uint32_t)received; pos < file->size;) {
        if (!upl_eligible()) {
            ESP_LOGW(TAG, "%s: resume stopped before PUT at %lu (%s)",
                     file->name, (unsigned long)pos, s_why);
            goto out;
        }
        uint32_t len = file->size - pos < MUSE_UPL_CHUNK_BYTES ? file->size - pos : MUSE_UPL_CHUNK_BYTES;
        bool last = pos + len == file->size;
        if (last) {
            /* The final PUT names the whole file's hash, so finish it first. */
            if (!upl_hash_range(f, len, buf, &hash) || !upl_hash_hex(&hash, hex)) {
                ESP_LOGW(TAG, "%s: final hash failed at %lu (ferror=%d)",
                         file->name, (unsigned long)pos, ferror(f));
                goto out;
            }
            muse_board_iomux_guard(true);
            int sk = fseek(f, (long)pos, SEEK_SET);
            muse_board_iomux_guard(false);
            if (sk) {
                ESP_LOGW(TAG, "%s: seek back to final chunk failed at %lu (%d)",
                         file->name, (unsigned long)pos, errno);
                goto out;
            }
            snprintf(url, sizeof(url), "%s/v1/%s/%s/%s?offset=%lu&total=%lu&sha256=%s", s_url, s_dev,
                     night, file->name, (unsigned long)pos, (unsigned long)file->size, hex);
        } else {
            snprintf(url, sizeof(url), "%s/v1/%s/%s/%s?offset=%lu&total=%lu", s_url, s_dev,
                     night, file->name, (unsigned long)pos, (unsigned long)file->size);
        }
        atomic_store(&s_phase, UPL_PHASE_TRANSFERRING);
        esp_err_t err = upl_http(HTTP_METHOD_PUT, url, NULL, 0, f, len, buf, last ? NULL : &hash, &r);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "%s: PUT at %lu failed: %s", file->name, (unsigned long)pos, esp_err_to_name(err));
            goto out;
        }
        if (r.status == 409) {
            rc = UPL_RESYNC;   /* the receiver's offset moved; start the file over */
            goto out;
        }
        uint64_t now = 0;
        bool done = false;
        muse_upl_json_u64(r.body, "received", &now);
        muse_upl_json_bool(r.body, "complete", &done);
        if ((r.status == 201 || r.status == 200) && done) {
            rc = last && muse_upl_json_str(r.body, "sha256", remote, sizeof(remote)) &&
                 !strcmp(remote, hex) ? UPL_OK : UPL_FAIL;
            goto out;
        }
        if (r.status != 200 || now != pos + len) {
            ESP_LOGW(TAG, "%s: HTTP %d %s", file->name, r.status, r.body);
            goto out;
        }
        pos += len;
    }
out:
    psa_hash_abort(&hash);
    muse_board_iomux_guard(true);
    fclose(f);
    muse_board_iomux_guard(false);
    return rc;
}

static int upl_list(upl_file_t *files)
{
    int n = 0;
    muse_board_iomux_guard(true);
    DIR *d = opendir("/sdcard");
    struct dirent *e;
    while (d && n < MUSE_UPL_MAX_FILES && (e = readdir(d)) != NULL) {
        if (!muse_upl_is_capture_name(e->d_name)) continue;
        char path[32];
        struct stat st;
        snprintf(path, sizeof(path), "/sdcard/%s", e->d_name);
        if (stat(path, &st) != 0) continue;
        if (st.st_size == 0) {
            /* A failed open leaves an empty file: no audio, nothing to send.
             * Safe to drop here, since upload runs only with no file open. */
            remove(path);
            continue;
        }
        if (st.st_size > 0x7fffffff) continue;
        memcpy(files[n].name, e->d_name, 11);
        files[n].size = (uint32_t)st.st_size;
        n++;
    }
    if (d) closedir(d);
    muse_board_iomux_guard(false);
    qsort(files, n, sizeof(files[0]), muse_upl_name_cmp);   /* name is the first member */
    return n;
}

/* Whole small file into a PSRAM buffer (NUL-terminated); NULL if absent. */
static char *upl_slurp(const char *path, size_t *len_out)
{
    muse_board_iomux_guard(true);
    char *data = NULL;
    FILE *f = fopen(path, "rb");
    struct stat st;
    if (f && fstat(fileno(f), &st) == 0 && st.st_size >= 0 && st.st_size < 2 * 1024 * 1024) {
        data = heap_caps_malloc((size_t)st.st_size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (data) {
            size_t got = fread(data, 1, (size_t)st.st_size, f);
            data[got] = '\0';
            if (len_out) *len_out = got;
        }
    }
    if (f) fclose(f);
    muse_board_iomux_guard(false);
    return data;
}

static bool upl_night(char night[MUSE_UPL_NIGHT_LEN], uint8_t *buf)
{
    char *saved = upl_slurp(UPL_NIGHT_FILE, NULL);
    if (saved) {
        saved[strcspn(saved, "\r\n")] = '\0';
        bool ok = muse_upl_night_valid(saved);
        if (ok) snprintf(night, MUSE_UPL_NIGHT_LEN, "%s", saved);
        free(saved);
        if (ok) return true;
    }
    time_t now = time(NULL);
    struct tm utc;
    gmtime_r(&now, &utc);
    char url[256];
    snprintf(url, sizeof(url), "%s/v1/%s/session?date=%04d-%02d-%02d", s_url, s_dev,
             utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday);
    upl_resp_t r;
    if (upl_http(HTTP_METHOD_POST, url, "", 0, NULL, 0, buf, NULL, &r) != ESP_OK || r.status != 200 ||
        !muse_upl_json_str(r.body, "night", night, MUSE_UPL_NIGHT_LEN) || !muse_upl_night_valid(night)) {
        ESP_LOGW(TAG, "session request failed (HTTP %d %s)", r.status, r.body);
        return false;
    }
    muse_board_iomux_guard(true);
    FILE *f = fopen(UPL_NIGHT_FILE, "w");
    if (f) {
        fprintf(f, "%s\n", night);
        fclose(f);
    }
    muse_board_iomux_guard(false);
    return f != NULL;
}

/* Seal the night, then clear the card: files first, then their RECORDS.CSV
 * rows (read-modify-write under the guard so the recorder cannot append in
 * between), then the saved night id. */
static bool upl_seal_and_clear(const char *night, const upl_file_t *files, int n, uint8_t *buf)
{
    char (*names)[11] = heap_caps_calloc(n, 11, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!names) return false;
    for (int i = 0; i < n; i++) memcpy(names[i], files[i].name, 11);
    size_t csv_len = 0;
    char *csv = upl_slurp(UPL_RECORDS, &csv_len);
    size_t rows_cap = csv_len + 2, body_cap = csv_len * 2 + (size_t)n * 16 + 64;
    char *rows = heap_caps_malloc(rows_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *body = heap_caps_malloc(body_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bool ok = false;
    int body_len = -1;
    if (rows && body && muse_upl_records_select(csv, names, n, true, rows, rows_cap) >= 0) {
        body_len = muse_upl_complete_body(names, n, rows, body, body_cap);
    }
    if (body_len > 0) {
        char url[256];
        upl_resp_t r;
        snprintf(url, sizeof(url), "%s/v1/%s/%s/complete", s_url, s_dev, night);
        esp_err_t err = upl_http(HTTP_METHOD_POST, url, body, body_len, NULL, 0, buf, NULL, &r);
        char error[40] = "";
        muse_upl_json_str(r.body, "error", error, sizeof(error));
        /* 409 "night sealed": an earlier seal landed but its reply was lost.
         * Every file was just verified against the receiver, so it is safe. */
        ok = err == ESP_OK && (r.status == 201 || (r.status == 409 && !strcmp(error, "night sealed")));
        if (!ok) ESP_LOGW(TAG, "seal %s failed (HTTP %d %s)", night, r.status, r.body);
    }
    if (ok) {
        muse_board_iomux_guard(true);
        for (int i = 0; i < n; i++) {
            char path[32];
            snprintf(path, sizeof(path), "/sdcard/%s", names[i]);
            remove(path);
        }
        free(csv);
        csv = NULL;
        FILE *f = fopen(UPL_RECORDS, "rb");
        struct stat st;
        char *now = NULL;
        if (f && fstat(fileno(f), &st) == 0 && st.st_size < 2 * 1024 * 1024) {
            now = heap_caps_malloc((size_t)st.st_size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (now) now[fread(now, 1, (size_t)st.st_size, f)] = '\0';
        }
        if (f) fclose(f);
        if (now) {
            size_t cap = strlen(now) + 2;
            char *keep = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (keep && muse_upl_records_select(now, names, n, false, keep, cap) >= 0) {
                FILE *w = fopen(UPL_RECORDS_NEW, "w");
                if (w) {
                    fputs(keep, w);
                    fclose(w);
                    remove(UPL_RECORDS);
                    rename(UPL_RECORDS_NEW, UPL_RECORDS);
                }
            }
            free(keep);
            free(now);
        }
        remove(UPL_NIGHT_FILE);
        muse_board_iomux_guard(false);
    }
    free(csv);
    free(rows);
    free(body);
    free(names);
    return ok;
}

static void upl_session(void)
{
    /* PSRAM, not internal DMA RAM: the SD driver bounces it a sector at a
     * time, slower but it leaves the scarce internal heap to Wi-Fi. */
    uint8_t *buf = heap_caps_malloc(UPL_BLOCK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    upl_file_t *files = heap_caps_calloc(MUSE_UPL_MAX_FILES, sizeof(upl_file_t),
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char night[MUSE_UPL_NIGHT_LEN] = "";
    if (!buf || !files) {
        atomic_store(&s_phase, UPL_PHASE_STALLED);
        upl_set_last("upload: out of memory");
        goto out;
    }
    int n = upl_list(files);
    if (!n) {
        atomic_store(&s_phase, UPL_PHASE_IDLE);
        goto out;   /* keep the last real outcome visible in >upload */
    }
    if (!upl_night(night, buf)) {
        atomic_store(&s_phase, UPL_PHASE_STALLED);
        upl_set_last("upload: receiver unreachable (%s)", s_url);
        goto out;
    }
    unsigned long long bytes = 0;
    for (int i = 0; i < n; i++) {
        upl_rc_t rc = upl_file(night, &files[i], buf);
        for (int retry = 0; rc == UPL_RESYNC && retry < 2; retry++) rc = upl_file(night, &files[i], buf);
        if (rc != UPL_OK) {
            atomic_store(&s_phase, UPL_PHASE_STALLED);
            upl_set_last("upload stopped at %s after %u file(s), %llu bytes (resumes next time)",
                         files[i].name, (unsigned)i, bytes);
            goto out;
        }
        bytes += files[i].size;
    }
    if (!upl_seal_and_clear(night, files, n, buf)) {
        atomic_store(&s_phase, UPL_PHASE_STALLED);
        upl_set_last("upload: night %s not sealed (%u files kept on card)", night, (unsigned)n);
        goto out;
    }
    upl_set_last("upload night %s sealed: %u file(s), %llu bytes, cleared from card", night, (unsigned)n, bytes);
    atomic_store(&s_phase, UPL_PHASE_IDLE);
out:
    free(files);
    free(buf);
}

/* Link's Wi-Fi keeper (main/muse_glue.c, patched by prepare.py) keeps the
 * station joined while this is true, even with the user's Wi-Fi switch off
 * (the operator: OK on the charger only). The switch itself is untouched. */
bool muse_upload_wants_wifi(void)
{
    return atomic_load(&s_want_wifi);
}

/* Diagnostic only: Wi-Fi is up because of the upload. Voice mode no longer
 * consumes this value; hardwired Auto remains Live while upload runs. */
bool muse_upload_holds_wifi(void)
{
    return atomic_load(&s_want_wifi) && !muse_settings_wifi_on();
}

/*
 * The RTC loses its time when the cell runs flat (PCF85063 OS flag; seen
 * after 2026-11-06), and nothing set it again, so the upload had no night
 * date and RECORDS.CSV stopped getting start stamps. Once Wi-Fi is up with
 * the clock unset, sync over SNTP, then write the RTC back once per boot.
 * Never from the SNTP callback: that runs on the small tcpip stack.
 */
static bool s_sntp_started, s_rtc_written;

static void upl_clock_tick(void)
{
    if (!muse_wifi_connected()) return;
    if (!s_sntp_started && time(NULL) < UPL_CLOCK_MIN) {
        esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, "pool.ntp.org");
        esp_sntp_init();
        s_sntp_started = true;
        ESP_LOGI(TAG, "clock not set; syncing over SNTP");
    }
    if (s_sntp_started && !s_rtc_written && time(NULL) >= UPL_CLOCK_MIN) {
        time_t now = time(NULL);
        struct tm utc;
        char iso[24];
        gmtime_r(&now, &utc);
        strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", &utc);
        muse_185b_rtc_set(iso);   /* prints @rtc.set; also re-sets system time */
        s_rtc_written = true;
        upl_set_last("clock set from SNTP: %s (RTC written)", iso);
    }
}

/* Cheap check for at least one non-empty closed capture file on the card.
 * Empty ones (a failed open) carry nothing and must not hold Wi-Fi up. */
static bool upl_have_files(void)
{
    bool found = false;
    muse_board_iomux_guard(true);
    DIR *d = opendir("/sdcard");
    struct dirent *e;
    while (d && !found && (e = readdir(d)) != NULL) {
        if (!muse_upl_is_capture_name(e->d_name)) continue;
        char path[32];
        struct stat st;
        snprintf(path, sizeof(path), "/sdcard/%s", e->d_name);
        found = stat(path, &st) == 0 && st.st_size > 0;
    }
    if (d) closedir(d);
    muse_board_iomux_guard(false);
    return found;
}

static void upl_update_wifi_want(void)
{
    bool want = atomic_load(&s_running) ||
                (atomic_load(&s_enabled) && s_url[0] && s_dev[0] && s_tok[0] &&
                 (!muse_state_on_battery() || atomic_load(&s_force)) &&
                 muse_185b_sd_mounted() && !muse_sseed_voice_recording() && upl_have_files());
    if (want != atomic_load(&s_want_wifi)) {
        atomic_store(&s_want_wifi, want);
        ESP_LOGI(TAG, "%s Wi-Fi for the upload", want ? "holding" : "releasing");
        muse_wifi_apply();
    }
}

static void upl_task(void *arg)
{
    (void)arg;
    int settled = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(UPL_POLL_MS));
        upl_update_wifi_want();
        upl_clock_tick();
        bool force = atomic_load(&s_force);
        if (!upl_eligible()) {
            settled = 0;
            atomic_store(&s_force, false);
            continue;
        }
        if (!force && ++settled < UPL_SETTLE_POLLS) continue;
        atomic_store(&s_running, true);
        atomic_store(&s_phase, UPL_PHASE_PROBING);
        upl_session();
        atomic_store(&s_running, false);
        atomic_store(&s_force, false);
        settled = 0;
        upl_update_wifi_want();   /* nothing left: let Wi-Fi go back to the switch */
        /* Whatever happened, wait a while before the next attempt. */
        vTaskDelay(pdMS_TO_TICKS(10 * 60 * 1000));
    }
}

static void upl_nvs_str(nvs_handle_t h, const char *key, char *out, size_t cap)
{
    char tmp[96];
    size_t len = sizeof(tmp);
    if (nvs_get_str(h, key, tmp, &len) == ESP_OK && len > 1 && len <= cap) memcpy(out, tmp, len);
}

void muse_upload_start(void)
{
    snprintf(s_url, sizeof(s_url), "%s", UPL_DEFAULT_URL);
    snprintf(s_dev, sizeof(s_dev), "%s", UPL_DEFAULT_DEV);
    snprintf(s_last, sizeof(s_last), "none yet");
    nvs_handle_t h;
    if (nvs_open("mote", NVS_READONLY, &h) == ESP_OK) {
        upl_nvs_str(h, "upl_url", s_url, sizeof(s_url));
        upl_nvs_str(h, "upl_dev", s_dev, sizeof(s_dev));
        upl_nvs_str(h, "upl_tok", s_tok, sizeof(s_tok));
        uint8_t off = 0;
        if (nvs_get_u8(h, "upl_off", &off) == ESP_OK) atomic_store(&s_enabled, !off);
        nvs_close(h);
    }
    if (xTaskCreatePinnedToCoreWithCaps(upl_task, "mote_upload", 8192, NULL, 1, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "upload task not started");
    }
}

static esp_err_t upl_nvs_set(const char *key, const char *str, int u8)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open("mote", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = str ? nvs_set_str(h, key, str) : nvs_set_u8(h, key, (uint8_t)u8);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

/* Console: "upload", "upload=on|off|now", "upload.url=", "upload.dev=", "upload.token=". */
void muse_upload_console(const char *line)
{
    esp_err_t err = ESP_OK;
    if (!strncmp(line, "upload.url=", 11) && strlen(line + 11) < sizeof(s_url) &&
        !strncmp(line + 11, "http://", 7)) {
        snprintf(s_url, sizeof(s_url), "%s", line + 11);
        err = upl_nvs_set("upl_url", s_url, 0);
    } else if (!strncmp(line, "upload.dev=", 11) && strlen(line + 11) > 0 &&
               strlen(line + 11) < sizeof(s_dev)) {
        snprintf(s_dev, sizeof(s_dev), "%s", line + 11);
        err = upl_nvs_set("upl_dev", s_dev, 0);
    } else if (!strncmp(line, "upload.token=", 13) && strlen(line + 13) >= 24 &&
               strlen(line + 13) < sizeof(s_tok)) {
        snprintf(s_tok, sizeof(s_tok), "%s", line + 13);
        err = upl_nvs_set("upl_tok", s_tok, 0);
    } else if (!strcmp(line, "upload=on") || !strcmp(line, "upload=off")) {
        atomic_store(&s_enabled, !strcmp(line, "upload=on"));
        err = upl_nvs_set("upl_off", NULL, !atomic_load(&s_enabled));
    } else if (!strcmp(line, "upload=now")) {
        atomic_store(&s_force, true);   /* next poll, skipping the settle wait and the battery gate */
    } else if (strcmp(line, "upload") != 0) {
        printf("@upload usage: >upload | >upload=on|off|now | >upload.url=http://... | "
               ">upload.dev=<name> | >upload.token=<24+ chars>\n");
        return;
    }
    upl_eligible();
    printf("@upload %s enabled=%d url=%s dev=%s token=%s wifi_hold=%d state=%s last=%s\n",
           err == ESP_OK ? "ok" : esp_err_to_name(err), (int)atomic_load(&s_enabled), s_url, s_dev,
           s_tok[0] ? "set" : "unset", (int)atomic_load(&s_want_wifi),
           atomic_load(&s_running) || atomic_load(&s_phase) == UPL_PHASE_STALLED ?
               upl_phase_name() : s_why, s_last);
}
