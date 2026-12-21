// Drop-in for work/recovery: change the package line to the one ProgramPerksFeed.java uses.
package program;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TreeMap;

/**
 * "מחירים בסופר", like CHP. Four tabs:
 *  - מוצרים: search a product or barcode, price in every chain, its promotions, price in my branches, add to basket.
 *  - מבצעים: every current promotion of the chains (PromoFull), searchable.
 *  - הסל שלי: the basket, its total in each of my branches, cheapest first.
 *  - הסניפים שלי: choose a city and up to 6 branches.
 * Data: the files the chains publish by law, built by prices/build.py.
 */
public final class ProgramPriceSearch {
    private ProgramPriceSearch() {}

    public static void show(Activity a, ProgramClubPicker.Theme theme) {
        new Screen(a, theme == null ? ProgramClubPicker.Theme.fid() : theme).dialog.show();
    }

    private static final class Screen {
        final Activity a;
        final ProgramClubPicker.Theme t;
        final Dialog dialog;
        final EditText search;
        final TextView status;
        final LinearLayout list, tabs;
        final Handler main = new Handler(Looper.getMainLooper());
        ProgramPerksData.Prices prices;
        List<ProgramPerksData.Promo> promos;
        List<ProgramPerksData.Store> stores;
        final Map<String, List<ProgramPerksData.Promo>> promosByCode = new HashMap<>();
        final Map<String, ProgramPerksData.Store> storeByKey = new HashMap<>();
        String tab = "products";
        Runnable pending;

        Screen(Activity a, ProgramClubPicker.Theme t) {
            this.a = a; this.t = t;
            dialog = new Dialog(a, android.R.style.Theme_Material_Light_NoActionBar);
            LinearLayout root = new LinearLayout(a);
            root.setOrientation(LinearLayout.VERTICAL);
            root.setBackgroundColor(t.bg);
            root.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);

            LinearLayout head = new LinearLayout(a);
            head.setOrientation(LinearLayout.VERTICAL);
            head.setPadding(dp(16), dp(12), dp(16), dp(10));
            head.setBackgroundColor(t.header);
            LinearLayout bar = new LinearLayout(a);
            bar.setGravity(Gravity.CENTER_VERTICAL);
            TextView back = label("→", 22, t.headerText, true);
            back.setPadding(0, 0, dp(12), 0);
            back.setOnClickListener(v -> dialog.dismiss());
            bar.addView(back);
            bar.addView(label("מחירים ומבצעים בסופר", 20, t.headerText, true));
            head.addView(bar);
            search = new EditText(a);
            search.setHint("שם מוצר, ברקוד או מבצע");
            search.setSingleLine(true);
            search.setTextColor(t.text);
            search.setHintTextColor(t.muted);
            search.setPadding(dp(16), dp(10), dp(16), dp(10));
            search.setBackground(round(0xFFFFFFFF, dp(24)));
            LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(-1, dp(46));
            sp.topMargin = dp(10);
            head.addView(search, sp);
            HorizontalScrollView hs = new HorizontalScrollView(a);
            hs.setHorizontalScrollBarEnabled(false);
            tabs = new LinearLayout(a);
            tabs.setPadding(0, dp(10), 0, 0);
            hs.addView(tabs);
            head.addView(hs);
            root.addView(head);

