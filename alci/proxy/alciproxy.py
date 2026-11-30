#!/usr/bin/env python3
"""alciproxy: an HTTP proxy that brings today's web to Alci's browser.

It runs on a modern computer (Windows, Linux or macOS, with Python 3.7 or
later) on the same network as the old PC, or on a server elsewhere. The
old PC asks it for pages over plain HTTP; the proxy fetches them, https:
included, and sends them back simplified for an 8088: no scripts, no style
sheets, plain ASCII text, at most about 40 KB, and links short enough for
the browser's 100-character address. Pictures are shrunk to 16-colour GIF
files when Pillow is installed (pip install pillow).

Three ways to use it from Alci's browser, in /etc/www.cfg:
  proxy=192.168.1.10:8080                     every page through it
  reader=http://192.168.1.10:8080/read.php?a= only https: pages, as with
                                              FrogFind's reader
  home=http://192.168.1.10:8080/              its page with a search box

Any browser that can use an HTTP proxy (Netscape, old Internet Explorer,
Lynx) can use it the same way.

Run:  python alciproxy.py            (port 8080, this network only)
      python alciproxy.py --help     (all the options)

It answers only computers of the local network unless --allow says
otherwise: on a server on the Internet, give the address of your home
connection (--allow 203.0.113.7), or it becomes a proxy for anyone.
"""

import argparse
import gzip
import html
import html.parser
import ipaddress
import re
import socket
import ssl
import sys
import threading
import time
import unicodedata
import urllib.error
import urllib.parse
import urllib.request
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

VERSION = "0.1"

try:
    from PIL import Image
except ImportError:                     # pictures then pass unchanged
    Image = None

PRIVATE = ["127.0.0.0/8", "10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16",
           "169.254.0.0/16", "::1/128", "fc00::/7", "fe80::/10"]

# tags kept, with the attributes kept on each; everything else is dropped
# but its text stays, except inside the tags of DROP
KEEP = {
    "a": ("href",), "p": (), "br": (), "hr": (), "pre": (), "code": (),
    "h1": (), "h2": (), "h3": (), "h4": (), "h5": (), "h6": (),
    "ul": (), "ol": (), "li": (), "dl": (), "dt": (), "dd": (),
    "b": (), "strong": (), "i": (), "em": (), "u": (), "tt": (),
    "blockquote": (), "center": (), "title": (),
    "table": (), "tr": (), "td": ("colspan",), "th": ("colspan",),
    "form": ("action", "method"),
    "input": ("type", "name", "value", "size", "checked"),
    "select": ("name",), "option": ("value", "selected"),
    "textarea": ("name", "rows", "cols"),
    "img": ("src", "alt"),
}
DROP = {"script", "style", "noscript", "svg", "iframe", "template",
        "canvas", "object", "embed", "video", "audio", "head", "math",
        "button"}
BREAK = {"div", "section", "article", "main", "header", "footer", "nav",
         "aside", "figure", "figcaption", "address", "details", "summary"}
VOID = {"br", "hr", "img", "input", "meta", "link", "source", "wbr"}
URLATTR = {"href", "src", "action"}

# letters that NFKD does not reduce to ASCII
ASCII = {
    "‘": "'", "’": "'", "‚": "'", "‛": "'",
    "“": '"', "”": '"', "„": '"', "«": '"',
    "»": '"', "‹": "<", "›": ">", "–": "-",
    "—": "-", "―": "-", "−": "-", "…": "...",
    " ": " ", " ": " ", " ": " ", " ": " ",
    "​": "", "­": "", "•": "*", "·": "*",
    "ß": "ss", "æ": "ae", "Æ": "AE", "œ": "oe",
    "Œ": "OE", "ø": "o", "Ø": "O", "ł": "l",
    "Ł": "L", "ð": "d", "Ð": "D", "þ": "th",
    "Þ": "Th", "€": "EUR", "£": "GBP", "©": "(c)",
    "®": "(R)", "™": "(TM)", "°": " deg", "×": "x",
    "÷": "/", "½": "1/2", "¼": "1/4", "¾": "3/4",
}


def to_ascii(text):
    out = []
    for ch in text:
        if ch < "\x80":
            out.append(ch)
        elif ch in ASCII:
            out.append(ASCII[ch])
        else:
            d = unicodedata.normalize("NFKD", ch)
            d = "".join(c for c in d if c < "\x80")
            out.append(d if d else "?")
    return "".join(out)


