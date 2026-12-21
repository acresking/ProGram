// Drop-in for work/recovery: change the package line to the one ProgramPerksFeed.java uses.
package program;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * "בחירת מועדונים" like Fid: search, the clubs I chose at the top, every group
 * of the catalog with check boxes, and for an issuer (Cal, Max, Isracard, ...)
 * a "כרטיסי מועדונים" sheet with its co-brand cards. "אישור (N)" saves.
 *
 * Usage from ProgramPerksFeed.Screen.editWallet():
 *   ProgramClubPicker.show(activity, catalog, wallet(), theme, next -> { ...save as before... });
 */
public final class ProgramClubPicker {
    private ProgramClubPicker() {}

    public interface Done { void done(Set<String> wallet); }

    /** Colours. fid() matches Fid; ProgramPerksFeed can pass its own text/muted/card colours instead. */
    public static final class Theme {
        public int bg, card, text, muted, header, headerText, accent, button, buttonText, selected;
        public static Theme fid() {
            Theme t = new Theme();
            t.bg = 0xFFF4F6F7; t.card = Color.WHITE; t.text = 0xFF1B2B30; t.muted = 0xFF7A8A90;
            t.header = 0xFF0E3A43; t.headerText = Color.WHITE; t.accent = 0xFFE39B2D;
            t.button = 0xFF1F5662; t.buttonText = Color.WHITE; t.selected = 0xFFE3EEF0;
            return t;
        }
    }

    public static void show(Activity a, ProgramPerksData.Catalog catalog, Set<String> wallet, Theme t, Done done) {
        new Picker(a, catalog, wallet, t == null ? Theme.fid() : t, done).dialog.show();
    }

    private static final class Picker {
        final Activity a;
        final ProgramPerksData.Catalog catalog;
        final Theme t;
        final Done done;
        final Set<String> chosen;
        final Dialog dialog;
        final LinearLayout list, mine;
        final TextView subtitle, confirm;
        final EditText search;

        Picker(Activity a, ProgramPerksData.Catalog catalog, Set<String> wallet, Theme t, Done done) {
            this.a = a; this.catalog = catalog; this.t = t; this.done = done;
            this.chosen = new LinkedHashSet<>(ProgramPerksData.migrateWallet(wallet, catalog));
            dialog = new Dialog(a, android.R.style.Theme_Material_Light_NoActionBar);
            LinearLayout root = new LinearLayout(a);
            root.setOrientation(LinearLayout.VERTICAL);
            root.setBackgroundColor(t.bg);
            root.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);

            // Header: back, title, "נבחרו N מועדונים", search.
            LinearLayout head = new LinearLayout(a);
            head.setOrientation(LinearLayout.VERTICAL);
            head.setPadding(dp(16), dp(12), dp(16), dp(14));
            head.setBackground(round(t.header, 0, 0, dp(22)));
            LinearLayout bar = new LinearLayout(a);
            bar.setGravity(Gravity.CENTER_VERTICAL);
            TextView back = label("→", 22, t.headerText, true);
            back.setPadding(0, 0, dp(12), 0);
            back.setOnClickListener(v -> dialog.dismiss());
            bar.addView(back);
            LinearLayout titles = new LinearLayout(a);
            titles.setOrientation(LinearLayout.VERTICAL);
            titles.addView(label("בחירת מועדונים", 20, t.headerText, true));
            subtitle = label("", 13, t.accent, false);
            titles.addView(subtitle);
            bar.addView(titles);
            head.addView(bar);
            search = new EditText(a);
            search.setHint("חפש מועדון או כרטיס");
            search.setSingleLine(true);
            search.setInputType(InputType.TYPE_CLASS_TEXT);
            search.setTextSize(TypedValue.COMPLEX_UNIT_DIP, 15);
            search.setTextColor(t.text);
            search.setHintTextColor(t.muted);
            search.setPadding(dp(16), dp(10), dp(16), dp(10));
            search.setBackground(round(Color.WHITE, dp(24), dp(24), dp(24)));
            LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(-1, dp(46));
            sp.topMargin = dp(12);
            head.addView(search, sp);
            root.addView(head);

