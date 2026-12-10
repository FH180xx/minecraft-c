/*
 * mask_test.c - the privacy rules for account identifiers:
 *   · access token: only the first and last character survive
 *   · UUID: same treatment (it identifies the account just as well)
 *   · XUID: same
 *   · no full secret may appear in the copied report either
 *
 *   gcc -std=c11 -Isrc tools/mask_test.c src/launcher.c -o build/mask_test.exe
 */
#include "launcher.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(int ok, const char *what, const char *detail)
{
    if (ok) {
        printf("ok    %s\n", what);
    } else {
        printf("FAIL  %s  %s\n", what, detail != NULL ? detail : "");
        failures++;
    }
}

int main(void)
{
    LoginInfo li;
    char token[1100];
    char uuid[1100];
    char report[4096];
    const char *full_token = "EwDYA+pvBAAUKods63Ys1fGlwiccIFJ";
    const char *full_uuid = "069a79f4-44e9-4726-a5be-fca90e38aaf5";
    const char *full_xuid = "2535400000000000";

    memset(&li, 0, sizeof(li));
    li.has_token = true;
    li.has_uuid = true;
    li.has_xuid = true;
    li.has_username = true;
    li.has_user_type = true;
    _snprintf(li.access_token, sizeof(li.access_token), "%s", full_token);
    _snprintf(li.uuid, sizeof(li.uuid), "%s", full_uuid);
    _snprintf(li.xuid, sizeof(li.xuid), "%s", full_xuid);
    _snprintf(li.username, sizeof(li.username), "%s", "Steve");
    _snprintf(li.user_type, sizeof(li.user_type), "%s", "msa");

    launcher_token_masked(&li, token, sizeof(token));
    check(strcmp(token, "E…J") == 0, "token keeps only first+last character", token);
    launcher_uuid_masked(&li, uuid, sizeof(uuid));
    check(strcmp(uuid, "0…5") == 0, "uuid keeps only first+last character", uuid);

    secret_mask(full_xuid, token, sizeof(token));
    check(strcmp(token, "2…0") == 0, "xuid keeps only first+last character", token);

    launcher_report(&li, report, sizeof(report));
    check(strstr(report, full_token) == NULL, "report never contains the full token", NULL);
    check(strstr(report, full_uuid) == NULL, "report never contains the full uuid", report);
    check(strstr(report, full_xuid) == NULL, "report never contains the full xuid", NULL);
    check(strstr(report, "E…J") != NULL, "report shows the masked token", NULL);

    /* a token shorter than three characters cannot be masked meaningfully */
    secret_mask("ab", token, sizeof(token));
    check(strcmp(token, "••") == 0, "short values are fully hidden", token);
    secret_mask("", token, sizeof(token));
    check(strcmp(token, "（未提供）") == 0, "empty values say so", token);

    printf("\n%s (%d failures)\n", failures == 0 ? "mask_test PASS" : "mask_test FAIL", failures);
    return failures == 0 ? 0 : 1;
}
