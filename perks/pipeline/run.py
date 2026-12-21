"""Collects benefits from every enabled source and writes public/benefits.json.

    python -m pipeline.run                 # all sources
    python -m pipeline.run --only max-site # one source, for testing a new one
"""
import argparse
import hashlib
import json
import os
import sys
import time
from datetime import date, datetime, timedelta, timezone

from pipeline import extract
from pipeline.http import Fetcher
from pipeline.sources.kinds import KINDS

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PUBLIC = os.path.join(ROOT, "public")
KEEP_DAYS = 30   # an item that no source returned for this long is dropped


def load(path, default):
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    return default


def finish(raw, src, matcher, catalog_ids, now):
    text = raw.pop("_text", "") or (raw.get("title", "") + " " + raw.get("description", ""))
    clubs = [c for c in raw.get("clubs", []) if c in catalog_ids]
    found = matcher.clubs_in(text)
    if src.get("type") == "coupon":
        clubs = found  # general coupon: only clubs actually named in it
    else:
        # A page of an issuer can be about one of its co-brand cards (Max -> בהצדעה).
        for c in found:
            if c not in clubs and set(matcher.parents.get(c, [])) & set(clubs):
                clubs.append(c)
    title = raw.get("title", "").strip()
    uid = hashlib.sha1(((raw.get("url") or "") + "|" + title).encode("utf-8")).hexdigest()[:14]
    return {
        "id": uid,
        "type": src.get("type", "official"),
        "source": src["id"],
        "title": title[:200],
        "description": (raw.get("description") or "")[:1200],
        "merchant": raw.get("merchant"),
        "discount": raw.get("discount"),
        "coupon": raw.get("coupon"),
        "url": raw.get("url"),
        "image": raw.get("image"),
        "expires": raw.get("expires"),
        "online": raw.get("online"),
        "locations": raw.get("locations") or [],
        "clubs": clubs,
        "categories": matcher.categories_in(text),
        "seen": now,
    }


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", help="run only this source id")
    ap.add_argument("--sources", default=os.path.join(ROOT, "pipeline", "sources.json"))
    args = ap.parse_args(argv)

    catalog = load(os.path.join(PUBLIC, "catalog.json"), None)
    if not catalog:
        sys.exit("run `python -m catalog.build` first")
    catalog_ids = {c["id"] for c in catalog["clubs"]}
    matcher = extract.Matcher(catalog)
    sources = [s for s in load(args.sources, {"sources": []})["sources"]
               if s.get("enabled", True) and (not args.only or s["id"] == args.only)]

    os.makedirs(os.path.join(ROOT, ".cache"), exist_ok=True)
    fetcher = Fetcher(os.path.join(ROOT, ".cache", "http.json"))
    previous = load(os.path.join(PUBLIC, "benefits.json"), {"benefits": []})["benefits"]
    now = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    today = date.today().isoformat()

    fresh, status = {}, {}
    for src in sources:
        started, errors, count = time.time(), [], 0
        try:
            for raw in KINDS[src["kind"]](fetcher, src, errors.append):
                b = finish(raw, src, matcher, catalog_ids, now)
                if b["title"] and (not b["expires"] or b["expires"] >= today):
                    fresh.setdefault(b["id"], b)
                    count += 1
        except Exception as e:  # one broken source must not stop the others
            errors.append("%s: %s" % (type(e).__name__, e))
        status[src["id"]] = {"items": count, "errors": errors[:10], "seconds": round(time.time() - started, 1)}
        print("%-28s %4d items %s" % (src["id"], count, ("; ".join(errors[:2]))[:150]), file=sys.stderr)
    fetcher.save()

    # Keep what a failing source returned last time, until it is too old or expired.
    cutoff = (datetime.now(timezone.utc) - timedelta(days=KEEP_DAYS)).strftime("%Y-%m-%dT%H:%M:%SZ")
    ran_ok = {s for s, st in status.items() if st["items"] > 0}
    for b in previous:
        if b["id"] in fresh or b["source"] in ran_ok:
            continue
        if args.only and b["source"] != args.only:
            fresh[b["id"]] = b  # partial run: leave other sources untouched
            continue
        if b.get("seen", "") >= cutoff and (not b.get("expires") or b["expires"] >= today):
            fresh[b["id"]] = b

    items = sorted(fresh.values(), key=lambda b: (b["type"] != "official", b["seen"]), reverse=False)
    out = {"version": 1, "generated": now, "count": len(items), "benefits": items}
    with open(os.path.join(PUBLIC, "benefits.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=False, separators=(",", ":"))
    with open(os.path.join(PUBLIC, "status.json"), "w", encoding="utf-8") as f:
        json.dump({"generated": now, "requests": fetcher.requests, "sources": status}, f, ensure_ascii=False, indent=1)
    print("benefits: %d (requests: %d)" % (len(items), fetcher.requests), file=sys.stderr)


if __name__ == "__main__":
    main()
