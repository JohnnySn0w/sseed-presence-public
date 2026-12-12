/* Host unit test for muse_mq_user.h (T-7362). cc -std=c11 -Wall -Wextra -Werror
 * Cases mirror echo-prismatic's registry.rs registry_validation and
 * classify tests: a name accepted here must be one Echo accepts. */
#include <stdio.h>
#include <string.h>
#include "muse_mq_user.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { FW_MAX = 39 };   /* muse_sseed_voice.c s_mq_user[40] */

int main(void)
{
    /* Accepted by Echo (registry.rs tests) and short enough for the firmware. */
    const char *good[] = {"dev-mote1", "dev-operator-pc", "dev-a", "dev-0", "dev-a-b-c", "dev-9x"};
    for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
        if (!muse_mq_user_ok(good[i], FW_MAX)) printf("rejected good %s\n", good[i]);
        CHECK(muse_mq_user_ok(good[i], FW_MAX));
    }

    /* Refused by Echo: the firmware must refuse them too. The first group is
     * Echo's own registry_validation cases; the rest are the T-7362 gap
     * (uppercase, underscore) and the topic-unsafe characters. */
    const char *bad[] = {
        "mote-1", "dev-", "dev-Mote", "dev-a/b", "dev--a", "dev-a-", "dev--",
        "dev-Mote_1", "dev-mote_1", "dev-MOTE1", "DEV-mote1", "dev-a+b", "dev-a#", "dev-a b",
        "dev-a.b", "dev-é", "", "dev", "dev-a--b", "dev--a-", "-dev-a",
        "dev_mote1", "devamote", "dev.mote1", "dev:mote1",   /* wrong 4th prefix byte */
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        if (muse_mq_user_ok(bad[i], FW_MAX)) printf("accepted bad %s\n", bad[i]);
        CHECK(!muse_mq_user_ok(bad[i], FW_MAX));
    }

    /* Length: Echo caps the whole name at 63 (dev- + 59 ok, dev- + 60 refused);
     * the firmware's tighter cap never admits more than Echo. */
    char name[80];
    memcpy(name, "dev-", 4);
    memset(name + 4, 'a', 60);
    name[64] = '\0';
    CHECK(!muse_mq_user_ok(name, 100));   /* 64 bytes: Echo refuses even with a big buffer */
    name[63] = '\0';
    CHECK(muse_mq_user_ok(name, 100));    /* 63 bytes: Echo's limit */
    CHECK(!muse_mq_user_ok(name, FW_MAX));
    name[FW_MAX] = '\0';
    CHECK(muse_mq_user_ok(name, FW_MAX)); /* 39 bytes: fits s_mq_user */
    name[FW_MAX] = 'a';
    name[FW_MAX + 1] = '\0';
    CHECK(!muse_mq_user_ok(name, FW_MAX)); /* 40 bytes: would not fit */

    if (fails) {
        printf("%d failure(s)\n", fails);
        return 1;
    }
    printf("test_mq_user: all passed\n");
    return 0;
}
