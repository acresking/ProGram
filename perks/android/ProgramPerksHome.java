// Drop-in for work/recovery: change the package line to the one ProgramPerksFeed.java uses.
package program;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.location.Location;
import android.location.LocationManager;
import android.net.Uri;
import android.os.Build;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.ArrayAdapter;
import android.widget.AutoCompleteTextView;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * The benefits screen like Fid. Bottom bar: דף הבית · מועדונים · שוברים · סביבי · פרופיל.
 *
 * - דף הבית: search, "בשבילי / כל ההטבות / קופונים / מחירים בסופר", categories in Fid's sections,
 *   selected and recommended benefits, brands. Search and category open a filtered list with
 *   filters by type (official / coupon, online, in store, with a code, ending soon, only my clubs).
 * - A brand ("נייק") opens its page: every benefit of that brand, mine first.
 * - מועדונים: the club picker (ProgramClubPicker).
 * - שוברים: vouchers and credits the user keeps, with expiry, code and "used".
 * - סביבי: benefits with a branch location, nearest first, with navigation.
 * - פרופיל: clubs, favourites, vouchers, my coupon codes, savings, supermarket prices.
 *
 * "קופונים" shows the existing Telegram/news feed, which the caller passes as couponsFeed,
 * so Telegram stays for general coupons only, as the user asked.
 */
public final class ProgramPerksHome {
    private ProgramPerksHome() {}

    /** Builds the old ProgramPerksFeed view, shown under "קופונים". */
    public interface Feed { View build(); }

    /** Wallet storage stays where ProgramPerksFeed keeps it. */
    public interface Wallet { Set<String> get(); void set(Set<String> ids); }

    public static View build(Activity a, ProgramClubPicker.Theme theme, Wallet wallet, Feed couponsFeed) {
        return new Screen(a, theme == null ? ProgramClubPicker.Theme.fid() : theme, wallet, couponsFeed).root;
    }

    private static final class Screen {
        final Activity a;
        final ProgramClubPicker.Theme t;
        final Wallet wallet;
        final Feed feed;
        final LinearLayout root, body, nav;
        final FrameLayout content;
        final EditText search;
        View feedView;
        ProgramPerksData.Catalog catalog;
        List<ProgramPerksData.Benefit> benefits = new ArrayList<>();
        String page = "home", mode = "mine", category = null, merchant = null;
        final Set<String> filters = new HashSet<>();
        String status = "טוען הטבות…";

        Screen(Activity a, ProgramClubPicker.Theme t, Wallet wallet, Feed feed) {
            this.a = a; this.t = t; this.wallet = wallet; this.feed = feed;
            root = new LinearLayout(a);
            root.setOrientation(LinearLayout.VERTICAL);
            root.setBackgroundColor(t.bg);
            root.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);

            LinearLayout head = new LinearLayout(a);
            head.setOrientation(LinearLayout.VERTICAL);
            head.setPadding(dp(16), dp(10), dp(16), dp(12));
            head.setBackground(corners(t.header, 0, dp(22)));
            search = new EditText(a);
            search.setHint("חפש הטבה, מותג או קוד");
            search.setSingleLine(true);
            search.setTextColor(t.text);
            search.setHintTextColor(t.muted);
            search.setPadding(dp(16), dp(10), dp(16), dp(10));
            search.setBackground(round(Color.WHITE, dp(24)));
            head.addView(search, new LinearLayout.LayoutParams(-1, dp(46)));
            root.addView(head);

            content = new FrameLayout(a);
            ScrollView scroll = new ScrollView(a);
            body = new LinearLayout(a);
            body.setOrientation(LinearLayout.VERTICAL);
            body.setPadding(dp(12), dp(6), dp(12), dp(16));
            scroll.addView(body);
            content.addView(scroll);
            root.addView(content, new LinearLayout.LayoutParams(-1, 0, 1));

            nav = new LinearLayout(a);
            nav.setBackgroundColor(t.card);
            nav.setPadding(0, dp(6), 0, dp(6));
            root.addView(nav, new LinearLayout.LayoutParams(-1, -2));

            search.addTextChangedListener(new TextWatcher() {
                public void beforeTextChanged(CharSequence s, int st, int c, int af) {}
                public void onTextChanged(CharSequence s, int st, int b, int c) { if (!"coupons".equals(mode)) render(); }
                public void afterTextChanged(Editable e) {}
            });
            ProgramPerksData.catalog(a, (cat, err) -> {
                if (cat == null) return;
                catalog = cat;
                Set<String> w = wallet.get(), m = ProgramPerksData.migrateWallet(w, cat);
                if (!m.equals(w)) wallet.set(m);
                render();
            });
            ProgramPerksData.benefits(a, (list, err) -> {
                if (list != null) benefits = list;
                status = list == null ? "אין חיבור לנתוני ההטבות (" + err + ")" : list.size() + " הטבות";
                render();
            });
            drawNav();
            render();
        }

