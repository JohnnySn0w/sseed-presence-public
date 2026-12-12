/* Host unit/integration test for the bounded voice journal (T-7020). */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "muse_voice_log.h"
#include "muse_voice_log_file.h"

/* CI compiles each test as one translation unit. Pull in the production
 * filesystem backend so these exercise its real fopen/repair/rotate/fsync. */
#include "muse_voice_log_file.c"

static int failed;
#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failed++; \
} } while (0)

static uint32_t packed(unsigned settle, bool vad)
{
    muse_voice_diag_t d = {
        .mode = 1, .resolved_live = true, .mqtt_connected = true,
        .wifi_on = true, .wifi_state = MUSE_VOICE_DIAG_WIFI_CONNECTED,
        .upload_want = true, .vad = vad, .settle = settle,
        .action = MUSE_VOICE_DIAG_HOLD, .valid = true,
    };
    return muse_voice_diag_pack(&d);
}

static void test_state_key(void)
{
    uint32_t wifi = packed(0, false);
    muse_voice_log_key_t a = muse_voice_log_key(packed(127, false), wifi);
    muse_voice_log_key_t b = muse_voice_log_key(packed(1, false), wifi);
    muse_voice_log_key_t c = muse_voice_log_key(packed(0, false), wifi);
    muse_voice_log_key_t d = muse_voice_log_key(packed(1, true), wifi);
    CHECK(muse_voice_log_key_equal(a, b));
    CHECK(!muse_voice_log_key_equal(b, c));
    CHECK(!muse_voice_log_key_equal(b, d));
    d = b;
    d.wifi ^= 1u << 27;
    CHECK(!muse_voice_log_key_equal(b, d));
}

static void test_rate_limit(void)
{
    muse_voice_log_rate_t rate = {0};
    for (unsigned i = 0; i < MUSE_VOICE_LOG_MAX_TRANSITIONS_PER_S; i++) {
        CHECK(muse_voice_log_admit(&rate, 10u + i));
    }
    CHECK(!muse_voice_log_admit(&rate, 50));
    CHECK(!muse_voice_log_admit(&rate, 999));
    CHECK(rate.suppressed == 2);
    CHECK(muse_voice_log_admit(&rate, 1000));
    CHECK(muse_voice_log_take_suppressed(&rate) == 2);
    CHECK(muse_voice_log_take_suppressed(&rate) == 0);
    rate.window_ms = UINT32_MAX - 500u;
    rate.admitted = MUSE_VOICE_LOG_MAX_TRANSITIONS_PER_S;
    CHECK(muse_voice_log_admit(&rate, 600));
}

static void test_storage_policy(void)
{
    CHECK(!muse_voice_log_should_rotate(0, 512));
    CHECK(!muse_voice_log_should_rotate(MUSE_VOICE_LOG_FILE_MAX_BYTES - 512, 512));
    CHECK(muse_voice_log_should_rotate(MUSE_VOICE_LOG_FILE_MAX_BYTES - 511, 512));
    CHECK(MUSE_VOICE_LOG_TOTAL_MAX_BYTES == 2u * 1024u * 1024u);
    CHECK(MUSE_VOICE_LOG_MIN_FREE_BYTES > MUSE_VOICE_LOG_TOTAL_MAX_BYTES);
    CHECK(!muse_voice_log_has_space(MUSE_VOICE_LOG_MIN_FREE_BYTES, 1));
    CHECK(!muse_voice_log_has_space(MUSE_VOICE_LOG_MIN_FREE_BYTES + 511, 512));
    CHECK(muse_voice_log_has_space(MUSE_VOICE_LOG_MIN_FREE_BYTES + 512, 512));
    CHECK(muse_voice_log_has_space(MUSE_VOICE_LOG_MIN_FREE_BYTES, 0));

    CHECK(!muse_voice_log_should_flush(0, false, false, MUSE_VOICE_LOG_FLUSH_MS));
    CHECK(!muse_voice_log_should_flush(1, true, false, MUSE_VOICE_LOG_FLUSH_MS));
    CHECK(!muse_voice_log_should_flush(1, false, true, MUSE_VOICE_LOG_FLUSH_MS));
    CHECK(!muse_voice_log_should_flush(1, false, false, MUSE_VOICE_LOG_FLUSH_MS - 1));
    CHECK(muse_voice_log_should_flush(1, false, false, MUSE_VOICE_LOG_FLUSH_MS));
    CHECK(!muse_voice_log_watchdog_paused(0, 0));
    CHECK(muse_voice_log_watchdog_paused(1, 0));
    CHECK(muse_voice_log_watchdog_paused(0, 1));

    const char complete[] = "one\ntwo\n";
    CHECK(muse_voice_log_recover_size(complete, strlen(complete), 0) == strlen(complete));
    const char partial[] = "one\ntwo";
    CHECK(muse_voice_log_recover_size(partial, strlen(partial), 0) == 4);
    CHECK(muse_voice_log_recover_size("partial", 7, 100) == 0);
}

