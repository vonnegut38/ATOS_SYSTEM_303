/* tests/web_host.c - WebATOS layout on the PC: page.html -> page.ppm (31.12.2026)
   web_host page.html out.ppm [width] [charset]: images next to the page are
   loaded and decoded as WEB.APP does (palette: the 6x6x6 cube). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "web.h"
#include "web_img.h"
static uint8_t *readf(const char *path, long *n)
{
    FILE *f = fopen(path, "rb"); uint8_t *d;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); d = malloc(*n + 1);
    if (fread(d, 1, *n, f) != (size_t)*n) { fclose(f); return 0; }
    fclose(f); return d;
}
int main(int argc, char **argv)
{
    static wpage_t p; static wimgref_t tab[WEB_IMG_MAX]; static uint8_t scratch[1 << 20], cssmem[1 << 20];
    uint8_t *src; long n; int W = argc > 3 ? atoi(argv[3]) : 620, H; uint32_t i;
    static uint32_t rgb[256]; uint16_t pal[236];
    void *mem = malloc(4u << 20); wsurf_t s;
    char dir[512]; const char *sl = strrchr(argv[1], '/');
    if (sl) { memcpy(dir, argv[1], (size_t)(sl - argv[1] + 1)); dir[sl - argv[1] + 1] = 0; } else dir[0] = 0;
    src = readf(argv[1], &n); if (!src) return 2;
    web_css_memory(cssmem, sizeof cssmem);
    web_page_init(&p, mem, 4u << 20);
    for (i = 0; i < 236; ++i) pal[i] = i < 216 ? (uint16_t)((i / 36 * 3) << 8 | (i / 6 % 6 * 3) << 4 | (i % 6 * 3)) : (uint16_t)((i - 216) * 0x111 / 2);
    pal[0] = 0x000; pal[1] = 0xfff;
    wimg_palette(pal, 236);
    p.img_on = 1;
    web_layout(&p, src, (uint32_t)n, (int16_t)W, argc > 4 ? argv[4] : 0, 0, 0, 0);
    /* the images, as the app does after the first layout */
    {   unsigned k, nt = 0;
        for (k = 0; k < p.nimgs && nt < WEB_IMG_MAX; ++k) {
            char path[1024]; long fn; uint8_t *d; int w, h, t;
            snprintf(path, sizeof path, "%s%s", dir, p.str + p.imgs[k].src);
            tab[nt].hash = p.imgs[k].hash; tab[nt].state = WIS_FAIL;
            d = readf(path, &fn);
            if (d && (t = wimg_probe(d, (uint32_t)fn, &w, &h)) && t != WIMG_OTHER) {
                if (p.imgs[k].w > 0 && p.imgs[k].h > 0) { w = p.imgs[k].w; h = p.imgs[k].h; }
                else if (p.imgs[k].w > 0) { h = h * p.imgs[k].w / w; w = p.imgs[k].w; }
                if (w > W - 24) { h = h * (W - 24) / w; w = W - 24; }
                tab[nt].pix = malloc((size_t)w * h); tab[nt].w = (uint16_t)w; tab[nt].h = (uint16_t)h;
                if (wimg_decode(d, (uint32_t)fn, tab[nt].pix, w, h, 1, scratch, sizeof scratch)) tab[nt].state = WIS_OK;
            }
            printf("img %s -> %s %dx%d\n", path, tab[nt].state == WIS_OK ? "ok" : "fail", tab[nt].w, tab[nt].h);
            ++nt;
        }
        p.imgtab = tab; p.nimgtab = (uint16_t)nt; p.maximgtab = WEB_IMG_MAX;
        web_layout(&p, src, (uint32_t)n, (int16_t)W, argc > 4 ? argv[4] : 0, 0, 0, 0);
    }
    printf("title '%s' height %d items %u glyphs %u links %u trunc %d images %u\n", p.title, p.height, p.nitems, p.nglyphs, p.nlinks, p.truncated, p.images);
    H = p.height > 2400 ? 2400 : p.height;
    s.w = W; s.h = H; s.pitch = W; s.pix = calloc((size_t)W * H, 1); s.cx0 = 0; s.cy0 = 0; s.cx1 = W; s.cy1 = H;
    web_draw_page(&s, &p, 0, 0, W, H, 0, 0);
    for (i = 0; i < 236; ++i) rgb[i] = ((pal[i] >> 8 & 15) * 17u) << 16 | ((pal[i] >> 4 & 15) * 17u) << 8 | (pal[i] & 15) * 17u;
    for (i = 0; i < 20; ++i) { uint16_t v = web_palette[i]; rgb[236 + i] = ((v >> 8 & 15) * 17u) << 16 | ((v >> 4 & 15) * 17u) << 8 | (v & 15) * 17u; }
    {   FILE *f = fopen(argv[2], "wb"); fprintf(f, "P6 %d %d 255\n", W, H);
        for (i = 0; i < (uint32_t)W * H; ++i) { uint32_t c = rgb[s.pix[i]]; fputc(c >> 16, f); fputc(c >> 8 & 255, f); fputc(c & 255, f); }
        fclose(f); }
    return 0;
}
