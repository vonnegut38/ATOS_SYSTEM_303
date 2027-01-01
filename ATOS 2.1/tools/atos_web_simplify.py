"""atos_web_simplify.py - a modern page -> a light one for WebATOS (1.01.2027).

Keeps headings, text, lists, tables, links and pictures; drops scripts,
styles, frames, forms, hidden parts, adverts and cookie boxes.  One column,
absolute addresses, lazy pictures resolved.  Plain Python 3, no packages.
No JavaScript is run: a page built only by scripts comes out (nearly) empty
and the caller is told so.
"""
import html, re
from html.parser import HTMLParser
from urllib.parse import urljoin, urlparse

RAW_PARAM = "atos_raw=1"
MAX_OUT = 140 * 1024          # a tab keeps the page source in a quarter of its memory
MAX_IMAGES = 60

VOID = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr", "param"}
DROP = {"script", "style", "noscript", "template", "svg", "iframe", "canvas", "video", "audio", "object",
        "form", "button", "select", "textarea", "input", "dialog", "head", "map", "ins"}
HEADINGS = {"h1": "h2", "h2": "h3", "h3": "h4", "h4": "h4", "h5": "h5", "h6": "h5"}
INLINE = {"b": "b", "strong": "b", "i": "i", "em": "i", "code": "code"}
BLOCK = {"div", "section", "article", "main", "header", "footer", "nav", "aside", "figure", "figcaption",
         "dl", "dt", "dd", "address", "details", "summary", "center", "body"}
KEPT = {"ul", "ol", "li", "table", "tr", "td", "th", "blockquote", "pre"}
# class/id words of things nobody wants on a small screen
JUNK = re.compile(r"(?:^|[\s_-])(ad|ads|adv|advert|advertisement|adslot|adbox|banner|reklama|sponsored|cookie|cookies|"
                  r"consent|rodo|gdpr|cmp|newsletter|popup|modal|overlay|share|social|sr-only|visually-hidden|"
                  r"breadcrumbs?|skiplink)(?:$|[\s_-])", re.I)
OPENED = re.compile(r"^<(?:ul|ol|li|table|tr|td|th|blockquote|p)(?: [^<>]*)?>$")
HIDDEN = re.compile(r"display\s*:\s*none|visibility\s*:\s*hidden", re.I)


class Node:
    __slots__ = ("tag", "attrs", "kids")

    def __init__(self, tag, attrs):
        self.tag, self.attrs, self.kids = tag, attrs, []


