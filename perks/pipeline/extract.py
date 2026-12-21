"""Turns a page or a text into benefit fields: JSON-LD, Open Graph, discount, coupon, expiry, clubs, categories."""
import html
import json
import re
from datetime import date, datetime

_LD = re.compile(r'<script[^>]+application/ld\+json[^>]*>(.*?)</script>', re.S | re.I)
_META = re.compile(r'<meta\s+[^>]*?(?:property|name)\s*=\s*["\']([^"\']+)["\'][^>]*?content\s*=\s*["\']([^"\']*)["\']', re.I)
_META_REV = re.compile(r'<meta\s+[^>]*?content\s*=\s*["\']([^"\']*)["\'][^>]*?(?:property|name)\s*=\s*["\']([^"\']+)["\']', re.I)
_TITLE = re.compile(r'<title[^>]*>(.*?)</title>', re.S | re.I)
_TAGS = re.compile(r'<(script|style|noscript)[^>]*>.*?</\1>|<[^>]+>', re.S | re.I)

PCT = re.compile(r'(\d{1,2}(?:\.\d)?)\s*%|(\d{1,2})\s*אחוז')
SHEKEL = re.compile(r'(?:₪\s*(\d[\d,]*)|(\d[\d,]*)\s*(?:₪|ש"ח|שח\b|שקל))')
OFF_WORDS = ("הנחה", "הטבה", "חיסכון", "במקום", "מתנה", "החזר", "קאשבק", "1+1", "1 + 1", "חינם", "בחינם", "זיכוי")
COUPON = re.compile(r'(?:קוד(?:\s+קופון|\s+הנחה|\s+הטבה)?|קופון|coupon|promo\s*code|code)\s*[:\-–]?\s*["\'“”]?([A-Za-z][A-Za-z0-9_\-]{2,24}|[0-9]{4,10})', re.I)
EXPIRY = [
    re.compile(r'(?:עד|בתוקף עד|תוקף|until|valid until)[^\d]{0,12}(\d{1,2})[./](\d{1,2})(?:[./](\d{2,4}))?'),
]


def page_fields(page_html):
    """Everything a single benefit page tells about itself."""
    out = {"ld": [], "meta": {}}
    for block in _LD.findall(page_html):
        try:
            data = json.loads(html.unescape(block.strip()))
        except ValueError:
            continue
        out["ld"].extend(_flatten_ld(data))
    for k, v in _META.findall(page_html):
        out["meta"].setdefault(k.lower(), html.unescape(v))
    for v, k in _META_REV.findall(page_html):
        out["meta"].setdefault(k.lower(), html.unescape(v))
    m = _TITLE.search(page_html)
    out["title"] = clean(m.group(1)) if m else ""
    return out


def _flatten_ld(data):
    if isinstance(data, list):
        r = []
        for d in data:
            r.extend(_flatten_ld(d))
        return r
    if not isinstance(data, dict):
        return []
    r = [data]
    for key in ("@graph", "itemListElement", "makesOffer", "offers", "item"):
        if key in data:
            r.extend(_flatten_ld(data[key]))
    return r


def text_of(page_html, limit=4000):
    return clean(_TAGS.sub(" ", page_html))[:limit]


def clean(s):
    return re.sub(r'\s+', ' ', html.unescape(s or "")).strip()


def discount(text):
    m = PCT.search(text)
    if m:
        return (m.group(1) or m.group(2)) + "%"
    for w in OFF_WORDS:
        if w in text:
            s = SHEKEL.search(text)
            if s:
                return "₪" + (s.group(1) or s.group(2)).replace(",", "")
            if w in ("1+1", "1 + 1"):
                return "1+1"
    return None


def coupon(text):
    m = COUPON.search(text)
    if not m:
        return None
    code = m.group(1)
    if code.lower() in ("the", "for", "and", "http", "https", "www"):
        return None
    return code


def expiry(text, today=None):
    today = today or date.today()
    for rx in EXPIRY:
        m = rx.search(text)
        if not m:
            continue
        d, mo, y = int(m.group(1)), int(m.group(2)), m.group(3)
        if not (1 <= d <= 31 and 1 <= mo <= 12):
            continue
        if y:
            y = int(y)
            y = y + 2000 if y < 100 else y
        else:
            y = today.year if (mo, d) >= (today.month, today.day) else today.year + 1
        try:
            return date(y, mo, d).isoformat()
        except ValueError:
            continue
    return None


def iso_date(v):
    if not v:
        return None
    try:
        return datetime.fromisoformat(str(v).replace("Z", "+00:00")).date().isoformat()
    except ValueError:
        return None


# A word counts only at the start of a word, allowing Hebrew prefix letters (ו ה ב ל מ ש כ),
# so "מאפ" matches "מאפייה" and "במאפה" but not "מאפשר"... unless the stem is a whole word.
PREFIX = "(?:^|[^0-9a-z\u0590-\u05ff])[והבלמשכ]{0,2}"


def word_regex(words, whole=False):
    alts = sorted((re.escape(w.strip()) for w in words if w.strip()), key=len, reverse=True)
    if not alts:
        return None
    tail = "(?![0-9a-z\u0590-\u05ff])" if whole else ""
    return re.compile(PREFIX + "(?:" + "|".join(alts) + ")" + tail)


class Matcher:
    """Finds clubs and categories in text. Club names must match whole words; category stems may continue."""

    def __init__(self, catalog):
        self.clubs = [(c["id"], word_regex(c["words"], whole=True)) for c in catalog["clubs"]]
        self.parents = {c["id"]: c["parents"] for c in catalog["clubs"]}
        self.categories = [(c["id"], word_regex(c["words"])) for c in catalog["categories"]]

    def clubs_in(self, text):
        low = " " + text.lower() + " "
        return [cid for cid, rx in self.clubs if rx and rx.search(low)]

    def categories_in(self, text):
        low = " " + text.lower() + " "
        return [cid for cid, rx in self.categories if rx and rx.search(low)]
