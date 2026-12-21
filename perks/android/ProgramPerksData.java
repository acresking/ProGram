// Drop-in for work/recovery: change the package line to the one ProgramPerksFeed.java uses.
package program;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Handler;
import android.os.Looper;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.zip.GZIPInputStream;

/**
 * Club catalog, official benefits and supermarket prices, as published by the
 * program-perks pipeline (public/catalog.json, public/benefits.json,
 * public/prices/products.json.gz).
 *
 * Every file is cached in filesDir/perks and refreshed with a conditional GET
 * at most every REFRESH_MS, so the screen opens instantly and works offline.
 * A built-in fallback (the old 31 BRANDS) is never needed after the first
 * successful download, but the cache is the source of truth from then on.
 */
public final class ProgramPerksData {
    private ProgramPerksData() {}

    /** Where the pipeline publishes. Overridable in prefs "program_perks_channels" key "data_url". */
    public static final String DEFAULT_BASE = "https://raw.githubusercontent.com/acresking/ProGram/perks-data/";
    static final long REFRESH_MS = 6L * 60 * 60 * 1000;
    static final String PREFS = "program_perks_channels";

    private static final ExecutorService IO = Executors.newSingleThreadExecutor();
    private static Handler main;
    /** Created on first use, so the parsing code also runs (and is tested) off Android. */
    private static synchronized Handler mainHandler() {
        if (main == null) main = new Handler(Looper.getMainLooper());
        return main;
    }

    // ------------------------------------------------------------------ model

    public static final class Group {
        public final String id, name;
        Group(String id, String name) { this.id = id; this.name = name; }
    }

    public static final class Club {
        public final String id, name, group, site;
        public final String[] words;
        public final List<String> parents;
        public final List<Club> children = new ArrayList<>();
        Club(String id, String name, String group, String site, String[] words, List<String> parents) {
            this.id = id; this.name = name; this.group = group; this.site = site; this.words = words; this.parents = parents;
        }
        private java.util.regex.Pattern rx;
        /** lower: text already lower-cased. A name counts only as a whole word, Hebrew prefixes allowed. */
        public boolean in(String lower) {
            if (rx == null) rx = wordPattern(words, true);
            return rx != null && rx.matcher(lower).find();
        }
    }

    public static final class Category {
        public final String id, name, section;
        public final String[] words;
        Category(String id, String section, String name, String[] words) { this.id = id; this.section = section; this.name = name; this.words = words; }
        private java.util.regex.Pattern rx;
        /** A category stem must start a word ("מאפ" matches "מאפייה", not "מאפשר" ... see words in catalog). */
        public boolean in(String lower) {
            if (rx == null) rx = wordPattern(words, false);
            return rx != null && rx.matcher(lower).find();
        }
    }

    /** Same rule as pipeline/extract.py word_regex, so the app and the pipeline agree. */
    static java.util.regex.Pattern wordPattern(String[] words, boolean whole) {
        ArrayList<String> alts = new ArrayList<>();
        for (String w : words) if (!w.trim().isEmpty()) alts.add(java.util.regex.Pattern.quote(w.trim()));
        if (alts.isEmpty()) return null;
        Collections.sort(alts, (x, y) -> Integer.compare(y.length(), x.length()));
        StringBuilder b = new StringBuilder("(?:^|[^0-9a-z\\u0590-\\u05ff])[\u05d5\u05d4\u05d1\u05dc\u05de\u05e9\u05db]{0,2}(?:");
        for (int i = 0; i < alts.size(); i++) b.append(i == 0 ? "" : "|").append(alts.get(i));
        b.append(")");
        if (whole) b.append("(?![0-9a-z\\u0590-\\u05ff])");
        return java.util.regex.Pattern.compile(b.toString());
    }

