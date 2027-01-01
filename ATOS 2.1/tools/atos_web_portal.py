"""atos_web_portal.py - a portal front page laid out for WebATOS (1.01.2027).

The front page of onet.pl is drawn by scripts, so the proxy builds one from
the portal's own RSS feeds: header, section bar, the main story with a large
picture, cards in columns.  Only what WebATOS can show: tables, colours,
pictures of a given size.  Pictures carry ?atos_size=WxH; the proxy scales
them to exactly that.
"""
import html, re, time
from concurrent.futures import ThreadPoolExecutor
from urllib.parse import urlparse
from atos_web_simplify import RAW_PARAM, feed_items

# (bar name, colour, address of the section, its feed)
ONET = [
    ("Wiadomości", "#c8102e", "https://wiadomosci.onet.pl/", "https://wiadomosci.onet.pl/.feed"),
    ("Sport", "#0a7d33", "https://przegladsportowy.onet.pl/", "https://przegladsportowy.onet.pl/.feed"),
    ("Biznes", "#14467a", "https://businessinsider.com.pl/", "https://businessinsider.com.pl/.feed"),
    ("Kultura", "#6b2d82", "https://kultura.onet.pl/", "https://kultura.onet.pl/.feed"),
    ("Moto", "#b45309", "https://www.auto-swiat.pl/", "https://www.auto-swiat.pl/.feed"),
    ("Podróże", "#0e7490", "https://podroze.onet.pl/", "https://podroze.onet.pl/.feed"),
    ("Kobieta", "#a21c5b", "https://kobieta.onet.pl/", "https://kobieta.onet.pl/.feed"),
]
PORTALS = {"www.onet.pl": ONET, "onet.pl": ONET}


def sections_for(url):
    """the sections if url is the front page of a known portal, else None"""
    p = urlparse(url)
    return PORTALS.get(p.hostname or "") if p.path in ("", "/") and not p.query else None


def e(s):
    return html.escape(s, quote=False)


def with_images(xml, url):
    """[(title, link, summary, picture or "")]"""
    pics = {}
    for item in re.findall(r"<item[\s>].*?</item>", xml, re.S):
        link = re.search(r"<link>\s*(.*?)\s*</link>", item, re.S)
        pic = re.search(r"<(?:enclosure|media:content|media:thumbnail)\s[^>]*url=[\"']([^\"']+)", item)
        if link and pic:
            pics[html.unescape(link.group(1))] = html.unescape(pic.group(1))
    return [(t, l, s, pics.get(l, "")) for t, l, s in feed_items(xml, url)]


def img(src, w, h, link):
    if not src:
        return ""
    src += ("&" if "?" in src else "?") + "atos_size=%dx%d" % (w, h)
    return '<a href="%s"><img src="%s" width="%d" height="%d" alt=""></a><br>' % (
        html.escape(link), html.escape(src), w, h)


def head(item):
    return '<a class="t" href="%s">%s</a>' % (html.escape(item[1]), e(item[0]))


def bar(name, colour, link):
    return ('<table width="100%%" cellpadding="3"><tr bgcolor="%s"><td><a class="w" href="%s"><b>%s</b></a></td></tr></table>\n'
            % (colour, html.escape(link), e(name)))


def cards(items):
    """up to three stories side by side"""
    cells = "".join('<td width="33%%">%s%s</td>' % (img(i[3], 232, 130, i[1]), head(i)) for i in items[:3])
    return '<table width="100%%" cellpadding="4"><tr>%s</tr></table>\n' % cells if cells else ""


def lines(items):
    return "".join("&bull; %s<br>" % head(i) for i in items)


def build(url, sections, fetch):
    """the page as bytes, or None when no feed answered"""
    def get(sec):
        try:
            return with_images(fetch(sec[3]), sec[3])
        except Exception:
            return []
    with ThreadPoolExecutor(max_workers=len(sections)) as pool:
        feeds = list(pool.map(get, sections))
    if not any(feeds):
        return None
    raw = url + "?" + RAW_PARAM
    out = ['<html><head><meta charset="utf-8"><title>Onet</title><style>\n'
           'a.t { color: #111111; text-decoration: none; font-weight: bold }\n'
           'a.w { color: #ffffff; text-decoration: none }\n'
           'a.n { color: #000000; text-decoration: none; font-weight: bold }\n'
           '.logo { color: #ffd800; font-size: 28px; font-weight: bold }\n'
           '.dim { color: #bbbbbb; font-size: 12px }\n'
           '</style></head><body>\n',
           '<table width="100%%" cellpadding="6"><tr bgcolor="#111111"><td width="30%%"><span class="logo">onet</span></td>'
           '<td align="right"><span class="dim">%s - wersja dla Atari</span> <a class="w" href="%s">Orygina\u0142</a></td></tr></table>\n'
           % (time.strftime("%d.%m.%Y %H:%M"), html.escape(raw)),
           '<table width="100%" cellpadding="4"><tr bgcolor="#ffd800">'
           + "".join('<td><a class="n" href="%s">%s</a></td>' % (s[2], e(s[0])) for s in sections)
           + "</tr></table>\n"]
    main = feeds[0]
    if main:
        top = main[0]
        out.append('<table width="100%%" cellpadding="5"><tr><td width="58%%">%s<h3>%s</h3><p>%s</p></td>'
                   '<td bgcolor="#f0f0f0">%s</td></tr></table>\n'
                   % (img(top[3], 420, 236, top[1]), head(top), e(top[2]),
                      "<br><br>".join("&bull; " + head(i) for i in main[1:7])))
        out.append(cards(main[7:10]))
        out.append('<p>%s</p>\n' % lines(main[10:22]))
    for (name, colour, link, _), items in list(zip(sections, feeds))[1:]:
        if not items:
            continue
        first = items[0]
        out.append(bar(name, colour, link))
        out.append('<table width="100%%" cellpadding="4"><tr><td width="33%%">%s%s</td><td>%s</td></tr></table>\n'
                   % (img(first[3], 232, 130, first[1]), head(first), lines(items[1:8])))
    out.append("</body></html>\n")
    return "".join(out).encode("utf-8")
