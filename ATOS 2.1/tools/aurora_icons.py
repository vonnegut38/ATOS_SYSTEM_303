#!/usr/bin/env python3
"""AURORA - icon set for ATOS in the soft silver / steel-blue look.

Every icon is drawn as vector shapes at 4x (192 px), shaded with vertical
gradients, a thin darker outline and a soft gloss, then reduced to the 48 px
master.  ATOS masks icons at 1 bit, so semi-transparent edge pixels are
pre-blended with the wallpaper's mid tone instead of being left translucent.

draw_all() -> {name: RGBA 48x48};  "<name>_C" variants are the deeper-toned
versions the system uses for the selected / pressed state.
"""
import math
from PIL import Image, ImageDraw, ImageFilter, ImageChops, ImageEnhance

S = 192                     # working size (4x)
OUT = 48

# ---- palette of the look ------------------------------------------------------
SILVER = ((248, 250, 252), (186, 194, 205), (104, 114, 130))
STEEL = ((176, 214, 244), (84, 138, 198), (46, 86, 138))
DEEP = ((112, 160, 220), (38, 78, 140), (26, 52, 98))
SLATE = ((112, 124, 142), (48, 56, 70), (28, 32, 42))
PAPER = ((255, 255, 255), (226, 232, 240), (130, 140, 156))
SKY = ((200, 228, 250), (130, 180, 228), (70, 116, 170))
RED = ((236, 128, 116), (176, 58, 52), (110, 32, 30))
GREEN = ((164, 214, 150), (74, 146, 82), (40, 90, 48))
AMBER = ((250, 222, 150), (214, 160, 64), (130, 92, 30))
EDGE_BG = (88, 112, 142)    # wallpaper mid tone for 1-bit edge blending


def new():
    return Image.new("RGBA", (S, S), (0, 0, 0, 0))


def mask_of(fn):
    m = Image.new("L", (S, S), 0)
    fn(ImageDraw.Draw(m))
    return m


def gradient(top, bottom, box=(0, 0, S, S), angle=0):
    x0, y0, x1, y1 = box
    g = Image.new("RGBA", (S, S))
    px = g.load()
    h = max(1, y1 - y0)
    w = max(1, x1 - x0)
    for y in range(S):
        for x in range(S):
            if angle:
                t = ((x - x0) / w * 0.35 + (y - y0) / h * 0.65)
            else:
                t = (y - y0) / h
            t = 0.0 if t < 0 else 1.0 if t > 1 else t
            px[x, y] = tuple(int(top[i] + (bottom[i] - top[i]) * t) for i in range(3)) + (255,)
    return g


_GCACHE = {}


def grad(top, bottom, box, angle=0):
    k = (top, bottom, box, angle)
    if k not in _GCACHE:
        _GCACHE[k] = gradient(top, bottom, box, angle)
    return _GCACHE[k]


def bbox(m):
    b = m.getbbox()
    return b if b else (0, 0, S, S)


def paint(img, m, scheme, outline=6, gloss=True, angle=0):
    """Fill mask m with the scheme's gradient, outline it, add a top gloss."""
    top, bottom, line = scheme
    b = bbox(m)
    if outline:
        grow = m.filter(ImageFilter.MaxFilter(outline * 2 + 1))
        img.paste(Image.new("RGBA", (S, S), line + (255,)), (0, 0), grow)
    img.paste(grad(top, bottom, b, angle), (0, 0), m)
    if gloss:
        x0, y0, x1, y1 = b
        gm = mask_of(lambda d: d.ellipse((x0 - (x1 - x0) * 0.3, y0 - (y1 - y0) * 0.75,
                                          x1 + (x1 - x0) * 0.3, y0 + (y1 - y0) * 0.45), fill=70))
        gm = ImageChops.multiply(gm, m)
        img.paste(Image.new("RGBA", (S, S), (255, 255, 255, 255)), (0, 0),
                  ImageChops.multiply(gm, m.point(lambda v: 255 if v else 0)))
    return img