    public static final class Catalog {
        public final List<Group> groups = new ArrayList<>();
        public final List<Club> clubs = new ArrayList<>();
        public final Map<String, Club> byId = new LinkedHashMap<>();
        public final List<Category> categories = new ArrayList<>();
        private List<Club> byWordLength;

        public List<Club> inGroup(String groupId) {
            ArrayList<Club> out = new ArrayList<>();
            for (Club c : clubs) if (c.group.equals(groupId)) out.add(c);
            return out;
        }

        /** Clubs named in a text, the most specific ("חבר קבע") before the general ones. */
        public List<Club> find(String text) {
            String lower = text.toLowerCase(Locale.ROOT);
            ArrayList<Club> out = new ArrayList<>();
            for (Club c : byWordLength) if (c.in(lower) && !out.contains(c)) out.add(c);
            return out;
        }

        /**
         * A wallet holds club ids. A benefit is "mine" when one of its clubs is in
         * the wallet, or when it belongs to an issuer whose co-brand card I hold
         * (a Max benefit applies to someone who chose "בהצדעה", issued by Max).
         */
        public Set<String> expand(Set<String> wallet) {
            HashSet<String> out = new HashSet<>(wallet);
            for (String id : wallet) {
                Club c = byId.get(id);
                if (c != null) out.addAll(c.parents);
            }
            return out;
        }
    }

    public static final class Benefit {
        public final String id, type, source, title, description, merchant, discount, coupon, url, image, expires;
        public final List<String> clubs, categories;
        public final List<double[]> locations;
        public final String seen;
        /** true: online, false: in a store, null: not known. */
        public final Boolean online;
        final JSONObject raw;
        Benefit(JSONObject o) {
            raw = o;
            id = o.optString("id");
            type = o.optString("type", "official");
            source = o.optString("source");
            title = o.optString("title");
            description = o.optString("description");
            merchant = str(o, "merchant");
            discount = str(o, "discount");
            coupon = str(o, "coupon");
            url = str(o, "url");
            image = str(o, "image");
            expires = str(o, "expires");
            seen = o.optString("seen");
            online = o.has("online") && !o.isNull("online") ? o.optBoolean("online") : null;
            clubs = strings(o.optJSONArray("clubs"));
            categories = strings(o.optJSONArray("categories"));
            locations = new ArrayList<>();
            JSONArray locs = o.optJSONArray("locations");
            if (locs != null) for (int i = 0; i < locs.length(); i++) {
                JSONObject l = locs.optJSONObject(i);
                if (l != null) locations.add(new double[]{l.optDouble("lat"), l.optDouble("lng")});
            }
        }
        public boolean official() { return "official".equals(type); }
        public boolean expired(String todayIso) { return expires != null && expires.compareTo(todayIso) < 0; }
        /** Text for ProgramFeeds.Post body, so the existing card code can show it. */
        public String body() {
            StringBuilder b = new StringBuilder(title);
            if (description != null && !description.isEmpty() && !description.equals(title)) b.append("\n\n").append(description);
            if (coupon != null && (description == null || !description.contains(coupon))) b.append("\nקוד קופון: ").append(coupon);
            if (expires != null) b.append("\nבתוקף עד ").append(expires.substring(8, 10)).append('.').append(expires.substring(5, 7));
            return b.toString();
        }
    }

    public static final class Product {
        public final String code, name, brand, size;
        /** chain index, min price, max price, number of branches. */
        public final double[][] prices;
        Product(String code, String name, String brand, String size, double[][] prices) {
            this.code = code; this.name = name; this.brand = brand; this.size = size; this.prices = prices;
        }
        public double cheapest() {
            double m = Double.MAX_VALUE;
            for (double[] p : prices) m = Math.min(m, p[1]);
            return m;
        }
    }

    public static final class Prices {
        public final List<String> chainNames = new ArrayList<>();
        public final List<String> chainIds = new ArrayList<>();
        public final Map<String, Product> byCode = new HashMap<>();
        public final List<Product> products = new ArrayList<>();
        public String generated = "";

