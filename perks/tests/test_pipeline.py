import json
import os
import re
import unittest

from catalog.build import build
from pipeline import extract
from pipeline.run import finish
from pipeline.sources import kinds

CATALOG = build()
MATCHER = extract.Matcher(CATALOG)
IDS = {c["id"] for c in CATALOG["clubs"]}

PAGE = """<html><head><title>הטבה - מקס</title>
<meta property="og:image" content="/img/pizza.jpg">
<script type="application/ld+json">{"@context":"https://schema.org","@type":"Offer",
 "name":"25% הנחה בפיצה האט למחזיקי בהצדעה","description":"בהזמנה באתר עם קוד קופון MAX25. בתוקף עד 31.12.2026",
 "validThrough":"2026-12-31","seller":{"@type":"Organization","name":"פיצה האט"}}</script>
<script type="application/ld+json">{"@type":"Restaurant","name":"פיצה האט דיזנגוף","geo":{"latitude":32.08,"longitude":34.78}}</script>
</head><body><h1>25% הנחה</h1></body></html>"""

SITEMAP = """<?xml version="1.0"?><urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">
<url><loc>https://www.max.co.il/benefits/pizza</loc><lastmod>2026-12-01</lastmod></url>
<url><loc>https://www.max.co.il/about</loc></url></urlset>"""

RSS = """<rss><channel>
<item><title>קוד קופון: 30% הנחה בשופרסל אונליין למחזיקי כאל</title><link>https://news.example/a</link><description>קוד: SALE30</description><source>ynet</source></item>
<item><title>מזג האוויר מחר</title><link>https://news.example/b</link></item>
</channel></rss>"""


class FakeFetcher:
    def __init__(self, pages):
        self.pages = pages

    def get(self, url, use_cache=True, check_robots=True):
        return self.pages[url], True

    def get_bytes(self, url, data=None, headers=None, method=None):
        return 200, self.pages[url].encode(), {}

    def sitemaps(self, base):
        return []


class Extract(unittest.TestCase):
    def test_fields(self):
        self.assertEqual(extract.discount("קבלו 15% הנחה"), "15%")
        self.assertEqual(extract.discount("הנחה של 50 ₪ בקנייה"), "₪50")
        self.assertEqual(extract.coupon("הזינו קוד קופון: SUMMER20 בקופה"), "SUMMER20")
        self.assertIsNone(extract.coupon("אין כאן כלום"))
        from datetime import date
        self.assertEqual(extract.expiry("בתוקף עד 5.1", date(2026, 12, 21)), "2027-01-05")
        self.assertEqual(extract.expiry("עד 31/12/2026"), "2026-12-31")

    def test_matcher_prefers_specific(self):
        found = MATCHER.clubs_in("הטבה בלעדית לחברי מועדון חבר קבע ולמחזיקי ישראכרט")
        self.assertIn("hever_keva", found)
        self.assertIn("isracard", found)
        self.assertIn("food", MATCHER.categories_in("הנחה במסעדה"))
        self.assertNotIn("food", MATCHER.categories_in("קוד שמאפשר הנחה על בגדים"))
        self.assertEqual(MATCHER.clubs_in("חבילות eSIM בהנחה"), [])
        self.assertIn("isracard", MATCHER.clubs_in("למחזיקי כרטיסי ישראכרט"))  # Hebrew prefix letter
        self.assertNotIn("max", MATCHER.clubs_in("maximum discount"))


