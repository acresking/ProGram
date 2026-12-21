"""Source kinds. Each one yields raw benefit dicts; run.py enriches and merges them.

Raw dict keys: title, description, url, image, merchant, discount, coupon,
expires (YYYY-MM-DD), clubs (list of club ids), locations [{name, lat, lng}], online (bool).
"""
import html
import json
import re
from html.parser import HTMLParser
import urllib.parse
import xml.etree.ElementTree as ET

from pipeline import extract

LD_TYPES = {"offer", "product", "event", "localbusiness", "restaurant", "store", "article", "newsarticle", "webpage"}


def _ld_type(d):
    t = d.get("@type", "")
    if isinstance(t, list):
        t = t[0] if t else ""
    return str(t).lower()


def benefit_from_page(url, page_html, club_ids):
    f = extract.page_fields(page_html)
    meta = f["meta"]
    b = {"url": url, "clubs": list(club_ids), "locations": []}
    best = None
    for d in f["ld"]:
        t = _ld_type(d)
        if t in ("offer", "product", "event"):
            best = d
            break
        if t in LD_TYPES and best is None:
            best = d
    if best:
        b["title"] = extract.clean(best.get("name") or best.get("headline") or "")
        b["description"] = extract.clean(best.get("description") or "")
        img = best.get("image")
        if isinstance(img, list):
            img = img[0] if img else None
        if isinstance(img, dict):
            img = img.get("url")
        b["image"] = img
        b["expires"] = extract.iso_date(best.get("validThrough") or best.get("endDate") or best.get("priceValidUntil"))
        seller = best.get("seller") or best.get("offeredBy") or best.get("brand") or best.get("organizer")
        if isinstance(seller, dict):
            b["merchant"] = extract.clean(seller.get("name", ""))
        for d in f["ld"]:
            geo = d.get("geo") if isinstance(d, dict) else None
            if isinstance(geo, dict) and geo.get("latitude"):
                try:
                    b["locations"].append({"name": extract.clean(d.get("name", "")),
                                           "lat": float(geo["latitude"]), "lng": float(geo["longitude"])})
                except (TypeError, ValueError):
                    pass
    b.setdefault("title", "")
    if not b["title"]:
        b["title"] = meta.get("og:title") or f["title"]
    if not b.get("description"):
        b["description"] = meta.get("og:description") or meta.get("description") or ""
    if not b.get("image"):
        b["image"] = meta.get("og:image")
    if b.get("image"):
        b["image"] = urllib.parse.urljoin(url, b["image"])
    body = extract.text_of(page_html)
    text = " ".join([b["title"], b["description"], body])
    b["discount"] = extract.discount(b["title"] + " " + b["description"]) or extract.discount(body)
    b["coupon"] = extract.coupon(text)
    b["expires"] = b.get("expires") or extract.expiry(b["description"] + " " + body)
    b["online"] = any(w in text for w in ("אונליין", "באתר", "online", "קוד קופון"))
    # Clubs and categories only from the benefit itself: the page body includes the site menu,
    # which names every club and category of the site.
    b["_text"] = (b["title"] + " " + b["description"])[:3000]
    return b


# ---------- sitemap: every page in the club's sitemap whose address looks like a benefit ----------

def sitemap_urls(fetcher, sitemap_url, include, exclude, limit, depth=0):
    text, _ = fetcher.get(sitemap_url)
    try:
        root = ET.fromstring(text.encode("utf-8"))
    except ET.ParseError:
        return []
    ns = {"s": root.tag.split("}")[0].strip("{")} if root.tag.startswith("{") else {}
    q = (lambda n: "s:" + n) if ns else (lambda n: n)
    out = []
    if root.tag.endswith("sitemapindex") and depth < 2:
        for loc in root.findall(".//%s/%s" % (q("sitemap"), q("loc")), ns):
            sub = loc.text.strip()
            if include.search(sub) or "benefit" in sub.lower() or "page" in sub.lower() or "post" in sub.lower():
                out += sitemap_urls(fetcher, sub, include, exclude, limit - len(out), depth + 1)
            if len(out) >= limit:
                break
        return out[:limit]
    for u in root.findall(".//%s" % q("url"), ns):
        loc = u.find(q("loc"), ns)
        if loc is None or not loc.text:
            continue
        link = loc.text.strip()
        if include.search(urllib.parse.unquote(link)) and not (exclude and exclude.search(link)):
            lm = u.find(q("lastmod"), ns)
            out.append((link, lm.text.strip() if lm is not None and lm.text else ""))
    out.sort(key=lambda x: x[1], reverse=True)  # newest first
    return out[:limit]