        // ---------------------------------------------------------------- navigation

        void drawNav() {
            nav.removeAllViews();
            String[][] items = {{"home", "🏠", "דף הבית"}, {"clubs", "💳", "מועדונים"}, {"vouchers", "🎟", "שוברים"},
                {"near", "📍", "סביבי"}, {"profile", "👤", "פרופיל"}};
            for (final String[] it : items) {
                LinearLayout b = new LinearLayout(a);
                b.setOrientation(LinearLayout.VERTICAL);
                b.setGravity(Gravity.CENTER);
                boolean on = it[0].equals(page);
                b.addView(label(it[1], 18, on ? t.button : t.muted, false));
                b.addView(label(it[2], 11, on ? t.button : t.muted, on));
                b.setOnClickListener(v -> {
                    if ("clubs".equals(it[0])) { pickClubs(); return; }
                    page = it[0]; category = null; merchant = null; filters.clear();
                    if (!"home".equals(page)) mode = "mine".equals(mode) || "all".equals(mode) ? mode : "all";
                    drawNav(); render();
                });
                nav.addView(b, new LinearLayout.LayoutParams(0, -2, 1));
            }
        }

        void pickClubs() {
            if (catalog == null) { toast("הרשימה עוד נטענת"); return; }
            ProgramClubPicker.show(a, catalog, wallet.get(), t, next -> { wallet.set(next); render(); });
        }

        void render() {
            body.removeAllViews();
            if (feedView != null) feedView.setVisibility(View.GONE);
            content.getChildAt(0).setVisibility(View.VISIBLE);
            switch (page) {
                case "vouchers": renderVouchers(); return;
                case "near": renderNear(); return;
                case "profile": renderProfile(); return;
                case "favorites": renderList("המועדפים שלי", ProgramPerksData.My.favorites(a)); return;
                case "codes": renderList("קודי הקופון שלי", codes()); return;
                default: renderHome();
            }
        }

        // ---------------------------------------------------------------- home

        void renderHome() {
            body.addView(modes());
            if ("coupons".equals(mode)) {
                if (feedView == null && feed != null) {
                    feedView = feed.build();
                    FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(-1, -1);
                    lp.topMargin = dp(58);  // below the mode chips, which stay usable
                    content.addView(feedView, lp);
                }
                if (feedView != null) feedView.setVisibility(View.VISIBLE);
                return;
            }
            String q = search.getText().toString().trim();
            if (merchant != null) { renderMerchant(); return; }
            if (!q.isEmpty() || category != null || !filters.isEmpty()) { renderResults(q); return; }
            if ("mine".equals(mode) && wallet.get().isEmpty()) {
                empty("עוד לא בחרת מועדונים", "בחר את הכרטיסים והמועדונים שלך, ותראה כאן את ההטבות שלהם.", "בחירת מועדונים", this::pickClubs);
            }
            body.addView(label(status, 12, t.muted, false));
            // Categories in Fid's sections.
            if (catalog != null) {
                LinkedHashMap<String, List<ProgramPerksData.Category>> sections = new LinkedHashMap<>();
                for (ProgramPerksData.Category c : catalog.categories) {
                    List<ProgramPerksData.Category> l = sections.get(c.section);
                    if (l == null) sections.put(c.section, l = new ArrayList<>());
                    l.add(c);
                }
                for (Map.Entry<String, List<ProgramPerksData.Category>> e : sections.entrySet()) {
                    body.addView(sectionTitle(e.getKey().isEmpty() ? "קטגוריות" : "קטגוריות " + e.getKey()));
                    LinearLayout row = hRow();
                    for (final ProgramPerksData.Category c : e.getValue()) {
                        int n = 0;
                        for (ProgramPerksData.Benefit b : visible()) if (b.categories.contains(c.id)) n++;
                        View tile = tile(c.name, n + " הטבות", () -> { category = c.id; render(); });
                        row.addView(tile);
                    }
                    body.addView((View) row.getParent());
                }
            }
            List<ProgramPerksData.Benefit> mine = visible();
            List<ProgramPerksData.Benefit> chosen = new ArrayList<>();
            for (ProgramPerksData.Benefit b : mine) if (b.official() && b.discount != null) chosen.add(b);
            if (!chosen.isEmpty()) {
                body.addView(sectionTitle("הטבות נבחרות"));
                LinearLayout row = hRow();
                for (int i = 0; i < chosen.size() && i < 15; i++) row.addView(smallCard(chosen.get(i)));
                body.addView((View) row.getParent());
            }
            // Brands: merchants with the most benefits.
            final Map<String, Integer> brands = new HashMap<>();
            for (ProgramPerksData.Benefit b : mine) if (b.merchant != null) brands.merge(b.merchant, 1, Integer::sum);
            if (!brands.isEmpty()) {
                List<String> names = new ArrayList<>(brands.keySet());
                Collections.sort(names, (x, y) -> brands.get(y) - brands.get(x));
                body.addView(sectionTitle("מותגים"));
                LinearLayout row = hRow();
                for (int i = 0; i < names.size() && i < 20; i++) {
                    final String m = names.get(i);
                    row.addView(tile(m, brands.get(m) + " הטבות", () -> { merchant = m; render(); }));
                }
                body.addView((View) row.getParent());
            }
            body.addView(sectionTitle("הטבות מומלצות"));
            int n = 0;
            for (ProgramPerksData.Benefit b : mine) {
                if (!b.official()) continue;
                body.addView(card(b));
                if (++n >= 30) break;
            }
            if (n == 0) body.addView(label("אין עדיין הטבות רשמיות למועדונים שבחרת.", 14, t.muted, false));
        }