def overlay(img, m, color, alpha=255):
    a = m.point(lambda v: v * alpha // 255)
    img.paste(Image.new("RGBA", (S, S), color + (255,)), (0, 0), a)
    return img


def rr(box, r):
    return lambda d: d.rounded_rectangle(box, r, fill=255)


def ell(box):
    return lambda d: d.ellipse(box, fill=255)


def poly(pts):
    return lambda d: d.polygon(pts, fill=255)


def stroke(img, pts, color, width, joint=True):
    d = ImageDraw.Draw(img)
    d.line(pts, fill=color + (255,), width=width, joint="curve" if joint else None)
    r = width // 2
    for p in (pts[0], pts[-1]):
        d.ellipse((p[0] - r, p[1] - r, p[0] + r, p[1] + r), fill=color + (255,))


def text_lines(img, x0, x1, y0, n, step, color, width=7):
    d = ImageDraw.Draw(img)
    for i in range(n):
        y = y0 + i * step
        xe = x1 if i % 3 != 2 else x0 + (x1 - x0) * 0.6
        d.rounded_rectangle((x0, y, xe, y + width), 3, fill=color + (255,))


def contact_shadow(img, box):
    """Soft floor shadow; becomes a solid dark ellipse after the 1-bit mask, so
    it is kept small and dark-slate."""
    m = mask_of(ell(box)).filter(ImageFilter.GaussianBlur(6))
    shadow = Image.new("RGBA", (S, S), (30, 38, 52, 0))
    shadow.putalpha(m.point(lambda v: v * 150 // 255))
    base = shadow
    base.alpha_composite(img)
    return base

# ---- building blocks ------------------------------------------------------------


def doc_sheet(img, scheme=PAPER, box=(40, 14, 152, 178), fold=34):
    x0, y0, x1, y1 = box
    m = mask_of(poly([(x0, y0), (x1 - fold, y0), (x1, y0 + fold), (x1, y1), (x0, y1)]))
    paint(img, m, scheme, outline=5, gloss=False)
    f = mask_of(poly([(x1 - fold, y0), (x1 - fold, y0 + fold), (x1, y0 + fold)]))
    overlay(img, f, (205, 214, 226))
    d = ImageDraw.Draw(img)
    d.line([(x1 - fold, y0), (x1 - fold, y0 + fold), (x1, y0 + fold)], fill=scheme[2] + (255,), width=4)
    return img


def folder(img, scheme=STEEL, box=(12, 36, 180, 168)):
    x0, y0, x1, y1 = box
    back = mask_of(lambda d: (d.rounded_rectangle((x0, y0, x1, y1), 14, fill=255),
                              d.rounded_rectangle((x0, y0 - 16, x0 + 70, y0 + 20), 12, fill=255)))
    dark = (tuple(max(0, c - 40) for c in scheme[0]), tuple(max(0, c - 40) for c in scheme[1]), scheme[2])
    paint(img, back, dark, outline=5, gloss=False)
    sheet = mask_of(rr((x0 + 14, y0 - 2, x1 - 14, y1 - 30), 6))
    overlay(img, sheet, (245, 248, 252))
    front = mask_of(rr((x0, y0 + 24, x1, y1), 14))
    paint(img, front, scheme, outline=5)
    return img


def screen(img, box=(16, 22, 176, 136), inner=None):
    x0, y0, x1, y1 = box
    paint(img, mask_of(rr(box, 14)), SLATE, outline=4, gloss=False)
    ib = inner or (x0 + 12, y0 + 12, x1 - 12, y1 - 12)
    img.paste(grad((120, 180, 236), (40, 88, 160), ib), (0, 0), mask_of(rr(ib, 4)))
    g = mask_of(poly([(ib[0], ib[1]), (ib[2], ib[1]), (ib[0], ib[3])]))
    overlay(img, ImageChops.multiply(g, mask_of(rr(ib, 4))), (255, 255, 255), 40)
    return ib


def circle_badge(img, scheme, box=(18, 18, 174, 174)):
    paint(img, mask_of(ell(box)), scheme, outline=6)
    return img


def letter(img, ch, box, color, size=None):
    """Draw a simple glyph from strokes (no font dependency)."""
    d = ImageDraw.Draw(img)
    x0, y0, x1, y1 = box
    w = x1 - x0
    lw = size or max(10, int(w * 0.16))
    c = color + (255,)
    if ch == "i":
        d.ellipse((x0 + w / 2 - lw * 0.8, y0, x0 + w / 2 + lw * 0.8, y0 + lw * 1.6), fill=c)
        d.rounded_rectangle((x0 + w / 2 - lw / 2 - 1, y0 + lw * 2.3, x0 + w / 2 + lw / 2 + 1, y1), 4, fill=c)
    elif ch == "?":
        from PIL import ImageFont
        f = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", int((y1 - y0) * 1.05))
        d.text(((x0 + x1) / 2, (y0 + y1) / 2), "?", font=f, fill=c, anchor="mm")


# ---- the icons --------------------------------------------------------------------


def i_folder():
    return folder(new())


def i_dysk():
    img = new()
    paint(img, mask_of(rr((14, 44, 178, 156), 22)), SILVER, outline=5)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((26, 124, 166, 134), 5, fill=(150, 160, 174, 255))
    d.ellipse((140, 76, 156, 92), fill=(110, 200, 120, 255))
    for i in range(5):
        d.rounded_rectangle((34 + i * 14, 80, 42 + i * 14, 98), 3, fill=(120, 130, 146, 255))
    return img


def i_cd_dvd():
    img = new()
    paint(img, mask_of(ell((12, 12, 180, 180))), SILVER, outline=4, gloss=False)
    ring = mask_of(ell((24, 24, 168, 168)))
    rb = new()
    px = rb.load()
    for y in range(S):
        for x in range(S):
            a = math.atan2(y - 96, x - 96)
            v = 0.5 + 0.5 * math.sin(a * 3)
            px[x, y] = (int(200 + 50 * v), int(212 + 38 * v), int(232 + 22 * v), 255)
    img.paste(rb, (0, 0), ring)
    overlay(img, mask_of(ell((70, 70, 122, 122))), (150, 160, 175))
    overlay(img, mask_of(ell((82, 82, 110, 110))), EDGE_BG)
    img = Image.composite(new(), img, mask_of(ell((86, 86, 106, 106))))
    return img


def i_dyskietka():
    img = new()
    paint(img, mask_of(poly([(20, 20), (160, 20), (176, 36), (176, 176), (20, 176)])), DEEP, outline=5, gloss=False)
    paint(img, mask_of(rr((50, 20, 140, 72), 4)), SILVER, outline=3, gloss=False)
    overlay(img, mask_of(rr((108, 28, 128, 66), 3)), (60, 70, 86))
    paint(img, mask_of(rr((40, 100, 156, 176), 6)), PAPER, outline=3, gloss=False)
    text_lines(img, 54, 142, 116, 3, 18, (150, 162, 180), 6)
    return img


def i_komputer():
    img = new()
    paint(img, mask_of(rr((26, 112, 166, 150), 10)), SILVER, outline=4)
    ib = screen(img, (18, 12, 174, 118))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((16, 140, 176, 180), 10, fill=SILVER[2] + (255,))
    paint(img, mask_of(rr((20, 142, 172, 176), 8)), SILVER, outline=0, gloss=False)
    for r in range(2):
        for k in range(10):
            d.rounded_rectangle((28 + k * 14, 148 + r * 12, 38 + k * 14, 156 + r * 12), 2, fill=(160, 170, 184, 255))
    # stylised "A" mountain on the screen: ATOS
    d.polygon([(ib[0] + 30, ib[3] - 14), (96, ib[1] + 16), (ib[2] - 30, ib[3] - 14)], fill=(235, 244, 255, 255))
    d.polygon([(76, ib[3] - 14), (96, ib[3] - 46), (116, ib[3] - 14)], fill=(60, 110, 180, 255))
    return img


def i_monitor():
    img = new()
    paint(img, mask_of(poly([(78, 136), (114, 136), (124, 168), (68, 168)])), SILVER, outline=4, gloss=False)
    paint(img, mask_of(rr((46, 162, 146, 178), 6)), SILVER, outline=4, gloss=False)
    ib = screen(img, (12, 18, 180, 140))
    pts = [(ib[0] + 6, 84), (60, 84), (72, 58), (88, 112), (104, 70), (116, 84), (ib[2] - 6, 84)]
    stroke(img, pts, (150, 240, 170), 8)
    return img


def i_kosz():
    img = new()
    body = mask_of(poly([(38, 52), (154, 52), (142, 178), (50, 178)]))
    paint(img, body, SILVER, outline=5)
    d = ImageDraw.Draw(img)
    for x in (66, 96, 126):
        d.line([(x, 70), (x + (x - 96) * 0.08, 164)], fill=(150, 160, 174, 255), width=7)
    paint(img, mask_of(rr((26, 34, 166, 56), 8)), SILVER, outline=5, gloss=False)
    paint(img, mask_of(rr((76, 20, 116, 40), 7)), SILVER, outline=4, gloss=False)
    return img


def i_kosz_full():
    return i_kosz()


def i_dokument():
    img = doc_sheet(new())
    text_lines(img, 60, 132, 66, 6, 17, (150, 166, 190))
    return img


def i_plik_tekstowy():
    img = doc_sheet(new())
    paint(img, mask_of(rr((30, 104, 140, 150), 10)), DEEP, outline=3, gloss=False)
    d = ImageDraw.Draw(img)
    # T X T in strokes
    c = (255, 255, 255, 255)
    d.line([(44, 116), (66, 116)], fill=c, width=7); d.line([(55, 116), (55, 140)], fill=c, width=7)
    d.line([(74, 116), (92, 140)], fill=c, width=7); d.line([(92, 116), (74, 140)], fill=c, width=7)
    d.line([(100, 116), (122, 116)], fill=c, width=7); d.line([(111, 116), (111, 140)], fill=c, width=7)
    text_lines(img, 60, 130, 50, 3, 16, (160, 172, 192))
    return img


def i_edytor():
    img = doc_sheet(new(), box=(28, 14, 140, 178))
    text_lines(img, 46, 116, 60, 6, 17, (170, 182, 200))
    # quill / pen
    pen = mask_of(poly([(160, 22), (178, 40), (92, 136), (70, 150), (78, 124)]))
    paint(img, pen, STEEL, outline=4, gloss=False)
    overlay(img, mask_of(poly([(70, 150), (78, 124), (92, 136)])), (240, 226, 190))
    return img


def i_archiwum():
    img = new()
    for k, y in enumerate((116, 72, 28)):
        paint(img, mask_of(rr((20, y, 172, y + 50), 10)), STEEL if k else DEEP, outline=4)
        overlay(img, mask_of(rr((76, y + 18, 116, y + 30), 5)), (235, 242, 250))
    return img


def i_kompresja():
    img = new()
    paint(img, mask_of(rr((26, 30, 166, 176), 12)), AMBER, outline=5)
    d = ImageDraw.Draw(img)
    for k in range(9):
        y = 30 + k * 12
        d.rectangle((88 if k % 2 else 96, y, 96 if k % 2 else 104, y + 12), fill=(90, 96, 110, 255))
    paint(img, mask_of(rr((78, 138, 114, 168), 6)), SILVER, outline=3, gloss=False)
    overlay(img, mask_of(rr((26, 74, 166, 96), 2)), (110, 140, 190))
    return img


def i_drukarka():
    img = new()
    paint(img, mask_of(rr((46, 14, 146, 80), 4)), PAPER, outline=4, gloss=False)
    paint(img, mask_of(rr((14, 64, 178, 146), 18)), SILVER, outline=5)
    paint(img, mask_of(rr((42, 120, 150, 180), 4)), PAPER, outline=4, gloss=False)
    text_lines(img, 56, 136, 136, 2, 16, (150, 166, 190), 6)
    d = ImageDraw.Draw(img)
    d.ellipse((148, 82, 162, 96), fill=(110, 200, 120, 255))
    return img


def i_dzwiek():
    img = new()
    paint(img, mask_of(poly([(20, 70), (56, 70), (100, 30), (100, 162), (56, 122), (20, 122)])), SILVER, outline=5)
    for r, w in ((42, 9), (70, 9)):
        ImageDraw.Draw(img).arc((100 - r, 96 - r * 1.2, 100 + r + 10, 96 + r * 1.2), -50, 50,
                                fill=STEEL[1] + (255,), width=w)
    return img


def i_muzyka():
    img = new()
    paint(img, mask_of(lambda d: (d.ellipse((24, 128, 80, 172), fill=255), d.ellipse((112, 108, 168, 152), fill=255),
                                  d.rectangle((66, 30, 80, 150), fill=255), d.rectangle((154, 14, 168, 130), fill=255),
                                  d.polygon([(66, 30), (168, 10), (168, 44), (66, 64)], fill=255))), DEEP, outline=5)
    return img


def i_grafika():
    img = new()
    pal = mask_of(lambda d: d.ellipse((14, 30, 178, 170), fill=255))
    hole = mask_of(ell((40, 112, 72, 144)))
    pal = ImageChops.subtract(pal, hole)
    paint(img, pal, SILVER, outline=5)
    for c, b in (((80, 140, 220), (70, 54, 100, 84)), ((236, 120, 110), (108, 50, 138, 80)),
                 ((246, 206, 100), (136, 84, 166, 114)), ((110, 190, 130), (110, 124, 140, 154))):
        paint(img, mask_of(ell(b)), (tuple(min(255, v + 40) for v in c), c, tuple(v // 2 for v in c)), outline=2, gloss=False)
    return img


def i_obraz():
    img = new()
    paint(img, mask_of(rr((12, 30, 180, 166), 10)), SILVER, outline=5, gloss=False)
    ib = (26, 44, 166, 152)
    img.paste(grad((150, 200, 244), (220, 236, 250), ib), (0, 0), mask_of(rr(ib, 3)))
    overlay(img, mask_of(poly([(26, 152), (70, 92), (110, 152)])), (70, 120, 170))
    overlay(img, mask_of(poly([(70, 152), (124, 78), (166, 130), (166, 152)])), (50, 96, 150))
    overlay(img, mask_of(ell((126, 54, 150, 78))), (255, 255, 255))
    return img


def i_kamera():
    img = new()
    paint(img, mask_of(rr((14, 52, 178, 164), 18)), SLATE, outline=5)
    paint(img, mask_of(rr((60, 32, 120, 60), 8)), SLATE, outline=4, gloss=False)
    paint(img, mask_of(ell((56, 66, 136, 146)), ), SILVER, outline=4, gloss=False)
    paint(img, mask_of(ell((72, 82, 120, 130))), DEEP, outline=2)
    overlay(img, mask_of(ell((144, 70, 160, 86))), (230, 236, 244))
    return img


def i_wideo():
    img = new()
    paint(img, mask_of(rr((14, 30, 178, 162), 20)), DEEP, outline=5)
    overlay(img, mask_of(poly([(76, 64), (76, 128), (130, 96)])), (250, 252, 255))
    return img


def i_informacje():
    img = circle_badge(new(), DEEP)
    letter(img, "i", (72, 48, 120, 148), (255, 255, 255), 22)
    return img


def i_pomoc():
    img = circle_badge(new(), STEEL)
    letter(img, "?", (60, 44, 132, 150), (255, 255, 255), 20)
    return img


def i_internet():
    img = new()
    paint(img, mask_of(ell((14, 14, 178, 178))), DEEP, outline=5, gloss=False)
    # continents
    land = mask_of(lambda d: (d.polygon([(52, 42), (96, 34), (108, 60), (84, 84), (90, 110), (70, 134), (52, 102), (34, 82)], fill=255),
                              d.polygon([(120, 92), (156, 84), (166, 120), (140, 156), (122, 130)], fill=255),
                              d.polygon([(118, 36), (150, 46), (136, 62)], fill=255)))
    land = ImageChops.multiply(land, mask_of(ell((14, 14, 178, 178))))
    img.paste(grad((150, 210, 160), (70, 140, 96), (14, 14, 178, 178)), (0, 0), land)
    d = ImageDraw.Draw(img)
    for k in (60, 96, 132):
        d.arc((14, k - 26, 178, k + 26), 0, 360, fill=(190, 220, 250, 90), width=2)
    gm = ImageChops.multiply(mask_of(ell((24, 16, 168, 110))), mask_of(ell((14, 14, 178, 178))))
    overlay(img, gm, (255, 255, 255), 60)
    return img


def i_poczta():
    img = new()
    paint(img, mask_of(rr((12, 42, 180, 156), 10)), PAPER, outline=5, gloss=False)
    d = ImageDraw.Draw(img)
    d.line([(16, 48), (96, 108), (176, 48)], fill=STEEL[2] + (255,), width=7, joint="curve")
    d.line([(16, 152), (74, 96)], fill=(170, 182, 198, 255), width=5)
    d.line([(176, 152), (118, 96)], fill=(170, 182, 198, 255), width=5)
    return img


def arrow(img, up, scheme):
    pts = [(96, 14), (172, 96), (126, 96), (126, 178), (66, 178), (66, 96), (20, 96)]
    if not up:
        pts = [(x, 192 - y) for x, y in pts]
    paint(img, mask_of(poly(pts)), scheme, outline=5)
    return img


def i_pobierz():
    return arrow(new(), False, GREEN)


def i_wyslij():
    return arrow(new(), True, STEEL)


def i_kalendarz():
    img = new()
    paint(img, mask_of(rr((18, 26, 174, 176), 14)), PAPER, outline=5, gloss=False)
    paint(img, mask_of(rr((18, 26, 174, 70), 14)), DEEP, outline=0)
    overlay(img, mask_of(lambda d: d.rectangle((18, 52, 174, 70), fill=255)), DEEP[1])
    d = ImageDraw.Draw(img)
    for x in (56, 136):
        d.rounded_rectangle((x - 7, 14, x + 7, 44), 6, fill=SILVER[2] + (255,))
    for r in range(3):
        for c in range(5):
            d.rounded_rectangle((34 + c * 26, 86 + r * 28, 52 + c * 26, 104 + r * 28), 4,
                                fill=(STEEL[1] if (r, c) == (1, 2) else (196, 206, 220)) + (255,))
    return img


def i_kalkulator():
    img = new()
    paint(img, mask_of(rr((34, 12, 158, 180), 16)), SLATE, outline=5)
    paint(img, mask_of(rr((48, 26, 144, 64), 6)), ((190, 220, 200), (150, 190, 160), (60, 90, 70)), outline=2, gloss=False)
    for r in range(3):
        for c in range(3):
            sch = STEEL if c == 2 else SILVER
            paint(img, mask_of(rr((48 + c * 34, 80 + r * 32, 74 + c * 34, 104 + r * 32), 5)), sch, outline=2, gloss=False)
    return img


def i_karty():
    img = new()
    m2 = mask_of(rr((60, 14, 168, 150), 12)).rotate(-12, center=(114, 82), resample=Image.BICUBIC)
    paint(img, m2.point(lambda v: 255 if v > 128 else 0), SILVER, outline=4, gloss=False)
    m1 = mask_of(rr((26, 40, 134, 176), 12)).rotate(8, center=(80, 108), resample=Image.BICUBIC)
    paint(img, m1.point(lambda v: 255 if v > 128 else 0), PAPER, outline=4, gloss=False)
    heart = mask_of(lambda d: (d.ellipse((50, 78, 82, 110), fill=255), d.ellipse((76, 78, 108, 110), fill=255),
                               d.polygon([(52, 100), (106, 100), (79, 140)], fill=255)))
    paint(img, heart, RED, outline=0, gloss=False)
    return img


def i_konfiguracja():
    img = new()
    paint(img, mask_of(rr((14, 14, 178, 178), 26)), SILVER, outline=5)
    d = ImageDraw.Draw(img)
    for k, pos in enumerate((70, 120, 90)):
        x = 50 + k * 46
        d.rounded_rectangle((x - 4, 34, x + 4, 158), 4, fill=(110, 122, 140, 255))
        paint(img, mask_of(rr((x - 15, pos - 10, x + 15, pos + 10), 6)), STEEL, outline=3, gloss=False)
    return img


def gear_mask(cx, cy, r_out, r_in, teeth, hole):
    def f(d):
        pts = []
        for i in range(teeth * 4):
            a = i * math.pi * 2 / (teeth * 4)
            r = r_out if (i % 4) in (1, 2) else r_in
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
        d.polygon(pts, fill=255)
    m = mask_of(f)
    return ImageChops.subtract(m, mask_of(ell((cx - hole, cy - hole, cx + hole, cy + hole))))


def i_ustawienia():
    img = new()
    paint(img, gear_mask(96, 96, 84, 64, 10, 26), SILVER, outline=5)
    return img


def i_narzedzia():
    img = new()
    # swiss-knife like tool (as in the photo's dock): silver blade + red body
    blade = mask_of(poly([(70, 120), (156, 18), (178, 30), (100, 140)]))
    paint(img, blade, SILVER, outline=5)
    blade2 = mask_of(poly([(64, 132), (30, 40), (48, 34), (88, 120)]))
    paint(img, blade2, SILVER, outline=5)
    body = mask_of(rr((14, 112, 178, 160), 24)).rotate(28, center=(96, 136), resample=Image.BICUBIC)
    paint(img, body.point(lambda v: 255 if v > 128 else 0), RED, outline=5)
    cross = mask_of(lambda d: (d.rectangle((86, 120, 104, 152), fill=255), d.rectangle((79, 127, 111, 145), fill=255)))
    overlay(img, cross, (250, 250, 250))
    return img


def i_nc():
    img = new()
    paint(img, mask_of(rr((10, 22, 182, 170), 12)), SLATE, outline=5, gloss=False)
    for x in (20, 100):
        ib = (x, 44, x + 72, 160)
        img.paste(grad((90, 140, 210), (36, 74, 140), ib), (0, 0), mask_of(rr(ib, 4)))
        text_lines(img, x + 8, x + 62, 54, 5, 20, (200, 222, 250), 6)
    ImageDraw.Draw(img).rounded_rectangle((20, 30, 172, 38), 3, fill=(170, 180, 196, 255))
    return img


def i_terminal():
    img = new()
    paint(img, mask_of(rr((10, 26, 182, 166), 14)), SLATE, outline=5)
    overlay(img, mask_of(rr((10, 26, 182, 52), 14)), (150, 160, 176))
    overlay(img, mask_of(lambda d: d.rectangle((10, 40, 182, 52), fill=255)), (150, 160, 176))
    d = ImageDraw.Draw(img)
    d.line([(36, 80), (64, 104), (36, 128)], fill=(200, 230, 255, 255), width=10, joint="curve")
    d.rounded_rectangle((76, 124, 120, 134), 4, fill=(200, 230, 255, 255))
    return img


def i_tos_prg():
    img = new()
    paint(img, mask_of(rr((12, 26, 180, 166), 12)), PAPER, outline=5, gloss=False)
    overlay(img, mask_of(rr((12, 26, 180, 54), 12)), STEEL[1])
    overlay(img, mask_of(lambda d: d.rectangle((12, 42, 180, 54), fill=255)), STEEL[1])
    d = ImageDraw.Draw(img)
    for x in (28, 46, 64):
        d.ellipse((x - 5, 35, x + 5, 45), fill=(235, 242, 252, 255))
    d.rounded_rectangle((30, 72, 92, 148), 6, fill=(206, 218, 234, 255))
    text_lines(img, 104, 162, 76, 4, 20, (160, 176, 200), 7)
    return img


def i_system():
    img = new()
    paint(img, mask_of(rr((40, 40, 152, 152), 12)), SLATE, outline=5)
    d = ImageDraw.Draw(img)
    for k in range(5):
        p = 54 + k * 21
        for a, b in (((p, 16), (p + 8, 40)), ((p, 152), (p + 8, 176)), ((16, p), (40, p + 8)), ((152, p), (176, p + 8))):
            d.rectangle((a[0], a[1], b[0], b[1]), fill=(196, 204, 216, 255))
    paint(img, mask_of(rr((62, 62, 130, 130), 8)), SILVER, outline=3, gloss=False)
    return img


def i_siec():
    img = new()
    d = ImageDraw.Draw(img)
    d.line([(96, 60), (96, 96), (40, 96), (40, 120)], fill=SILVER[2] + (255,), width=8)
    d.line([(96, 96), (152, 96), (152, 120)], fill=SILVER[2] + (255,), width=8)
    d.line([(96, 96), (96, 120)], fill=SILVER[2] + (255,), width=8)
    paint(img, mask_of(rr((62, 14, 130, 62), 8)), DEEP, outline=4)
    for x in (40, 96, 152):
        paint(img, mask_of(rr((x - 28, 120, x + 28, 170), 8)), STEEL, outline=4)
    return img


def i_siec_alt():
    img = new()
    d = ImageDraw.Draw(img)
    d.line([(60, 76), (132, 120)], fill=SILVER[2] + (255,), width=8)
    for box in ((10, 30, 104, 104), (88, 84, 182, 158)):
        x0, y0, x1, y1 = box
        screen(img, (x0, y0, x1, y1 - 14))
        paint(img, mask_of(rr((x0 + 30, y1 - 16, x1 - 30, y1), 4)), SILVER, outline=3, gloss=False)
    return img


def i_polaczenia():
    img = new()
    d = ImageDraw.Draw(img)
    pts = [(40, 50), (150, 60), (100, 146), (40, 50)]
    d.line(pts, fill=SILVER[2] + (255,), width=8)
    for (x, y) in pts[:3]:
        paint(img, mask_of(ell((x - 28, y - 28, x + 28, y + 28))), STEEL, outline=4)
    return img


def i_szukaj():
    img = new()
    h = mask_of(poly([(118, 128), (134, 112), (180, 158), (164, 174)]))
    paint(img, h, SLATE, outline=4, gloss=False)
    paint(img, mask_of(ell((14, 14, 140, 140))), SILVER, outline=5, gloss=False)
    lens = mask_of(ell((32, 32, 122, 122)))
    img.paste(grad((214, 236, 252), (130, 180, 228), (32, 32, 122, 122)), (0, 0), lens)
    overlay(img, ImageChops.multiply(mask_of(ell((40, 36, 100, 80))), lens), (255, 255, 255), 120)
    return img


def i_usb():
    img = new()
    m = mask_of(rr((70, 60, 130, 182), 14)).rotate(-35, center=(96, 110), resample=Image.BICUBIC)
    paint(img, m.point(lambda v: 255 if v > 128 else 0), DEEP, outline=5)
    c = mask_of(rr((80, 14, 120, 66), 4)).rotate(-35, center=(96, 110), resample=Image.BICUBIC)
    paint(img, c.point(lambda v: 255 if v > 128 else 0), SILVER, outline=4, gloss=False)
    return img


def i_wylacz():
    img = circle_badge(new(), SILVER)
    d = ImageDraw.Draw(img)
    d.arc((50, 50, 142, 142), -60, 240, fill=RED[1] + (255,), width=16)
    d.rounded_rectangle((88, 34, 104, 98), 8, fill=RED[1] + (255,))
    return img


def i_o_atos():
    img = circle_badge(new(), STEEL)
    d = ImageDraw.Draw(img)
    # an original "A" monogram (mountain + bar) - ATOS
    d.polygon([(48, 146), (96, 40), (144, 146), (122, 146), (96, 86), (70, 146)], fill=(255, 255, 255, 255))
    d.rounded_rectangle((74, 112, 118, 126), 5, fill=(255, 255, 255, 255))
    return img


def gamepad(img, scheme):
    m = mask_of(lambda d: (d.rounded_rectangle((14, 60, 178, 140), 38, fill=255),
                           d.ellipse((14, 92, 82, 168), fill=255), d.ellipse((110, 92, 178, 168), fill=255)))
    paint(img, m, scheme, outline=5)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((40, 92, 80, 106), 4, fill=(240, 244, 250, 255))
    d.rounded_rectangle((53, 79, 67, 119), 4, fill=(240, 244, 250, 255))
    for (x, y, c) in ((132, 86, RED[1]), (150, 104, (90, 170, 100)), (114, 104, AMBER[1]), (132, 122, STEEL[0])):
        d.ellipse((x - 9, y - 9, x + 9, y + 9), fill=c + (255,))
    return img


def i_gry():
    return gamepad(new(), SILVER)


def i_platformowe():
    img = new()
    paint(img, mask_of(rr((26, 132, 166, 176), 14)), SLATE, outline=5)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((88, 60, 104, 140), 6, fill=SILVER[2] + (255,))
    paint(img, mask_of(rr((90, 62, 102, 138), 4)), SILVER, outline=0, gloss=False)
    paint(img, mask_of(ell((62, 16, 130, 84))), DEEP, outline=4)
    paint(img, mask_of(ell((126, 138, 152, 158))), RED, outline=2, gloss=False)
    return img


def i_arkanoid():
    img = new()
    cols = (DEEP, STEEL, SKY)
    for r in range(3):
        for c in range(4):
            paint(img, mask_of(rr((14 + c * 42, 18 + r * 26, 50 + c * 42, 38 + r * 26), 4)), cols[r], outline=2, gloss=False)
    paint(img, mask_of(ell((96, 104, 124, 132))), SILVER, outline=3, gloss=False)
    paint(img, mask_of(rr((40, 152, 152, 172), 9)), SLATE, outline=3)
    return img


def i_pinball():
    img = new()
    paint(img, mask_of(ell((22, 22, 170, 170))), SILVER, outline=5)
    overlay(img, mask_of(ell((50, 40, 100, 84))), (255, 255, 255), 200)
    return img


def i_strategia():
    img = new()
    d = ImageDraw.Draw(img)
    paint(img, mask_of(ell((18, 18, 174, 174))), PAPER, outline=5, gloss=False)
    for r, c in ((60, STEEL[1]), (34, DEEP[1])):
        d.ellipse((96 - r, 96 - r, 96 + r, 96 + r), outline=c + (255,), width=12)
    d.ellipse((84, 84, 108, 108), fill=RED[1] + (255,))
    for a, b in (((96, 8), (96, 44)), ((96, 148), (96, 184)), ((8, 96), (44, 96)), ((148, 96), (184, 96))):
        d.line([a, b], fill=SLATE[1] + (255,), width=8)
    return img


def i_szachy():
    img = new()
    m = mask_of(lambda d: (d.polygon([(56, 158), (64, 112), (50, 92), (70, 56), (100, 22), (126, 40), (150, 80), (148, 96),
                                      (126, 92), (110, 82), (120, 118), (136, 158)], fill=255),
                           d.rounded_rectangle((40, 150, 152, 178), 8, fill=255)))
    paint(img, m, SILVER, outline=5)
    ImageDraw.Draw(img).ellipse((100, 46, 112, 58), fill=(70, 80, 96, 255))
    return img


def i_wyscigi():
    img = new()
    flag = mask_of(poly([(46, 24), (174, 34), (166, 118), (40, 108)]))
    chk = new()
    d = ImageDraw.Draw(chk)
    for r in range(6):
        for c in range(8):
            col = (250, 252, 255) if (r + c) % 2 else (54, 62, 78)
            d.rectangle((40 + c * 18, 20 + r * 17, 58 + c * 18, 37 + r * 17), fill=col + (255,))
    grow = flag.filter(ImageFilter.MaxFilter(9))
    img.paste(Image.new("RGBA", (S, S), SLATE[2] + (255,)), (0, 0), grow)
    img.paste(chk, (0, 0), flag)
    paint(img, mask_of(rr((28, 18, 44, 182), 6)), SILVER, outline=4, gloss=False)
    return img


ICONS = {
    "archiwum": i_archiwum, "arkanoid": i_arkanoid, "cd_dvd": i_cd_dvd, "dokument": i_dokument,
    "drukarka": i_drukarka, "dysk": i_dysk, "dyskietka": i_dyskietka, "dzwiek": i_dzwiek,
    "edytor": i_edytor, "folder": i_folder, "grafika": i_grafika, "gry": i_gry,
    "informacje": i_informacje, "internet": i_internet, "kalendarz": i_kalendarz,
    "kalkulator": i_kalkulator, "kamera": i_kamera, "karty": i_karty, "kompresja": i_kompresja,
    "komputer": i_komputer, "konfiguracja": i_konfiguracja, "kosz": i_kosz, "monitor": i_monitor,
    "muzyka": i_muzyka, "narzedzia": i_narzedzia, "nc": i_nc, "o_atos": i_o_atos, "obraz": i_obraz,
    "pinball": i_pinball, "platformowe": i_platformowe, "plik_tekstowy": i_plik_tekstowy,
    "pobierz": i_pobierz, "poczta": i_poczta, "polaczenia": i_polaczenia, "pomoc": i_pomoc,
    "siec": i_siec, "siec_alt": i_siec_alt, "strategia": i_strategia, "system": i_system,
    "szachy": i_szachy, "szukaj": i_szukaj, "terminal": i_terminal, "tos_prg": i_tos_prg,
    "usb": i_usb, "ustawienia": i_ustawienia, "wideo": i_wideo, "wylacz": i_wylacz,
    "wyscigi": i_wyscigi, "wyslij": i_wyslij,
}


def finish(img):
    """192 -> 48, then make every kept edge pixel opaque by blending it with the
    wallpaper tone (ATOS masks at 1 bit, alpha >= 128)."""
    small = img.resize((OUT, OUT), Image.LANCZOS)
    px = small.load()
    for y in range(OUT):
        for x in range(OUT):
            r, g, b, a = px[x, y]
            if a >= 128:
                t = a / 255.0
                # un-premultiplied colour mixed toward the wallpaper tone
                px[x, y] = (int(r * t + EDGE_BG[0] * (1 - t)), int(g * t + EDGE_BG[1] * (1 - t)),
                            int(b * t + EDGE_BG[2] * (1 - t)), 255)
            else:
                px[x, y] = (0, 0, 0, 0)
    return small


def deeper(img):
    """_C variant: the same icon a step deeper (selected / pressed)."""
    rgb = img.convert("RGB")
    rgb = ImageEnhance.Brightness(rgb).enhance(0.80)
    rgb = ImageEnhance.Contrast(rgb).enhance(1.10)
    out = rgb.convert("RGBA")
    out.putalpha(img.getchannel("A"))
    return out


def draw_all():
    out = {}
    for name, fn in ICONS.items():
        big = fn()
        m = finish(big)
        out[name] = m
        out[name + "_C"] = deeper(m)
    return out


if __name__ == "__main__":
    import sys, os
    dst = sys.argv[1] if len(sys.argv) > 1 else "ICONS_AURORA"
    os.makedirs(dst, exist_ok=True)
    icons = draw_all()
    for n, im in icons.items():
        im.save(os.path.join(dst, n + ".png"))
    print(len(icons), "icons ->", dst)