def run_sitemap(fetcher, src, log):
    include = re.compile(src.get("include", r"benefit|hatava|hatavot|הטב|deal|offer|mivtza|מבצע"), re.I)
    exclude = re.compile(src["exclude"], re.I) if src.get("exclude") else None
    maps = src.get("sitemaps") or fetcher.sitemaps(src["site"].rstrip("/")) or [src["site"].rstrip("/") + "/sitemap.xml"]
    seen = set()
    for sm in maps:
        try:
            urls = sitemap_urls(fetcher, sm, include, exclude, src.get("max_pages", 150))
        except Exception as e:
            log("sitemap %s: %s" % (sm, e))
            continue
        for link, _ in urls:
            if link in seen:
                continue
            seen.add(link)
            yield from _page(fetcher, link, src, log)


def _page(fetcher, link, src, log):
    try:
        page, _ = fetcher.get(link)
    except Exception as e:
        log("page %s: %s" % (link, e))
        return
    b = benefit_from_page(link, page, src.get("clubs") or [src["club"]])
    if b["title"]:
        yield b


# ---------- listing: one page that links to many benefit pages ----------

_HREF = re.compile(r'href\s*=\s*["\']([^"\'#]+)["\']', re.I)


def run_listing(fetcher, src, log):
    include = re.compile(src["link_include"], re.I)
    links = []
    for listing in src["urls"] if "urls" in src else [src["url"]]:
        try:
            page, _ = fetcher.get(listing)
        except Exception as e:
            log("listing %s: %s" % (listing, e))
            continue
        for h in _HREF.findall(page):
            full = urllib.parse.urljoin(listing, h)
            if include.search(urllib.parse.unquote(full)) and full not in links:
                links.append(full)
    for link in links[: src.get("max_pages", 150)]:
        yield from _page(fetcher, link, src, log)


# ---------- json: an official API that returns the benefits as JSON ----------

def dig(obj, path):
    for part in path.split(".") if path else []:
        if isinstance(obj, list):
            try:
                obj = obj[int(part)]
            except (ValueError, IndexError):
                return None
        elif isinstance(obj, dict):
            obj = obj.get(part)
        else:
            return None
    return obj


def run_json(fetcher, src, log):
    body = json.dumps(src["body"]).encode() if src.get("body") is not None else None
    headers = {"Accept": "application/json", **({"Content-Type": "application/json"} if body else {}), **src.get("headers", {})}
    pages = src.get("pages", 1)
    for page_no in range(1, pages + 1):
        url = src["url"].replace("{page}", str(page_no))
        try:
            status, raw, _ = fetcher.get_bytes(url, data=body, headers=headers, method=src.get("method"))
            data = json.loads(raw.decode("utf-8", "replace"))
        except Exception as e:
            log("json %s: %s" % (url, e))
            return
        items = dig(data, src.get("items", "")) or []
        if not items:
            return
        fmap = src["fields"]
        for it in items:
            g = lambda k: dig(it, fmap[k]) if fmap.get(k) else None
            title = extract.clean(str(g("title") or ""))
            if not title:
                continue
            link = g("url")
            link = urllib.parse.urljoin(src.get("url_prefix", src["url"]), str(link)) if link else src.get("fallback_url", src["url"])
            desc = extract.clean(str(g("description") or ""))
            img = g("image")
            text = title + " " + desc
            yield {
                "title": title, "description": desc, "url": link,
                "image": urllib.parse.urljoin(src.get("url_prefix", src["url"]), str(img)) if img else None,
                "merchant": extract.clean(str(g("merchant") or "")) or None,
                "discount": extract.clean(str(g("discount") or "")) or extract.discount(text),
                "coupon": (str(g("coupon")) if g("coupon") else None) or extract.coupon(text),
                "expires": extract.iso_date(g("expires")) or extract.expiry(text),
                "clubs": src.get("clubs") or [src["club"]], "locations": [], "online": None, "_text": text,
            }


