"""Builds the supermarket files the app reads (all under public/prices/):

  products.json.gz   every product, with its price range in each chain
  promos.json.gz     every current promotion (PromoFull), with the products it covers
  stores.json        every branch: chain, id, name, city, address, and whether its prices were read
  store/<chain>/<branch>.json.gz   {barcode: price} of one branch, for "my branch" and the basket
  meta.json          chains, counts, time

    python -m prices.build                     # all chains in chains.json
    python -m prices.build --only ramilevy --max-stores 2
"""
import argparse
import gzip
import io
import json
import os
import sys
import time
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone

from prices import fetch

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "public", "prices")


def _local(tag):
    return tag.split("}")[-1].lower()


def _fields(el):
    return {_local(c.tag): (c.text or "").strip() for c in el}


def _num(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return None


def items(xml_bytes):
    """PriceFull: one dict per product. Tag case differs between chains, so tags are compared lower-case."""
    for _, el in ET.iterparse(io.BytesIO(xml_bytes)):
        if _local(el.tag) != "item":
            continue
        f = _fields(el)
        el.clear()
        price = _num(f.get("itemprice"))
        code = f.get("itemcode", "")
        if not code or not price or price <= 0:
            continue
        maker = f.get("manufacturername", "")
        yield {
            "code": code.lstrip("0") or code,
            "name": f.get("itemname", ""),
            "brand": "" if maker.lower() in ("לא ידוע", "unknown", "כללי") else maker,
            "qty": f.get("quantity", ""),
            "unit": f.get("unitqty", "") or f.get("unitofmeasure", ""),
            "price": price,
        }


CLUB = {"0": 0, "1": 0, "2": 1, "3": 2}  # file: 0/1 everyone, 2 club members, 3 card holders -> app: 0, 1, 2


def promos(xml_bytes):
    """PromoFull: one dict per promotion, with the barcodes it covers. Two layouts exist:
    flat (PromotionEndDate, PromotionItems/Item, MinQty on the promotion) and Shufersal's
    (PromotionEndDateTime, Groups/Group/PromotionItems/PromotionItem with MinQty and price per item)."""
    for _, el in ET.iterparse(io.BytesIO(xml_bytes)):
        if _local(el.tag) != "promotion":
            continue
        first, codes = {}, []
        for sub in el.iter():
            tag = _local(sub.tag)
            text = (sub.text or "").strip()
            if tag == "itemcode" and text:
                codes.append(text.lstrip("0") or text)
            elif text and tag not in first:
                first[tag] = text
        el.clear()
        desc = first.get("promotiondescription", "")
        if not desc or not codes:
            continue
        end = first.get("promotionenddate") or first.get("promotionenddatetime") or ""
        club = (first.get("clubid") or "0").strip()[:1]
        yield {
            "id": first.get("promotionid", desc),
            "desc": desc,
            "end": end[:10],
            "min_qty": _num(first.get("minqty")),
            "price": _num(first.get("discountedprice")),
            "rate": _num(first.get("discountrate")),
            "club": CLUB.get(club, 0),
            "codes": codes,
        }


def stores(xml_bytes):
    """Stores: one dict per branch."""
    for _, el in ET.iterparse(io.BytesIO(xml_bytes)):
        if _local(el.tag) not in ("store", "branch"):
            continue
        f = _fields(el)
        el.clear()
        sid = f.get("storeid") or f.get("storeidnum") or ""
        if not sid:
            continue
        yield {"id": sid.lstrip("0") or "0", "name": f.get("storename", ""), "city": f.get("city", ""),
               "address": f.get("address", ""), "sub": f.get("subchainname", "")}


def branch_id(store_part):
    """'001-001' (sub-chain - branch) and '001' both name branch 1."""
    return store_part.split("-")[-1].lstrip("0") or "0"


class Index:
    def __init__(self, out_dir=OUT):
        self.out = out_dir
        self.chains, self.products, self.promos, self.stores = [], {}, {}, []

    def chain(self, cid, name):
        self.chains.append({"id": cid, "name": name, "branches_read": 0, "error": None})
        return len(self.chains) - 1

    def _key(self, ci, code):
        # Short codes are each chain's own (produce, bakery): not comparable between chains.
        return code if len(code) >= 8 else "%s:%s" % (self.chains[ci]["id"], code)

    def add_prices(self, ci, branch, xml_bytes):
        self.chains[ci]["branches_read"] += 1
        own = {}
        for it in items(xml_bytes):
            key = self._key(ci, it["code"])
            own[key] = it["price"]
            p = self.products.get(key)
            if p is None:
                p = self.products[key] = {"name": it["name"], "brand": it["brand"], "qty": it["qty"], "unit": it["unit"], "chains": {}}
            elif len(it["name"]) > len(p["name"]):
                p["name"] = it["name"]
            c = p["chains"].get(ci)
            if c is None:
                p["chains"][ci] = [it["price"], it["price"], 1]
            else:
                c[0] = min(c[0], it["price"]); c[1] = max(c[1], it["price"]); c[2] += 1
        path = os.path.join(self.out, "store", self.chains[ci]["id"])
        os.makedirs(path, exist_ok=True)
        with gzip.open(os.path.join(path, branch + ".json.gz"), "wb", compresslevel=9) as f:
            f.write(json.dumps(own, separators=(",", ":")).encode())
        return len(own)

    def add_promos(self, ci, branch, xml_bytes, today):
        n = 0
        for pr in promos(xml_bytes):
            if pr["end"] and pr["end"] < today:
                continue
            key = (ci, pr["id"], pr["desc"])
            cur = self.promos.get(key)
            if cur is None:
                cur = self.promos[key] = dict(pr, codes=[self._key(ci, c) for c in pr["codes"]][:300], branches=[])
            cur["branches"].append(branch)
            n += 1
        return n

    def add_stores(self, ci, xml_bytes, read):
        for st in stores(xml_bytes):
            self.stores.append([ci, st["id"], st["name"], st["city"], st["address"], st["id"] in read])

    def write(self):
        os.makedirs(self.out, exist_ok=True)
        now = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        rows = [[code, p["name"], p["brand"], (p["qty"] + " " + p["unit"]).strip(),
                 [[ci, round(v[0], 2), round(v[1], 2), v[2]] for ci, v in sorted(p["chains"].items())]]
                for code, p in self.products.items()]
        rows.sort(key=lambda r: (-len(r[4]), r[1]))  # products sold in many chains first
        chains = [{"id": c["id"], "name": c["name"], "branches_read": c["branches_read"]} for c in self.chains]
        sizes = {}

        def dump(name, data):
            raw = json.dumps(data, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
            if name.endswith(".gz"):
                with gzip.open(os.path.join(self.out, name), "wb", compresslevel=9) as f:
                    f.write(raw)
            else:
                with open(os.path.join(self.out, name), "wb") as f:
                    f.write(raw)
            sizes[name] = os.path.getsize(os.path.join(self.out, name))

        dump("products.json.gz", {"version": 2, "generated": now, "chains": chains,
                                  "fields": ["code", "name", "brand", "size", "prices[chain,min,max,branches]"], "products": rows})
        promo_rows = [[k[0], p["desc"], p["price"], p["rate"], p["min_qty"], p["end"], p["club"], p["codes"], sorted(set(p["branches"]))]
                      for k, p in self.promos.items()]
        dump("promos.json.gz", {"version": 1, "generated": now,
                                "fields": ["chain", "description", "price", "rate", "min_qty", "end", "club(0 all,1 members,2 card)", "codes", "branches"],
                                "promos": promo_rows})
        dump("stores.json", {"version": 1, "generated": now, "chains": [c["id"] for c in self.chains],
                             "fields": ["chain", "id", "name", "city", "address", "has_prices"], "stores": self.stores})
        meta = {"generated": now, "chains": [dict(c) for c in self.chains], "products": len(rows),
                "promos": len(promo_rows), "stores": len(self.stores), "bytes": sizes}
        with open(os.path.join(self.out, "meta.json"), "w", encoding="utf-8") as f:
            json.dump(meta, f, ensure_ascii=False, indent=1)
        return meta


def run_chain(idx, ch, max_stores, deadline, log):
    ci = idx.chain(ch["id"], ch["name"])
    s = fetch.Session()
    files = fetch.KINDS[ch["kind"]](ch, s)
    chosen = fetch.select(files, max_stores if max_stores else ch.get("max_stores"))
    log("%s: %d files listed, %d branches chosen" % (ch["id"], len(files), len(chosen["branches"])))
    today = datetime.now().strftime("%Y-%m-%d")

    def one(item):
        store, (price_ref, promo_ref) = item
        if time.time() > deadline:
            return store, None, None
        try:
            price_xml = fetch.decompress(price_ref.fetch())
            promo_xml = fetch.decompress(promo_ref.fetch()) if promo_ref else None
            return store, price_xml, promo_xml
        except Exception as e:
            log("  %s %s: %s" % (ch["id"], store, e))
            return store, None, None

    read = set()
    with ThreadPoolExecutor(max_workers=4) as pool:
        for store, price_xml, promo_xml in pool.map(one, chosen["branches"].items()):
            if price_xml is None:
                continue
            b = branch_id(store)
            n = idx.add_prices(ci, b, price_xml)
            m = idx.add_promos(ci, b, promo_xml, today) if promo_xml else 0
            read.add(b)
            log("  %s branch %s: %d prices, %d promos" % (ch["id"], b, n, m))
    if chosen["stores"]:
        try:
            idx.add_stores(ci, fetch.decompress(chosen["stores"].fetch()), read)
        except Exception as e:
            log("  %s stores: %s" % (ch["id"], e))
    listed = {r[1] for r in idx.stores if r[0] == ci}
    for b in sorted(read - listed):   # no Stores file (Rami Levy, Osher Ad): still offer the branch, without a city
        idx.stores.append([ci, b, "סניף " + b, "", "", True])


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--only")
    ap.add_argument("--max-stores", type=int, default=int(os.environ.get("PRICES_MAX_STORES", "0")) or None)
    ap.add_argument("--minutes", type=float, default=float(os.environ.get("PRICES_MINUTES", "90")))
    args = ap.parse_args(argv)
    with open(os.path.join(ROOT, "prices", "chains.json"), encoding="utf-8") as f:
        chains = json.load(f)["chains"]
    idx = Index()
    deadline = time.time() + args.minutes * 60
    log = lambda m: print(m, file=sys.stderr, flush=True)
    for ch in chains:
        if args.only and ch["id"] not in args.only.split(","):
            continue
        try:
            run_chain(idx, ch, args.max_stores, deadline, log)
        except Exception as e:
            idx.chains[-1]["error"] = "%s: %s" % (type(e).__name__, str(e)[:200])
            log("%s failed: %s" % (ch["id"], idx.chains[-1]["error"]))
    meta = idx.write()
    log("products %d, promos %d, stores %d, chains with prices %d" % (
        meta["products"], meta["promos"], meta["stores"], sum(1 for c in meta["chains"] if c["branches_read"])))


if __name__ == "__main__":
    main()
