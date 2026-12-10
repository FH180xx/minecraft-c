/*
 * json_test.c - offline check of the tiny JSON reader against the exact
 * response shapes of the Microsoft / Xbox / Minecraft endpoints.
 *
 *   gcc -std=c11 -Isrc tools/json_test.c src/json.c -o build/json_test.exe
 */
#include "json.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void expect_str(const char *json, const char *key, const char *want)
{
    char got[512];
    bool ok = json_string(json, key, got, sizeof(got));
    if (!ok || strcmp(got, want) != 0) {
        printf("FAIL  %-22s want '%s' got '%s' (found=%d)\n", key, want, got, (int)ok);
        failures++;
    } else {
        printf("ok    %-22s '%s'\n", key, got);
    }
}

static void expect_num(const char *json, const char *key, double want)
{
    double got = 0.0;
    bool ok = json_number(json, key, &got);
    if (!ok || got != want) {
        printf("FAIL  %-22s want %.0f got %.0f (found=%d)\n", key, want, got, (int)ok);
        failures++;
    } else {
        printf("ok    %-22s %.0f\n", key, got);
    }
}

static void expect_missing(const char *json, const char *key)
{
    char got[64];
    if (json_string(json, key, got, sizeof(got))) {
        printf("FAIL  %-22s should be absent, got '%s'\n", key, got);
        failures++;
    } else {
        printf("ok    %-22s absent\n", key);
    }
}

int main(void)
{
    /* login.live.com/oauth20_connect.srf */
    const char *device =
        "{\"user_code\":\"H7QK-4M2P\",\"device_code\":\"M.C524_BAY.2.7.UwF1AA\","
        "\"verification_uri\":\"https://www.microsoft.com/link\",\"expires_in\":900,"
        "\"interval\":5,\"message\":\"To sign in, use a web browser to open ...\"}";
    /* login.live.com/oauth20_token.srf (success and the pending case) */
    const char *token =
        "{\"token_type\":\"bearer\",\"expires_in\":86400,\"scope\":\"service::user.auth.xboxlive.com::"
        "MBI_SSL\",\"access_token\":\"EwBwA8l6BAAU...AA==\",\"refresh_token\":\"M.R3_BAY.a1b2c3\","
        "\"user_id\":\"b0a1c2\"}";
    const char *pending =
        "{\"error\":\"authorization_pending\",\"error_description\":\"The authorization request is "
        "still pending. Please try again.\"}";
    /* user.auth.xboxlive.com/user/authenticate + xsts.auth.xboxlive.com */
    const char *xbl =
        "{\"IssueInstant\":\"2024-05-01T10:00:00.0000000Z\",\"NotAfter\":\"2024-05-15T10:00:00.0000000Z\","
        "\"Token\":\"eyJhbGciOiJSUzI1NiJ9.xbox.token\",\"DisplayClaims\":{\"xui\":[{\"uhs\":\"2535"
        "400000000000\"}]}}";
    const char *xerr =
        "{\"Identity\":\"0\",\"XErr\":2148916233,\"Message\":\"\",\"Redirect\":\"https://start.ui."
        "xboxlive.com/AddChildToFamily\"}";
    /* api.minecraftservices.com */
    const char *mc =
        "{\"username\":\"0123456789abcdef0123456789abcdef\",\"access_token\":\"eyJhbGciOiJIUzI1NiJ9."
        "mc.token\",\"token_type\":\"Bearer\",\"expires_in\":86400}";
    const char *profile =
        "{\"id\":\"069a79f444e94726a5befca90e38aaf5\",\"name\":\"Steve\",\"skins\":[{\"id\":\"x\","
        "\"state\":\"ACTIVE\"}],\"capes\":[]}";
    const char *escaped = "{\"name\":\"Steve \\\"the\\\" Stev\\u00e9\"}";

    expect_str(device, "user_code", "H7QK-4M2P");
    expect_str(device, "device_code", "M.C524_BAY.2.7.UwF1AA");
    expect_str(device, "verification_uri", "https://www.microsoft.com/link");
    expect_num(device, "expires_in", 900);
    expect_num(device, "interval", 5);

    expect_str(token, "access_token", "EwBwA8l6BAAU...AA==");
    expect_str(token, "refresh_token", "M.R3_BAY.a1b2c3");
    expect_num(token, "expires_in", 86400);

    expect_str(pending, "error", "authorization_pending");
    expect_missing(pending, "access_token");

    expect_str(xbl, "Token", "eyJhbGciOiJSUzI1NiJ9.xbox.token");
    expect_str(xbl, "uhs", "2535400000000000");

    expect_num(xerr, "XErr", 2148916233.0);

    expect_str(mc, "username", "0123456789abcdef0123456789abcdef");
    expect_str(mc, "access_token", "eyJhbGciOiJIUzI1NiJ9.mc.token");

    expect_str(profile, "id", "069a79f444e94726a5befca90e38aaf5");
    expect_str(profile, "name", "Steve");

    expect_str(escaped, "name", "Steve \"the\" Stev\u00e9");

    printf("\n%s (%d failures)\n", failures == 0 ? "json_test PASS" : "json_test FAIL", failures);
    return failures == 0 ? 0 : 1;
}
