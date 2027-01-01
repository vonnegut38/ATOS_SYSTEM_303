#!/usr/bin/env python3
"""atos_web_proxy.py - HTTPS for WebATOS through a PC or Mac (31.12.2026).

The Atari sends an ordinary HTTP proxy request ("GET https://site/page
HTTP/1.1"), this program fetches the page over HTTPS (or HTTP), unpacks gzip,
converts text to UTF-8 and sends it back as plain HTTP.  Redirects are
followed here; the final address goes back in the X-ATOS-URL header.

Run on the PC/Mac in the same network as the Atari (Python 3, no extra
packages):
    python3 atos_web_proxy.py            # port 8080
    python3 atos_web_proxy.py 8888
Then on the Atari, \\SYSTEM\\WEB.CFG:
    PROXY=192.168.1.10:8080              # the PC's address (printed at start)
Images (when Pillow is installed, "pip3 install pillow"): WebP, AVIF,
progressive JPEG, interlaced PNG and BMP become plain PNG for the Atari; with
"X-ATOS-Images: small" (WebATOS on a 68030) every image is made at most 640
pixels wide with 128 colours, so it downloads and decodes quickly.
Big or script-heavy pages are simplified (atos_web_simplify.py): text, links,
tables and pictures in one column, no scripts, adverts or cookie boxes.  The
"Oryginal" link on such a page (?atos_raw=1) fetches it unchanged.
    python3 atos_web_proxy.py --full     # never simplify
    python3 atos_web_proxy.py --simple   # always simplify
JavaScript is not run, and sites that refuse programs (a bot check) stay
refused.
Only addresses of the local network may use it (10.x, 172.16-31.x, 192.168.x,
127.x); the program is not an open proxy for the internet.
"""
import gzip, html, http.server, io, ipaddress, re, socket, socketserver, sys, urllib.error, urllib.request, zlib
try:
    from PIL import Image          # optional: converts images the Atari cannot decode
except ImportError:
    Image = None
import os
import shutil
import subprocess
import tempfile
from atos_web_simplify import RAW_PARAM, simplify
import atos_web_portal

SIMPLIFY = "auto"              # "auto", "never" (--full), "always" (--simple)
BIG_PAGE = 40 * 1024

UA = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120 Safari/537.36 WebATOS-proxy/0.1"
MAX_BODY = 4 << 20


def local(addr):
    try:
        ip = ipaddress.ip_address(addr)
        return ip.is_private or ip.is_loopback
    except ValueError:
        return False


def get_text(url):
    """a news feed, for a front page that is empty without JavaScript"""
    req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept-Encoding": "identity"})
    with urllib.request.urlopen(req, timeout=15) as r:
        data = r.read(MAX_BODY)
    m = re.search(rb"<\?xml[^>]*encoding=[\"']([\w-]+)", data[:200])
    return data.decode(m.group(1).decode() if m else "utf-8", "replace")


def needs_convert(body):
    """True for pictures WebATOS cannot decode (no Pillow: look at the bytes)"""
    if body[:3] == b"GIF":
        return False
    if body[:8] == b"\x89PNG\r\n\x1a\n":
        return len(body) > 28 and body[28] == 1                 # interlaced
    if body[:2] == b"\xff\xd8":
        i = 2
        while i + 4 <= len(body) and body[i] == 0xff:
            if body[i + 1] in (0xc0, 0xc1):
                return False
            if body[i + 1] == 0xc2:
                return True                                   # progressive
            i += 2 + int.from_bytes(body[i + 2:i + 4], "big")
        return False
    return True                                               # WebP, AVIF ...