        View modes() {
            LinearLayout row = hRow();
            String[][] all = {{"mine", "בשבילי"}, {"all", "כל ההטבות"}, {"coupons", "קופונים לכולם"}, {"prices", "מחירים בסופר"}};
            for (final String[] m : all) {
                TextView chip = chip(m[1], m[0].equals(mode));
                chip.setOnClickListener(v -> {
                    if ("prices".equals(m[0])) { ProgramPriceSearch.show(a, t); return; }
                    mode = m[0]; category = null; merchant = null; render();
                });
                row.addView(chip);
            }
            return (View) row.getParent();
        }

        /** Benefits of the current mode: mine = my clubs (and their issuers); all = every official and coupon benefit. */
        List<ProgramPerksData.Benefit> visible() {
            ArrayList<ProgramPerksData.Benefit> out = new ArrayList<>();
            Set<String> mine = catalog == null ? wallet.get() : catalog.expand(wallet.get());
            for (ProgramPerksData.Benefit b : benefits) {
                if ("mine".equals(mode)) {
                    boolean match = false;
                    for (String c : b.clubs) if (mine.contains(c)) { match = true; break; }
                    if (!match) continue;
                }
                out.add(b);
            }
            return out;
        }

        // ---------------------------------------------------------------- results with filters

        void renderResults(String q) {
            LinearLayout row = hRow();
            if (category != null && catalog != null) {
                for (ProgramPerksData.Category c : catalog.categories) if (c.id.equals(category)) {
                    TextView x = chip("✕ " + c.name, true);
                    x.setOnClickListener(v -> { category = null; render(); });
                    row.addView(x);
                }
            }
            String[][] f = {{"official", "רשמיות"}, {"coupon", "קופונים"}, {"code", "עם קוד"}, {"online", "אונליין"},
                {"store", "בחנות"}, {"soon", "מסתיים בקרוב"}};
            for (final String[] x : f) {
                TextView c = chip(x[1], filters.contains(x[0]));
                c.setOnClickListener(v -> { if (!filters.remove(x[0])) filters.add(x[0]); render(); });
                row.addView(c);
            }
            body.addView((View) row.getParent());
            String low = q.toLowerCase(Locale.ROOT);
            String soon = plusDays(7);
            ArrayList<ProgramPerksData.Benefit> shown = new ArrayList<>();
            for (ProgramPerksData.Benefit b : visible()) {
                if (category != null && !b.categories.contains(category)) continue;
                if (filters.contains("official") && !b.official()) continue;
                if (filters.contains("coupon") && b.official()) continue;
                if (filters.contains("code") && b.coupon == null) continue;
                if (filters.contains("online") && !Boolean.TRUE.equals(b.online)) continue;
                if (filters.contains("store") && b.locations.isEmpty() && !Boolean.FALSE.equals(b.online)) continue;
                if (filters.contains("soon") && (b.expires == null || b.expires.compareTo(soon) > 0)) continue;
                if (!low.isEmpty() && !(b.title + " " + b.description + " " + (b.merchant == null ? "" : b.merchant) + " " + (b.coupon == null ? "" : b.coupon)).toLowerCase(Locale.ROOT).contains(low)) continue;
                shown.add(b);
            }
            body.addView(label(shown.size() + " הטבות", 12, t.muted, false));
            for (int i = 0; i < shown.size() && i < 100; i++) body.addView(card(shown.get(i)));
        }

