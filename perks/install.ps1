# Installs the perks screens into the Android app (work\recovery) and connects them to the perks tab.
#   powershell -ExecutionPolicy Bypass -File perks\install.ps1           copy and connect
#   powershell -ExecutionPolicy Bypass -File perks\install.ps1 -Build    and build + install with build-bridge-293.ps1
# Safe to run again: files are overwritten, ProgramPerksFeed.java is patched once (a .bak copy is kept).
param(
    [string]$Work = (Join-Path (Split-Path $PSScriptRoot -Parent) 'work'),
    [switch]$Build
)
$ErrorActionPreference = 'Stop'
$utf8 = New-Object System.Text.UTF8Encoding($false)   # javac rejects a BOM
$recovery = Join-Path $Work 'recovery'
$feed = Join-Path $recovery 'ProgramPerksFeed.java'
if (-not (Test-Path $feed)) { throw "Not found: $feed. Pass -Work <path of the work folder>." }

$feedText = [IO.File]::ReadAllText($feed, $utf8)
$m = [regex]::Match($feedText, '(?m)^\s*package\s+([\w.]+)\s*;')
$package = if ($m.Success) { 'package ' + $m.Groups[1].Value + ';' } else { '' }
Write-Host ("Package: " + $(if ($package) { $package } else { '(none)' }))

# 1. Copy the four files with ProgramPerksFeed's package.
$files = 'ProgramPerksData.java', 'ProgramClubPicker.java', 'ProgramPriceSearch.java', 'ProgramPerksHome.java'
foreach ($f in $files) {
    $text = [IO.File]::ReadAllText((Join-Path $PSScriptRoot "android\$f"), $utf8)
    $text = $text -replace '(?m)^package program;', $package
    [IO.File]::WriteAllText((Join-Path $recovery $f), $text, $utf8)
    Write-Host "Copied $f"
}

# 2. The perks tab opens ProgramPerksHome; the old feed becomes its "coupons for everyone" mode.
$old = 'return new Screen(context, account, host, back).root;'
if ($feedText.Contains('ProgramPerksHome.build')) {
    Write-Host 'ProgramPerksFeed.java is already connected.'
} elseif (([regex]::Matches($feedText, [regex]::Escape($old))).Count -ne 1) {
    Write-Warning "ProgramPerksFeed.java changed since the patch was written: '$old' is not there exactly once. See perks\INTEGRATION.md step 3 and connect it by hand."
} else {
    $new = @'
if (!(context instanceof android.app.Activity)) return new Screen(context, account, host, back).root;
        final android.content.SharedPreferences perksPrefs =
            context.getSharedPreferences("program_perks_channels", android.content.Context.MODE_PRIVATE);
        return ProgramPerksHome.build((android.app.Activity) context, ProgramClubPicker.Theme.fid(),
            new ProgramPerksHome.Wallet() {
                public java.util.Set<String> get() {
                    return new java.util.HashSet<String>(perksPrefs.getStringSet("wallet", new java.util.HashSet<String>()));
                }
                public void set(java.util.Set<String> ids) { perksPrefs.edit().putStringSet("wallet", ids).apply(); }
            },
            new ProgramPerksHome.Feed() {
                public android.view.View build() { return new Screen(context, account, host, back).root; }
            });
'@
    Copy-Item $feed "$feed.bak" -Force
    [IO.File]::WriteAllText($feed, $feedText.Replace($old, $new.TrimEnd()), $utf8)
    Write-Host 'Connected ProgramPerksFeed.build to ProgramPerksHome (backup: ProgramPerksFeed.java.bak)'
}

# 3. A build script that names its files needs the new ones too.
$bridge = Join-Path $recovery 'build-bridge-293.ps1'
if ((Test-Path $bridge) -and (Get-Content $bridge -Raw).Contains('ProgramPerksFeed.java')) {
    $missing = $files | Where-Object { -not (Get-Content $bridge -Raw).Contains($_) }
    if ($missing) { Write-Warning ("build-bridge-293.ps1 lists files by name. Add: " + ($missing -join ', ')) }
}

if ($Build) {
    Push-Location $Work
    try { & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $recovery 'build-bridge-293.ps1') }
    finally { Pop-Location }
}
Write-Host 'Done. Open the perks tab: Home, Clubs, Vouchers, Near me, Profile; "prices" for the supermarket.'
