/* Renders the HUD icons into build/icons.png for visual inspection.
 *
 *   gcc -std=c11 -Isrc tools/svgicon_test.c src/svgpath.c src/svgicon_paths.c \
 *       src/pngsave.c -o build/svgicon_test.exe
 *   build/svgicon_test.exe
 */
#include "pngsave.h"
#include "svgicon.h"
#include "svgpath.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void blend_px(unsigned char *dst, int x, int y, int w, unsigned char r, unsigned char g,
                     unsigned char b, unsigned char a)
{
    unsigned char *p = dst + ((size_t)y * w + x) * 4;
    float fa = (float)a / 255.0f;
    p[0] = (unsigned char)(p[0] * (1.0f - fa) + r * fa);
    p[1] = (unsigned char)(p[1] * (1.0f - fa) + g * fa);
    p[2] = (unsigned char)(p[2] * (1.0f - fa) + b * fa);
    p[3] = 255;
}

static void blit_icon(unsigned char *dst, int W, int x0, int y0, int size, int icon,
                      unsigned char r, unsigned char g, unsigned char b)
{
    unsigned char *buf = (unsigned char *)malloc((size_t)size * size * 4);
    int x;
    int y;
    if (buf == NULL || !svg_fill_path(svgicon_path(icon), size, buf)) {
        free(buf);
        return;
    }
    for (y = 0; y < size; ++y) {
        for (x = 0; x < size; ++x) {
            unsigned char a = buf[((size_t)y * size + x) * 4 + 3];
            if (a != 0) {
                blend_px(dst, x0 + x, y0 + y, W, r, g, b, a);
            }
        }
    }
    free(buf);
}

int main(void)
{
    const int W = 760;
    const int H = 340;
    unsigned char *img = (unsigned char *)malloc((size_t)W * H * 4);
    int i;
    if (img == NULL) {
        return 1;
    }
    for (i = 0; i < W * H; ++i) {
        img[i * 4 + 0] = 0x1E;
        img[i * 4 + 1] = 0x1F;
        img[i * 4 + 2] = 0x22;
        img[i * 4 + 3] = 255;
    }
    /* big previews */
    blit_icon(img, W, 24, 24, 200, ICON_HEART, 255, 255, 255);
    blit_icon(img, W, 264, 24, 200, ICON_DRUMSTICK, 255, 255, 255);
    /* HUD sizes on a card-like strip */
    {
        int sizes[] = {14, 16, 18, 20, 24, 28};
        int x = 520;
        int y = 30;
        for (i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])); ++i) {
            blit_icon(img, W, x, y, sizes[i], ICON_HEART, 255, 255, 255);
            blit_icon(img, W, x + 36, y, sizes[i], ICON_DRUMSTICK, 255, 255, 255);
            y += sizes[i] + 14;
        }
    }
    if (!png_save_rgba("build/icons.png", W, H, img)) {
        fprintf(stderr, "png save failed\n");
        free(img);
        return 1;
    }
    free(img);
    printf("wrote build/icons.png\n");
    return 0;
}