        // ---------------------------------------------------------------- brand page

        void renderMerchant() {
            TextView back = label("→ חזרה", 14, t.button, true);
            back.setOnClickListener(v -> { merchant = null; render(); });
            body.addView(back);
            ArrayList<ProgramPerksData.Benefit> all = new ArrayList<>();
            String mode0 = mode;
            mode = "all";
            for (ProgramPerksData.Benefit b : visible()) if (merchant.equals(b.merchant)) all.add(b);
            mode = mode0;
            final Set<String> mine = catalog == null ? wallet.get() : catalog.expand(wallet.get());
            Collections.sort(all, (x, y) -> Boolean.compare(!hasAny(x.clubs, mine), !hasAny(y.clubs, mine)));
            body.addView(label(merchant, 22, t.text, true));
            body.addView(label(all.size() + " הטבות בכרטיסים ובמועדונים", 13, t.muted, false));
            for (ProgramPerksData.Benefit b : all) body.addView(card(b));
        }

        // ---------------------------------------------------------------- near me

        void renderNear() {
            body.addView(sectionTitle("הטבות סביבי"));
            Location here = location();
            if (here == null) {
                empty("צריך הרשאת מיקום", "כדי למיין את ההטבות לפי המרחק ממך.", "אישור מיקום", () -> {
                    if (Build.VERSION.SDK_INT >= 23) a.requestPermissions(new String[]{Manifest.permission.ACCESS_FINE_LOCATION}, 7301);
                    render();
                });
            }
            final ArrayList<Object[]> near = new ArrayList<>();  // {distance km, benefit, location}
            for (ProgramPerksData.Benefit b : visible()) for (double[] l : b.locations) {
                float[] d = new float[1];
                if (here != null) Location.distanceBetween(here.getLatitude(), here.getLongitude(), l[0], l[1], d);
                near.add(new Object[]{here == null ? 0f : d[0] / 1000f, b, l});
            }
            Collections.sort(near, (x, y) -> Float.compare((Float) x[0], (Float) y[0]));
            if (near.isEmpty()) {
                body.addView(label("אין עדיין הטבות עם מיקום סניף למועדונים שבחרת.", 14, t.muted, false));
                return;
            }
            for (int i = 0; i < near.size() && i < 60; i++) {
                final Object[] n = near.get(i);
                final ProgramPerksData.Benefit b = (ProgramPerksData.Benefit) n[1];
                final double[] l = (double[]) n[2];
                LinearLayout c = (LinearLayout) card(b);
                if (here != null) c.addView(label(String.format(Locale.ROOT, "📍 %.1f ק\"מ ממך", (Float) n[0]), 13, t.accent, true), 1);
                TextView go = button("ניווט");
                go.setOnClickListener(v -> open("geo:" + l[0] + "," + l[1] + "?q=" + l[0] + "," + l[1] + "(" + Uri.encode(b.title) + ")"));
                c.addView(go);
                body.addView(c);
            }
        }

        Location location() {
            if (Build.VERSION.SDK_INT >= 23 && a.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED
                && a.checkSelfPermission(Manifest.permission.ACCESS_COARSE_LOCATION) != PackageManager.PERMISSION_GRANTED) return null;
            try {
                LocationManager lm = (LocationManager) a.getSystemService(Context.LOCATION_SERVICE);
                Location best = null;
                for (String p : lm.getProviders(true)) {
                    Location l = lm.getLastKnownLocation(p);
                    if (l != null && (best == null || l.getTime() > best.getTime())) best = l;
                }
                return best;
            } catch (SecurityException e) { return null; }
        }

        // ---------------------------------------------------------------- vouchers and credits

