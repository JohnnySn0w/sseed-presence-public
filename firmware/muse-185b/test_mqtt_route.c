/* Host unit test for muse_mqtt_route.h (T-6391). SSIDs here are invented
 * examples, never real network names. */
#include <stdio.h>
#include <string.h>

#include "muse_mqtt_route.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define HOME "ExampleHomeAP"
#define AWAY "ExampleCafeAP"
#define PUB "mqtts://broker.example.test:8883"
#define LAN_TLS "mqtts://192.0.2.10:8883"
#define LAN_CLEAR "mqtt://192.0.2.10:1883"

static muse_mqtt_route_t route_lan(const char *home, const char *public_uri, const char *lan_uri,
                                   bool associated, const char *current)
{
    return muse_mqtt_route_select(home, public_uri, lan_uri, true, associated,
                                  (const uint8_t *)current,
                                  current ? strlen(current) : 0);
}

static muse_mqtt_route_t route(const char *home, const char *public_uri,
                               bool associated, const char *current)
{
    return route_lan(home, public_uri, LAN_TLS, associated, current);
}

static void incomplete_tuple_is_compatible_lan_only(void)
{
    CHECK(route("", "", false, NULL) == MUSE_MQTT_ROUTE_LAN);
    CHECK(route(HOME, "", true, AWAY) == MUSE_MQTT_ROUTE_LAN);
    CHECK(route("", PUB, true, AWAY) == MUSE_MQTT_ROUTE_LAN);
}

/* T-6391 review, blocking 1: with a clear-text LAN URI the mobile route must
 * stay off, whatever the SSID, so no attempt can ever carry the CONNECT in
 * the clear to the wrong host. */
static void clear_text_lan_uri_disables_mobile_route(void)
{
    CHECK(!muse_mqtt_mobile_route_enabled(HOME, PUB, LAN_CLEAR, true));
    CHECK(route_lan(HOME, PUB, LAN_CLEAR, true, AWAY) == MUSE_MQTT_ROUTE_LAN);
    CHECK(route_lan(HOME, PUB, LAN_CLEAR, false, NULL) == MUSE_MQTT_ROUTE_LAN);
    CHECK(route_lan(HOME, PUB, "", true, AWAY) == MUSE_MQTT_ROUTE_LAN);
    CHECK(route_lan(HOME, PUB, NULL, true, AWAY) == MUSE_MQTT_ROUTE_LAN);
    CHECK(muse_mqtt_mobile_route_enabled(HOME, PUB, LAN_TLS, true));
    CHECK(route_lan(HOME, PUB, LAN_TLS, true, AWAY) == MUSE_MQTT_ROUTE_PUBLIC);
}

/* T-6391 round 2: without a pinned LAN CA the mobile route stays off, so
 * fail-closed on the LAN route never rests on SDK verification defaults. */
static void missing_lan_ca_disables_mobile_route(void)
{
    CHECK(!muse_mqtt_mobile_route_enabled(HOME, PUB, LAN_TLS, false));
    CHECK(muse_mqtt_route_select(HOME, PUB, LAN_TLS, false, true,
                                 (const uint8_t *)AWAY, strlen(AWAY)) == MUSE_MQTT_ROUTE_LAN);
    CHECK(muse_mqtt_route_select(HOME, PUB, LAN_TLS, false, false, NULL, 0) == MUSE_MQTT_ROUTE_LAN);
}

static void exact_home_match_uses_lan(void)
{
    CHECK(route(HOME, PUB, true, HOME) == MUSE_MQTT_ROUTE_LAN);
    CHECK(route(HOME, PUB, true, "examplehomeap") == MUSE_MQTT_ROUTE_PUBLIC);
    CHECK(route(HOME, PUB, true, HOME "-guest") == MUSE_MQTT_ROUTE_PUBLIC);
}

static void away_and_missing_ap_are_distinct(void)
{
    CHECK(route(HOME, PUB, true, AWAY) == MUSE_MQTT_ROUTE_PUBLIC);
    CHECK(route(HOME, PUB, false, NULL) == MUSE_MQTT_ROUTE_WAIT_AP);
}

