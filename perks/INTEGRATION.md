# Integration into ProGram (Android), `work/recovery`

For the Claude session on the user's computer (`C:\Users\Meir\Desktop\ProGram\work`).
Nothing here was compiled against ProGram itself: `android/*.java` compile against
Android SDK 34 and their parsing is tested (`python -m catalog.build`, then `tests/run_java.sh`), but `ProgramPerksFeed`
was only seen through an earlier session's excerpts. Read the current file first.

## 1. Copy the files: `perks\install.ps1`

From `C:\Users\Meir\Desktop\ProGram`: `powershell -ExecutionPolicy Bypass -File perks\install.ps1` (add `-Build`
to run `recovery\build-bridge-293.ps1` after it). It:

- copies `ProgramPerksData`, `ProgramClubPicker`, `ProgramPriceSearch` and `ProgramPerksHome` to `work\recovery`
  with the package line of `ProgramPerksFeed.java` (UTF-8 without BOM);
- does step 3 below: replaces `return new Screen(context, account, host, back).root;` in `ProgramPerksFeed.build`
  (keeping `ProgramPerksFeed.java.bak`). If that line has changed, it says so and changes nothing;
- warns if `build-bridge-293.ps1` lists source files by name and the new ones are missing.

The patched code was compiled against Android SDK 34 with a stub `ProgramPerksFeed` that has the same `build`.
They only use the Android SDK and org.json, with no TjGram classes and no `ProgramNames` mapping.

## 2. Catalog in place of the built-in `BRANDS`

`BRANDS` (in `ProgramPerksFeed`, ~95 entries since 1.0.319) becomes the fallback. When the
catalog is loaded, rebuild it from the catalog. Keep the `Brand` class so `Offer` stays the same,
but let a catalog brand match the way the pipeline does (whole words, Hebrew prefix letters
allowed, so "max" no longer matches "maximum" and "מקס" still matches "במקס"):

```java
static volatile List<Brand> BRANDS = BUILTIN_BRANDS;   // rename the current list to BUILTIN_BRANDS
static ProgramPerksData.Catalog CATALOG;

// Brand gets one optional field and one line in in():
//     ProgramPerksData.Club club;   // null for the built-in list
//     boolean in(String lower) { if (club != null) return club.in(lower); ...existing loop... }

// in Screen's constructor, before load():
ProgramPerksData.catalog(context, (cat, err) -> {
    if (cat == null) return;
    CATALOG = cat;
    ArrayList<Brand> list = new ArrayList<>();
    for (ProgramPerksData.Club c : cat.clubs) {
        String group = c.group;
        for (ProgramPerksData.Group g : cat.groups) if (g.id.equals(c.group)) group = g.name;
        Brand b = new Brand(c.id, c.name, group, c.words);
        b.club = c;
        list.add(b);
    }
    BRANDS = list;
    prefs().edit().putStringSet("wallet", ProgramPerksData.migrateWallet(wallet(), cat)).apply();
    render();
});
```

"Mine" filter in `render()`: compare against `CATALOG == null ? mine : CATALOG.expand(mine)`.
That way a "בהצדעה" holder also sees Max's own benefits, like Fid.

## 3. The screen: `ProgramPerksHome` in place of the feed

`ProgramPerksHome.build(...)` is the whole Fid-like screen. Return it from the perks tab where
`ProgramPerksFeed.build(...)` is returned today, and pass the old feed in, so it shows under
"קופונים לכולם" (Telegram channels, Google News and coupon sites), as the user asked:

```java
public static View build(Context context, int account, Object host, Runnable back) {
    if (!(context instanceof Activity)) return new Screen(context, account, host, back).root;
    final SharedPreferences p = context.getSharedPreferences("program_perks_channels", Context.MODE_PRIVATE);
    ProgramClubPicker.Theme th = ProgramClubPicker.Theme.fid();   // or the app theme's colours, for dark mode
    return ProgramPerksHome.build((Activity) context, th,
        new ProgramPerksHome.Wallet() {
            public Set<String> get() { return new HashSet<>(p.getStringSet("wallet", new HashSet<>())); }
            public void set(Set<String> ids) {
                p.edit().putStringSet("wallet", ids).apply();
                try { ProgramBackup.autoBackupSilent(context); } catch (Throwable ignored) {}
            }
        },
        () -> new Screen(context, account, host, back).root);   // the existing feed = "קופונים לכולם"
}
```

What the screen has (bottom bar: דף הבית · מועדונים · שוברים · סביבי · פרופיל):

| Fid | here |
|---|---|
| חיפוש הטבה | search box: title, description, brand, code |
| קטגוריות בילויים / נופש ופנאי / קניות ... | category tiles in the same sections, from `catalog.json` |
| הטבות נבחרות, הטבות מומלצות | official benefits of my clubs with a discount; newest official benefits |
| דף מותג ("נייק · 120 הטבות בכרטיסים") | tap a brand: all its benefits, mine first |
| בחירת מועדונים | `ProgramClubPicker`, tab "מועדונים" |
| זיכויים ושוברים | tab "שוברים": add (store autocomplete, amount, code, expiry, note), mark used, edit, delete; expiring ones in red |
| מפת הטבות / סביבי | tab "סביבי": benefits with a branch location, nearest first, "ניווט" opens the maps app. ProGram has no maps SDK, so it is a list, not a map |
| פרופיל: מועדונים שבחרתי, מועדפים, ארנק, קודי קופון, חסכון | tab "פרופיל": all of these; savings = vouchers marked used |
| — | "מחירים בסופר" (CHP): products, promotions, basket, my branches |

Filters in search and category results: רשמיות · קופונים · עם קוד · אונליין · בחנות · מסתיים בקרוב,
plus "בשבילי / כל ההטבות" at the top.

Location: the screen asks for `ACCESS_FINE_LOCATION` with request code 7301. Check that the
manifest of TjGram already declares it (Telegram does, for location sharing).

## 4. Inside the old feed (now "קופונים לכולם")

### Catalog brands
Optional but better: in the old feed, match brands with the catalog (step below), so Telegram
posts are tagged with the same 196 clubs.

## 5. Official and coupon benefits also in the old feed

Not needed any more: `ProgramPerksHome` shows `benefits.json` itself. Keep the old feed for
Telegram, Google News and the user's own channels.

## 6. Backup

Nothing to add: `filesDir/perks` is only a cache. The wallet is still the `wallet` StringSet in
`program_perks_channels`, which `ProgramBackup` already exports.

## 7. Check on the phone

1. Tab "מועדונים": the full-screen picker. Choose Max, then "בהצדעה" inside its sheet. "אישור (2)".
2. "בשבילי": selected and recommended benefits of Max; the category tiles (מסעדות, אופנה, טיסות...) open filtered lists.
3. Tap a brand under "מותגים": its page, my clubs first. Filters "עם קוד", "מסתיים בקרוב" narrow the list.
4. "קופונים לכולם": the old feed with Telegram, Google News and the coupon sites.
5. Tab "שוברים": add a voucher (store, ₪, code, expiry); mark it used; "פרופיל" shows the saving.
6. Tab "סביבי": allow location; benefits with a branch, nearest first; "ניווט" opens maps.
7. "מחירים בסופר": "הסניפים שלי" → city → tick 2 branches. "מוצרים": search "חלב", tap: price per chain and
   in my branches, promotions under it, "+ לסל". "הסל שלי": total per branch, cheapest first. "מבצעים": search "במבה".
