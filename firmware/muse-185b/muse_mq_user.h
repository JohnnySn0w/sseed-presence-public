/* Mote broker username rule (T-7362). Pure C, host-tested by test_mq_user.c.
 *
 * The username is the device principal: it names the device to Echo and is a
 * topic level (echo/<user>/input/pcm_stamped). It must be a name Echo's
 * DeviceRegistry accepts (echo-prismatic crates/echo-adapter-mqtt-audio-source
 * src/registry.rs, is_device_name): "dev-" then a slug of lowercase letters,
 * digits and single interior hyphens (no leading or trailing '-', no "--"),
 * at most 63 bytes in all. The firmware stores it in a smaller buffer, so it
 * also caps the length at max_len (< 63), which only ever refuses more.
 * Everything accepted here is topic-safe: no '+', '#' or '/'. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

enum { MUSE_MQ_USER_ECHO_MAX = 63 };   /* Echo registry MAX_LEN */

static inline bool muse_mq_user_ok(const char *u, size_t max_len)
{
    size_t n = strlen(u);
    if (n > max_len || n > MUSE_MQ_USER_ECHO_MAX || strncmp(u, "dev-", 4)) return false;
    const char *s = u + 4;
    size_t m = n - 4;
    if (!m || s[0] == '-' || s[m - 1] == '-') return false;
    for (size_t i = 0; i < m; i++) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok || (c == '-' && s[i + 1] == '-')) return false;
    }
    return true;
}