# ---------- rss: news and consumer sites (general coupons, not a club's own catalog) ----------

def run_rss(fetcher, src, log):
    url = src.get("url") or ("https://news.google.com/rss/search?q=%s&hl=he&gl=IL&ceid=IL:he"
                             % urllib.parse.quote(src["query"] + " when:%dd" % src.get("days", 14)))
    try:
        text, _ = fetcher.get(url, check_robots=False)
        root = ET.fromstring(text.encode("utf-8"))
    except Exception as e:
        log("rss %s: %s" % (url, e))
        return
    for item in root.iter("item"):
        title = extract.clean(item.findtext("title") or "")
        desc = extract.text_of(item.findtext("description") or "", 600)
        text = title + " " + desc
        if not any(w in text for w in extract.OFF_WORDS + ("קופון", "מבצע", "%")):
            continue
        yield {
            "title": title, "description": desc, "url": item.findtext("link"), "image": None,
            "merchant": extract.clean(item.findtext("source") or "") or None,
            "discount": extract.discount(text), "coupon": extract.coupon(text),
            "expires": extract.expiry(text), "clubs": src.get("clubs", []), "locations": [],
            "online": None, "published": item.findtext("pubDate"), "_text": text,
        }


# ---------- coupons: a coupon site's page that shows many coupons ----------

_SCRIPT_JSON = re.compile(r'<script[^>]+(?:id="__NEXT_DATA__"|type="application/json")[^>]*>(.*?)</script>', re.S | re.I)
CODE_KEYS = ("coupon_code", "couponcode", "code", "promo_code", "promocode", "coupon")
TITLE_KEYS = ("title", "description", "name", "headline", "text")
URL_KEYS = ("url", "link", "company_site", "store_url", "affiliate_url", "href")
END_KEYS = ("expiry", "expires", "expiration_date", "end_date", "valid_until", "enddate", "expire_date")
STORE_KEYS = ("company_name", "store_name", "store", "company", "brand", "merchant", "shop")


def _first(d, keys):
    low = {k.lower(): v for k, v in d.items()}
    for k in keys:
        v = low.get(k)
        if isinstance(v, dict):
            v = v.get("name") or v.get("title")
        if v not in (None, "", [], {}) and not isinstance(v, (list, dict)):
            return str(v).strip()
    return None


def coupons_from_json(page_html, base_url):
    """Coupons a site embeds as JSON (Next.js __NEXT_DATA__ and the like): every object with a code field."""
    out = []

    def walk(o, depth=0):
        if depth > 12:
            return
        if isinstance(o, dict):
            code = _first(o, CODE_KEYS)
            title = _first(o, TITLE_KEYS)
            if code and title and 2 < len(code) <= 30 and " " not in code:
                value, kind = _first(o, ("value", "discount", "amount")), (_first(o, ("type", "discount_type")) or "").lower()
                disc = None
                if value:
                    disc = value + ("%" if "prec" in kind or "perc" in kind or kind == "%" else "") if re.fullmatch(r"[\d.]+", value) else value
                link = _first(o, URL_KEYS)
                text = title + " " + (_first(o, ("full_description", "terms", "details")) or "")
                out.append({
                    "title": title, "description": extract.clean(text)[:400],
                    "url": urllib.parse.urljoin(base_url, link) if link else base_url, "image": None,
                    "merchant": _first(o, STORE_KEYS), "discount": disc or extract.discount(text), "coupon": code,
                    "expires": extract.iso_date(_first(o, END_KEYS)) or extract.expiry(text),
                    "clubs": [], "locations": [], "online": True, "_text": text,
                })
                return
            for v in o.values():
                walk(v, depth + 1)
        elif isinstance(o, list):
            for v in o:
                walk(v, depth + 1)

    for block in _SCRIPT_JSON.findall(page_html):
        try:
            walk(json.loads(html.unescape(block)))
        except ValueError:
            continue
    return out