class Sources(unittest.TestCase):
    def test_sitemap_page(self):
        f = FakeFetcher({"https://www.max.co.il/sitemap.xml": SITEMAP, "https://www.max.co.il/benefits/pizza": PAGE})
        src = {"id": "max-site", "kind": "sitemap", "clubs": ["max"], "site": "https://www.max.co.il"}
        raws = list(kinds.run_sitemap(f, src, print))
        self.assertEqual(len(raws), 1)  # /about is filtered out
        b = finish(raws[0], src, MATCHER, IDS, "2026-12-21T00:00:00Z")
        self.assertEqual(b["discount"], "25%")
        self.assertEqual(b["coupon"], "MAX25")
        self.assertEqual(b["expires"], "2026-12-31")
        self.assertEqual(b["merchant"], "פיצה האט")
        self.assertEqual(b["image"], "https://www.max.co.il/img/pizza.jpg")
        self.assertEqual(b["locations"][0]["lat"], 32.08)
        self.assertEqual(b["clubs"], ["max", "behazdaa"])  # co-brand card of Max named on the page
        self.assertIn("food", b["categories"])

    def test_rss_general_coupons(self):
        src = {"id": "c", "kind": "rss", "type": "coupon", "url": "https://rss"}
        raws = list(kinds.run_rss(FakeFetcher({"https://rss": RSS}), src, print))
        self.assertEqual(len(raws), 1)  # weather item dropped
        b = finish(raws[0], src, MATCHER, IDS, "now")
        self.assertEqual(b["type"], "coupon")
        self.assertEqual(b["coupon"], "SALE30")
        self.assertIn("cal", b["clubs"])
        self.assertIn("shufersal", b["clubs"])

    def test_json_api(self):
        api = json.dumps({"data": {"items": [{"name": "1+1 בקולנוע", "text": "לחברי שווה", "link": "/b/1",
                                              "pic": "/p.png", "end": "2027-01-10"}]}})
        src = {"id": "j", "kind": "json", "clubs": ["shave"], "url": "https://api.example/list",
               "items": "data.items", "fields": {"title": "name", "description": "text", "url": "link",
                                                  "image": "pic", "expires": "end"}}
        raws = list(kinds.run_json(FakeFetcher({"https://api.example/list": api}), src, print))
        b = finish(raws[0], src, MATCHER, IDS, "now")
        self.assertEqual(b["url"], "https://api.example/b/1")
        self.assertEqual(b["expires"], "2027-01-10")
        self.assertIn("shows", b["categories"])


class CatalogShape(unittest.TestCase):
    def test_catalog(self):
        self.assertGreater(len(CATALOG["clubs"]), 180)
        for c in CATALOG["clubs"]:
            self.assertTrue(c["words"], c["id"])
            self.assertTrue(re.fullmatch(r"[a-z0-9_]+", c["id"]), c["id"])


if __name__ == "__main__":
    unittest.main()


class Coupons(unittest.TestCase):
    def test_coupon_lines(self):
        page = """<html><body><div class="elementor-element coupons-grid"><div class="card">
        <h3>ASOS</h3><p>15% הנחה על כל האתר</p><span data-code="ASOS15"></span><a href="/go/asos">לקופון</a></div>
        <div class="card"><strong>משלוח חינם</strong><p>בהזמנה מעל 200 ₪ קוד קופון: FREESHIP</p></div>
        <div class="card"><h3>eSIM</h3><p>קוד ESIM21</p></div>
        <script>const t = `<div class="coupon-code-box">${site.cupon}</div>`;</script>
        </div></body></html>"""
        blocks = kinds.coupon_blocks(page, "https://coupons.example/")
        self.assertEqual([(b["title"], b["coupon"]) for b in blocks], [("ASOS", "ASOS15"), ("משלוח חינם", "FREESHIP"), ("eSIM", "ESIM21")])
        self.assertIsNone(blocks[2]["discount"])  # not the 200 ₪ of the coupon above it
        self.assertEqual(blocks[0]["discount"], "15%")
        self.assertNotIn("class", blocks[0]["description"])

    def test_coupons_from_next_data(self):
        page = ('<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"initCoupons":['
                '{"id":"1","coupon_code":"COUPY10","value":"10","type":"precentage","description":"קופון לגולף קידס",'
                '"company_site":"https://l5k.me/x","company_name":"גולף קידס"}]}}}</script>')
        b = kinds.coupons_from_json(page, "https://www.coupy.co.il/")[0]
        self.assertEqual((b["coupon"], b["discount"], b["merchant"], b["url"]),
                         ("COUPY10", "10%", "גולף קידס", "https://l5k.me/x"))