class Tree(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.root = Node("root", {})
        self.stack = [self.root]
        self.title = ""
        self.in_title = False

    def handle_starttag(self, tag, attrs):
        if tag == "title":
            self.in_title = True
        if tag == "body":                       # a <head> without </head> must not swallow the page
            del self.stack[1:]
        if tag in ("li", "p", "tr", "td", "th", "a"):       # omitted end tags
            stop = {"li": ("ul", "ol"), "tr": ("table",), "td": ("tr", "table"), "th": ("tr", "table")}.get(tag, ())
            for i in range(len(self.stack) - 1, 0, -1):
                t = self.stack[i].tag
                if t in stop:
                    break
                if t == tag:
                    del self.stack[i:]
                    break
        n = Node(tag, {k: (v or "") for k, v in attrs})
        self.stack[-1].kids.append(n)
        if tag not in VOID and len(self.stack) < 200:
            self.stack.append(n)

    def handle_startendtag(self, tag, attrs):
        self.stack[-1].kids.append(Node(tag, {k: (v or "") for k, v in attrs}))

    def handle_endtag(self, tag):
        if tag == "title":
            self.in_title = False
        for i in range(len(self.stack) - 1, 0, -1):
            if self.stack[i].tag == tag:
                del self.stack[i:]
                return

    def handle_data(self, data):
        if self.in_title:
            self.title += data
        else:
            self.stack[-1].kids.append(data)


def junk(n):
    a = n.attrs
    if n.tag in DROP:
        return True
    if n.tag in ("body", "main", "article", "html"):
        return False                            # state classes like "has-cookie-bar" sit here
    if "hidden" in a or a.get("aria-hidden") == "true" or HIDDEN.search(a.get("style", "")):
        return True
    return bool(JUNK.search(a.get("class", "")) or JUNK.search(a.get("id", "")))


def words(n):
    """the visible text inside a node"""
    if isinstance(n, str):
        return n
    return "" if junk(n) else " ".join(words(k) for k in n.kids)


def feed_items(xml, url, limit=40):
    """[(title, link, summary)] of an RSS or Atom feed"""
    out = []
    for item in re.findall(r"<(?:item|entry)[\s>].*?</(?:item|entry)>", xml, re.S)[:limit]:
        def field(name):
            m = re.search(r"<%s(?:\s[^>]*)?>(.*?)</%s>" % (name, name), item, re.S)
            if not m:
                return ""
            v = m.group(1).strip()
            if v.startswith("<![CDATA["):
                v = v[9:-3]
            else:
                v = html.unescape(v)
            return " ".join(html.unescape(re.sub(r"<[^>]*>", " ", v)).split())
        link = field("link")
        if not link:
            m = re.search(r"<link[^>]*href=[\"']([^\"']+)", item)
            link = html.unescape(m.group(1)) if m else ""
        title = field("title")
        if title and link:
            out.append((title, urljoin(url, link), (field("description") or field("summary"))[:240]))
    return out


# front pages that are empty without JavaScript and name no feed of their own
FEEDS = {"www.onet.pl": "https://wiadomosci.onet.pl/.feed", "onet.pl": "https://wiadomosci.onet.pl/.feed"}


def feed_of(page, url):
    """the feed that can stand in for a front page built by scripts, or None"""
    p = urlparse(url)
    if p.path not in ("", "/"):
        return None
    for tag in re.findall(r"<link\s[^>]*>", page):
        if re.search(r"application/(?:rss|atom)\+xml", tag):
            m = re.search(r"href=[\"']([^\"']+)", tag)
            if m:
                return urljoin(url, html.unescape(m.group(1)))
    return FEEDS.get(p.hostname or "")


def picture(n, base):
    a = n.attrs
    src = ""
    for k in ("data-src", "data-original", "data-lazy-src", "src"):
        v = a.get(k, "").strip()
        if v and not v.startswith("data:"):
            src = v
            break
    if not src:
        for k in ("data-srcset", "srcset"):
            parts = [p.split() for p in a.get(k, "").split(",") if p.strip()]
            if parts:
                src = parts[0][0]
                break
    if not src or src.startswith("data:"):
        return None
    dim = {}
    for k in ("width", "height"):
        v = a.get(k, "").strip()
        if v.isdigit():
            dim[k] = int(v)
    if dim.get("width", 99) < 24 or dim.get("height", 99) < 24:
        return None                             # icons and tracking pixels
    u = urljoin(base, src)
    if u.split("?")[0].lower().endswith(".svg"):
        return None
    w, h = dim.get("width"), dim.get("height")
    size = ""
    if w and h:
        if w > 700:
            w, h = 700, max(1, h * 700 // w)
        size = ' width="%d" height="%d"' % (w, h)
    return u, '<img src="%s"%s alt="%s">' % (html.escape(u), size, html.escape(a.get("alt", "")[:80]))


class Writer:
    def __init__(self, base):
        self.base = base
        self.out = []
        self.size = 0
        self.images = set()
        self.links = set()
        self.text = 0
        self.full = False
        self.pre = 0
        self.inside_link = False
        self.menu_links = set()

    def put(self, s):
        if self.full:
            return
        self.out.append(s)
        self.size += len(s.encode("utf-8"))
        self.full = self.size > MAX_OUT

    def brk(self):
        if self.inside_link:                    # blocks inside a link stay apart by a space
            if self.out and not self.out[-1].endswith((" ", ">")):
                self.put(" ")
            return
        if self.out and not self.out[-1].endswith(">\n") and not OPENED.search(self.out[-1]):
            self.put("<br>\n")

    def menu(self, n):
        """A cluster of short links (a menu): one compact line, each link once."""
        links, loose = [], [0]

        def look(m, depth):
            if isinstance(m, str):
                loose[0] += len(m.strip())
            elif depth < 60 and not junk(m):
                if m.tag == "a":
                    links.append((m.attrs.get("href", "").strip(), " ".join(words(m).split())))
                else:
                    for k in m.kids:
                        look(k, depth + 1)
        look(n, 0)
        named = [(h, x) for h, x in links if x and h and not h.startswith(("#", "javascript:", "data:"))]
        if len(named) < 6:
            return False
        total = sum(len(x) for _, x in named)
        if total > 22 * len(named) or max(len(x) for _, x in named) > 40 or loose[0] > total // 3:
            return False
        line = []
        for h, x in named:
            u = urljoin(self.base, h)
            if (u, x) not in self.menu_links:
                self.menu_links.add((u, x))
                line.append('<a href="%s">%s</a>' % (html.escape(u), html.escape(x, quote=False)))
        if line:
            self.brk()
            self.text += total
            self.put("<p><small>" + " | \n".join(line) + "</small></p>\n")
        return True

    def walk(self, n, in_link=False, depth=0):
        if isinstance(n, str):
            s = n if self.pre else re.sub(r"\s+", " ", n)
            if s.strip() == "REKLAMA":
                return
            if s.strip() or (s and self.out and not self.out[-1].endswith("\n")):
                self.text += len(s.strip())
                self.put(html.escape(s, quote=False))
            return
        if self.full or depth > 150 or junk(n):
            return
        t = n.tag
        if t == "img":
            p = picture(n, self.base)
            if p and p[0] not in self.images and len(self.images) < MAX_IMAGES:
                self.images.add(p[0])
                self.put(p[1] + " ")
            return
        if t == "br":
            self.put("<br>\n")
            return
        if t == "hr":
            self.put("<hr>\n")
            return
        if not in_link and (t in ("ul", "ol", "nav", "div", "header", "footer", "section", "aside")) and self.menu(n):
            return
        before, after = "", ""
        if t == "a" and not in_link:
            href = n.attrs.get("href", "").strip()
            if href and not href.startswith(("#", "javascript:", "data:")):
                before, after, in_link = '<a href="%s">' % html.escape(urljoin(self.base, href)), "</a> ", True
        elif t in HEADINGS:
            self.brk()
            before, after = "<%s>" % HEADINGS[t], "</%s>\n" % HEADINGS[t]
        elif t in INLINE:
            before, after = "<%s>" % INLINE[t], "</%s>" % INLINE[t]
        elif t in KEPT:
            self.brk()
            extra = ""
            for k in ("colspan", "rowspan"):
                if n.attrs.get(k, "").isdigit():
                    extra += ' %s="%s"' % (k, n.attrs[k])
            before, after = "<%s%s>" % (t, extra), "</%s>\n" % t
            if t == "pre":
                self.pre += 1
        elif t == "p":
            before, after = "<p>", "</p>\n"
        elif t in BLOCK:
            self.brk()
        mark, had = len(self.out), (self.text, len(self.images))
        if before:
            self.put(before)
        outer = self.inside_link
        self.inside_link = in_link
        for k in n.kids:
            self.walk(k, in_link, depth + 1)
        self.inside_link = outer
        if t == "pre":
            self.pre -= 1
        empty = had == (self.text, len(self.images))
        if before and empty and t not in ("td", "th", "tr") and not self.full:
            del self.out[mark:]                 # nothing inside: no empty links, bullets, headings
            return
        if after:
            if self.full:                       # still close what is open
                self.out.append(after)
            else:
                self.put(after)
        if t in BLOCK:
            self.brk()


def menus_last(body):
    """Move what stands before the first headline (menus, service lists) to the end."""
    first = None
    for m in re.finditer(r"<(a|p)(?: [^<>]*)?>(.*?)</\1>", body, re.S):
        n = len(re.sub(r"<[^>]*>", "", m.group(2)).strip())
        if (m.group(1) == "a" and n > 45) or (m.group(1) == "p" and n > 120 and "<a " not in m.group(2)):
            first = m.start()
            break
    if first is None:
        return body
    depth, cut = 0, 0
    for m in re.finditer(r"<(/?)(ul|ol|li|table|tr|td|th|blockquote|pre|h[1-6]|a|p|small|b|i)\b[^>]*>", body):
        if depth == 0 and m.start() <= first:
            cut = m.start()
        if m.start() >= first:
            break
        depth += -1 if m.group(1) else 1
    head, rest = body[:cut], body[cut:]
    if len(re.sub(r"<[^>]*>|\s+", "", head)) < 500:
        return body
    return rest + "<hr>\n<h3>Menu</h3>\n" + head


def simplify(page, url, fetch=None):
    """(bytes of the light page, number of characters of text in it)

    fetch(url) -> str is used for the news feed of a front page that has
    next to no text of its own."""
    tree = Tree()
    tree.feed(page)
    tree.close()
    base = url
    m = re.search(r"<base[^>]+href=[\"']([^\"']+)", page[:8192], re.I)
    if m:
        base = urljoin(url, m.group(1))
    w = Writer(base)
    for k in tree.root.kids:
        w.walk(k)
    own = w.text
    feed = feed_of(page, url) if fetch and own < 3000 else None
    news = ""
    if feed:
        try:
            items = feed_items(fetch(feed), feed)
        except Exception:
            items = []
        for title_, link, summary in items:
            news += '<h4><a href="%s">%s</a></h4>\n' % (html.escape(link), html.escape(title_, quote=False))
            if summary:
                news += "<p>%s</p>\n" % html.escape(summary, quote=False)
            w.text += len(title_) + len(summary)
        if news:
            news = "<h2>Najnowsze</h2>\n" + news + "<hr>\n"
    title = html.escape(tree.title.strip()[:120] or url)
    raw = url + ("&" if "?" in url else "?") + RAW_PARAM
    note = ""
    if w.text < 200:
        note = "<p><b>Ta strona powstaje dopiero w JavaScripcie - uproszczona wersja jest pusta.</b></p>\n"
    if w.full:
        w.out.append("<p><b>(strona skrocona)</b></p>\n")
    head = ('<html><head><meta charset="utf-8"><title>%s</title></head><body>\n'
            '<p><small>Wersja uproszczona dla Atari. <a href="%s">Oryginal</a></small></p>\n%s'
            % (title, html.escape(raw), note))
    body = "".join(w.out)
    if not news:
        body = menus_last(body)
    return (head + news + body + "\n</body></html>\n").encode("utf-8"), w.text
