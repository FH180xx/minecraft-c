/*
 * cred_test.c - the encrypted credential store.
 *
 *   gcc -std=c11 -Isrc tools/cred_test.c src/credentials.c src/log.c src/trace.c
 *       -o build\cred_test.exe -lcrypt32
 */
#include "credentials.h"
#include "trace.h"

#include <stdio.h>
#include <stdlib.h>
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

static bool file_contains(const char *path, const char *needle)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    long size;
    bool found = false;
    if (f == NULL) {
        return false;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (char *)malloc((size_t)size + 1);
    if (buf != NULL && fread(buf, 1, (size_t)size, f) == (size_t)size) {
        buf[size] = 0;
        found = strstr(buf, needle) != NULL;
        free(buf);
    }
    fclose(f);
    return found;
}

int main(void)
{
    const char *path = "build\\cred_test.bin";
    Credentials in;
    Credentials out;
    char token[] = "eyJhbGciOiJIUzI1NiJ9.PLAINTEXT-SECRET-TOKEN.0123456789";

    trace_set_enabled(true);

    memset(&in, 0, sizeof(in));
    in.version = 1;
    in.source = 1;
    _snprintf(in.username, sizeof(in.username), "%s", "Steve");
    _snprintf(in.uuid, sizeof(in.uuid), "%s", "069a79f4-44e9-4726-a5be-fca90e38aaf5");
    _snprintf(in.xuid, sizeof(in.xuid), "%s", "2535400000000000");
    _snprintf(in.site, sizeof(in.site), "%s", "");
    _snprintf(in.token, sizeof(in.token), "%s", token);
    _snprintf(in.refresh, sizeof(in.refresh), "%s", "M.C504_REFRESH");

    cred_clear(path);
    check(!cred_exists(path), "no file before saving", NULL);
    check(cred_save(path, &in), "save encrypted credentials", NULL);
    check(cred_exists(path), "file written", NULL);

    /* the point of the exercise: no plaintext in the file */
    check(!file_contains(path, token), "token is not in the file in plain text", NULL);
    check(!file_contains(path, "Steve"), "username is not in the file either", NULL);
    check(!file_contains(path, "MCCRED01"), "blob magic is encrypted too", NULL);

    check(cred_load(path, &out), "load decrypts", NULL);
    check(strcmp(out.username, "Steve") == 0, "username round-trip", out.username);
    check(strcmp(out.token, token) == 0, "token round-trip", NULL);
    check(strcmp(out.uuid, in.uuid) == 0 && out.source == in.source, "uuid + source", NULL);
    check(strcmp(out.refresh, "M.C504_REFRESH") == 0, "refresh token", NULL);

    /* a tampered file must not decrypt into garbage */
    {
        FILE *f = fopen(path, "r+b");
        if (f != NULL) {
            unsigned char byte = 0;
            fseek(f, 40, SEEK_SET);
            if (fread(&byte, 1, 1, f) == 1) {
                byte ^= 0xFF;
                fseek(f, 40, SEEK_SET);
                fwrite(&byte, 1, 1, f);
            }
            fclose(f);
        }
        check(!cred_load(path, &out), "tampered blob is rejected", NULL);
    }

    cred_clear(path);
    check(!cred_exists(path), "signing out removes the file", NULL);
    check(!cred_load(path, &out), "loading a missing file fails cleanly", NULL);

    printf("\n%s (%d failures)\n", failures == 0 ? "cred_test PASS" : "cred_test FAIL", failures);
    return failures == 0 ? 0 : 1;
}