class Links:
    """Short addresses (/l/N) for links longer than the browser takes."""

    def __init__(self):
        self.lock = threading.Lock()
        self.urls = {}
        self.ids = {}

    def short(self, url):
        with self.lock:
            if url not in self.ids:
                n = len(self.urls) + 1
                self.urls[n] = url
                self.ids[url] = n
            return self.ids[url]

    def get(self, n):
        with self.lock:
            return self.urls.get(n)


class Cache:
    """Pages fetched in the last minute: a redirect sent back to the
    browser is then answered without a second fetch."""

    def __init__(self, seconds=60):
        self.lock = threading.Lock()
        self.items = {}
        self.seconds = seconds

    def put(self, url, value):
        with self.lock:
            now = time.time()
            for k in [k for k, v in self.items.items() if v[0] < now]:
                del self.items[k]
            self.items[url] = (now + self.seconds, value)

    def get(self, url):
        with self.lock:
            v = self.items.get(url)
            return v[1] if v and v[0] >= time.time() else None


class Simplifier(html.parser.HTMLParser):
    """Rebuilds a page with the tags of KEEP only."""

    def __init__(self, base, shorten, limit, only_main, pictures=None):
        super().__init__(convert_charrefs=True)
        self.base = base
        self.pictures = pictures        # url -> link to the picture, Alci
        self.shorten = shorten          # url -> address for the page
        self.limit = limit
        self.only_main = only_main      # inside <main>/<article> only
        self.out = []
        self.size = 0
        self.full = False
        self.drop = 0                   # depth inside DROP tags
        self.main = 0                   # depth inside main/article
        self.title = ""
        self.in_title = False
        self.pre = 0
        self.space = True
        self.gap = False                # a dropped tag between two texts
        self.broken = True              # the last thing out was a break

    def emit(self, s):
        if self.full:
            return
        self.broken = s == "\n<br>"
        self.out.append(s)
        self.size += len(s)
        if self.size > self.limit:
            self.full = True

    def visible(self):
        return not self.drop and (not self.only_main or self.main)

    def handle_starttag(self, tag, attrs):
        if tag in ("main", "article"):
            self.main += 1
        if tag == "title":
            self.in_title = True
            return
        if tag in DROP:
            if tag not in VOID:
                self.drop += 1
            return
        if not self.visible():
            return
        if tag in BREAK:
            if not self.broken:
                self.emit("\n<br>")
            self.space = True
            return
        if tag not in KEEP:
            self.gap = True
            return
        if tag == "pre":
            self.pre += 1
        if tag == "a" and self.out and self.out[-1] == "</a>":
            self.emit(" ")              # two links side by side
        if tag == "img" and self.pictures:
            # Alci's browser: a link to the picture drawn for its screen
            a = dict(attrs)
            src = a.get("src") or ""
            if not src or src.startswith("data:"):
                return
            alt = to_ascii(re.sub(r"\s+", " ", a.get("alt") or "").strip())
            link = self.pictures(urllib.parse.urljoin(self.base, src))
            self.emit('<a href="%s">[%s]</a> ' % (
                link, html.escape("picture: " + alt[:40] if alt else
                                  "picture")))
            return
        parts = [tag]
        for name, value in attrs:
            if name not in KEEP[tag] or value is None:
                continue
            if name in URLATTR:
                value = self.shorten(urllib.parse.urljoin(self.base, value))
            elif tag == "img" and name == "alt" and not value.strip():
                continue
            parts.append('%s="%s"' % (name, html.escape(to_ascii(value))))
        if tag == "img" and not any(p.startswith("alt=") for p in parts):
            parts.append('alt="picture"')
        self.emit("<%s>" % " ".join(parts))
        if tag in ("p", "li", "h1", "h2", "h3", "h4", "h5", "h6", "tr", "dt",
                   "dd", "blockquote"):
            self.space = True

    def handle_startendtag(self, tag, attrs):
        self.handle_starttag(tag, attrs)

    def handle_endtag(self, tag):
        if tag in ("main", "article") and self.main:
            self.main -= 1
        if tag == "title":
            self.in_title = False
            return
        if tag in DROP:
            if self.drop:
                self.drop -= 1
            return
        if not self.visible():
            return
        if tag not in KEEP or tag in VOID:
            self.gap = True
            return
        if tag == "pre" and self.pre:
            self.pre -= 1
        self.emit("</%s>" % tag)

    def handle_data(self, data):
        if self.in_title:
            self.title += data
            return
        if not self.visible():
            return
        text = to_ascii(data)
        if not self.pre:
            text = re.sub(r"\s+", " ", text)
            if self.gap and not self.space and not text.startswith(" "):
                text = " " + text
            if self.space:
                text = text.lstrip()
            if not text:
                return
            self.gap = False
            self.space = text.endswith(" ")
        self.emit(html.escape(text, quote=False))