        /** Every word of the query must appear in name or brand; a number-only query also matches barcodes. */
        public List<Product> search(String query, int limit) {
            String q = query.trim().toLowerCase(Locale.ROOT);
            ArrayList<Product> out = new ArrayList<>();
            if (q.isEmpty()) return out;
            String[] words = q.split("\\s+");
            boolean digits = q.matches("\\d{4,}");
            for (Product p : products) {
                if (digits && p.code.contains(q)) { out.add(p); }
                else {
                    String hay = (p.name + " " + p.brand).toLowerCase(Locale.ROOT);
                    boolean all = true;
                    for (String w : words) if (!hay.contains(w)) { all = false; break; }
                    if (all) out.add(p);
                }
                if (out.size() >= limit) break;
            }
            return out;
        }
    }

    /** A supermarket promotion from a chain's PromoFull file (promos.json.gz). */
    public static final class Promo {
        public final int chain, club;               // club: 0 everyone, 1 club members, 2 card holders
        public final String description, end;
        public final double price, rate, minQty;     // NaN when the file has none
        public final List<String> codes, branches;
        Promo(JSONArray r) {
            chain = r.optInt(0); description = r.optString(1);
            price = r.isNull(2) ? Double.NaN : r.optDouble(2);
            rate = r.isNull(3) ? Double.NaN : r.optDouble(3);
            minQty = r.isNull(4) ? Double.NaN : r.optDouble(4);
            end = r.optString(5); club = r.optInt(6);
            codes = strings(r.optJSONArray(7)); branches = strings(r.optJSONArray(8));
        }
    }

    /** A branch from a chain's Stores file (stores.json). */
    public static final class Store {
        public final int chain;
        public final String id, name, city, address;
        public final boolean hasPrices;
        Store(JSONArray r) {
            chain = r.optInt(0); id = r.optString(1); name = r.optString(2);
            city = r.optString(3).trim(); address = r.optString(4); hasPrices = r.optBoolean(5);
        }
        public String key(List<String> chainIds) { return chainIds.get(chain) + "/" + id; }
    }

    public static List<Promo> parsePromos(String json) throws Exception {
        JSONArray a = new JSONObject(json).getJSONArray("promos");
        ArrayList<Promo> out = new ArrayList<>();
        for (int i = 0; i < a.length(); i++) out.add(new Promo(a.getJSONArray(i)));
        return out;
    }

    public static List<Store> parseStores(String json) throws Exception {
        JSONArray a = new JSONObject(json).getJSONArray("stores");
        ArrayList<Store> out = new ArrayList<>();
        for (int i = 0; i < a.length(); i++) out.add(new Store(a.getJSONArray(i)));
        return out;
    }

    /** {barcode: price} of one branch (prices/store/<chain>/<branch>.json.gz). */
    public static Map<String, Double> parseBranch(String json) throws Exception {
        JSONObject o = new JSONObject(json);
        HashMap<String, Double> out = new HashMap<>();
        java.util.Iterator<String> it = o.keys();
        while (it.hasNext()) { String k = it.next(); out.put(k, o.getDouble(k)); }
        return out;
    }

    /**
     * Basket total in one branch: sum of price x quantity for the items the branch sells.
     * Returns {total, found count}. An item the branch does not sell is left out and counted as missing.
     */
    public static double[] basketTotal(Map<String, Double> branch, Map<String, Integer> basket) {
        double total = 0;
        int found = 0;
        for (Map.Entry<String, Integer> e : basket.entrySet()) {
            Double p = branch.get(e.getKey());
            if (p != null) { total += p * e.getValue(); found++; }
        }
        return new double[]{Math.round(total * 100) / 100.0, found};
    }

    // ------------------------------------------------------------------ parsing (pure, unit-tested)