        void renderVouchers() {
            body.addView(sectionTitle("זיכויים ושוברים"));
            TextView add = button("+ הוספת זיכוי או שובר");
            add.setOnClickListener(v -> editVoucher(null));
            body.addView(add);
            List<ProgramPerksData.My.Voucher> list = ProgramPerksData.My.vouchers(a);
            if (list.isEmpty()) {
                empty("עדיין אין לך שוברים", "שמור כאן זיכויים ושוברים שקיבלת, ותראה מתי הם פגים.", null, null);
                return;
            }
            String today = ProgramPerksData.today(), soon = plusDays(14);
            for (final ProgramPerksData.My.Voucher v : list) {
                LinearLayout c = cardBox();
                c.setAlpha(v.used ? 0.5f : 1f);
                c.addView(label(v.store + (v.amount > 0 ? String.format(Locale.ROOT, " · ₪%.0f", v.amount) : ""), 16, t.text, true));
                if (v.expires != null) {
                    boolean expired = v.expires.compareTo(today) < 0, near = v.expires.compareTo(soon) <= 0;
                    c.addView(label((expired ? "פג ב־" : "בתוקף עד ") + date(v.expires), 13, expired || near ? 0xFFC0392B : t.muted, near));
                }
                if (v.code != null) c.addView(codeBox(v.code));
                if (v.note != null) c.addView(label(v.note, 13, t.muted, false));
                LinearLayout actions = new LinearLayout(a);
                TextView used = button(v.used ? "סמן כלא מומש" : "מימשתי");
                used.setOnClickListener(x -> { v.used = !v.used; ProgramPerksData.My.saveVoucher(a, v); render(); });
                TextView edit = button("עריכה");
                edit.setOnClickListener(x -> editVoucher(v));
                actions.addView(used);
                actions.addView(edit);
                c.addView(actions);
                body.addView(c);
            }
        }

        void editVoucher(final ProgramPerksData.My.Voucher old) {
            LinearLayout f = new LinearLayout(a);
            f.setOrientation(LinearLayout.VERTICAL);
            f.setPadding(dp(20), dp(8), dp(20), 0);
            f.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
            final AutoCompleteTextView store = new AutoCompleteTextView(a);
            store.setHint("שם החנות או הרשת");
            List<String> names = new ArrayList<>();
            for (ProgramPerksData.Benefit b : benefits) if (b.merchant != null && !names.contains(b.merchant)) names.add(b.merchant);
            if (catalog != null) for (ProgramPerksData.Club c : catalog.clubs) names.add(c.name);
            store.setAdapter(new ArrayAdapter<>(a, android.R.layout.simple_dropdown_item_1line, names));
            store.setThreshold(1);
            final EditText amount = field("סכום (₪)", InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_DECIMAL);
            final EditText code = field("קוד או מספר שובר (לא חובה)", InputType.TYPE_CLASS_TEXT);
            final EditText exp = field("בתוקף עד: dd.mm.yyyy (לא חובה)", InputType.TYPE_CLASS_DATETIME);
            final EditText note = field("הערה (לא חובה)", InputType.TYPE_CLASS_TEXT);
            if (old != null) {
                store.setText(old.store);
                if (old.amount > 0) amount.setText(String.valueOf(old.amount));
                if (old.code != null) code.setText(old.code);
                if (old.expires != null) exp.setText(date(old.expires) + "." + old.expires.substring(0, 4));
                if (old.note != null) note.setText(old.note);
            }
            for (View v : new View[]{store, amount, code, exp, note}) f.addView(v);
            AlertDialog.Builder d = new AlertDialog.Builder(a).setTitle(old == null ? "זיכוי או שובר חדש" : "עריכת שובר").setView(f)
                .setPositiveButton("שמירה", (x, y) -> {
                    String s = store.getText().toString().trim();
                    if (s.isEmpty()) { toast("צריך שם חנות"); return; }
                    ProgramPerksData.My.Voucher v = old != null ? old : new ProgramPerksData.My.Voucher();
                    v.store = s;
                    try { v.amount = Double.parseDouble(amount.getText().toString().trim()); } catch (NumberFormatException e) { v.amount = 0; }
                    v.code = emptyToNull(code.getText().toString());
                    v.expires = parseDate(exp.getText().toString());
                    v.note = emptyToNull(note.getText().toString());
                    ProgramPerksData.My.saveVoucher(a, v);
                    render();
                })
                .setNegativeButton("ביטול", null);
            if (old != null) d.setNeutralButton("מחיקה", (x, y) -> { ProgramPerksData.My.deleteVoucher(a, old.id); render(); });
            d.show();
        }

        // ---------------------------------------------------------------- profile