            ScrollView scroll = new ScrollView(a);
            LinearLayout body = new LinearLayout(a);
            body.setOrientation(LinearLayout.VERTICAL);
            body.setPadding(dp(14), dp(8), dp(14), dp(16));
            body.addView(label("המועדונים שלי", 13, t.muted, false));
            HorizontalScrollView hs = new HorizontalScrollView(a);
            hs.setHorizontalScrollBarEnabled(false);
            mine = new LinearLayout(a);
            mine.setPadding(0, dp(6), 0, dp(10));
            hs.addView(mine);
            body.addView(hs);
            body.addView(label("רשימת המועדונים", 13, t.muted, false));
            list = new LinearLayout(a);
            list.setOrientation(LinearLayout.VERTICAL);
            body.addView(list);
            scroll.addView(body);
            root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));

            // Bottom: "אישור (N)".
            LinearLayout foot = new LinearLayout(a);
            foot.setPadding(dp(14), dp(8), dp(14), dp(12));
            foot.setBackgroundColor(t.bg);
            confirm = label("", 16, t.buttonText, true);
            confirm.setGravity(Gravity.CENTER);
            confirm.setBackground(round(t.button, dp(24), dp(24), dp(24)));
            confirm.setOnClickListener(v -> { done.done(new LinkedHashSet<>(chosen)); dialog.dismiss(); });
            foot.addView(confirm, new LinearLayout.LayoutParams(-1, dp(50)));
            root.addView(foot);

            search.addTextChangedListener(new TextWatcher() {
                public void beforeTextChanged(CharSequence s, int st, int c, int af) {}
                public void onTextChanged(CharSequence s, int st, int b, int c) { renderList(); }
                public void afterTextChanged(Editable e) {}
            });
            dialog.setContentView(root);
            Window w = dialog.getWindow();
            if (w != null) {
                w.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
                w.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
            }
            renderAll();
        }

        void renderAll() { renderMine(); renderList(); renderCount(); }

        void renderCount() {
            subtitle.setText("נבחרו " + chosen.size() + " מועדונים");
            confirm.setText("אישור (" + chosen.size() + ")");
        }

        void renderMine() {
            mine.removeAllViews();
            for (final String id : chosen) {
                ProgramPerksData.Club c = catalog.byId.get(id);
                final String name = c != null ? c.name : id;
                LinearLayout chip = new LinearLayout(a);
                chip.setOrientation(LinearLayout.VERTICAL);
                chip.setGravity(Gravity.CENTER_HORIZONTAL);
                chip.setPadding(dp(4), 0, dp(4), 0);
                chip.addView(avatar(name, dp(46)));
                TextView l = label(shortName(name), 11, t.text, false);
                l.setMaxWidth(dp(64));
                l.setSingleLine(true);
                l.setGravity(Gravity.CENTER);
                chip.addView(l);
                chip.setOnClickListener(v -> { chosen.remove(id); renderAll(); });
                mine.addView(chip);
            }
            if (chosen.isEmpty()) mine.addView(label("עוד לא בחרת. סמן למטה את הכרטיסים והמועדונים שלך.", 13, t.muted, false));
        }

        void renderList() {
            list.removeAllViews();
            String q = search.getText().toString().trim().toLowerCase(Locale.ROOT);
            for (ProgramPerksData.Group g : catalog.groups) {
                List<ProgramPerksData.Club> rows = new ArrayList<>();
                for (ProgramPerksData.Club c : catalog.inGroup(g.id)) if (q.isEmpty() || matches(c, q)) rows.add(c);
                if (rows.isEmpty()) continue;
                TextView h = label(g.name, 17, t.accent, true);
                h.setGravity(Gravity.CENTER);
                h.setPadding(0, dp(12), 0, dp(12));
                h.setBackground(round(t.card, dp(12), dp(12), dp(12)));
                LinearLayout.LayoutParams hp = new LinearLayout.LayoutParams(-1, -2);
                hp.topMargin = dp(10);
                hp.bottomMargin = dp(4);
                list.addView(h, hp);
                for (ProgramPerksData.Club c : rows) list.addView(row(c));
            }
            // Free text, for a club that is not in the catalog yet. Stored as its own id, as before.
            if (!q.isEmpty() && !catalog.byId.containsKey(q)) {
                final String typed = search.getText().toString().trim();
                TextView add = label("+ הוספת \"" + typed + "\" לרשימה שלי", 15, t.button, true);
                add.setPadding(dp(14), dp(16), dp(14), dp(16));
                add.setOnClickListener(v -> { chosen.add(typed); search.setText(""); renderAll(); });
                list.addView(add);
            }
        }

        View row(final ProgramPerksData.Club c) {
            final boolean on = chosen.contains(c.id);
            LinearLayout r = new LinearLayout(a);
            r.setGravity(Gravity.CENTER_VERTICAL);
            r.setPadding(dp(12), dp(8), dp(12), dp(8));
            r.setBackground(round(on ? t.selected : t.card, dp(12), dp(12), dp(12)));
            r.addView(avatar(c.name, dp(40)));
            LinearLayout texts = new LinearLayout(a);
            texts.setOrientation(LinearLayout.VERTICAL);
            texts.setPadding(dp(12), 0, dp(12), 0);
            texts.addView(label(c.name, 15, t.text, false));
            if (!c.children.isEmpty()) {
                int n = 0;
                for (ProgramPerksData.Club k : c.children) if (chosen.contains(k.id)) n++;
                texts.addView(label(c.children.size() + " כרטיסי מועדונים" + (n > 0 ? " · נבחרו " + n : ""), 12, t.muted, false));
            }
            r.addView(texts, new LinearLayout.LayoutParams(0, -2, 1));
            CheckBox box = new CheckBox(a);
            box.setChecked(on);
            box.setClickable(false);
            r.addView(box);
            r.setOnClickListener(v -> {
                if (!c.children.isEmpty() && !on) { coBrands(c); return; }
                if (on) chosen.remove(c.id); else chosen.add(c.id);
                renderAll();
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
            lp.topMargin = dp(6);
            r.setLayoutParams(lp);
            return r;
        }

        /** Fid's "כרטיסי מועדונים" sheet: the issuer on top, its co-brand cards as a two-column grid. */
        void coBrands(final ProgramPerksData.Club issuer) {
            final Dialog d = new Dialog(a);
            d.requestWindowFeature(Window.FEATURE_NO_TITLE);
            final LinkedHashSet<String> local = new LinkedHashSet<>(chosen);
            local.add(issuer.id);
            LinearLayout root = new LinearLayout(a);
            root.setOrientation(LinearLayout.VERTICAL);
            root.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
            root.setPadding(dp(16), dp(16), dp(16), dp(12));
            root.setBackground(round(t.bg, dp(20), dp(20), dp(20)));
            final LinearLayout grid = new LinearLayout(a);
            grid.setOrientation(LinearLayout.VERTICAL);
            Runnable[] draw = new Runnable[1];
            draw[0] = () -> {
                grid.removeAllViews();
                grid.addView(tile(issuer, local, draw[0]), new LinearLayout.LayoutParams(-1, -2));
                TextView h = label("כרטיסי מועדונים", 17, t.text, true);
                h.setGravity(Gravity.CENTER);
                h.setPadding(0, dp(14), 0, dp(8));
                grid.addView(h);
                LinearLayout line = null;
                for (int i = 0; i < issuer.children.size(); i++) {
                    if (i % 2 == 0) { line = new LinearLayout(a); grid.addView(line); }
                    LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, -2, 1);
                    lp.setMargins(dp(4), dp(4), dp(4), dp(4));
                    line.addView(tile(issuer.children.get(i), local, draw[0]), lp);
                }
                if (issuer.children.size() % 2 == 1) line.addView(new View(a), new LinearLayout.LayoutParams(0, 1, 1));
            };
            draw[0].run();
            ScrollView sc = new ScrollView(a);
            sc.addView(grid);
            root.addView(sc, new LinearLayout.LayoutParams(-1, 0, 1));
            LinearLayout buttons = new LinearLayout(a);
            buttons.setPadding(0, dp(10), 0, 0);
            TextView ok = label("אישור", 16, t.buttonText, true);
            ok.setGravity(Gravity.CENTER);
            ok.setBackground(round(t.button, dp(22), dp(22), dp(22)));
            ok.setOnClickListener(v -> {
                chosen.remove(issuer.id);
                for (ProgramPerksData.Club k : issuer.children) chosen.remove(k.id);
                chosen.addAll(local);
                d.dismiss();
                renderAll();
            });
            TextView cancel = label("ביטול", 16, t.button, true);
            cancel.setGravity(Gravity.CENTER);
            GradientDrawable border = round(Color.TRANSPARENT, dp(22), dp(22), dp(22));
            border.setStroke(dp(1), t.button);
            cancel.setBackground(border);
            cancel.setOnClickListener(v -> d.dismiss());
            LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(0, dp(46), 1);
            bp.setMargins(dp(4), 0, dp(4), 0);
            buttons.addView(ok, bp);
            buttons.addView(cancel, new LinearLayout.LayoutParams(bp));
            root.addView(buttons);
            d.setContentView(root);
            Window w = d.getWindow();
            if (w != null) {
                w.setBackgroundDrawableResource(android.R.color.transparent);
                w.setLayout((int) (a.getResources().getDisplayMetrics().widthPixels * 0.92),
                    (int) (a.getResources().getDisplayMetrics().heightPixels * 0.8));
            }
            d.show();
        }

        View tile(final ProgramPerksData.Club c, final Set<String> local, final Runnable redraw) {
            final boolean on = local.contains(c.id);
            FrameLayout f = new FrameLayout(a);
            LinearLayout v = new LinearLayout(a);
            v.setOrientation(LinearLayout.VERTICAL);
            v.setGravity(Gravity.CENTER_HORIZONTAL);
            v.setPadding(dp(8), dp(12), dp(8), dp(10));
            v.addView(avatar(c.name, dp(42)));
            TextView l = label(c.name, 13, t.text, false);
            l.setGravity(Gravity.CENTER);
            l.setMaxLines(2);
            v.addView(l);
            GradientDrawable bg = round(on ? t.selected : t.card, dp(12), dp(12), dp(12));
            if (on) bg.setStroke(dp(1), t.button);
            f.setBackground(bg);
            f.addView(v, new FrameLayout.LayoutParams(-1, -2));
            CheckBox box = new CheckBox(a);
            box.setChecked(on);
            box.setClickable(false);
            f.addView(box, new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.START));
            f.setOnClickListener(x -> { if (on) local.remove(c.id); else local.add(c.id); redraw.run(); });
            return f;
        }

        boolean matches(ProgramPerksData.Club c, String q) {
            if (c.name.toLowerCase(Locale.ROOT).contains(q)) return true;
            for (String w : c.words) if (w.contains(q)) return true;
            return false;
        }

        /** No logos are shipped: a coloured circle with the club's first letters, stable per name. */
        View avatar(String name, int size) {
            String s = shortName(name).replaceAll("[^\\p{L}\\p{N}]", "");
            TextView v = label(s.length() > 2 ? s.substring(0, 2) : s, 13, Color.WHITE, true);
            v.setGravity(Gravity.CENTER);
            int[] palette = {0xFF1F5662, 0xFF2E7D6B, 0xFF7A4FB0, 0xFFC0533A, 0xFF2D6CB5, 0xFFB5852D, 0xFF3A3F8F, 0xFFB03A6B};
            GradientDrawable g = new GradientDrawable();
            g.setShape(GradientDrawable.OVAL);
            g.setColor(palette[Math.abs(name.hashCode()) % palette.length]);
            v.setBackground(g);
            v.setLayoutParams(new LinearLayout.LayoutParams(size, size));
            return v;
        }

        static String shortName(String name) {
            String[] parts = name.split("\\s*[/\\\\]\\s*");
            for (String p : parts) if (p.matches(".*[\\u0590-\\u05FF].*")) return p.trim();
            return parts[0].trim();
        }

        TextView label(String s, int sp, int color, boolean bold) {
            TextView v = new TextView(a);
            v.setText(s);
            v.setTextSize(TypedValue.COMPLEX_UNIT_DIP, sp);
            v.setTextColor(color);
            if (bold) v.setTypeface(Typeface.DEFAULT_BOLD);
            return v;
        }

        GradientDrawable round(int color, int tl, int tr, int bottom) {
            GradientDrawable g = new GradientDrawable();
            g.setColor(color);
            g.setCornerRadii(new float[]{tl, tl, tr, tr, bottom, bottom, bottom, bottom});
            return g;
        }

        int dp(int v) { return (int) (v * a.getResources().getDisplayMetrics().density + 0.5f); }
    }
}
