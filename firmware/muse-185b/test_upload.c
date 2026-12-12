/* Host unit test for muse_upload.h (T-6396). cc -std=c11 -Wall -Werror */
#include <stdio.h>

#include "muse_upload.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void test_capture_names(void)
{
    CHECK(muse_upl_is_capture_name("S00001.RAW"));
    CHECK(muse_upl_is_capture_name("C12345.RAW"));
    CHECK(!muse_upl_is_capture_name("GAUGE.CSV"));
    CHECK(!muse_upl_is_capture_name("RECORDS.CSV"));
    CHECK(!muse_upl_is_capture_name("S0001.RAW"));
    CHECK(!muse_upl_is_capture_name("S000011.RAW"));
    CHECK(!muse_upl_is_capture_name("s00001.raw"));
    CHECK(!muse_upl_is_capture_name("S0000A.RAW"));
    CHECK(!muse_upl_is_capture_name("SDBENCH.TMP"));
    CHECK(!muse_upl_is_capture_name(NULL));
}

static void test_night_ids(void)
{
    CHECK(muse_upl_night_valid("2026-11-10"));
    CHECK(muse_upl_night_valid("2026-11-10-2"));
    CHECK(muse_upl_night_valid("2026-11-10-123"));
    CHECK(!muse_upl_night_valid("2026-11-10-"));
    CHECK(!muse_upl_night_valid("2026-11-10-1234"));
    CHECK(!muse_upl_night_valid("2026/11/10"));
    CHECK(!muse_upl_night_valid("../etc"));
    CHECK(!muse_upl_night_valid(""));
}

static void test_json(void)
{
    const char *st = "{\"received\": 1200, \"complete\": false, \"sha256\": null}";
    uint64_t n = 0;
    bool b = true;
    char s[65];
    CHECK(muse_upl_json_u64(st, "received", &n) && n == 1200);
    CHECK(muse_upl_json_bool(st, "complete", &b) && !b);
    CHECK(!muse_upl_json_str(st, "sha256", s, sizeof(s)));   /* null */
    const char *done = "{\"received\": 115200000, \"complete\": true, \"sha256\": \"ab12\"}";
    CHECK(muse_upl_json_u64(done, "received", &n) && n == 115200000ull);
    CHECK(muse_upl_json_bool(done, "complete", &b) && b);
    CHECK(muse_upl_json_str(done, "sha256", s, sizeof(s)) && !strcmp(s, "ab12"));
    CHECK(muse_upl_json_str("{\"night\": \"2026-11-10-2\"}", "night", s, sizeof(s)) && !strcmp(s, "2026-11-10-2"));
    CHECK(!muse_upl_json_str("{\"night\": \"2026-11-10-2\"}", "night", s, 5));   /* too long */
    /* a key that is only a substring of another must not match */
    CHECK(!muse_upl_json_u64("{\"xreceived\": 5}", "received", &n));
    CHECK(!muse_upl_json_u64("{\"error\": \"received\"}", "received", &n));
}

static void test_hex(void)
{
    uint8_t d[32];
    for (int i = 0; i < 32; i++) d[i] = (uint8_t)(i * 9);
    char h[65];
    muse_upl_hex(d, h);
    CHECK(strlen(h) == 64 && !strncmp(h, "0009121b", 8));
}

static void test_resume_action(void)
{
    const uint32_t live_partial = 93323264u;
    CHECK(muse_upl_resume_action(0, live_partial, false) == MUSE_UPL_RESUME_TRANSFER);
    CHECK(muse_upl_resume_action(42, live_partial, false) == MUSE_UPL_RESUME_TRANSFER);
    CHECK(muse_upl_resume_action(live_partial, live_partial, false) == MUSE_UPL_RESUME_FINALIZE);
    CHECK(muse_upl_resume_action(live_partial, live_partial, true) ==
          MUSE_UPL_RESUME_VERIFY_COMPLETE);
    CHECK(muse_upl_resume_action((uint64_t)live_partial + 1, live_partial, false) ==
          MUSE_UPL_RESUME_INVALID);
    CHECK(muse_upl_resume_action(live_partial - 1, live_partial, true) ==
          MUSE_UPL_RESUME_INVALID);
}

static const char CSV[] =
    "file,start_utc\n"
    "S00001.RAW,2026-11-09T14:00:00Z\n"
    "S00002.RAW,2026-11-09T14:30:00Z\r\n"
    "S00003.RAW,2026-11-09T15:00:00Z\n"
    "S00003.RAWX,bogus\n";

static void test_records_select(void)
{
    const char names[2][11] = {"S00001.RAW", "S00002.RAW"};
    char out[256];
    int n = muse_upl_records_select(CSV, names, 2, true, out, sizeof(out));
    CHECK(n > 0 && !strcmp(out, "S00001.RAW,2026-11-09T14:00:00Z\nS00002.RAW,2026-11-09T14:30:00Z\n"));
    n = muse_upl_records_select(CSV, names, 2, false, out, sizeof(out));
    CHECK(n > 0 && !strcmp(out, "file,start_utc\nS00003.RAW,2026-11-09T15:00:00Z\nS00003.RAWX,bogus\n"));
    CHECK(muse_upl_records_select(CSV, names, 2, false, out, 10) == -1);
    CHECK(muse_upl_records_select("", names, 2, true, out, sizeof(out)) == 0 && out[0] == '\0');
    CHECK(muse_upl_records_select(NULL, names, 2, true, out, sizeof(out)) == 0);
}

static void test_complete_body(void)
{
    const char names[2][11] = {"S00001.RAW", "S00002.RAW"};
    char out[256];
    int n = muse_upl_complete_body(names, 2, "S00001.RAW,2026-11-09T14:00:00Z\nbad\"row\n", out, sizeof(out));
    CHECK(n > 0 && !strcmp(out, "{\"files\":[\"S00001.RAW\",\"S00002.RAW\"],"
                                "\"records\":\"S00001.RAW,2026-11-09T14:00:00Z\\n\"}"));
    CHECK(muse_upl_complete_body(names, 2, "", out, 20) == -1);
    n = muse_upl_complete_body(names, 1, NULL, out, sizeof(out));
    CHECK(n > 0 && !strcmp(out, "{\"files\":[\"S00001.RAW\"],\"records\":\"\"}"));
}

static void test_sort(void)
{
    char names[3][11] = {"S00010.RAW", "C00002.RAW", "S00002.RAW"};
    qsort(names, 3, sizeof(names[0]), muse_upl_name_cmp);
    CHECK(!strcmp(names[0], "C00002.RAW") && !strcmp(names[1], "S00002.RAW") && !strcmp(names[2], "S00010.RAW"));
}

int main(void)
{
    test_capture_names();
    test_night_ids();
    test_json();
    test_hex();
    test_resume_action();
    test_records_select();
    test_complete_body();
    test_sort();
    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("ok\n");
    return 0;
}
