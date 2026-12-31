#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "web.h"
#include "web_img.h"
extern uint8_t *wimg_test_rgb;
int main(int argc, char **argv)
{
    FILE *f = fopen(argv[1], "rb"); long n; uint8_t *d; int w, h, t; static uint8_t scratch[1 << 20]; uint16_t pal[216]; unsigned i;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET); d = malloc(n); if (fread(d, 1, n, f) != (size_t)n) return 3; fclose(f);
    t = wimg_probe(d, (uint32_t)n, &w, &h);
    for (i = 0; i < 216; ++i) pal[i] = (uint16_t)((i / 36 * 3) << 8 | (i / 6 % 6 * 3) << 4 | (i % 6 * 3));
    wimg_palette(pal, 216);
    if (argc > 3) { w = atoi(argv[3]); h = atoi(argv[4]); }
    {   uint8_t *out = malloc((size_t)w * h); int ok;
        wimg_test_rgb = calloc((size_t)w * h, 4);
        ok = wimg_decode(d, (uint32_t)n, out, w, h, 0, scratch, sizeof scratch);
        printf("type %d %dx%d ok %d\n", t, w, h, ok);
        f = fopen(argv[2], "wb"); fprintf(f, "P6 %d %d 255\n", w, h);
        for (i = 0; i < (unsigned)(w * h); ++i) { fputc(wimg_test_rgb[i * 4], f); fputc(wimg_test_rgb[i * 4 + 1], f); fputc(wimg_test_rgb[i * 4 + 2], f); }
        fclose(f);
        f = fopen("dither.ppm", "wb"); fprintf(f, "P6 %d %d 255\n", w, h);
        for (i = 0; i < (unsigned)(w * h); ++i) { uint16_t v = pal[out[i]]; fputc((v >> 8) * 17, f); fputc((v >> 4 & 15) * 17, f); fputc((v & 15) * 17, f); }
        fclose(f);
    }
    return 0;
}
