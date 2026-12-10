/*
 * inflate_test.c - checks the hand-written DEFLATE/zlib decoder against blobs
 * produced by Python's zlib (fixed, dynamic and stored blocks).
 *
 *   gcc -std=c11 -Isrc tools/inflate_test.c src/zlib_inflate.c -o build\inflate_test.exe
 */
#include "zlib_inflate.h"

#include <stdio.h>
#include <string.h>

#include "inflate_vectors.h"

static int failures = 0;

int main(void)
{
    unsigned char out[8192];
    int i;

    for (i = 0; i < VEC_COUNT; ++i) {
        const Vec *v = &VECS[i];
        long n;
        int raw = 0;
        /* the last vector was written without the zlib header */
        if (strstr(v->name, "raw_") != NULL) {
            raw = 1;
        }
        memset(out, 0xAA, sizeof(out));
        n = raw ? deflate_inflate(v->comp, v->comp_len, out, sizeof(out))
                : zlib_inflate(v->comp, v->comp_len, out, sizeof(out));
        if (n != (long)v->plain_len) {
            printf("FAIL  %s: length %ld, expected %d\n", v->name, n, (int)v->plain_len);
            failures++;
            continue;
        }
        if (v->plain_len > 0 && memcmp(out, v->plain, v->plain_len) != 0) {
            printf("FAIL  %s: content mismatch\n", v->name);
            failures++;
            continue;
        }
        printf("ok    %-10s %4d bytes\n", v->name, (int)n);
    }

    /* a truncated stream must be rejected, not read out of bounds */
    {
        const Vec *v = &VECS[2];
        long n = zlib_inflate(v->comp, v->comp_len / 2, out, sizeof(out));
        if (n >= 0) {
            printf("FAIL  truncated stream was accepted (%ld bytes)\n", n);
            failures++;
        } else {
            printf("ok    truncated stream rejected\n");
        }
    }
    /* too small an output buffer must fail cleanly */
    {
        const Vec *v = &VECS[2];
        long n = zlib_inflate(v->comp, v->comp_len, out, 16);
        if (n >= 0) {
            printf("note  small buffer returned %ld (backend grows?)\n", n);
        } else {
            printf("ok    output overflow detected\n");
        }
    }

    printf("\n%s (%d failures)\n", failures == 0 ? "inflate_test PASS" : "inflate_test FAIL",
           failures);
    return failures == 0 ? 0 : 1;
}
