import gzip
import json
import os
import tempfile
import unittest

from prices import fetch
from prices.build import Index, branch_id, items, promos, stores

A = """<?xml version="1.0" encoding="utf-8"?><root><ChainId>1</ChainId><Items>
<Item><ItemCode>7290000066318</ItemCode><ItemName>חלב 3% 1 ליטר</ItemName><ManufacturerName>תנובה</ManufacturerName>
<ItemPrice>6.90</ItemPrice><Quantity>1</Quantity><UnitQty>ליטר</UnitQty></Item>
<Item><ItemCode>1234</ItemCode><ItemName>עגבניות</ItemName><ItemPrice>7.90</ItemPrice></Item>
</Items></root>""".encode()
B = """<Root><Items><Item><itemcode>7290000066318</itemcode><itemname>חלב תנובה 3%</itemname><itemprice>6.20</itemprice></Item>
<Item><itemcode>1234</itemcode><itemname>מלפפון</itemname><itemprice>0</itemprice></Item></Items></Root>""".encode()
PROMO = """<Root><Promotions>
<Promotion><PromotionId>55</PromotionId><PromotionDescription>2 חלב ב-10</PromotionDescription>
<PromotionEndDate>2099-01-31</PromotionEndDate><MinQty>2</MinQty><DiscountedPrice>10</DiscountedPrice>
<PromotionItems><Item><ItemCode>7290000066318</ItemCode></Item></PromotionItems>
<Clubs><ClubId>2</ClubId></Clubs></Promotion>
<Promotion><PromotionId>9</PromotionId><PromotionDescription>ישן</PromotionDescription><PromotionEndDate>2001-01-01</PromotionEndDate>
<PromotionItems><Item><ItemCode>1</ItemCode></Item></PromotionItems></Promotion>
</Promotions></Root>""".encode()
STORES = """<Root><SubChains><SubChain><Stores>
<Store><StoreId>001</StoreId><StoreName>דיזנגוף</StoreName><Address>דיזנגוף 50</Address><City>תל אביב</City></Store>
<Store><StoreId>002</StoreId><StoreName>גילה</StoreName><City>ירושלים</City></Store>
</Stores></SubChain></SubChains></Root>""".encode()
SHUF_PROMO = """<Root><Promotions><Promotion><PromotionID>667573</PromotionID>
<PromotionDescription>דבש - מתנה</PromotionDescription><PromotionEndDateTime>2031-01-01T02:59:00.000</PromotionEndDateTime>
<ClubID>0 - כלל הלקוחות</ClubID><Groups><Group><PromotionItems><PromotionItem><ItemCode>7296073173045</ItemCode>
<MinQty>1.00</MinQty><DiscountRate>100</DiscountRate><DiscountedPrice>0.00</DiscountedPrice></PromotionItem>
<PromotionItem><ItemCode>7296073173046</ItemCode></PromotionItem></PromotionItems></Group></Groups></Promotion></Promotions></Root>""".encode()
SHUF_STORES = "<asx:abap xmlns:asx='http://www.sap.com/abapxml'><asx:values><STORES><STORE><STOREID>1</STOREID><STORENAME>שלי</STORENAME><CITY>חיפה</CITY></STORE></STORES></asx:values></asx:abap>".encode()


class Parse(unittest.TestCase):
    def test_items_case_insensitive(self):
        self.assertEqual([i["code"] for i in items(A)], ["7290000066318", "1234"])
        self.assertEqual([i["price"] for i in items(B)], [6.2])  # zero price dropped

    def test_promos_and_stores(self):
        p = list(promos(PROMO))
        self.assertEqual(p[0]["codes"], ["7290000066318"])
        self.assertEqual((p[0]["price"], p[0]["min_qty"], p[0]["club"], p[0]["end"]), (10.0, 2.0, 1, "2099-01-31"))
        sp = list(promos(SHUF_PROMO))[0]
        self.assertEqual((sp["end"], sp["club"], sp["rate"], sp["codes"]), ("2031-01-01", 0, 100.0, ["7296073173045", "7296073173046"]))
        self.assertEqual([s["city"] for s in stores(STORES)], ["תל אביב", "ירושלים"])
        self.assertEqual(list(stores(SHUF_STORES))[0]["name"], "שלי")

    def test_names(self):
        self.assertEqual(fetch.parse_name("PriceFull7290027600007-001-001-20261221-030000.gz?sv=1"),
                         ("pricefull", "7290027600007", "001-001", "20261221030000"))
        self.assertEqual(fetch.parse_name("PromoFull7290058140886-039-202612210010.gz")[0], "promofull")
        self.assertEqual(fetch.parse_name("Stores7290058140886-000-202612210300.xml")[:3], ("stores", "7290058140886", "000"))
        self.assertEqual(branch_id("001-039"), "39")

    def test_select_newest_per_branch(self):
        refs = [fetch.FileRef(n, None) for n in [
            "PriceFull1234567-001-202612200100.gz", "PriceFull1234567-001-202612210100.gz",
            "PromoFull1234567-001-202612210100.gz", "PriceFull1234567-002-202612210100.gz",
            "Stores1234567-000-202612190100.xml", "Stores1234567-000-202612210100.xml", "Price1234567-001-202612210100.gz"]]
        sel = fetch.select(refs, max_stores=5)
        self.assertEqual(sel["stores"].name, "Stores1234567-000-202612210100.xml")
        self.assertEqual(sel["branches"]["001"][0].name, "PriceFull1234567-001-202612210100.gz")
        self.assertEqual(sel["branches"]["001"][1].name, "PromoFull1234567-001-202612210100.gz")
        self.assertIsNone(sel["branches"]["002"][1])
        self.assertEqual(fetch.decompress(gzip.compress(A)), A)


class Build(unittest.TestCase):
    def test_index_files(self):
        with tempfile.TemporaryDirectory() as d:
            idx = Index(d)
            a, b = idx.chain("a", "A"), idx.chain("b", "B")
            idx.add_prices(a, "1", A); idx.add_prices(a, "2", A.replace(b"6.90", b"7.50")); idx.add_prices(b, "7", B)
            idx.add_promos(a, "1", PROMO, "2026-12-21")
            idx.add_stores(a, STORES, {"1"})
            meta = idx.write()
            with gzip.open(os.path.join(d, "products.json.gz")) as f:
                rows = {r[0]: r for r in json.load(f)["products"]}
            self.assertEqual(rows["7290000066318"][4], [[0, 6.9, 7.5, 2], [1, 6.2, 6.2, 1]])
            self.assertIn("a:1234", rows)  # short internal code stays per chain
            with gzip.open(os.path.join(d, "store", "a", "2.json.gz")) as f:
                self.assertEqual(json.load(f)["7290000066318"], 7.5)
            with gzip.open(os.path.join(d, "promos.json.gz")) as f:
                pr = json.load(f)["promos"]
            self.assertEqual(len(pr), 1)  # the expired one is dropped
            self.assertEqual(pr[0][7], ["7290000066318"])
            with open(os.path.join(d, "stores.json"), encoding="utf-8") as f:
                st = json.load(f)["stores"]
            self.assertEqual(st[0], [0, "1", "דיזנגוף", "תל אביב", "דיזנגוף 50", True])
            self.assertFalse(st[1][5])
            self.assertEqual((meta["products"], meta["promos"], meta["stores"]), (2, 1, 2))


if __name__ == "__main__":
    unittest.main()