    public static Catalog parseCatalog(String json) throws Exception {
        JSONObject o = new JSONObject(json);
        Catalog c = new Catalog();
        JSONArray g = o.getJSONArray("groups");
        for (int i = 0; i < g.length(); i++) c.groups.add(new Group(g.getJSONObject(i).getString("id"), g.getJSONObject(i).getString("name")));
        JSONArray cl = o.getJSONArray("clubs");
        for (int i = 0; i < cl.length(); i++) {
            JSONObject x = cl.getJSONObject(i);
            Club club = new Club(x.getString("id"), x.getString("name"), x.getString("group"), str(x, "site"),
                strings(x.optJSONArray("words")).toArray(new String[0]), strings(x.optJSONArray("parents")));
            c.clubs.add(club);
            c.byId.put(club.id, club);
        }
        for (Club club : c.clubs) for (String p : club.parents) {
            Club parent = c.byId.get(p);
            if (parent != null) parent.children.add(club);
        }
        JSONArray cat = o.optJSONArray("categories");
        if (cat != null) for (int i = 0; i < cat.length(); i++) {
            JSONObject x = cat.getJSONObject(i);
            c.categories.add(new Category(x.getString("id"), x.optString("section", ""), x.getString("name"), strings(x.optJSONArray("words")).toArray(new String[0])));
        }
        c.byWordLength = new ArrayList<>(c.clubs);
        Collections.sort(c.byWordLength, (a, b) -> Integer.compare(longest(b), longest(a)));
        return c;
    }

    public static List<Benefit> parseBenefits(String json, String todayIso) throws Exception {
        JSONArray a = new JSONObject(json).getJSONArray("benefits");
        ArrayList<Benefit> out = new ArrayList<>();
        for (int i = 0; i < a.length(); i++) {
            Benefit b = new Benefit(a.getJSONObject(i));
            if (!b.title.isEmpty() && !b.expired(todayIso)) out.add(b);
        }
        return out;
    }

    public static Prices parsePrices(String json) throws Exception {
        JSONObject o = new JSONObject(json);
        Prices p = new Prices();
        p.generated = o.optString("generated");
        JSONArray ch = o.getJSONArray("chains");
        for (int i = 0; i < ch.length(); i++) {
            p.chainNames.add(ch.getJSONObject(i).getString("name"));
            p.chainIds.add(ch.getJSONObject(i).optString("id"));
        }
        JSONArray rows = o.getJSONArray("products");
        for (int i = 0; i < rows.length(); i++) {
            JSONArray r = rows.getJSONArray(i);
            JSONArray pr = r.getJSONArray(4);
            double[][] prices = new double[pr.length()][];
            for (int k = 0; k < pr.length(); k++) {
                JSONArray x = pr.getJSONArray(k);
                prices[k] = new double[]{x.getInt(0), x.getDouble(1), x.getDouble(2), x.getInt(3)};
            }
            Product prod = new Product(r.getString(0), r.getString(1), r.getString(2), r.getString(3), prices);
            p.products.add(prod);
            p.byCode.put(prod.code, prod);
        }
        return p;
    }

    /**
     * Wallet ids of the old built-in BRANDS list that the catalog names differently.
     * Ids that are equal in both (max, isracard, cal, amex, diners, behazdaa, shufersal, ramilevy, ...)
     * need no entry; ids the catalog does not know (free text the user typed) are kept as they are.
     */
    static final Map<String, String> LEGACY = new HashMap<>();
    static {
        String[] pairs = {
            "fly", "fly_card", "leumi", "leumi_go", "mizrahi", "mizrahi_club", "one0", "one_zero",
            "hever", "hever_keva", "histadrut", "ashmoret", "hitech", "hitechzone", "teachers", "tmura",
            "superpharm", "lifestyle", "elal", "elal_matmid",
        };
        for (int i = 0; i < pairs.length; i += 2) LEGACY.put(pairs[i], pairs[i + 1]);
    }

