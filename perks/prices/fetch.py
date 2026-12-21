"""Lists and downloads the files the chains publish under the Food Act: PriceFull, PromoFull and Stores.

Each kind's lister returns FileRef objects; select() keeps the newest file of each type per branch.
"""
import ftplib
import gzip
import html
import http.cookiejar
import io
import json
import re
import time
import urllib.parse
import urllib.request
import zipfile

UA = "Mozilla/5.0 (compatible; ProGramPrices/1.0)"
CERBERUS = "https://url.publishedprices.co.il"
CERBERUS_FTP = "url.retail.publishedprices.co.il"
SHUFERSAL = "https://prices.shufersal.co.il"
TYPES = ("pricefull", "promofull", "stores")
_NAME = re.compile(r'(PriceFull|PromoFull|StoresFull|Stores)(\d{6,})((?:-\d+)+)', re.I)


class FileRef:
    def __init__(self, name, fetch):
        self.name, self.fetch = name, fetch  # fetch() -> raw bytes (maybe compressed)
        self.type, self.chain, self.store, self.stamp = parse_name(name) or (None, None, None, None)

    def __repr__(self):
        return "FileRef(%s)" % self.name


def parse_name(n):
    """('pricefull', '7290027600007', '001-001', '20261221030000') from any chain's naming:
    PriceFull<chain>-<store>-<yyyymmddhhmm>, PriceFull<chain>-<sub>-<store>-<yyyymmdd>-<hhmmss>, Stores<chain>-000-<...>"""
    m = _NAME.search(urllib.parse.unquote(n))
    if not m:
        return None
    kind = m.group(1).lower()
    kind = "stores" if kind.startswith("stores") else kind
    parts = m.group(3).strip("-").split("-")
    i = next((k for k, x in enumerate(parts) if len(x) >= 8 and x.startswith("20")), None)
    if i is None:
        return None
    return kind, m.group(2), "-".join(parts[:i]) or "0", "".join(parts[i:])


def select(files, max_stores=None, stores_only=None):
    """Newest PriceFull and PromoFull of each branch (the same branches for both), and the newest Stores file."""
    best = {}
    for f in files:
        if f.type is None:
            continue
        key = (f.type, f.store if f.type != "stores" else "*")
        if key not in best or f.stamp > best[key].stamp:
            best[key] = f
    branches = sorted({s for (t, s) in best if t == "pricefull"})
    if stores_only:
        branches = [b for b in branches if b in stores_only]
    if max_stores:
        branches = branches[:max_stores]
    out = {"stores": best.get(("stores", "*")), "branches": {}}
    for b in branches:
        out["branches"][b] = (best[("pricefull", b)], best.get(("promofull", b)))
    return out


def decompress(raw):
    if raw[:2] == b"\x1f\x8b":
        return gzip.decompress(raw)
    if raw[:2] == b"PK":
        with zipfile.ZipFile(io.BytesIO(raw)) as z:
            return z.read(z.namelist()[0])
    return raw


class Session:
    def __init__(self):
        self.jar = http.cookiejar.CookieJar()
        self.opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(self.jar))

    def open(self, url, data=None, tries=3):
        if isinstance(data, dict):
            data = urllib.parse.urlencode(data).encode()
        req = urllib.request.Request(url, data=data, headers={"User-Agent": UA})
        for attempt in range(tries):
            try:
                with self.opener.open(req, timeout=120) as r:
                    return r.read()
            except Exception as e:
                text = str(e)
                if attempt == tries - 1 or "403" in text or "reset" in text.lower():
                    raise
                time.sleep(4 * (attempt + 1))


# ---------- Shufersal: catID 2 = PriceFull, 4 = PromoFull, 5 = Stores ----------

def shufersal(chain, s):
    files, seen = [], set()
    for cat in (2, 4, 5):
        for page in range(1, 200):
            body = s.open("%s/FileObject/UpdateCategory?catID=%d&storeId=0&page=%d" % (SHUFERSAL, cat, page)).decode("utf-8", "replace")
            links = [html.unescape(u) for u in re.findall(r'href="(https?://[^"]+?\.(?:gz|xml)[^"]*)"', body)]
            new = [u for u in links if u not in seen]
            if not new:
                break  # past the last page (Shufersal repeats the last page)
            seen.update(new)
            files += [FileRef(u, (lambda u=u: s.open(u))) for u in new]
    return files


# ---------- Cerberus: HTTPS web client, FTP if the web login fails ----------

def _token(page):
    m = re.search(rb'name="csrftoken"\s+content="([^"]+)"', page) or re.search(rb'id="csrftoken"[^>]*value="([^"]+)"', page)
    return m.group(1).decode() if m else ""