def simplify(body, charset, url, shorten, limit, reader, pictures=None):
    text = body.decode(charset or "utf-8", errors="replace")
    only_main = bool(reader and re.search(r"<(main|article)[\s>]", text, re.I))
    # reader: True (only the page's <main> or <article>, if it has one),
    # False (the whole page)
    p = Simplifier(url, shorten, limit, only_main, pictures)
    p.feed(text)
    p.close()
    title = to_ascii(re.sub(r"\s+", " ", p.title).strip()) or url
    page = ["<html><head><title>%s</title></head><body>" %
            html.escape(title, quote=False)]
    if reader:
        page.append("<h2>%s</h2>" % html.escape(title, quote=False))
    page.extend(p.out)
    if p.full:
        page.append("<hr><p>[The proxy cut this page here: it is too long "
                    "for the browser.]</p>")
    page.append("</body></html>\n")
    return "".join(page).encode("ascii", errors="replace")


def picture(body, width, colours):
    im = Image.open(__import__("io").BytesIO(body))
    im.load()
    if im.mode in ("RGBA", "LA", "P"):
        im = im.convert("RGBA")
        bg = Image.new("RGBA", im.size, (255, 255, 255, 255))
        bg.alpha_composite(im)
        im = bg
    im = im.convert("RGB")
    if im.width > width:
        im = im.resize((width, max(1, im.height * width // im.width)))
    im = im.quantize(colors=colours, dither=Image.Dither.FLOYDSTEINBERG
                     if hasattr(Image, "Dither") else 3)
    out = __import__("io").BytesIO()
    im.save(out, "GIF")
    return out.getvalue()


def cells(body, cellh, cols, rows, width, height):
    """A picture as Alci's browser draws it: one-bit cells of 8 pixels by
    the screen's cell height, at most cols x rows cells, for a screen of
    width x height cells (its pixels' shape, 4:3 overall). Returns the
    header "AIMG", columns, rows, cell height, bits (1), then the cells,
    row by row, each cellh bytes from the top, the leftmost pixel in the
    high bit, 1 for ink."""
    import io
    im = Image.open(io.BytesIO(body))
    im.load()
    if im.mode in ("RGBA", "LA", "P", "PA"):
        im = im.convert("RGBA")
        bg = Image.new("RGBA", im.size, (255, 255, 255, 255))
        bg.alpha_composite(im)
        im = bg
    im = im.convert("L")
    # height / width of one screen pixel on a 4:3 screen
    aspect = 3.0 * width * 8 / (4.0 * height * cellh)
    iw, ih = im.size
    maxw, maxh = cols * 8, rows * cellh
    tw = min(maxw, iw)
    th = max(1, round(tw * ih / (iw * aspect)))
    if th > maxh:
        th = maxh
        tw = max(1, round(th * aspect * iw / ih))
    im = im.resize((tw, th), Image.LANCZOS if hasattr(Image, "LANCZOS")
                   else 1).convert("1")        # Floyd-Steinberg dither
    cw, ch = (tw + 7) // 8, (th + cellh - 1) // cellh
    canvas = Image.new("1", (cw * 8, ch * cellh), 1)
    canvas.paste(im, (0, 0))
    px = canvas.load()
    out = bytearray(b"AIMG" + bytes((cw, ch, cellh, 1)))
    for cy in range(ch):
        for cx in range(cw):
            for r in range(cellh):
                y, b = cy * cellh + r, 0
                for c in range(8):
                    b = b << 1 | (px[cx * 8 + c, y] == 0)
                out.append(b)
    return bytes(out)


class Proxy(BaseHTTPRequestHandler):
    server_version = "alciproxy/" + VERSION
    protocol_version = "HTTP/1.0"

    # -- helpers --------------------------------------------------------

    def log_message(self, fmt, *args):
        if not self.server.opts.quiet:
            sys.stderr.write("%s %s %s\n" % (time.strftime("%H:%M:%S"),
                                             self.client_address[0],
                                             fmt % args))

    def allowed(self):
        try:
            ip = ipaddress.ip_address(self.client_address[0])
        except ValueError:
            return False
        if ip.version == 6 and ip.ipv4_mapped:
            ip = ip.ipv4_mapped
        return any(ip in n for n in self.server.allow)

    def send(self, code, body, ctype="text/html", headers=()):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def message(self, code, title, text):
        body = ("<html><head><title>%s</title></head><body><h2>%s</h2>"
                "<p>%s</p><p><a href=\"%s\">alciproxy</a></p></body></html>\n" %
                (title, title, html.escape(to_ascii(text)), self.own("/")))
        self.send(code, body.encode("ascii", errors="replace"))

    def own(self, path):
        """This proxy's address as the old PC reaches it."""
        host = self.headers.get("Host", "")
        name = host.rsplit(":", 1)[0] if host else ""
        target = urllib.parse.urlsplit(self.path).hostname \
            if self.path.startswith("http") else None
        if not name or (target and name == target):
            name = self.connection.getsockname()[0]
        return "http://%s:%d%s" % (name, self.server.server_address[1], path)

    def is_own(self, parts):
        """Is this absolute address one of the proxy's own pages?"""
        host = (parts.hostname or "").lower()
        if host == "alciproxy":
            return True
        port = parts.port or (443 if parts.scheme == "https" else 80)
        if port != self.server.server_address[1]:
            return False
        names = {"localhost", self.connection.getsockname()[0]}
        if self.server.opts.name:
            names.add(self.server.opts.name.lower())
        return host in names

    def shortener(self):
        limit = self.server.opts.max_link

        def short(url):
            url = unduck(url)
            if len(url) <= limit or not url.startswith("http"):
                return url
            return self.own("/l/%d" % self.server.links.short(url))
        return short

    # -- requests -------------------------------------------------------

    def do_HEAD(self):
        self.do_GET()

    def do_POST(self):
        self.do_GET()

    def do_GET(self):
        if not self.allowed():
            self.message(403, "Not allowed",
                         "This proxy does not answer %s: see --allow." %
                         self.client_address[0])
            return
        path = self.path
        if path.startswith(("http://", "https://")):
            parts = urllib.parse.urlsplit(path)
            if not self.is_own(parts):
                self.fetch(path, reader=False)
                return
            path = urllib.parse.urlunsplit(("", "", parts.path or "/",
                                            parts.query, ""))
        self.internal(path)

    def internal(self, path):
        parts = urllib.parse.urlsplit(path)
        q = urllib.parse.parse_qs(parts.query)
        if parts.path in ("/read.php", "/read") and "a" in q:
            self.fetch(q["a"][0], reader=True)
        elif parts.path.startswith("/l/") and parts.path[3:].isdigit():
            url = self.server.links.get(int(parts.path[3:]))
            if url:
                self.send(302, b"", headers=[("Location", url)])
            else:
                self.message(404, "Link expired",
                             "The proxy was restarted: go back and reload "
                             "the page.")
        elif parts.path.startswith("/p/") and parts.path[3:].isdigit():
            self.picture(int(parts.path[3:]), q)
        elif parts.path == "/go" and "u" in q:
            url = q["u"][0].strip()
            if not re.match(r"https?://", url):
                url = "http://" + url
            self.send(302, b"", headers=[("Location", url)])
        elif parts.path == "/search" and "q" in q:
            self.fetch(self.server.opts.search +
                       urllib.parse.quote_plus(q["q"][0]), reader=False)
        elif parts.path == "/":
            self.home()
        else:
            self.message(404, "Not found", parts.path)

    def picture(self, n, q):
        url = self.server.pictures.get(n)
        if not url:
            self.message(404, "Picture expired",
                         "The proxy was restarted: reload the page.")
            return
        if Image is None:
            self.message(501, "No pictures",
                         "Install Pillow on the proxy's computer: "
                         "pip install pillow")
            return
        try:
            num = {k: int(q[k][0]) for k in "hcrWH"}
        except (KeyError, ValueError):
            num = {"h": 8, "c": 40, "r": 20, "W": 80, "H": 25}
        opts = self.server.opts
        req = urllib.request.Request(url, headers={
            "User-Agent": opts.agent, "Accept": "image/*",
            "Referer": url})
        try:
            with self.server.opener.open(req, timeout=opts.timeout) as r:
                body = r.read(opts.max_fetch + 1)
            data = cells(body, max(1, min(num["h"], 32)),
                         max(1, min(num["c"], 80)), max(1, min(num["r"], 60)),
                         max(1, num["W"]), max(1, num["H"]))
        except Exception as e:
            self.message(502, "Cannot show the picture", "%s: %s" % (url, e))
            return
        self.send(200, data, "image/x-alci")

    def home(self):
        body = ("<html><head><title>alciproxy</title></head><body>"
                "<h2>alciproxy %s</h2>"
                "<form action=\"%s\"><p>Search: <input name=\"q\" size=\"30\">"
                "<input type=\"submit\" value=\"Search\"></p></form>"
                "<form action=\"%s\"><p>Address: <input name=\"u\" size=\"30\">"
                "<input type=\"submit\" value=\"Go\"></p></form>"
                "<p>Pictures: %s.</p></body></html>\n" %
                (VERSION, self.own("/search"), self.own("/go"),
                 "shrunk to GIF" if Image else
                 "unchanged (install Pillow to shrink them)"))
        self.send(200, body.encode("ascii"))

    def fetch(self, url, reader):
        opts = self.server.opts
        if not re.match(r"https?://", url):
            url = "http://" + url
        url = unduck(url)
        got = self.server.cache.get(url)
        if got is None:
            data = None
            if self.command == "POST":
                n = int(self.headers.get("Content-Length") or 0)
                data = self.rfile.read(n) if n else b""
            req = urllib.request.Request(url, data=data, headers={
                "User-Agent": opts.agent,
                "Accept": "text/html,text/plain,image/*;q=0.8,*/*;q=0.5",
                "Accept-Language": opts.language,
                "Accept-Encoding": "gzip, deflate",
            })
            if data is not None:
                req.add_header("Content-Type", self.headers.get(
                    "Content-Type", "application/x-www-form-urlencoded"))
            try:
                with self.server.opener.open(req, timeout=opts.timeout) as r:
                    body = r.read(opts.max_fetch + 1)
                    final = r.geturl()
                    info = r.headers
                    code = r.status
            except urllib.error.HTTPError as e:
                if 300 <= e.code < 400:     # urllib gave up: a loop
                    self.message(502, "Too many redirects", url)
                    return
                body, final, info, code = e.read(opts.max_fetch + 1), url, \
                    e.headers, e.code
            except Exception as e:      # DNS, TLS, timeout...
                self.message(502, "Cannot open the page",
                             "%s: %s" % (url, e))
                return
            enc = (info.get("Content-Encoding") or "").lower()
            try:
                if enc == "gzip":
                    body = gzip.decompress(body)
                elif enc == "deflate":
                    body = zlib.decompress(body, -zlib.MAX_WBITS)
            except Exception:
                pass
            got = (code, final, info.get_content_type(),
                   info.get_content_charset(), body)
            if final != url:
                # the browser must know the address it is really on,
                # or its relative links go astray: send it there, and
                # answer the second request from the cache
                self.server.cache.put(final, got)
                self.send(302, b"", headers=[("Location", final)])
                return
        code, final, ctype, charset, body = got
        if ctype in ("text/html", "application/xhtml+xml"):
            if charset is None:
                m = re.search(rb'<meta[^>]+charset=["\']?([\w-]+)', body[:4096],
                              re.I)
                charset = m.group(1).decode() if m else "utf-8"
            pictures = None
            if "Contiki" in self.headers.get("User-Agent", ""):
                # Alci's desktop browser: pictures as links it can open
                pictures = lambda u: "http://alciproxy/p/%d" % \
                    self.server.pictures.short(u)
            try:
                body = simplify(body, charset, final, self.shortener(),
                                opts.max_page, reader or not opts.full,
                                pictures)
            except LookupError:
                body = simplify(body, "utf-8", final, self.shortener(),
                                opts.max_page, reader or not opts.full,
                                pictures)
            self.send(code, body, "text/html")
        elif ctype.startswith("image/") and Image and not opts.no_pictures:
            try:
                body = picture(body, opts.picture_width, opts.colours)
                self.send(code, body, "image/gif")
            except Exception:
                self.send(code, body, ctype)
        elif ctype.startswith("text/"):
            text = body.decode(charset or "utf-8", errors="replace")
            self.send(code, to_ascii(text).encode("ascii", errors="replace"),
                      ctype)
        else:
            self.send(code, body, ctype)


def unduck(url):
    """DuckDuckGo's result links lead through its own redirect."""
    p = urllib.parse.urlsplit(url)
    if p.hostname and p.hostname.endswith("duckduckgo.com") and \
            p.path.startswith("/l/"):
        u = urllib.parse.parse_qs(p.query).get("uddg")
        if u:
            return u[0]
    return url


class Server(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, opts):
        family = socket.AF_INET6 if ":" in opts.bind else socket.AF_INET
        self.address_family = family
        super().__init__((opts.bind, opts.port), Proxy)
        self.opts = opts
        self.links = Links()
        self.pictures = Links()
        self.cache = Cache()
        self.allow = []
        for a in opts.allow.split(","):
            a = a.strip()
            if a == "local":
                self.allow += [ipaddress.ip_network(n) for n in PRIVATE]
            elif a == "any":
                self.allow += [ipaddress.ip_network("0.0.0.0/0"),
                               ipaddress.ip_network("::/0")]
            elif a:
                self.allow.append(ipaddress.ip_network(a, strict=False))
        ctx = ssl.create_default_context()
        if opts.insecure:
            ctx.check_hostname = False
            ctx.verify_mode = ssl.CERT_NONE
        self.opener = urllib.request.build_opener(
            urllib.request.HTTPSHandler(context=ctx))


def main():
    a = argparse.ArgumentParser(
        description="HTTP proxy that brings today's web, https: included, "
        "to Alci's browser and other old browsers.")
    a.add_argument("--port", type=int, default=8080,
                   help="port to listen on (default 8080)")
    a.add_argument("--bind", default="0.0.0.0",
                   help="address to listen on (default all)")
    a.add_argument("--allow", default="local",
                   help="who may use it: 'local' (the local networks, the "
                   "default), 'any', or addresses and networks separated "
                   "by commas, e.g. local,203.0.113.7")
    a.add_argument("--name", default="",
                   help="the name or address the old PC uses for this "
                   "proxy, if it is not the one it connects to (behind NAT)")
    a.add_argument("--full", action="store_true",
                   help="keep whole pages; by default a page that marks its "
                   "text with <main> or <article> is cut to that, without "
                   "the site's menus")
    a.add_argument("--max-page", type=int, default=40000,
                   help="largest page sent, in bytes (default 40000: the "
                   "browser keeps 48 KB)")
    a.add_argument("--max-link", type=int, default=90,
                   help="longer links get a short /l/N address (default 90; "
                   "the browser takes 100 characters)")
    a.add_argument("--max-fetch", type=int, default=4000000,
                   help="most bytes read from a site (default 4000000)")
    a.add_argument("--picture-width", type=int, default=320,
                   help="pictures shrunk to this width (default 320)")
    a.add_argument("--colours", type=int, default=16,
                   help="colours of the pictures (default 16)")
    a.add_argument("--no-pictures", action="store_true",
                   help="leave pictures as they are")
    a.add_argument("--search", default="https://lite.duckduckgo.com/lite/?q=",
                   help="search page the query is appended to")
    a.add_argument("--agent", default="Mozilla/5.0 (compatible; alciproxy/%s;"
                   " +https://github.com/proxybarrio/alci)" % VERSION,
                   help="User-Agent sent to the sites")
    a.add_argument("--language", default="en,it;q=0.8",
                   help="Accept-Language sent to the sites")
    a.add_argument("--timeout", type=float, default=20,
                   help="seconds to wait for a site (default 20)")
    a.add_argument("--insecure", action="store_true",
                   help="do not check the sites' certificates")
    a.add_argument("--quiet", action="store_true", help="no log lines")
    opts = a.parse_args()
    try:
        server = Server(opts)
    except OSError as e:
        sys.exit("cannot listen on port %d: %s" % (opts.port, e))
    names = set()
    try:
        names.add(socket.gethostbyname(socket.gethostname()))
    except OSError:
        pass
    print("alciproxy %s on port %d%s; pictures %s" %
          (VERSION, opts.port,
           " (this computer: %s)" % ", ".join(sorted(names)) if names else "",
           "shrunk to GIF" if Image else "unchanged (no Pillow)"))
    print("In Alci's /etc/www.cfg:  proxy=<this computer's address>:%d" %
          opts.port)
    if opts.allow != "local":
        print("Answers: %s" % opts.allow)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("stopped")


if __name__ == "__main__":
    main()