        void renderProfile() {
            body.addView(sectionTitle("החשבון שלי"));
            int favs = ProgramPerksData.My.favorites(a).size();
            body.addView(profileRow("💳", "מועדונים שבחרתי", String.valueOf(wallet.get().size()), this::pickClubs));
            body.addView(profileRow("⭐", "מועדפים", String.valueOf(favs), () -> { page = "favorites"; render(); }));
            body.addView(sectionTitle("הארנק שלי"));
            body.addView(profileRow("🎟", "זיכויים ושוברים", String.valueOf(ProgramPerksData.My.vouchers(a).size()), () -> { page = "vouchers"; drawNav(); render(); }));
            body.addView(profileRow("🏷", "קודי קופון", String.valueOf(codes().size()), () -> { page = "codes"; render(); }));
            body.addView(profileRow("💰", "חיסכון משוברים שמימשתי", String.format(Locale.ROOT, "₪%.0f", ProgramPerksData.My.saved(a)), null));
            body.addView(profileRow("🛒", "מחירים ומבצעים בסופר", "", () -> ProgramPriceSearch.show(a, t)));
        }

        /** Coupon codes of benefits for my clubs, coupons for everyone, and my favourites. */
        List<ProgramPerksData.Benefit> codes() {
            ArrayList<ProgramPerksData.Benefit> out = new ArrayList<>();
            HashSet<String> ids = new HashSet<>();
            for (ProgramPerksData.Benefit b : ProgramPerksData.My.favorites(a)) if (b.coupon != null && ids.add(b.id)) out.add(b);
            String m = mode;
            mode = "mine";
            for (ProgramPerksData.Benefit b : visible()) if (b.coupon != null && ids.add(b.id)) out.add(b);
            mode = m;
            for (ProgramPerksData.Benefit b : benefits) if (!b.official() && b.coupon != null && ids.add(b.id)) out.add(b);
            return out;
        }

        void renderList(String title, List<ProgramPerksData.Benefit> list) {
            TextView back = label("→ חזרה", 14, t.button, true);
            back.setOnClickListener(v -> { page = "profile"; render(); });
            body.addView(back);
            body.addView(sectionTitle(title + " (" + list.size() + ")"));
            for (ProgramPerksData.Benefit b : list) body.addView(card(b));
        }

        // ---------------------------------------------------------------- benefit card

        View card(final ProgramPerksData.Benefit b) {
            final LinearLayout c = cardBox();
            LinearLayout top = new LinearLayout(a);
            top.setGravity(Gravity.CENTER_VERTICAL);
            LinearLayout texts = new LinearLayout(a);
            texts.setOrientation(LinearLayout.VERTICAL);
            if (b.merchant != null) {
                TextView m = label(b.merchant, 13, t.button, true);
                m.setOnClickListener(v -> { page = "home"; merchant = b.merchant; drawNav(); render(); });
                texts.addView(m);
            }
            texts.addView(label(b.title, 15, t.text, true));
            top.addView(texts, new LinearLayout.LayoutParams(0, -2, 1));
            if (b.discount != null) {
                TextView badge = label(b.discount, 15, Color.WHITE, true);
                badge.setPadding(dp(10), dp(4), dp(10), dp(4));
                badge.setBackground(round(t.accent, dp(12)));
                top.addView(badge);
            }
            c.addView(top);
            // Clubs, ✓ for mine.
            if (catalog != null && !b.clubs.isEmpty()) {
                Set<String> mine = catalog.expand(wallet.get());
                StringBuilder s = new StringBuilder();
                for (String id : b.clubs) {
                    ProgramPerksData.Club club = catalog.byId.get(id);
                    if (club == null) continue;
                    if (s.length() > 0) s.append(" · ");
                    s.append(mine.contains(id) ? "✓ " : "").append(club.name);
                }
                c.addView(label(s.toString(), 12, t.muted, false));
            } else if (!b.official()) {
                c.addView(label("קופון לכולם", 12, t.muted, false));
            }
            if (b.description != null && !b.description.isEmpty() && !b.description.equals(b.title)) {
                final TextView d = label(b.description, 13, t.text, false);
                d.setMaxLines(3);
                d.setOnClickListener(v -> d.setMaxLines(d.getMaxLines() == 3 ? 40 : 3));
                c.addView(d);
            }
            if (b.expires != null) c.addView(label("בתוקף עד " + date(b.expires), 12, t.muted, false));
            if (b.coupon != null) c.addView(codeBox(b.coupon));
            LinearLayout actions = new LinearLayout(a);
            actions.setPadding(0, dp(4), 0, 0);
            if (b.url != null) {
                TextView go = button(b.official() ? "לפרטים באתר" : "לקופון");
                go.setOnClickListener(v -> open(b.url));
                actions.addView(go);
            }
            final TextView fav = button(ProgramPerksData.My.isFavorite(a, b.id) ? "★ במועדפים" : "☆ מועדף");
            fav.setOnClickListener(v -> {
                boolean on = !ProgramPerksData.My.isFavorite(a, b.id);
                ProgramPerksData.My.setFavorite(a, b, on);
                fav.setText(on ? "★ במועדפים" : "☆ מועדף");
            });
            actions.addView(fav);
            TextView share = button("שיתוף");
            share.setOnClickListener(v -> {
                Intent i = new Intent(Intent.ACTION_SEND).setType("text/plain")
                    .putExtra(Intent.EXTRA_TEXT, b.body() + (b.url != null ? "\n" + b.url : ""));
                a.startActivity(Intent.createChooser(i, "שיתוף הטבה"));
            });
            actions.addView(share);
            HorizontalScrollView hs = new HorizontalScrollView(a);
            hs.setHorizontalScrollBarEnabled(false);
            hs.addView(actions);
            c.addView(hs);
            return c;
        }