    public static Set<String> migrateWallet(Set<String> wallet, Catalog catalog) {
        HashSet<String> out = new HashSet<>();
        for (String id : wallet) {
            String mapped = LEGACY.get(id);
            out.add(mapped != null && catalog.byId.containsKey(mapped) ? mapped : id);
        }
        return out;
    }

    // ------------------------------------------------------------------ loading

    public interface Result<T> { void done(T value, String error); }

    private static Catalog catalog;
    private static List<Benefit> benefits;
    private static Prices prices;

    /** Cached catalog right away (if any), then again if a newer one was downloaded. */
    public static void catalog(Context ctx, Result<Catalog> cb) {
        if (catalog != null) cb.done(catalog, null);
        load(ctx, "catalog.json", false, catalog == null, text -> catalog = parseCatalog(text), () -> catalog, cb);
    }

    public static void benefits(Context ctx, Result<List<Benefit>> cb) {
        if (benefits != null) cb.done(benefits, null);
        load(ctx, "benefits.json", false, benefits == null,
            text -> benefits = parseBenefits(text, today()), () -> benefits, cb);
    }

    /** About 5–15 MB once uncompressed, so it is only loaded when the price screen opens. */
    public static void prices(Context ctx, Result<Prices> cb) {
        if (prices != null) { cb.done(prices, null); return; }
        load(ctx, "prices/products.json.gz", true, true, text -> prices = parsePrices(text), () -> prices, cb);
    }

    private static List<Promo> promos;
    private static List<Store> stores;
    private static final Map<String, Map<String, Double>> branches = new HashMap<>();

    public static void promos(Context ctx, Result<List<Promo>> cb) {
        if (promos != null) { cb.done(promos, null); return; }
        load(ctx, "prices/promos.json.gz", true, true, text -> promos = parsePromos(text), () -> promos, cb);
    }

    public static void stores(Context ctx, Result<List<Store>> cb) {
        if (stores != null) { cb.done(stores, null); return; }
        load(ctx, "prices/stores.json", false, true, text -> stores = parseStores(text), () -> stores, cb);
    }

    /** key: "<chain id>/<branch id>", as Store.key gives it. */
    public static void branch(Context ctx, final String key, Result<Map<String, Double>> cb) {
        Map<String, Double> have = branches.get(key);
        if (have != null) { cb.done(have, null); return; }
        final Map<String, Double>[] box = new Map[1];
        load(ctx, "prices/store/" + key + ".json.gz", true, true, text -> {
            box[0] = parseBranch(text);
            branches.put(key, box[0]);
        }, () -> box[0], cb);
    }

    interface Parser { void parse(String text) throws Exception; }
    interface Getter<T> { T get(); }

    private static <T> void load(Context ctx, String name, boolean gz, boolean useCacheFirst,
                                 Parser parser, Getter<T> getter, Result<T> cb) {
        final Context app = ctx.getApplicationContext();
        IO.execute(() -> {
            File dir = new File(app.getFilesDir(), "perks");
            File file = new File(dir, name.replace('/', '_'));
            SharedPreferences sp = app.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
            String error = null;
            boolean parsedCache = false;
            if (useCacheFirst && file.exists()) {
                try {
                    parser.parse(read(file, gz));
                    parsedCache = true;
                    final T v = getter.get();
                    mainHandler().post(() -> cb.done(v, null));
                } catch (Throwable t) { file.delete(); }
            }
            long last = sp.getLong("data_time_" + name, 0);
            if (!parsedCache || System.currentTimeMillis() - last > REFRESH_MS) {
                try {
                    dir.mkdirs();
                    String base = sp.getString("data_url", DEFAULT_BASE);
                    HttpURLConnection c = (HttpURLConnection) new URL(base + name).openConnection();
                    c.setConnectTimeout(15000);
                    c.setReadTimeout(60000);
                    String etag = sp.getString("data_etag_" + name, null);
                    if (etag != null && file.exists()) c.setRequestProperty("If-None-Match", etag);
                    int code = c.getResponseCode();
                    if (code == 200) {
                        File tmp = new File(dir, file.getName() + ".tmp");
                        try (InputStream in = c.getInputStream(); FileOutputStream out = new FileOutputStream(tmp)) {
                            byte[] buf = new byte[65536];
                            int n;
                            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                        }
                        parser.parse(read(tmp, gz)); // only replace the cache with a file that parses
                        if (!tmp.renameTo(file)) { file.delete(); tmp.renameTo(file); }
                        sp.edit().putString("data_etag_" + name, c.getHeaderField("ETag"))
                            .putLong("data_time_" + name, System.currentTimeMillis()).apply();
                        final T v = getter.get();
                        mainHandler().post(() -> cb.done(v, null));
                        return;
                    } else if (code == 304) {
                        sp.edit().putLong("data_time_" + name, System.currentTimeMillis()).apply();
                    } else {
                        error = "HTTP " + code;
                    }
                } catch (Throwable t) {
                    error = t.getClass().getSimpleName() + ": " + t.getMessage();
                }
            }
            if (!parsedCache) {
                final String e = error == null ? "אין נתונים" : error;
                mainHandler().post(() -> cb.done(getter.get(), e));
            }
        });
    }

