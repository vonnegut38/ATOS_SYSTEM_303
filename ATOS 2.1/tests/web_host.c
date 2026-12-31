/* tests/web_host.c - WEB.APP layout on the PC: page.html -> page.ppm (31.12.2026) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "web.h"
int main(int argc, char **argv)
{
    static wpage_t p; FILE *f; uint8_t *src; long n; int W = argc > 3 ? atoi(argv[3]) : 620, H; uint32_t i;
    static uint32_t rgb[256];
    void *mem = malloc(4u << 20); wsurf_t s;
    f = fopen(argv[1], "rb"); if (!f) return 2;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET); src = malloc(n + 1); fread(src, 1, n, f); fclose(f);
    web_page_init(&p, mem, 4u << 20);
    { static uint8_t cssmem[1<<20]; web_css_memory(cssmem, sizeof cssmem); }
    web_layout(&p, src, (uint32_t)n, (int16_t)W, argc > 4 ? argv[4] : 0, 0, 0, 0);
    printf("title '%s' height %d items %u glyphs %u links %u trunc %d images %u\n", p.title, p.height, p.nitems, p.nglyphs, p.nlinks, p.truncated, p.images);
    H = p.height > 2400 ? 2400 : p.height;
    s.w = W; s.h = H; s.pitch = W; s.pix = calloc((size_t)W * H, 1); s.cx0 = 0; s.cy0 = 0; s.cx1 = W; s.cy1 = H;
    web_draw_page(&s, &p, 0, 0, W, H, 0, 0);
    rgb[0] = 0; rgb[1] = 0xffffff;
    for (i = 0; i < 20; ++i) { uint16_t v = web_palette[i]; rgb[236 + i] = ((v >> 8 & 15) * 17u) << 16 | ((v >> 4 & 15) * 17u) << 8 | (v & 15) * 17u; }
    f = fopen(argv[2], "wb"); fprintf(f, "P6 %d %d 255\n", W, H);
    for (i = 0; i < (uint32_t)W * H; ++i) { uint32_t c = rgb[s.pix[i]]; fputc(c >> 16, f); fputc(c >> 8 & 255, f); fputc(c & 255, f); }
    fclose(f);
    return 0;
}
