/* web_img.h - GIF / PNG / JPEG for WebATOS (31.12.2026, stage C).
 *
 * The decoders hand out source rows (RGB + alpha) to a sink that scales them
 * (nearest neighbour) to the size the page wants and dithers them (ordered,
 * 4x4 Bayer) to the palette in use: the result is an 8 bpp bitmap, ready to
 * copy into the window.  Nothing at full resolution is kept in memory.
 * Supported: GIF (87a/89a, first frame, transparency, interlace), PNG (all
 * colour types, 1-16 bit, not interlaced), JPEG baseline (Huffman, 1 or 3
 * components, any sampling, restart markers).  Progressive JPEG, interlaced
 * PNG, WebP, SVG: not (yet) - the page keeps the placeholder.
 */
#ifndef WEB_IMG_H
#define WEB_IMG_H
#include <stdint.h>

enum { WIMG_NONE, WIMG_GIF, WIMG_PNG, WIMG_JPEG, WIMG_OTHER };
/* type and natural size from the first bytes; 0 = not an image we can decode */
int wimg_probe(const uint8_t *d, uint32_t n, int *w, int *h);
/* the palette in use: 0xRGB entries 0..count-1 (WebATOS passes 236) */
void wimg_palette(const uint16_t *pal, unsigned count);
/* decode into out[dw*dh]; scratch for tables and row buffers (>= 256 KB).
   bg = palette index for transparent pixels.  1 ok, 0 broken or unsupported */
int wimg_decode(const uint8_t *d, uint32_t n, uint8_t *out, int dw, int dh, uint8_t bg, void *scratch, uint32_t scratch_bytes);
#endif
