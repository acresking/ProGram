"""Polite HTTP: robots.txt, one request per host per delay, retries, conditional GET cache."""
import gzip
import json
import os
import time
import urllib.error
import urllib.parse
import urllib.request
import urllib.robotparser

UA = "ProGramPerksBot/1.0 (+benefits catalog for a personal app)"
DELAY = float(os.environ.get("PERKS_DELAY", "1.5"))


class Fetcher:
    def __init__(self, cache_path=None):
        self.cache_path = cache_path
        self.cache = {}
        if cache_path and os.path.exists(cache_path):
            with open(cache_path, encoding="utf-8") as f:
                self.cache = json.load(f)
        self._robots = {}
        self._last = {}
        self.requests = 0
        self.dead = {}  # host -> reason: unreachable this run, skip its other pages

    def save(self):
        if self.cache_path:
            with open(self.cache_path, "w", encoding="utf-8") as f:
                json.dump(self.cache, f)

    def allowed(self, url):
        p = urllib.parse.urlsplit(url)
        base = "%s://%s" % (p.scheme, p.netloc)
        rp = self._robots.get(base)
        if rp is None:
            rp = urllib.robotparser.RobotFileParser()
            try:
                body = self._raw(base + "/robots.txt", {})[1]
                rp.parse(body.decode("utf-8", "replace").splitlines())
            except urllib.error.HTTPError:
                rp.parse([])  # no robots.txt: allowed
            except Exception:
                rp.parse([])
                if p.netloc in self.dead:
                    raise
            self._robots[base] = rp
        return rp.can_fetch(UA, url)

    def sitemaps(self, base):
        self.allowed(base + "/")
        rp = self._robots.get(base)
        return list(getattr(rp, "site_maps", lambda: None)() or [])

    def _wait(self, host):
        last = self._last.get(host, 0)
        gap = time.time() - last
        if gap < DELAY:
            time.sleep(DELAY - gap)
        self._last[host] = time.time()

    def _raw(self, url, headers, data=None, method=None):
        host = urllib.parse.urlsplit(url).netloc
        if host in self.dead:
            raise ConnectionError("%s unreachable earlier in this run: %s" % (host, self.dead[host]))
        req = urllib.request.Request(url, data=data, method=method, headers={
            "User-Agent": UA, "Accept-Language": "he,en;q=0.8", "Accept-Encoding": "gzip", **headers})
        for attempt in range(3):
            self._wait(host)
            self.requests += 1
            try:
                with urllib.request.urlopen(req, timeout=30) as r:
                    body = r.read()
                    if r.headers.get("Content-Encoding") == "gzip":
                        body = gzip.decompress(body)
                    return r.status, body, dict(r.headers)
            except urllib.error.HTTPError as e:
                if e.code == 304:
                    return 304, b"", dict(e.headers)
                if e.code in (429, 500, 502, 503, 504) and attempt < 2:
                    time.sleep(5 * (attempt + 1))
                    continue
                raise
            except (urllib.error.URLError, TimeoutError, ConnectionError) as e:
                reason = str(getattr(e, "reason", e))
                refused = "403" in reason or "refused" in reason.lower() or "reset" in reason.lower()
                if attempt < 2 and not refused:
                    time.sleep(5 * (attempt + 1))
                    continue
                self.dead[host] = reason[:120]
                raise

    def get(self, url, use_cache=True, check_robots=True):
        """Returns (text, changed). changed is False when the server said 304."""
        if check_robots and not self.allowed(url):
            raise PermissionError("robots.txt disallows " + url)
        headers = {}
        entry = self.cache.get(url) if use_cache else None
        if entry:
            if entry.get("etag"):
                headers["If-None-Match"] = entry["etag"]
            if entry.get("modified"):
                headers["If-Modified-Since"] = entry["modified"]
        status, body, h = self._raw(url, headers)
        if status == 304 and entry:
            return entry.get("text", ""), False
        text = body.decode(_charset(h), "replace")
        if use_cache:
            self.cache[url] = {"etag": h.get("ETag"), "modified": h.get("Last-Modified"), "text": text[:3000000]}
        return text, True

    def get_bytes(self, url, data=None, headers=None, method=None):
        return self._raw(url, headers or {}, data=data, method=method)


def _charset(h):
    ct = h.get("Content-Type", "")
    if "charset=" in ct:
        return ct.split("charset=")[-1].split(";")[0].strip() or "utf-8"
    return "utf-8"