def cerberus(chain, s):
    try:
        token = _token(s.open(CERBERUS + "/login"))
        s.open(CERBERUS + "/login/user", {"r": "", "username": chain["user"], "password": chain.get("password", ""),
                                          "Submit": "Sign in", "csrftoken": token})
        token = _token(s.open(CERBERUS + "/file")) or token
        listing = json.loads(s.open(CERBERUS + "/file/json/dir", {
            "sEcho": "1", "iColumns": "5", "sColumns": ",,,,", "iDisplayStart": "0", "iDisplayLength": "100000",
            "sSearch": "", "bRegex": "false", "iSortingCols": "0", "cd": "/", "csrftoken": token}))
        names = [row["name"] for row in listing.get("aaData", []) if "name" in row]
        if names:
            return [FileRef(n, (lambda n=n: s.open(CERBERUS + "/file/d/" + urllib.parse.quote(n)))) for n in names]
    except Exception:
        pass
    return cerberus_ftp(chain)


def cerberus_ftp(chain):
    def connect():
        f = ftplib.FTP(CERBERUS_FTP, timeout=120)
        f.login(chain["user"], chain.get("password", ""))
        return f

    ftp = connect()
    names = ftp.nlst()
    ftp.quit()

    def get(n):
        f = connect()
        buf = io.BytesIO()
        f.retrbinary("RETR " + n, buf.write)
        f.quit()
        return buf.getvalue()

    return [FileRef(n, (lambda n=n: get(n))) for n in names]


# ---------- PublishPrice: prices.<site>.co.il (Carrefour, Mega, Quik) ----------

def publishprice(chain, s):
    base = "https://prices.%s.co.il/" % chain["site"]
    page = s.open(base).decode("utf-8", "replace")
    path = re.search(r"const path\s*=\s*['\"]([^'\"]*)['\"]", page)
    files = re.search(r"const files\s*=\s*(\[.*?\]);?\s*\n", page, re.S)
    if not files:
        return []
    root = base.rstrip("/") + ("/" + path.group(1).strip("/") if path and path.group(1).strip("/") else "")
    return [FileRef(f["name"], (lambda u=root + "/" + f["name"]: s.open(u))) for f in json.loads(files.group(1))]


# ---------- laibcatalog.co.il API (Victory, Mahsanei HaShuk, H. Cohen) ----------

def laib(chain, s):
    out = []
    for edi in chain["chain_ids"]:
        try:
            rows = json.loads(s.open("https://laibcatalog.co.il/webapi/api/getfiles?edi=%s" % edi))
        except Exception:
            continue
        for r in rows:
            name = r.get("fileName") or ""
            if name:
                out.append(FileRef(name, (lambda u="https://laibcatalog.co.il/webapi/%s/%s" % (edi, name): s.open(u))))
    return out


# ---------- Bina Projects: <host>.binaprojects.com, WFileType 1 Stores, 4 PriceFull, 5 PromoFull ----------

def bina(chain, s):
    base = "http://%s.binaprojects.com/" % chain["host"]
    out = []
    for t in (4, 5, 1):
        try:
            rows = json.loads(s.open(base + "MainIO_Hok.aspx?WFileType=%d&WDate=&WStore=" % t))
        except Exception:
            continue
        for r in rows:
            name = r.get("FileNm", "")
            if name:
                def get(n=name):
                    info = json.loads(s.open(base + "Download.aspx?FileNm=" + urllib.parse.quote(n)))
                    return s.open(info[0]["SPath"])
                out.append(FileRef(name, get))
    return out


# ---------- a page that links straight to the files ----------

def page_links(s, url, pages=1, follow=False):
    out = []
    for page in range(1, pages + 1):
        u = url.replace("{page}", str(page))
        if page > 1 and u == url:
            break
        body = s.open(u).decode("utf-8", "replace")
        found = [urllib.parse.urljoin(u, html.unescape(h)) for h in re.findall(r'href\s*=\s*["\']([^"\']+)["\']', body)]
        files = [f for f in found if parse_name(f)]
        if follow and not files:  # an index of daily pages (Wolt): open the newest one
            subs = sorted(f for f in found if f.endswith(".html") and f != u)
            for sub in subs[-1:]:
                files += page_links(s, sub)
        if not files and page > 1:
            break
        out += [f for f in files if f not in out]
    return out


def links(chain, s):
    urls = page_links(s, chain["url"], chain.get("pages", 1), chain.get("follow", False))
    return [FileRef(u, (lambda u=u: s.open(u))) for u in urls]


KINDS = {"shufersal": shufersal, "cerberus": cerberus, "publishprice": publishprice, "laib": laib,
         "bina": bina, "links": links}