static void test_crc_and_names(void)
{
    CHECK(muse_voice_log_crc32("123456789", 9) == 0xCBF43926u);
    CHECK(!strcmp(muse_voice_log_reason_name(MUSE_VOICE_LOG_BOOT), "boot"));
    CHECK(!strcmp(muse_voice_log_reason_name(MUSE_VOICE_LOG_STORAGE_RECOVERED),
                  "storage_recovered"));
    CHECK(!strcmp(muse_voice_log_reason_name((muse_voice_log_reason_t)99), "invalid"));
}

static size_t read_file(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t n = fread(out, 1, cap, f);
    fclose(f);
    return n;
}

static void test_filesystem_backend(void)
{
    char dir[] = "/tmp/muse-voice-log-XXXXXX";
    char *made = mkdtemp(dir);
    CHECK(made != NULL);
    if (!made) return;
    char active[256], previous[256], missing[256];
    snprintf(active, sizeof(active), "%s/VOICE.CSV", dir);
    snprintf(previous, sizeof(previous), "%s/VOICE.PREV", dir);
    snprintf(missing, sizeof(missing), "%s/missing/VOICE.CSV", dir);
    char tail[64], got[64];
    bool rotated = true;

    FILE *f = fopen(active, "wb");
    CHECK(f != NULL);
    if (f) {
        CHECK(fwrite("one\ntorn", 1, 8, f) == 8);
        CHECK(fclose(f) == 0);
    }
    CHECK(muse_voice_log_file_append(active, previous, "two\n", 4,
                                     tail, sizeof(tail), &rotated));
    CHECK(!rotated);
    memset(got, 0, sizeof(got));
    CHECK(read_file(active, got, sizeof(got)) == 8);
    CHECK(!memcmp(got, "one\ntwo\n", 8));

    f = fopen(active, "r+b");
    CHECK(f != NULL);
    if (f) {
        CHECK(ftruncate(fileno(f), MUSE_VOICE_LOG_FILE_MAX_BYTES) == 0);
        CHECK(fseek(f, -(long)sizeof("complete\n") + 1, SEEK_END) == 0);
        CHECK(fwrite("complete\n", 1, sizeof("complete\n") - 1, f) ==
              sizeof("complete\n") - 1);
        CHECK(fclose(f) == 0);
    }
    CHECK(muse_voice_log_file_append(active, previous, "new\n", 4,
                                     tail, sizeof(tail), &rotated));
    CHECK(rotated);
    struct stat st;
    CHECK(stat(previous, &st) == 0);
    CHECK((size_t)st.st_size == MUSE_VOICE_LOG_FILE_MAX_BYTES);
    memset(got, 0, sizeof(got));
    CHECK(read_file(active, got, sizeof(got)) == 4);
    CHECK(!memcmp(got, "new\n", 4));

    CHECK(!muse_voice_log_file_append(missing, previous, "x\n", 2,
                                      tail, sizeof(tail), &rotated));
    CHECK(!muse_voice_log_file_append(active, previous, "x\n", 2,
                                      NULL, 0, &rotated));

    CHECK(unlink(active) == 0);
    CHECK(unlink(previous) == 0);
    CHECK(rmdir(dir) == 0);
}

int main(void)
{
    test_state_key();
    test_rate_limit();
    test_storage_policy();
    test_crc_and_names();
    test_filesystem_backend();
    if (failed) return 1;
    puts("voice log tests passed");
    return 0;
}