def sips_convert(body, ctype, size):
    """macOS without Pillow: the system's sips scales and converts"""
    if not shutil.which("sips") or (not size and not needs_convert(body)):
        return body, ctype
    try:
        with tempfile.TemporaryDirectory() as d:
            src, out = os.path.join(d, "in"), os.path.join(d, "out.jpg")
            with open(src, "wb") as f:
                f.write(body)
            cmd = ["sips", "-s", "format", "jpeg", "-s", "formatOptions", "75"]
            cmd += ["-z", str(size[1]), str(size[0])] if size else ["--resampleHeightWidthMax", "640"]
            subprocess.run(cmd + [src, "--out", out], check=True, timeout=20,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            with open(out, "rb") as f:
                return f.read(), "image/jpeg"
    except Exception as e:
        sys.stderr.write("  sips: %s\n" % e)
        return body, ctype


def pil_scale(body, ctype, size):
    try:
        out = io.BytesIO()
        Image.open(io.BytesIO(body)).convert("RGB").resize(size).save(out, "JPEG", quality=75)
        return out.getvalue(), "image/jpeg"
    except Exception:
        return body, ctype


def charset_of(ctype, body):
    m = re.search(r"charset=[\"']?([\w-]+)", ctype or "", re.I)
    if m:
        return m.group(1)
    m = re.search(rb"<meta[^>]+charset=[\"']?([\w-]+)", body[:4096], re.I)
    if m:
        return m.group(1).decode("ascii", "replace")
    return "utf-8"


class Proxy(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, fmt, *args):
        sys.stderr.write("%s %s\n" % (self.client_address[0], fmt % args))

    def do_GET(self):
        self.fetch(None)

    def do_HEAD(self):
        self.fetch(None)

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0") or 0)
        self.fetch(self.rfile.read(min(n, 1 << 20)))

    def reply(self, status, ctype, body, final):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-ATOS-URL", final)
        self.send_header("Connection", "close")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def fetch(self, data):
        if not local(self.client_address[0]):
            self.reply(403, "text/plain", b"only for the local network\n", "")
            return
        url = self.path
        if url.startswith("/"):              # http://proxy:8080/https://site/... typed by hand
            url = url[1:]
        if not re.match(r"https?://", url, re.I):
            url = "http://" + url
        raw = RAW_PARAM in url
        if raw:
            url = re.sub(r"[?&]" + RAW_PARAM + r"$", "", url)
        size = re.search(r"[?&]atos_size=(\d{1,4})x(\d{1,4})$", url)
        if size:                               # a picture of the portal page: scale it
            url = url[:size.start()]
            size = (min(int(size.group(1)), 800), min(int(size.group(2)), 600))
        sections = atos_web_portal.sections_for(url)
        if sections and not raw and data is None and SIMPLIFY != "never":
            page = atos_web_portal.build(url, sections, get_text)
            if page:
                sys.stderr.write("  portal: %d B\n" % len(page))
                return self.reply(200, "text/html; charset=utf-8", page, url)
        req = urllib.request.Request(url, data=data, method=self.command, headers={
            "User-Agent": UA, "Accept": self.headers.get("Accept", "text/html,*/*;q=0.8"),
            "Accept-Language": self.headers.get("Accept-Language", "pl,en;q=0.7"),
            "Accept-Encoding": "gzip, deflate"})
        if data is not None:
            req.add_header("Content-Type", self.headers.get("Content-Type", "application/x-www-form-urlencoded"))
        final = url
        try:
            r = urllib.request.urlopen(req, timeout=30)
            status, hdrs, body, final = r.status, r.headers, r.read(MAX_BODY), r.geturl()
        except urllib.error.HTTPError as e:
            status, hdrs, body = e.code, e.headers, e.read(MAX_BODY)
        except Exception as e:
            msg = "<html><head><title>Proxy</title></head><body><h2>Proxy: nie mo\u017cna pobra\u0107 strony</h2>" \
                  "<p>%s<p><b>%s</b></body></html>" % (html.escape(url), html.escape(str(e)))
            self.reply(502, "text/html; charset=utf-8", msg.encode("utf-8"), url)
            return
        enc = (hdrs.get("Content-Encoding") or "").lower()
        try:
            if enc == "gzip":
                body = gzip.decompress(body)
            elif enc == "deflate":
                try:
                    body = zlib.decompress(body)
                except zlib.error:
                    body = zlib.decompress(body, -15)
        except Exception:
            pass
        ctype = hdrs.get("Content-Type") or "application/octet-stream"
        base = ctype.split(";")[0].strip().lower()
        if base.startswith("image/") and Image is None and status < 300:
            body, ctype = sips_convert(body, ctype, size)
            base = ctype.split(";")[0].strip().lower()
        elif base.startswith("image/") and size and status < 300:
            body, ctype = pil_scale(body, ctype, size)
        if base.startswith("image/") and Image is not None and status < 300:
            body, ctype = self.image(body, ctype, self.headers.get("X-ATOS-Images", "") == "small")
            base = ctype
        if base.startswith("text/") or base in ("application/xhtml+xml", "application/xml"):
            cs = charset_of(ctype, body)
            try:
                body = body.decode(cs, "replace").encode("utf-8")
                ctype = base + "; charset=utf-8"
                if (base in ("text/html", "application/xhtml+xml") and status < 300 and not raw
                        and data is None and SIMPLIFY != "never"
                        and (SIMPLIFY == "always" or len(body) > BIG_PAGE or body.count(b"<script") > 8)):
                    light, text = simplify(body.decode("utf-8"), final, get_text)
                    sys.stderr.write("  uproszczono %d -> %d B (%d znakow tekstu)\n" % (len(body), len(light), text))
                    body = light
            except LookupError:
                pass
            except Exception as e:             # a broken page goes through unchanged
                sys.stderr.write("  upraszczanie nieudane: %s\n" % e)
        self.reply(status, ctype, body, final)


def _atari_ok(im, raw):
    """formats WebATOS decodes itself: GIF, PNG (not interlaced), baseline JPEG"""
    f = (im.format or "").upper()
    if f == "GIF":
        return True
    if f == "PNG":
        return not im.info.get("interlace")
    if f == "JPEG":
        return not im.info.get("progressive") and not im.info.get("progression")
    return False


def _convert(self, body, ctype, small):
    try:
        im = Image.open(io.BytesIO(body))
        if _atari_ok(im, body) and not small:
            return body, ctype
        im.seek(0)
        if im.mode in ("RGBA", "LA", "P"):
            im = im.convert("RGBA")
            bg = Image.new("RGB", im.size, (255, 255, 255))
            bg.paste(im, mask=im.split()[3])
            im = bg
        else:
            im = im.convert("RGB")
        if small and im.width > 640:
            im = im.resize((640, max(1, im.height * 640 // im.width)))
        out = io.BytesIO()
        im.convert("P", palette=Image.ADAPTIVE, colors=128 if small else 256).save(out, "PNG", optimize=False)
        return out.getvalue(), "image/png"
    except Exception:
        return body, ctype


Proxy.image = _convert


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def addresses():
    out = set()
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("192.0.2.1", 9))
        out.add(s.getsockname()[0])
        s.close()
    except OSError:
        pass
    return sorted(out) or ["(adres tego komputera)"]


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    SIMPLIFY = "never" if "--full" in sys.argv else "always" if "--simple" in sys.argv else "auto"
    port = int(args[0]) if args else 8080
    srv = Server(("0.0.0.0", port), Proxy)
    print("WebATOS proxy na porcie %d.  W \\SYSTEM\\WEB.CFG na Atari wpisz:" % port)
    for a in addresses():
        print("    PROXY=%s:%d" % (a, port))
    print("(w Hatari ze slirp: PROXY=10.0.2.2:%d)  Ctrl+C konczy." % port)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