    // ------------------------------------------------------------------ the user's own data (prefs, backed up with the wallet)

    /**
     * What the user keeps: favourite benefits, vouchers and credits, the supermarket basket and chosen branches.
     * Stored as JSON strings in the same prefs file as the wallet ("program_perks_channels"), so
     * ProgramBackup's existing export of that file covers it.
     */
    public static final class My {
        private My() {}

        static SharedPreferences sp(Context c) { return c.getSharedPreferences(PREFS, Context.MODE_PRIVATE); }

        static JSONObject obj(Context c, String key) {
            try { return new JSONObject(sp(c).getString(key, "{}")); } catch (Exception e) { return new JSONObject(); }
        }

        static JSONArray arr(Context c, String key) {
            try { return new JSONArray(sp(c).getString(key, "[]")); } catch (Exception e) { return new JSONArray(); }
        }

        static void put(Context c, String key, Object json) { sp(c).edit().putString(key, json.toString()).apply(); }

        // Favourites: benefit id -> the benefit's JSON, so a favourite survives after the source drops it.
        public static boolean isFavorite(Context c, String id) { return obj(c, "fav").has(id); }

        public static void setFavorite(Context c, Benefit b, boolean on) {
            JSONObject f = obj(c, "fav");
            try { if (on) f.put(b.id, b.raw); else f.remove(b.id); } catch (Exception ignored) {}
            put(c, "fav", f);
        }

        public static List<Benefit> favorites(Context c) {
            JSONObject f = obj(c, "fav");
            ArrayList<Benefit> out = new ArrayList<>();
            java.util.Iterator<String> it = f.keys();
            while (it.hasNext()) { JSONObject o = f.optJSONObject(it.next()); if (o != null) out.add(new Benefit(o)); }
            return out;
        }

        // Vouchers and credits ("זיכויים ושוברים"): store, amount, code, expiry, note, used.
        public static final class Voucher {
            public String id, store, code, expires, note;
            public double amount;
            public boolean used;
            JSONObject json() throws Exception {
                return new JSONObject().put("id", id).put("store", store).put("code", code).put("expires", expires)
                    .put("note", note).put("amount", amount).put("used", used);
            }
            static Voucher from(JSONObject o) {
                Voucher v = new Voucher();
                v.id = o.optString("id"); v.store = o.optString("store"); v.code = str(o, "code");
                v.expires = str(o, "expires"); v.note = str(o, "note"); v.amount = o.optDouble("amount", 0); v.used = o.optBoolean("used");
                return v;
            }
        }