        View smallCard(final ProgramPerksData.Benefit b) {
            LinearLayout c = new LinearLayout(a);
            c.setOrientation(LinearLayout.VERTICAL);
            c.setPadding(dp(12), dp(10), dp(12), dp(10));
            c.setBackground(round(t.card, dp(14)));
            if (b.discount != null) c.addView(label(b.discount, 20, t.accent, true));
            TextView title = label(b.title, 13, t.text, false);
            title.setMaxLines(3);
            c.addView(title);
            if (b.merchant != null) c.addView(label(b.merchant, 12, t.muted, false));
            c.setOnClickListener(v -> { search.setText(b.title.length() > 30 ? b.title.substring(0, 30) : b.title); });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(170), -2);
            lp.setMarginEnd(dp(8));
            c.setLayoutParams(lp);
            return c;
        }

        View codeBox(final String code) {
            TextView v = label("קוד: " + code + "   ⧉ העתקה", 15, t.button, true);
            v.setPadding(dp(12), dp(8), dp(12), dp(8));
            GradientDrawable g = round(t.selected, dp(10));
            g.setStroke(dp(1), t.button);
            v.setBackground(g);
            v.setOnClickListener(x -> {
                ClipboardManager cm = (ClipboardManager) a.getSystemService(Context.CLIPBOARD_SERVICE);
                cm.setPrimaryClip(ClipData.newPlainText("code", code));
                toast("הקוד הועתק");
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
            lp.topMargin = dp(6);
            v.setLayoutParams(lp);
            return v;
        }

        // ---------------------------------------------------------------- small views

        View profileRow(String icon, String title, String value, final Runnable click) {
            LinearLayout r = cardBox();
            r.setOrientation(LinearLayout.HORIZONTAL);
            r.setGravity(Gravity.CENTER_VERTICAL);
            r.addView(label(icon + "  " + title, 15, t.text, false), new LinearLayout.LayoutParams(0, -2, 1));
            r.addView(label(value, 15, t.button, true));
            if (click != null) r.setOnClickListener(v -> click.run());
            return r;
        }

        View tile(String name, String sub, final Runnable click) {
            LinearLayout c = new LinearLayout(a);
            c.setOrientation(LinearLayout.VERTICAL);
            c.setGravity(Gravity.CENTER);
            c.setPadding(dp(8), dp(12), dp(8), dp(10));
            int[] palette = {0xFF2E7D6B, 0xFF7A4FB0, 0xFFC0533A, 0xFF2D6CB5, 0xFFB5852D, 0xFF1F5662, 0xFFB03A6B, 0xFF3A3F8F};
            c.setBackground(round(palette[Math.abs(name.hashCode()) % palette.length], dp(16)));
            TextView n = label(name, 14, Color.WHITE, true);
            n.setGravity(Gravity.CENTER);
            n.setMaxLines(2);
            c.addView(n);
            c.addView(label(sub, 11, 0xDDFFFFFF, false));
            c.setOnClickListener(v -> click.run());
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(112), dp(96));
            lp.setMarginEnd(dp(8));
            c.setLayoutParams(lp);
            return c;
        }

        LinearLayout hRow() {
            HorizontalScrollView hs = new HorizontalScrollView(a);
            hs.setHorizontalScrollBarEnabled(false);
            LinearLayout row = new LinearLayout(a);
            row.setPadding(0, dp(6), 0, dp(6));
            hs.addView(row);
            return row;
        }

        TextView chip(String s, boolean on) {
            TextView c = label(s, 14, on ? Color.WHITE : t.text, on);
            c.setPadding(dp(14), dp(7), dp(14), dp(7));
            GradientDrawable g = round(on ? t.button : t.card, dp(18));
            g.setStroke(dp(1), on ? t.button : 0x22000000);
            c.setBackground(g);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
            lp.setMarginEnd(dp(8));
            c.setLayoutParams(lp);
            return c;
        }

        TextView sectionTitle(String s) {
            TextView v = label(s, 18, t.text, true);
            v.setPadding(dp(2), dp(14), dp(2), dp(4));
            return v;
        }

        void empty(String title, String sub, String action, Runnable click) {
            LinearLayout box = cardBox();
            box.setGravity(Gravity.CENTER_HORIZONTAL);
            TextView tt = label(title, 16, t.text, true);
            tt.setGravity(Gravity.CENTER);
            box.addView(tt);
            TextView s = label(sub, 13, t.muted, false);
            s.setGravity(Gravity.CENTER);
            box.addView(s);
            if (action != null) {
                TextView b = button(action);
                b.setOnClickListener(v -> click.run());
                box.addView(b);
            }
            body.addView(box);
        }

        LinearLayout cardBox() {
            LinearLayout c = new LinearLayout(a);
            c.setOrientation(LinearLayout.VERTICAL);
            c.setPadding(dp(14), dp(12), dp(14), dp(12));
            c.setBackground(round(t.card, dp(14)));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
            lp.topMargin = dp(8);
            c.setLayoutParams(lp);
            return c;
        }

        TextView button(String s) {
            TextView b = label(s, 13, t.button, true);
            b.setGravity(Gravity.CENTER);
            b.setPadding(dp(12), dp(7), dp(12), dp(7));
            GradientDrawable g = round(Color.TRANSPARENT, dp(16));
            g.setStroke(dp(1), t.button);
            b.setBackground(g);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
            lp.setMargins(0, dp(6), dp(6), 0);
            b.setLayoutParams(lp);
            return b;
        }

        EditText field(String hint, int type) {
            EditText e = new EditText(a);
            e.setHint(hint);
            e.setInputType(type);
            e.setSingleLine(true);
            return e;
        }

        TextView label(String s, int sp, int color, boolean bold) {
            TextView v = new TextView(a);
            v.setText(s);
            v.setTextSize(TypedValue.COMPLEX_UNIT_DIP, sp);
            v.setTextColor(color);
            if (bold) v.setTypeface(Typeface.DEFAULT_BOLD);
            return v;
        }

        void open(String url) {
            try { a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url))); } catch (Exception e) { toast("אין אפליקציה שפותחת את זה"); }
        }

        void toast(String s) { Toast.makeText(a, s, Toast.LENGTH_SHORT).show(); }

        static boolean hasAny(List<String> a, Set<String> b) {
            for (String x : a) if (b.contains(x)) return true;
            return false;
        }

        static String emptyToNull(String s) { s = s.trim(); return s.isEmpty() ? null : s; }

        /** "31.12.2026" or "31/12/26" -> "2026-12-31"; anything else -> null. */
        static String parseDate(String s) {
            String[] p = s.trim().split("[./-]");
            if (p.length < 2) return null;
            try {
                int d = Integer.parseInt(p[0]), m = Integer.parseInt(p[1]);
                int y = p.length > 2 ? Integer.parseInt(p[2]) : Integer.parseInt(ProgramPerksData.today().substring(0, 4));
                if (y < 100) y += 2000;
                if (d < 1 || d > 31 || m < 1 || m > 12) return null;
                return String.format(Locale.ROOT, "%04d-%02d-%02d", y, m, d);
            } catch (NumberFormatException e) { return null; }
        }

        static String date(String iso) { return iso.length() >= 10 ? iso.substring(8, 10) + "." + iso.substring(5, 7) : iso; }

        static String plusDays(int days) {
            java.util.Calendar c = java.util.Calendar.getInstance();
            c.add(java.util.Calendar.DAY_OF_MONTH, days);
            return String.format(Locale.ROOT, "%04d-%02d-%02d", c.get(java.util.Calendar.YEAR), c.get(java.util.Calendar.MONTH) + 1, c.get(java.util.Calendar.DAY_OF_MONTH));
        }

        GradientDrawable round(int color, int r) {
            GradientDrawable g = new GradientDrawable();
            g.setColor(color);
            g.setCornerRadius(r);
            return g;
        }

        GradientDrawable corners(int color, int top, int bottom) {
            GradientDrawable g = new GradientDrawable();
            g.setColor(color);
            g.setCornerRadii(new float[]{top, top, top, top, bottom, bottom, bottom, bottom});
            return g;
        }

        int dp(int v) { return (int) (v * a.getResources().getDisplayMetrics().density + 0.5f); }
    }
}
