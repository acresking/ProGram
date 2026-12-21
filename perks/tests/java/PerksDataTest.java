import program.ProgramPerksData;
import program.ProgramPerksData.*;

import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.*;

/** Runs the app-side parsing on the real public/catalog.json. Run with tests/run_java.sh. */
public class PerksDataTest {
    static int failures = 0;
    static void check(boolean ok, String what) {
        System.out.println((ok ? "ok   " : "FAIL ") + what);
        if (!ok) failures++;
    }

    public static void main(String[] args) throws Exception {
        String root = args[0];
        Catalog c = ProgramPerksData.parseCatalog(new String(Files.readAllBytes(Paths.get(root, "public/catalog.json")), "UTF-8"));
        check(c.clubs.size() > 180, "catalog has " + c.clubs.size() + " clubs");
        check(c.groups.size() == 14, "14 groups");
        check(c.byId.get("max").children.size() > 5, "Max has co-brand cards: " + c.byId.get("max").children.size());
        List<Club> found = c.find("הטבה לחברי חבר קבע עם כרטיס ישראכרט");
        check(found.contains(c.byId.get("hever_keva")) && found.contains(c.byId.get("isracard")), "find clubs in text");
        check(!c.find("maximum discount").contains(c.byId.get("max")), "max not inside maximum");
        check(c.find("למחזיקי כרטיסי ישראכרט").contains(c.byId.get("isracard")), "Hebrew prefix letter");
        Category food = null;
        for (Category k : c.categories) if (k.id.equals("food")) food = k;
        check(food.in("הנחה במאפייה") && !food.in("קוד שמאפשר הנחה"), "category stems start a word");
        Set<String> mine = c.expand(new HashSet<>(Arrays.asList("behazdaa")));
        check(mine.contains("max"), "בהצדעה holder also gets Max benefits");
        Set<String> migrated = ProgramPerksData.migrateWallet(new HashSet<>(Arrays.asList("fly", "hever", "max", "my own club")), c);
        check(migrated.equals(new HashSet<>(Arrays.asList("fly_card", "hever_keva", "max", "my own club"))), "old wallet ids migrate: " + migrated);

        String benefits = "{\"benefits\":[{\"id\":\"a\",\"type\":\"official\",\"title\":\"25% הנחה\",\"description\":\"בפיצה\",\"coupon\":\"MAX25\","
            + "\"expires\":\"2099-01-31\",\"clubs\":[\"max\"],\"categories\":[\"food\"],\"locations\":[{\"lat\":32.1,\"lng\":34.8}],\"merchant\":null},"
            + "{\"id\":\"b\",\"title\":\"ישן\",\"expires\":\"2000-01-01\"}]}";
        List<Benefit> bs = ProgramPerksData.parseBenefits(benefits, "2026-12-21");
        check(bs.size() == 1, "expired benefit dropped");
        Benefit b = bs.get(0);
        check(b.merchant == null && b.official() && b.locations.get(0)[0] == 32.1, "benefit fields");
        check(b.body().equals("25% הנחה\n\nבפיצה\nקוד קופון: MAX25\nבתוקף עד 31.01"), "body for the card: " + b.body().replace("\n", "|"));

        String prices = "{\"generated\":\"2026-12-21T03:00:00Z\",\"chains\":[{\"id\":\"shufersal\",\"name\":\"שופרסל\"},{\"id\":\"ramilevy\",\"name\":\"רמי לוי\"}],\"products\":["
            + "[\"7290000066318\",\"חלב 3% 1 ליטר\",\"תנובה\",\"1 ליטר\",[[0,6.9,7.5,2],[1,6.2,6.2,1]]],"
            + "[\"7290000000001\",\"לחם אחיד\",\"אנג'ל\",\"\",[[1,8.1,8.1,1]]]]}";
        Prices p = ProgramPerksData.parsePrices(prices);
        check(p.search("חלב תנובה", 10).size() == 1, "search by words in name and brand");
        check(p.search("66318", 10).size() == 1, "search by barcode");
        check(p.search("חלב", 10).get(0).cheapest() == 6.2, "cheapest price");
        List<Promo> promos = ProgramPerksData.parsePromos("{\"promos\":[[1,\"2 חלב ב-10\",10,null,2,\"2099-01-31\",1,[\"7290000066318\"],[\"1\"]]]}");
        Promo pr = promos.get(0);
        check(pr.chain == 1 && pr.price == 10 && Double.isNaN(pr.rate) && pr.minQty == 2 && pr.club == 1 && pr.codes.get(0).equals("7290000066318"), "promo fields");
        List<Store> stores = ProgramPerksData.parseStores("{\"stores\":[[0,\"1\",\"דיזנגוף\",\"תל אביב \",\"דיזנגוף 50\",true]]}");
        check(stores.get(0).city.equals("תל אביב") && stores.get(0).key(p.chainIds).equals("shufersal/1"), "store fields and key");
        Map<String, Double> branch = ProgramPerksData.parseBranch("{\"7290000066318\":6.9,\"7290000000001\":8.1}");
        Map<String, Integer> basket = new LinkedHashMap<>();
        basket.put("7290000066318", 2); basket.put("7290000000001", 1); basket.put("999", 1);
        double[] tot = ProgramPerksData.basketTotal(branch, basket);
        check(tot[0] == 21.9 && tot[1] == 2, "basket total 2x6.9+8.1, one item missing: " + tot[0]);
        Catalog c2 = c;
        Category food2 = null;
        for (Category k : c2.categories) if (k.id.equals("food")) food2 = k;
        check("בילויים".equals(food2.section), "category section");
        if (failures > 0) System.exit(1);
    }
}
