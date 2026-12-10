/*
 * skin_test.c - offline checks for the third-party skin site client:
 * URL normalization and authlib-injector response parsing (no network).
 *
 *   gcc -std=c11 -Isrc tools/skin_test.c src/skinsite.c src/json.c src/http.c
 *       src/md5.c src/trace.c src/log.c -o build/skin_test.exe -lwinhttp
 */
#include "skinsite.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(bool ok, const char *what, const char *detail)
{
    if (ok) {
        printf("ok    %s\n", what);
    } else {
        printf("FAIL  %s %s\n", what, detail != NULL ? detail : "");
        failures++;
    }
}

static void site_case(const char *raw, const char *want_host, const char *want_base, bool want_ok)
{
    char host[192];
    char base[160];
    bool ok = skin_parse_site(raw, host, sizeof(host), base, sizeof(base));
    char label[256];
    char detail[512];

    _snprintf(label, sizeof(label), "site '%s'", raw);
    label[sizeof(label) - 1] = 0;
    if (!want_ok) {
        check(!ok, label, "(should be rejected)");
        return;
    }
    _snprintf(detail, sizeof(detail), "-> host='%s' base='%s'", host, base);
    detail[sizeof(detail) - 1] = 0;
    check(ok && strcmp(host, want_host) == 0 && strcmp(base, want_base) == 0, label, detail);
}

int main(void)
{
    char user[64];
    char uuid[64];
    char token[2048];
    char err[512];

    site_case("littleskin.cn", "littleskin.cn", "/api/yggdrasil", true);
    site_case("https://littleskin.cn", "littleskin.cn", "/api/yggdrasil", true);
    site_case("https://littleskin.cn/api/yggdrasil/", "littleskin.cn", "/api/yggdrasil", true);
    site_case("https://skin.example.com/custom", "skin.example.com", "/custom/api/yggdrasil", true);
    site_case("http://insecure.example.com", "", "", false);
    site_case("", "", "", false);

    /* a real LittleSkin-shaped success payload */
    {
        const char *ok_json =
            "{\"accessToken\":\"tok-123\",\"clientToken\":\"cli-1\","
            "\"availableProfiles\":[{\"id\":\"069a79f444e94726a5befca90e38aaf5\",\"name\":"
            "\"Notch\"}],"
            "\"selectedProfile\":{\"id\":\"069a79f444e94726a5befca90e38aaf5\",\"name\":\"Notch\"},"
            "\"user\":{\"id\":\"user-1\",\"email\":\"a@b.c\",\"username\":\"a@b.c\"}}";
        bool ok = skin_parse_auth(ok_json, user, sizeof(user), uuid, sizeof(uuid), token,
                                  sizeof(token), err, sizeof(err));
        check(ok && strcmp(user, "Notch") == 0, "auth success name", user);
        check(strcmp(uuid, "069a79f4-44e9-4726-a5be-fca90e38aaf5") == 0, "auth success uuid", uuid);
        check(strcmp(token, "tok-123") == 0, "auth success token", token);
    }

    /* a payload without selectedProfile still resolves via availableProfiles */
    {
        const char *flat = "{\"accessToken\":\"tok-9\",\"availableProfiles\":[{\"id\":"
                           "\"b50ad385829d3141a2167e7d7539ba7f\",\"name\":\"Steve\"}]}";
        bool ok = skin_parse_auth(flat, user, sizeof(user), uuid, sizeof(uuid), token,
                                  sizeof(token), err, sizeof(err));
        check(ok && strcmp(user, "Steve") == 0, "auth fallback name", user);
        check(strcmp(uuid, "b50ad385-829d-3141-a216-7e7d7539ba7f") == 0, "auth fallback uuid",
              uuid);
    }

    /* credential failure */
    {
        const char *bad = "{\"error\":\"ForbiddenOperationException\",\"errorMessage\":"
                          "\"Invalid credentials. Invalid username or password.\"}";
        bool ok = skin_parse_auth(bad, user, sizeof(user), uuid, sizeof(uuid), token,
                                  sizeof(token), err, sizeof(err));
        check(!ok, "auth failure rejected", NULL);
        check(strstr(err, "Invalid credentials") != NULL, "auth failure message", err);
    }

    printf("\n%s (%d failures)\n", failures == 0 ? "skin_test PASS" : "skin_test FAIL",
           failures);
    return failures == 0 ? 0 : 1;
}