        public static List<Voucher> vouchers(Context c) {
            JSONArray a = arr(c, "vouchers");
            ArrayList<Voucher> out = new ArrayList<>();
            for (int i = 0; i < a.length(); i++) out.add(Voucher.from(a.optJSONObject(i)));
            Collections.sort(out, (x, y) -> String.valueOf(x.expires == null ? "9999" : x.expires)
                .compareTo(y.expires == null ? "9999" : y.expires));
            return out;
        }

        public static void saveVoucher(Context c, Voucher v) {
            if (v.id == null) v.id = Long.toString(System.currentTimeMillis(), 36);
            JSONArray a = arr(c, "vouchers"), next = new JSONArray();
            for (int i = 0; i < a.length(); i++) if (!v.id.equals(a.optJSONObject(i).optString("id"))) next.put(a.optJSONObject(i));
            try { next.put(v.json()); } catch (Exception ignored) {}
            put(c, "vouchers", next);
        }

        public static void deleteVoucher(Context c, String id) {
            JSONArray a = arr(c, "vouchers"), next = new JSONArray();
            for (int i = 0; i < a.length(); i++) if (!id.equals(a.optJSONObject(i).optString("id"))) next.put(a.optJSONObject(i));
            put(c, "vouchers", next);
        }

        /** What the user saved: sum of used vouchers. Shown as "חיסכון" in the profile, like Fid. */
        public static double saved(Context c) {
            double t = 0;
            for (Voucher v : vouchers(c)) if (v.used) t += v.amount;
            return t;
        }

        // Supermarket basket: barcode -> quantity.
        public static Map<String, Integer> basket(Context c) {
            JSONObject o = obj(c, "basket");
            LinkedHashMap<String, Integer> out = new LinkedHashMap<>();
            java.util.Iterator<String> it = o.keys();
            while (it.hasNext()) { String k = it.next(); out.put(k, o.optInt(k, 1)); }
            return out;
        }

        public static void setQty(Context c, String code, int qty) {
            JSONObject o = obj(c, "basket");
            try { if (qty <= 0) o.remove(code); else o.put(code, qty); } catch (Exception ignored) {}
            put(c, "basket", o);
        }

        // Chosen branches: "<chain id>/<branch id>", at most MAX_BRANCHES.
        public static final int MAX_BRANCHES = 6;

        public static List<String> branches(Context c) { return strings(arr(c, "branches")); }

        public static void setBranches(Context c, List<String> keys) {
            JSONArray a = new JSONArray();
            for (int i = 0; i < keys.size() && i < MAX_BRANCHES; i++) a.put(keys.get(i));
            put(c, "branches", a);
        }

        public static String city(Context c) { return sp(c).getString("city", ""); }
        public static void setCity(Context c, String city) { sp(c).edit().putString("city", city).apply(); }
    }

    // ------------------------------------------------------------------ helpers

    static String read(File f, boolean gz) throws Exception {
        try (InputStream raw = new FileInputStream(f); InputStream in = gz ? new GZIPInputStream(raw, 65536) : raw) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            return new String(out.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    public static String today() {
        java.util.Calendar c = java.util.Calendar.getInstance();
        return String.format(Locale.ROOT, "%04d-%02d-%02d", c.get(java.util.Calendar.YEAR),
            c.get(java.util.Calendar.MONTH) + 1, c.get(java.util.Calendar.DAY_OF_MONTH));
    }

    static String str(JSONObject o, String k) {
        if (o.isNull(k)) return null;
        String s = o.optString(k, null);
        return s == null || s.isEmpty() ? null : s;
    }

    static List<String> strings(JSONArray a) {
        if (a == null) return new ArrayList<>();
        String[] out = new String[a.length()];
        for (int i = 0; i < a.length(); i++) out[i] = a.optString(i);
        return new ArrayList<>(Arrays.asList(out));
    }

    static int longest(Club c) {
        int m = 0;
        for (String w : c.words) m = Math.max(m, w.length());
        return m;
    }
}
