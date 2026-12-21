"""Writes public/catalog.json from catalog_src.py and checks it.

    python -m catalog.build
"""
import json
import os
import sys
from datetime import datetime, timezone

from catalog.catalog_src import CATEGORIES, CLUBS, GROUPS

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "public", "catalog.json")


def build():
    group_ids = [g for g, _ in GROUPS]
    seen, clubs = set(), []
    for gid, rows in CLUBS.items():
        if gid not in group_ids:
            raise ValueError("unknown group %s" % gid)
        for cid, name, words, site, parents in rows:
            if cid in seen:
                raise ValueError("duplicate club id %s" % cid)
            seen.add(cid)
            # The name (both halves of "English / עברית") is always a match word.
            base = [p.strip().lower() for p in name.replace("\\", "/").split("/") if len(p.strip()) >= 3]
            all_words = []
            for w in base + [w.lower() for w in words]:
                if w and w not in all_words:
                    all_words.append(w)
            clubs.append({
                "id": cid, "name": name, "group": gid, "words": all_words,
                "site": site or None, "parents": parents,
            })
    for c in clubs:
        for p in c["parents"]:
            if p not in seen:
                raise ValueError("%s: unknown parent %s" % (c["id"], p))
    return {
        "version": 1,
        "generated": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "groups": [{"id": g, "name": n} for g, n in GROUPS],
        "clubs": clubs,
        "categories": [{"id": i, "section": sec, "name": n, "words": w} for i, sec, n, w in CATEGORIES],
    }


def main():
    data = build()
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=1)
    print("catalog: %d groups, %d clubs, %d categories -> %s" % (
        len(data["groups"]), len(data["clubs"]), len(data["categories"]), OUT), file=sys.stderr)


if __name__ == "__main__":
    main()