class _Lines(HTMLParser):
    """Visible text split into lines at block elements; data-code attributes become [[code]] markers."""
    BLOCK = {"p", "div", "li", "article", "section", "h1", "h2", "h3", "h4", "h5", "tr", "td", "br", "span"}

    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.lines, self.cur, self.skip, self.heads, self.links = [], [], 0, [], []
        self.in_head = False

    def flush(self):
        t = extract.clean(" ".join(self.cur))
        if t:
            self.lines.append((t, self.in_head, self.links[-1] if self.links else None))
        self.cur = []

    def handle_starttag(self, tag, attrs):
        if tag in ("script", "style", "noscript", "template", "svg"):
            self.skip += 1
            return
        a = dict(attrs)
        for k in ("data-code", "data-coupon", "data-clipboard-text", "data-promo"):
            if a.get(k):
                self.cur.append("[[%s]]" % a[k])
        if tag == "a" and a.get("href"):
            self.links.append(a["href"])
        if tag in self.BLOCK:
            self.flush()
        if tag in ("h1", "h2", "h3", "h4", "strong", "b"):
            self.in_head = True

    def handle_endtag(self, tag):
        if tag in ("script", "style", "noscript", "template", "svg"):
            self.skip = max(0, self.skip - 1)
            return
        if tag in self.BLOCK or tag in ("h1", "h2", "h3", "h4", "strong", "b"):
            self.flush()
        if tag in ("h1", "h2", "h3", "h4", "strong", "b"):
            self.in_head = False

    def handle_data(self, data):
        if not self.skip and "${" not in data:
            self.cur.append(data)


_MARK = re.compile(r"\[\[([^\]]{3,30})\]\]")


def coupon_blocks(page_html, base_url):
    """Fallback for plain pages: each line with a code, with the nearest heading above it as the title."""
    p = _Lines()
    p.feed(page_html)
    p.flush()
    out, seen, last_head = [], set(), None
    for i, (line, is_head, link) in enumerate(p.lines):
        if is_head:
            last_head = line
            continue
        m = _MARK.search(line)
        code = m.group(1) if m else extract.coupon(line)
        if not code:
            continue
        # Only this coupon's own lines: from its heading down to the code line.
        start = i
        while start > 0 and i - start < 4 and not p.lines[start][1]:
            start -= 1
        context = _MARK.sub("", " ".join(l for l, _, _ in p.lines[start: i + 1]))
        title = last_head if last_head and len(last_head) < 120 else _MARK.sub("", line)[:120]
        if (title, code) in seen:
            continue
        seen.add((title, code))
        out.append({
            "title": title, "description": context[:400],
            "url": urllib.parse.urljoin(base_url, link) if link else base_url, "image": None, "merchant": None,
            "discount": extract.discount(context), "coupon": code, "expires": extract.expiry(context),
            "clubs": [], "locations": [], "online": True, "_text": context,
        })
    return out


def run_coupons(fetcher, src, log):
    for url in src.get("urls") or [src["url"]]:
        try:
            page, _ = fetcher.get(url)
        except Exception as e:
            log("coupons %s: %s" % (url, e))
            continue
        blocks = coupons_from_json(page, url) or coupon_blocks(page, url)
        if not blocks:
            log("coupons %s: no coupons found in the page (it may load them with JavaScript: add a 'json' source for its API)" % url)
        for b in blocks[: src.get("max_items", 300)]:
            yield b


KINDS = {"sitemap": run_sitemap, "listing": run_listing, "json": run_json, "rss": run_rss, "coupons": run_coupons}