/* An unknown AP keeps the route in force; a known one decides. */
static void next_route_keeps_current_without_evidence(void)
{
    CHECK(muse_mqtt_route_next(MUSE_MQTT_ROUTE_LAN, MUSE_MQTT_ROUTE_WAIT_AP) == MUSE_MQTT_ROUTE_LAN);
    CHECK(muse_mqtt_route_next(MUSE_MQTT_ROUTE_PUBLIC, MUSE_MQTT_ROUTE_WAIT_AP) == MUSE_MQTT_ROUTE_PUBLIC);
    CHECK(muse_mqtt_route_next(MUSE_MQTT_ROUTE_LAN, MUSE_MQTT_ROUTE_PUBLIC) == MUSE_MQTT_ROUTE_PUBLIC);
    CHECK(muse_mqtt_route_next(MUSE_MQTT_ROUTE_PUBLIC, MUSE_MQTT_ROUTE_LAN) == MUSE_MQTT_ROUTE_LAN);
}

/* T-6391 review, blocking 2 + port: only mqtts://host:port with an explicit
 * port passes, so esp-mqtt's URI parse cannot fail and no port is inherited. */
static void tls_uri_is_strict(void)
{
    CHECK(muse_mqtt_tls_uri_valid("mqtts://echo.example.test:8883"));
    CHECK(muse_mqtt_tls_uri_valid("mqtts://192.0.2.10:1"));
    CHECK(muse_mqtt_tls_uri_valid("mqtts://a:65535"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://echo.example.test"));       /* no port */
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://echo.example.test:"));      /* empty port */
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://echo.example.test:0"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://echo.example.test:65536"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://echo.example.test:123456"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://echo.example.test:88a3"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://echo.example.test:8883/path"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://user:pw@echo.example.test:8883"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://:8883"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://.example.test:8883"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://example.test-:8883"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://exa mple.test:8883"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://[2001:db8::1]:8883"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtt://echo.example.test:1883"));
    CHECK(!muse_mqtt_tls_uri_valid("MQTTS://echo.example.test:8883"));
    CHECK(!muse_mqtt_tls_uri_valid("mqtts://"));
    CHECK(!muse_mqtt_tls_uri_valid(""));
    CHECK(!muse_mqtt_tls_uri_valid(NULL));
}

static void input_boundaries_are_bounded(void)
{
    char ssid32[MUSE_MQTT_LAN_SSID_MAX + 1];
    memset(ssid32, 's', sizeof(ssid32) - 1);
    ssid32[sizeof(ssid32) - 1] = 0;
    CHECK(muse_mqtt_lan_ssid_valid(ssid32));
    CHECK(route(ssid32, PUB, true, ssid32) == MUSE_MQTT_ROUTE_LAN);
    char ssid33[MUSE_MQTT_LAN_SSID_MAX + 2];
    memset(ssid33, 's', sizeof(ssid33) - 1);
    ssid33[sizeof(ssid33) - 1] = 0;
    CHECK(!muse_mqtt_lan_ssid_valid(ssid33));

    /* Longest URI that fits the 96-byte store: "mqtts://" + host + ":8883". */
    char uri95[MUSE_MQTT_URI_CAP];
    memcpy(uri95, "mqtts://", 8);
    size_t hl = sizeof(uri95) - 1 - 8 - 5;
    memset(uri95 + 8, 'h', hl);
    memcpy(uri95 + 8 + hl, ":8883", 5);
    uri95[sizeof(uri95) - 1] = 0;
    CHECK(strlen(uri95) == MUSE_MQTT_URI_CAP - 1);
    CHECK(muse_mqtt_public_uri_valid(uri95));
    char uri96[MUSE_MQTT_URI_CAP + 1];
    memcpy(uri96, "mqtts://h", 9);
    memset(uri96 + 9, 'h', sizeof(uri96) - 1 - 9 - 5);
    memcpy(uri96 + sizeof(uri96) - 1 - 5, ":8883", 5);
    uri96[sizeof(uri96) - 1] = 0;
    CHECK(strlen(uri96) == MUSE_MQTT_URI_CAP);
    CHECK(!muse_mqtt_public_uri_valid(uri96));
}

int main(void)
{
    incomplete_tuple_is_compatible_lan_only();
    clear_text_lan_uri_disables_mobile_route();
    missing_lan_ca_disables_mobile_route();
    exact_home_match_uses_lan();
    away_and_missing_ap_are_distinct();
    next_route_keeps_current_without_evidence();
    tls_uri_is_strict();
    input_boundaries_are_bounded();
    printf(fails ? "mqtt route: %d failures\n" : "mqtt route: ok\n", fails);
    return fails != 0;
}
