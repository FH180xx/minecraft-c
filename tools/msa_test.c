/*
 * msa_test.c - offline end-to-end test of the Microsoft login chain.
 *
 * The HTTP transport is replaced with canned responses that use the real field
 * names of each endpoint, so the whole state machine runs without any network:
 *
 *   device code -> poll (pending, then success) -> Xbox Live -> XSTS ->
 *   Minecraft services -> profile
 *
 * Build: gcc -std=c11 -Isrc tools/msa_test.c src/msa.c src/json.c -o build/msa_test.exe
 */
#include "msa.h"

#include <stdio.h>
#include <string.h>

static int polls = 0;
static char seen_xbl[8192];
static char seen_xsts[8192];
static char seen_mc[8192];

static bool respond(HttpResult *out, int status, const char *body)
{
    size_t n = strlen(body) + 1;
    memset(out, 0, sizeof(*out));
    out->body = (char *)malloc(n);
    if (out->body == NULL) {
        return false;
    }
    memcpy(out->body, body, n);
    out->len = n - 1;
    out->status = status;
    return true;
}

static bool is_path(const wchar_t *path, const wchar_t *want)
{
    return path != NULL && wcscmp(path, want) == 0;
}

static void keep(char *dst, size_t cap, const char *src)
{
    if (src == NULL) {
        src = "";
    }
    _snprintf(dst, cap, "%s", src);
    dst[cap - 1] = 0;
}

static bool fake_post(const wchar_t *host, const wchar_t *path, const char *ctype,
                      const char *body, size_t len, const wchar_t *extra, HttpResult *out)
{
    (void)host;
    (void)ctype;
    (void)extra;
    (void)len;

    if (is_path(path, L"/oauth20_connect.srf")) {
        return respond(out, 200,
                       "{\"user_code\":\"TEST-CODE\",\"device_code\":\"dev-code-1\","
                       "\"verification_uri\":\"https://www.microsoft.com/link\","
                       "\"expires_in\":900,\"interval\":1,"
                       "\"message\":\"open a browser\"}");
    }
    if (is_path(path, L"/oauth20_token.srf")) {
        polls++;
        if (polls < 2) {
            return respond(out, 400,
                           "{\"error\":\"authorization_pending\",\"error_description\":"
                           "\"authorization request is still pending\"}");
        }
        return respond(out, 200,
                       "{\"token_type\":\"bearer\",\"expires_in\":86400,"
                       "\"scope\":\"service::user.auth.xboxlive.com::MBI_SSL\","
                       "\"access_token\":\"msa-access-token\","
                       "\"refresh_token\":\"refresh-1\",\"user_id\":\"user-1\"}");
    }
    if (is_path(path, L"/user/authenticate")) {
        keep(seen_xbl, sizeof(seen_xbl), body);
        return respond(out, 200,
                       "{\"Token\":\"xbl-token\",\"DisplayClaims\":{\"xui\":[{\"uhs\":"
                       "\"2535400000000000\"}]}}");
    }
    if (is_path(path, L"/xsts/authorize")) {
        keep(seen_xsts, sizeof(seen_xsts), body);
        return respond(out, 200,
                       "{\"Token\":\"xsts-token\",\"DisplayClaims\":{\"xui\":[{\"uhs\":"
                       "\"2535400000000000\"}]}}");
    }
    if (is_path(path, L"/authentication/login_with_xbox")) {
        keep(seen_mc, sizeof(seen_mc), body);
        return respond(out, 200,
                       "{\"username\":\"069a79f444e94726a5befca90e38aaf5\","
                       "\"access_token\":\"minecraft-token\",\"token_type\":\"Bearer\","
                       "\"expires_in\":86400}");
    }
    return respond(out, 404, "{\"error\":\"unexpected\"}");
}

static bool fake_get(const wchar_t *host, const wchar_t *path, const wchar_t *extra,
                     HttpResult *out)
{
    (void)host;
    if (is_path(path, L"/minecraft/profile")) {
        if (extra == NULL || wcsstr(extra, L"Authorization: Bearer minecraft-token") == NULL) {
            return respond(out, 401, "{\"error\":\"unauthorized\"}");
        }
        return respond(out, 200,
                       "{\"id\":\"069a79f444e94726a5befca90e38aaf5\",\"name\":\"TestSteve\","
                       "\"skins\":[],\"capes\":[]}");
    }
    return respond(out, 404, "{}");
}

int main(void)
{
    static MsaHttpOps ops;
    MsaSession session;
    MsaSnapshot snap;
    int waited = 0;
    int failures = 0;
    bool done = false;

    ops.post = fake_post;
    ops.get = fake_get;

    msa_init(&session);
    msa_set_http_ops(&ops);
    if (!msa_begin(&session)) {
        printf("FAIL  msa_begin refused to start\n");
        return 1;
    }

    while (waited < 200) {
        msa_snapshot(&session, &snap);
        if (snap.phase == MSA_SUCCESS || snap.phase == MSA_FAILED ||
            snap.phase == MSA_CANCELLED) {
            done = true;
            break;
        }
        Sleep(100);
        waited++;
    }

    if (!done) {
        printf("FAIL  chain did not finish within 20s (phase=%s)\n", msa_phase_text(snap.phase));
        failures++;
    }
    if (snap.phase != MSA_SUCCESS) {
        printf("FAIL  final phase %s: %s\n", msa_phase_text(snap.phase), snap.error);
        failures++;
    } else {
        printf("ok    final phase %s\n", msa_phase_text(snap.phase));
    }

#define CHECK(cond, label)                                                  \
    do {                                                                    \
        if (cond) {                                                         \
            printf("ok    %s\n", label);                                    \
        } else {                                                            \
            printf("FAIL  %s\n", label);                                    \
            failures++;                                                     \
        }                                                                   \
    } while (0)

    CHECK(polls >= 2, "polled the token endpoint until authorized");
    CHECK(strcmp(snap.user_code, "TEST-CODE") == 0, "device code propagated to the UI");
    CHECK(strcmp(snap.username, "TestSteve") == 0, "profile name reached the account");
    CHECK(strcmp(snap.uuid, "069a79f444e94726a5befca90e38aaf5") == 0, "profile uuid reached the account");
    CHECK(strcmp(snap.mc_token, "minecraft-token") == 0, "minecraft token stored");
    CHECK(strstr(seen_xbl, "\"RpsTicket\":\"d=msa-access-token\"") != NULL,
          "xbox live request carries the MSA ticket");
    CHECK(strstr(seen_xbl, "\"SiteName\":\"user.auth.xboxlive.com\"") != NULL,
          "xbox live request uses the documented site name");
    CHECK(strstr(seen_xsts, "\"SandboxId\":\"RETAIL\"") != NULL, "xsts request is RETAIL");
    CHECK(strstr(seen_xsts, "\"RelyingParty\":\"rp://api.minecraftservices.com/\"") != NULL,
          "xsts relying party is minecraft services");
    CHECK(strstr(seen_mc, "\"identityToken\":\"XBL3.0 x=2535400000000000;xsts-token\"") != NULL,
          "minecraft login uses XBL3.0 x=<uhs>;<token>");

    msa_shutdown(&session);
    printf("\n%s (%d failures)\n", failures == 0 ? "msa_test PASS" : "msa_test FAIL", failures);
    return failures == 0 ? 0 : 1;
}
