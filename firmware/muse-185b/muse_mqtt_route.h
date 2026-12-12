#ifndef MUSE_MQTT_ROUTE_H
#define MUSE_MQTT_ROUTE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* IEEE 802.11 SSIDs are at most 32 bytes. MQTT URI storage includes NUL. */
#define MUSE_MQTT_LAN_SSID_MAX 32u
#define MUSE_MQTT_URI_CAP 96u

typedef enum {
    MUSE_MQTT_ROUTE_LAN = 0,
    MUSE_MQTT_ROUTE_PUBLIC,
    MUSE_MQTT_ROUTE_WAIT_AP,
} muse_mqtt_route_t;

static inline bool muse_mqtt_lan_ssid_valid(const char *ssid)
{
    size_t n = ssid ? strlen(ssid) : 0;
    return n >= 1 && n <= MUSE_MQTT_LAN_SSID_MAX;
}

/* True for "mqtts://" + host + ":" + port and nothing else: host is 1-253
 * chars of [A-Za-z0-9.-] not starting or ending with '.' or '-', port is a
 * decimal 1-65535 that MUST be present (esp-mqtt keeps the previous port for
 * a URI without one, so an implicit port would inherit the LAN route's). No
 * userinfo, path, query or IPv6. A URI that passes cannot fail esp-mqtt's
 * URI parse, which matters because a failing esp_mqtt_set_config frees the
 * client's config (esp-mqtt 1.1.0 mqtt_client.c:733-777, T-6391 review). */
static inline bool muse_mqtt_tls_uri_valid(const char *uri)
{
    static const char prefix[] = "mqtts://";
    const size_t pl = sizeof(prefix) - 1;
    size_t n = uri ? strlen(uri) : 0;
    if (n <= pl || n >= MUSE_MQTT_URI_CAP || memcmp(uri, prefix, pl)) return false;
    const char *host = uri + pl;
    const char *colon = strchr(host, ':');
    if (!colon) return false;
    size_t hl = (size_t)(colon - host);
    if (hl < 1 || hl > 253) return false;
    if (host[0] == '.' || host[0] == '-' || host[hl - 1] == '.' || host[hl - 1] == '-') return false;
    for (size_t i = 0; i < hl; i++) {
        char c = host[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '-';
        if (!ok) return false;
    }
    const char *p = colon + 1;
    if (!*p || strlen(p) > 5) return false;
    unsigned long port = 0;
    for (; *p; p++) {
        if (*p < '0' || *p > '9') return false;
        port = port * 10 + (unsigned long)(*p - '0');
    }
    return port >= 1 && port <= 65535;
}

static inline bool muse_mqtt_public_uri_valid(const char *uri)
{
    return muse_mqtt_tls_uri_valid(uri);
}

/* The away route is only allowed when the HOME route is TLS too. With a
 * clear-text LAN URI (mqtt://, the Kconfig default) a mis-classified or
 * transitional attempt could send the CONNECT, password included, in the
 * clear to whatever host the device was reaching (T-6391 review, blocking
 * 1). Requiring mqtts:// on both routes means every cross-route attempt
 * fails closed in the TLS handshake. */
static inline bool muse_mqtt_mobile_route_enabled(const char *lan_ssid,
                                                   const char *public_uri,
                                                   const char *lan_uri,
                                                   bool lan_ca_pinned)
{
    /* The LAN route must also pin the internal CA, so that fail-closed on
     * that route rests on this code, not on SDK verification defaults
     * (T-6391 round-2 review; moved here from the firmware so a host test
     * covers it). */
    return lan_ca_pinned && muse_mqtt_lan_ssid_valid(lan_ssid) &&
           muse_mqtt_public_uri_valid(public_uri) &&
           muse_mqtt_tls_uri_valid(lan_uri);
}

/* An incomplete mobile-route tuple preserves the existing LAN-only behavior.
 * Once enabled, an unavailable AP identity is distinct from "away": callers
 * can retain the pinned internal-CA route until association becomes visible. */
static inline muse_mqtt_route_t muse_mqtt_route_select(const char *lan_ssid,
                                                        const char *public_uri,
                                                        const char *lan_uri,
                                                        bool lan_ca_pinned,
                                                        bool ap_associated,
                                                        const uint8_t *ap_ssid,
                                                        size_t ap_ssid_len)
{
    if (!muse_mqtt_mobile_route_enabled(lan_ssid, public_uri, lan_uri, lan_ca_pinned)) {
        return MUSE_MQTT_ROUTE_LAN;
    }
    if (!ap_associated || !ap_ssid) return MUSE_MQTT_ROUTE_WAIT_AP;
    size_t lan_len = strlen(lan_ssid);
    if (lan_len == ap_ssid_len && !memcmp(lan_ssid, ap_ssid, lan_len)) {
        return MUSE_MQTT_ROUTE_LAN;
    }
    return MUSE_MQTT_ROUTE_PUBLIC;
}

/* The route to APPLY given the one in force and a fresh selection. An
 * unknown AP keeps the route in force (both routes are verified TLS, so
 * staying put never exposes anything; switching on no evidence would only
 * add a failed attempt). The caller applies a change only while the client
 * is disconnected, before esp-mqtt rebuilds the transport. */
static inline muse_mqtt_route_t muse_mqtt_route_next(muse_mqtt_route_t current,
                                                     muse_mqtt_route_t selected)
{
    if (selected == MUSE_MQTT_ROUTE_WAIT_AP) return current;
    return selected;
}

#endif
