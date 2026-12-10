/* zip_test.c - mczip vs the real client jar: central directory, text entry and
 * one deflated PNG. */
#include "mczip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int ok, const char *what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failures++;
    }
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "26.3-Fabric 0.19.5.zip";
    McZip *z = mczip_open(path);
    char *version;
    int vi;
    int ti;
    unsigned char *png = NULL;
    size_t png_len = 0;
    int i;
    int pngs = 0;

    if (z == NULL) {
        printf("FAIL  open %s\n", path);
        return 1;
    }
    check(mczip_count(z) > 1000, "entry count");
    vi = mczip_find(z, "version.json");
    check(vi >= 0, "version.json found");
    version = vi >= 0 ? mczip_read_text(z, vi) : NULL;
    check(version != NULL && strstr(version, "\"id\"") != NULL, "version.json readable");
    if (version != NULL) {
        printf("      %.120s\n", version);
    }
    ti = mczip_find(z, "assets/minecraft/textures/block/stone.png");
    check(ti >= 0, "stone.png found");
    check(ti >= 0 && mczip_read(z, ti, &png, &png_len), "stone.png inflates");
    check(png_len > 8 && png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G',
          "stone.png is a PNG");
    free(png);
    /* every .png under textures/block must inflate: catches a broken inflate */
    for (i = 0; i < mczip_count(z) && pngs < 40; ++i) {
        const char *n = mczip_name(z, i);
        size_t ln = strlen(n);
        if (ln > 4 && strcmp(n + ln - 4, ".png") == 0 && strstr(n, "/textures/block/") != NULL) {
            unsigned char *b = NULL;
            size_t bl = 0;
            if (!mczip_read(z, i, &b, &bl) || bl < 8 || b[0] != 0x89) {
                printf("FAIL  inflate %s\n", n);
                failures++;
                free(b);
                break;
            }
            free(b);
            pngs++;
        }
    }
    check(pngs >= 40, "sample of 40 block PNGs inflates");
    free(version);
    mczip_close(z);
    printf("zip_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