            status = label("טוען…", 13, t.muted, false);
            status.setPadding(dp(16), dp(8), dp(16), dp(4));
            root.addView(status);
            ScrollView scroll = new ScrollView(a);
            list = new LinearLayout(a);
            list.setOrientation(LinearLayout.VERTICAL);
            list.setPadding(dp(12), 0, dp(12), dp(16));
            scroll.addView(list);
            root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));

            search.addTextChangedListener(new TextWatcher() {
                public void beforeTextChanged(CharSequence s, int st, int c, int af) {}
                public void onTextChanged(CharSequence s, int st, int b, int c) { schedule(); }
                public void afterTextChanged(Editable e) {}
            });
            dialog.setContentView(root);
            Window w = dialog.getWindow();
            if (w != null) {
                w.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
                w.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
            }
            drawTabs();
            ProgramPerksData.prices(a, (p, error) -> {
                prices = p;
                if (p == null) { status.setText("אין עדיין נתוני מחירים (" + error + ")"); return; }
                status.setText(String.format(Locale.ROOT, "%,d מוצרים מ־%d רשתות · עודכן %s",
                    p.products.size(), p.chainNames.size(), p.generated.length() >= 10 ? p.generated.substring(0, 10) : p.generated));
                schedule();
            });
            ProgramPerksData.promos(a, (list, error) -> {
                promos = list;
                if (list != null) for (ProgramPerksData.Promo pr : list) for (String c : pr.codes) {
                    List<ProgramPerksData.Promo> l = promosByCode.get(c);
                    if (l == null) promosByCode.put(c, l = new ArrayList<>());
                    l.add(pr);
                }
                schedule();
            });
            ProgramPerksData.stores(a, (list, error) -> { stores = list; schedule(); });
        }

        void drawTabs() {
            tabs.removeAllViews();
            String[][] all = {{"products", "מוצרים"}, {"promos", "מבצעים"}, {"basket", "הסל שלי (" + ProgramPerksData.My.basket(a).size() + ")"},
                {"branches", "הסניפים שלי (" + ProgramPerksData.My.branches(a).size() + ")"}};
            for (final String[] x : all) {
                TextView chip = label(x[1], 14, x[0].equals(tab) ? t.header : t.headerText, true);
                chip.setPadding(dp(14), dp(6), dp(14), dp(6));
                GradientDrawable g = round(x[0].equals(tab) ? 0xFFFFFFFF : 0x00000000, dp(16));
                g.setStroke(dp(1), 0x66FFFFFF);
                chip.setBackground(g);
                chip.setOnClickListener(v -> { tab = x[0]; drawTabs(); render(); });
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
                lp.setMarginEnd(dp(8));
                tabs.addView(chip, lp);
            }
        }

        /** Searching 100k products takes a moment, so wait until typing pauses. */
        void schedule() {
            if (pending != null) main.removeCallbacks(pending);
            pending = this::render;
            main.postDelayed(pending, 250);
        }

        void render() {
            list.removeAllViews();
            if (stores != null && storeByKey.isEmpty() && prices != null)
                for (ProgramPerksData.Store s : stores) storeByKey.put(s.key(prices.chainIds), s);
            switch (tab) {
                case "promos": renderPromos(); break;
                case "basket": renderBasket(); break;
                case "branches": renderBranches(); break;
                default: renderProducts();
            }
        }

        // ---------------------------------------------------------------- products

        void renderProducts() {
            if (prices == null) return;
            String q = search.getText().toString();
            if (q.trim().length() < 2) { hint("חפש מוצר לפי שם או ברקוד. לחיצה על מוצר משווה בין הרשתות ומוסיפה לסל."); return; }
            List<ProgramPerksData.Product> found = prices.search(q, 60);
            if (found.isEmpty()) { hint("לא נמצאו מוצרים"); return; }
            for (ProgramPerksData.Product p : found) list.addView(productCard(p));
        }

        View productCard(final ProgramPerksData.Product p) {
            final LinearLayout c = card();
            c.addView(label(p.name, 15, t.text, true));
            String sub = (p.brand + " " + p.size).trim();
            if (!sub.isEmpty()) c.addView(label(sub, 12, t.muted, false));
            double[][] sorted = p.prices.clone();
            Arrays.sort(sorted, (x, y) -> Double.compare(x[1], y[1]));
            double[] best = sorted[0];
            TextView top = label(String.format(Locale.ROOT, "₪%.2f · %s", best[1], chain((int) best[0], (int) best[3])), 16, t.button, true);
            top.setPadding(0, dp(6), 0, 0);
            c.addView(top);
            List<ProgramPerksData.Promo> pr = promosByCode.get(p.code);
            if (pr != null && !pr.isEmpty()) c.addView(label("🏷 " + pr.size() + " מבצעים על המוצר", 13, t.accent, true));
            if (sorted.length > 1) c.addView(label(String.format(Locale.ROOT, "ב־%d רשתות · לחץ להשוואה", sorted.length), 12, t.muted, false));

            final LinearLayout detail = new LinearLayout(a);
            detail.setOrientation(LinearLayout.VERTICAL);
            detail.setVisibility(View.GONE);
            detail.setPadding(0, dp(8), 0, 0);
            for (double[] x : sorted) {
                String price = x[1] == x[2] ? String.format(Locale.ROOT, "₪%.2f", x[1]) : String.format(Locale.ROOT, "₪%.2f–%.2f", x[1], x[2]);
                detail.addView(row(chain((int) x[0], (int) x[3]), price, x == best));
            }
            if (pr != null) for (ProgramPerksData.Promo m : pr) detail.addView(label("• " + promoLine(m), 13, t.text, false));
            final LinearLayout mine = new LinearLayout(a);
            mine.setOrientation(LinearLayout.VERTICAL);
            detail.addView(mine);
            if (p.code.length() >= 8) detail.addView(label("ברקוד " + p.code, 11, t.muted, false));
            final TextView add = button("");
            Runnable label = () -> {
                Integer q = ProgramPerksData.My.basket(a).get(p.code);
                add.setText(q == null ? "+ הוספה לסל" : "בסל: " + q + " · עוד אחד");
            };
            label.run();
            add.setOnClickListener(v -> {
                Integer q = ProgramPerksData.My.basket(a).get(p.code);
                ProgramPerksData.My.setQty(a, p.code, q == null ? 1 : q + 1);
                label.run();
                drawTabs();
            });
            detail.addView(add);
            c.addView(detail);
            c.setOnClickListener(v -> {
                boolean open = detail.getVisibility() == View.GONE;
                detail.setVisibility(open ? View.VISIBLE : View.GONE);
                if (open) fillMyBranches(p.code, mine);
            });
            return c;
        }

        /** The product's price in each of my branches. */
        void fillMyBranches(final String code, final LinearLayout box) {
            box.removeAllViews();
            for (final String key : ProgramPerksData.My.branches(a)) {
                ProgramPerksData.branch(a, key, (map, err) -> {
                    if (map == null) return;
                    Double price = map.get(code);
                    box.addView(row("📍 " + branchName(key), price == null ? "לא נמכר" : String.format(Locale.ROOT, "₪%.2f", price), false));
                });
            }
        }

        // ---------------------------------------------------------------- promotions

        void renderPromos() {
            if (promos == null) { hint("טוען מבצעים…"); return; }
            String q = search.getText().toString().trim().toLowerCase(Locale.ROOT);
            int n = 0;
            for (ProgramPerksData.Promo m : promos) {
                if (!q.isEmpty() && !m.description.toLowerCase(Locale.ROOT).contains(q)) continue;
                LinearLayout c = card();
                c.addView(label(m.description, 15, t.text, true));
                c.addView(label(promoLine(m), 13, t.accent, false));
                if (prices != null && !m.codes.isEmpty()) {
                    ProgramPerksData.Product p = prices.byCode.get(m.codes.get(0));
                    if (p != null) c.addView(label(p.name + (m.codes.size() > 1 ? " ועוד " + (m.codes.size() - 1) : ""), 12, t.muted, false));
                }
                list.addView(c);
                if (++n >= 80) break;
            }
            status.setText(String.format(Locale.ROOT, "%,d מבצעים בתוקף", promos.size()));
            if (n == 0) hint("לא נמצאו מבצעים");
        }

        String promoLine(ProgramPerksData.Promo m) {
            StringBuilder b = new StringBuilder(prices != null && m.chain < prices.chainNames.size() ? prices.chainNames.get(m.chain) : "");
            if (!Double.isNaN(m.price) && m.price > 0) {
                b.append(" · ");
                if (!Double.isNaN(m.minQty) && m.minQty > 1) b.append((int) m.minQty).append(" ב־");
                b.append(String.format(Locale.ROOT, "₪%.2f", m.price));
            } else if (!Double.isNaN(m.rate) && m.rate > 0) {
                b.append(m.rate >= 100 ? " · מתנה" : String.format(Locale.ROOT, " · %.0f%% הנחה", m.rate));
            }
            if (m.club == 1) b.append(" · לחברי מועדון");
            if (m.club == 2) b.append(" · למחזיקי כרטיס");
            if (m.end != null && m.end.length() >= 10) b.append(" · עד ").append(m.end.substring(8, 10)).append('.').append(m.end.substring(5, 7));
            return b.toString();
        }

        // ---------------------------------------------------------------- basket

        void renderBasket() {
            final Map<String, Integer> basket = ProgramPerksData.My.basket(a);
            if (basket.isEmpty()) { hint("הסל ריק. הוסף מוצרים מלשונית \"מוצרים\"."); return; }
            final List<String> mine = ProgramPerksData.My.branches(a);
            final LinearLayout totals = new LinearLayout(a);
            totals.setOrientation(LinearLayout.VERTICAL);
            list.addView(label("השוואת הסל", 16, t.text, true));
            list.addView(totals);
            if (mine.isEmpty()) {
                // No branches chosen: compare chains by their cheapest branch price.
                TreeMap<Double, String> byChain = new TreeMap<>();
                if (prices != null) for (int ci = 0; ci < prices.chainNames.size(); ci++) {
                    double total = 0;
                    int found = 0;
                    for (Map.Entry<String, Integer> e : basket.entrySet()) {
                        ProgramPerksData.Product p = prices.byCode.get(e.getKey());
                        if (p == null) continue;
                        for (double[] x : p.prices) if ((int) x[0] == ci) { total += x[1] * e.getValue(); found++; }
                    }
                    if (found > 0) byChain.put(total + ci * 1e-9, prices.chainNames.get(ci) + " (" + found + "/" + basket.size() + " מוצרים)");
                }
                for (Map.Entry<Double, String> e : byChain.entrySet())
                    totals.addView(row(e.getValue(), String.format(Locale.ROOT, "₪%.2f", e.getKey()), e == byChain.firstEntry()));
                totals.addView(label("לפי המחיר הזול ברשת. לבחירת סניפים: \"הסניפים שלי\".", 12, t.muted, false));
            } else {
                final TreeMap<String, View> rows = new TreeMap<>();
                for (final String key : mine) {
                    ProgramPerksData.branch(a, key, (map, err) -> {
                        if (map == null) return;
                        double[] r = ProgramPerksData.basketTotal(map, basket);
                        String missing = r[1] < basket.size() ? " · חסרים " + (basket.size() - (int) r[1]) : "";
                        rows.put(String.format(Locale.ROOT, "%012.2f%s", r[0] + (basket.size() - r[1]) * 1000, key),
                            row(branchName(key) + missing, String.format(Locale.ROOT, "₪%.2f", r[0]), false));
                        totals.removeAllViews();
                        for (View v : rows.values()) totals.addView(v);
                    });
                }
            }
            list.addView(label("המוצרים בסל", 16, t.text, true));
            for (final Map.Entry<String, Integer> e : basket.entrySet()) {
                ProgramPerksData.Product p = prices == null ? null : prices.byCode.get(e.getKey());
                LinearLayout r = card();
                LinearLayout line = new LinearLayout(a);
                line.setGravity(Gravity.CENTER_VERTICAL);
                line.addView(label(p == null ? e.getKey() : p.name, 14, t.text, false), new LinearLayout.LayoutParams(0, -2, 1));
                TextView minus = label(" − ", 18, t.button, true), plus = label(" + ", 18, t.button, true);
                minus.setOnClickListener(v -> { ProgramPerksData.My.setQty(a, e.getKey(), e.getValue() - 1); drawTabs(); render(); });
                plus.setOnClickListener(v -> { ProgramPerksData.My.setQty(a, e.getKey(), e.getValue() + 1); render(); });
                line.addView(minus);
                line.addView(label(String.valueOf(e.getValue()), 15, t.text, true));
                line.addView(plus);
                r.addView(line);
                list.addView(r);
            }
        }

        // ---------------------------------------------------------------- branches

        void renderBranches() {
            if (stores == null || prices == null) { hint("טוען סניפים…"); return; }
            final String q = search.getText().toString().trim();
            final List<String> mine = new ArrayList<>(ProgramPerksData.My.branches(a));
            TreeMap<String, Integer> cities = new TreeMap<>();
            for (ProgramPerksData.Store s : stores) if (s.hasPrices && !s.city.isEmpty()) cities.merge(s.city, 1, Integer::sum);
            String city = ProgramPerksData.My.city(a);
            list.addView(label("עיר: " + (city.isEmpty() ? "לא נבחרה" : city) + " · נבחרו " + mine.size() + " מתוך " + ProgramPerksData.My.MAX_BRANCHES, 14, t.text, true));
            if (city.isEmpty() || !q.isEmpty()) {
                list.addView(label("בחר עיר (אפשר לחפש למעלה):", 13, t.muted, false));
                for (final String c : cities.keySet()) {
                    if (!q.isEmpty() && !c.contains(q)) continue;
                    TextView v = label(c + " (" + cities.get(c) + " סניפים)", 15, t.button, false);
                    v.setPadding(dp(8), dp(10), dp(8), dp(10));
                    v.setOnClickListener(x -> { ProgramPerksData.My.setCity(a, c); search.setText(""); render(); });
                    list.addView(v);
                }
                return;
            }
            TextView change = label("החלפת עיר", 14, t.button, true);
            change.setPadding(0, dp(6), 0, dp(6));
            change.setOnClickListener(x -> { ProgramPerksData.My.setCity(a, ""); render(); });
            list.addView(change);
            for (final ProgramPerksData.Store s : stores) {
                if (!s.hasPrices || !s.city.equals(city)) continue;
                final String key = s.key(prices.chainIds);
                LinearLayout r = card();
                LinearLayout line = new LinearLayout(a);
                line.setGravity(Gravity.CENTER_VERTICAL);
                LinearLayout texts = new LinearLayout(a);
                texts.setOrientation(LinearLayout.VERTICAL);
                texts.addView(label(prices.chainNames.get(s.chain) + " · " + s.name, 15, t.text, false));
                if (!s.address.isEmpty()) texts.addView(label(s.address, 12, t.muted, false));
                line.addView(texts, new LinearLayout.LayoutParams(0, -2, 1));
                CheckBox box = new CheckBox(a);
                box.setChecked(mine.contains(key));
                box.setClickable(false);
                line.addView(box);
                r.addView(line);
                r.setOnClickListener(x -> {
                    LinkedHashSet<String> next = new LinkedHashSet<>(mine);
                    if (!next.remove(key)) {
                        if (next.size() >= ProgramPerksData.My.MAX_BRANCHES) { status.setText("אפשר לבחור עד " + ProgramPerksData.My.MAX_BRANCHES + " סניפים"); return; }
                        next.add(key);
                    }
                    ProgramPerksData.My.setBranches(a, new ArrayList<>(next));
                    drawTabs();
                    render();
                });
                list.addView(r);
            }
        }

        String branchName(String key) {
            ProgramPerksData.Store s = storeByKey.get(key);
            if (s == null || prices == null) return key;
            return prices.chainNames.get(s.chain) + " " + s.name;
        }

        // ---------------------------------------------------------------- helpers

        String chain(int i, int branches) {
            String name = prices != null && i < prices.chainNames.size() ? prices.chainNames.get(i) : "?";
            return branches > 1 ? name + " (" + branches + " סניפים)" : name;
        }

        void hint(String s) {
            TextView v = label(s, 14, t.muted, false);
            v.setPadding(dp(4), dp(16), dp(4), dp(16));
            list.addView(v);
        }

        LinearLayout card() {
            LinearLayout c = new LinearLayout(a);
            c.setOrientation(LinearLayout.VERTICAL);
            c.setPadding(dp(14), dp(12), dp(14), dp(12));
            c.setBackground(round(t.card, dp(14)));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
            lp.topMargin = dp(8);
            c.setLayoutParams(lp);
            return c;
        }

        View row(String left, String right, boolean strong) {
            LinearLayout r = new LinearLayout(a);
            r.setPadding(0, dp(4), 0, dp(4));
            r.addView(label(left, 14, t.text, false), new LinearLayout.LayoutParams(0, -2, 1));
            r.addView(label(right, 14, strong ? t.button : t.text, strong));
            return r;
        }

        TextView button(String s) {
            TextView b = label(s, 14, t.buttonText, true);
            b.setGravity(Gravity.CENTER);
            b.setPadding(dp(12), dp(8), dp(12), dp(8));
            b.setBackground(round(t.button, dp(18)));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
            lp.topMargin = dp(8);
            b.setLayoutParams(lp);
            return b;
        }

        TextView label(String s, int sp, int color, boolean bold) {
            TextView v = new TextView(a);
            v.setText(s);
            v.setTextSize(TypedValue.COMPLEX_UNIT_DIP, sp);
            v.setTextColor(color);
            if (bold) v.setTypeface(Typeface.DEFAULT_BOLD);
            return v;
        }

        GradientDrawable round(int color, int r) {
            GradientDrawable g = new GradientDrawable();
            g.setColor(color);
            g.setCornerRadius(r);
            return g;
        }

        int dp(int v) { return (int) (v * a.getResources().getDisplayMetrics().density + 0.5f); }
    }
}
