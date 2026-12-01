# Regenerates the toys-to-life figure catalogs:
#   src/Cafe/OS/libs/nsyshid/SkylanderCatalogData.inc
#   src/Cafe/OS/libs/nsyshid/InfinityCatalogData.inc
#
# Only factual metadata (figure ID, variant ID, name, element, release game, type) is
# taken from the sources; no figure data or dumps. Sources:
#   - this repo: Cemu's Skylander and Infinity tables (src/Cafe/OS/libs/nsyshid/*.cpp)
#   - Dolphin's Skylanders table (dolphin-emu/dolphin, Source/Core/Core/IOS/USB/Emulated/Skylanders/Skylander.cpp)
#   - portalsync's figure_names.json / figure_details.json (rhsts/portalsync)
#   - tools/toys-to-life/infinity-groups.csv (Infinity franchise / disc type groupings)
# Needs the GitHub CLI (gh). Run from the repo root:
#   powershell -ExecutionPolicy Bypass -File tools\toys-to-life\Generate-ToysCatalogs.ps1
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$nsyshid = Join-Path $root 'src\Cafe\OS\libs\nsyshid'

function Get-GitHubRaw([string]$repo, [string]$path) {
    $text = gh api -H 'Accept: application/vnd.github.raw' "repos/$repo/contents/$path" | Out-String
    if (-not $text -or $text.Length -lt 1000) { throw "Could not read $repo/$path" }
    return $text
}
function CStr([string]$s) { '"' + ($s -replace '\\', '\\' -replace '"', '\"') + '"' }
function Write-Utf8([string]$path, [string]$text) { [IO.File]::WriteAllText($path, ($text -replace "`r", ''), (New-Object Text.UTF8Encoding $false)) }

# ---------------------------------------------------------------- Skylanders
$gameNum = @{ 'SpyrosAdv' = 1; "Spyro's Adventure" = 1; 'Giants' = 2; 'SwapForce' = 3; 'Swap Force' = 3; 'TrapTeam' = 4; 'Trap Team' = 4; 'SuperChargers' = 5; 'Imaginators' = 6 } # keys are case-insensitive
$elemNum = @{ 'Magic' = 1; 'Water' = 2; 'Air' = 3; 'Undead' = 4; 'Tech' = 5; 'Fire' = 6; 'Earth' = 7; 'Life' = 8; 'Dark' = 9; 'Light' = 10 }

$dolphin = Get-GitHubRaw 'dolphin-emu/dolphin' 'Source/Core/Core/IOS/USB/Emulated/Skylanders/Skylander.cpp'
$names = Get-GitHubRaw 'rhsts/portalsync' 'figure_names.json'
$details = Get-GitHubRaw 'rhsts/portalsync' 'figure_details.json'
$cemu = [IO.File]::ReadAllText((Join-Path $nsyshid 'Skylander.cpp'))

$D = @{}; foreach ($m in [regex]::Matches($dolphin, '\{\{(\d+),\s*0x([0-9A-Fa-f]+)\},\s*\{"((?:[^"\\]|\\.)*)",\s*Game::(\w+),\s*Element::(\w+),\s*Type::(\w+)\}\}')) {
    $D["$([int]$m.Groups[1].Value):$([Convert]::ToInt32($m.Groups[2].Value,16))"] = @{ name = $m.Groups[3].Value; game = $m.Groups[4].Value; element = $m.Groups[5].Value; type = $m.Groups[6].Value } }
$N = @{}; foreach ($m in [regex]::Matches($names, '"(\d+):(\d+)":\s*"((?:[^"\\]|\\.)*)"')) { $N["$([int]$m.Groups[1].Value):$([int]$m.Groups[2].Value)"] = $m.Groups[3].Value }
$P = @{}; foreach ($m in [regex]::Matches($details, '"(\d+):(\d+)":\s*\["([^"]*)",\s*"([^"]*)"\]')) { $P["$([int]$m.Groups[1].Value):$([int]$m.Groups[2].Value)"] = @{ game = $m.Groups[3].Value; element = $m.Groups[4].Value } }
$C = @{}; foreach ($m in [regex]::Matches($cemu, '\{\{(\d+), 0x([0-9A-Fa-f]{4})\}, "([^"]+)"\}')) { $C["$([int]$m.Groups[1].Value):$([Convert]::ToInt32($m.Groups[2].Value,16))"] = $m.Groups[3].Value }
if ($D.Count -lt 400 -or $N.Count -lt 400 -or $C.Count -lt 400) { throw "A source parsed too few entries (Dolphin $($D.Count), portalsync $($N.Count), Cemu $($C.Count))." }

$keys = @($D.Keys) + @($N.Keys) + @($P.Keys) + @($C.Keys) | Sort-Object -Unique
# Cemu and portalsync list many later-game figures with variant 0; the real base figure
# carries its release-year bits (e.g. Pop Fizz is 108/0x1000, King Pen 601/0x5000). Checked
# against 1,128 real dumps: no figure with ID >= 100 uses variant 0x0000. Drop the 0x0000
# entry when such a real base exists (unless Dolphin's figure-accurate table lists it), so
# one physical figure never shows up twice.
$byId = $keys | Group-Object { [int]($_ -split ':')[0] }
$realBase = @{}; foreach ($g in $byId) { foreach ($k in $g.Group) { $v = [int]($k -split ':')[1]; if ($v -ne 0 -and ($v -band 0x0FFF) -eq 0) { $realBase[[int]$g.Name] = $true } } }
$keys = $keys | Where-Object { $id, $v = $_ -split ':'; -not ($v -eq '0' -and $realBase[[int]$id] -and -not $D.ContainsKey($_)) }

# Element per figure ID from any variant (elements belong to the character, not the deco).
$idElement = @{}
foreach ($k in $keys) { $id = [int]($k -split ':')[0]
    $e = if ($D.ContainsKey($k) -and $elemNum.ContainsKey($D[$k].element)) { $D[$k].element } elseif ($P.ContainsKey($k) -and $elemNum.ContainsKey($P[$k].element)) { $P[$k].element } else { $null }
    if ($e -and -not $idElement.ContainsKey($id)) { $idElement[$id] = $e } }
$idElement[3426] = 'Light' # Astroblast: Dolphin says Light, portalsync Tech; Light per Dolphin.

$lines = New-Object System.Collections.Generic.List[string]
foreach ($k in ($keys | Sort-Object { [int]($_ -split ':')[0] }, { [int]($_ -split ':')[1] })) {
    $id, $v = $k -split ':' | ForEach-Object { [int]$_ }
    $name = if ($D.ContainsKey($k) -and $D[$k].name) { $D[$k].name } elseif ($N.ContainsKey($k)) { $N[$k] } else { $C[$k] }
    if ($id -ge 210 -and $id -le 220 -and $C.ContainsKey($k) -and $D.ContainsKey($k) -and $C[$k] -ne $D[$k].name) { $name = "$($C[$k]) ($($D[$k].name))" }
    $game = if ($D.ContainsKey($k)) { $gameNum[$D[$k].game] } elseif ($P.ContainsKey($k)) { $gameNum[$P[$k].game] } else { 0 }
    if (-not $game) { $game = 0 }
    $elem = if ($idElement.ContainsKey($id)) { $elemNum[$idElement[$id]] } else { 0 }
    $kind = 0; $flags = 0
    if ($D.ContainsKey($k)) {
        switch ($D[$k].type) {
            'Skylander' { $kind = 1 } 'Giant' { $kind = 1; $flags = 1 } 'TrapMaster' { $kind = 1; $flags = 2 }
            'Swapper' { $kind = if ($id -ge 1000 -and $id -lt 2000) { 2 } elseif ($id -ge 2000 -and $id -lt 3000) { 3 } else { 1 } }
            'Mini' { $kind = 4 } 'Trap' { $kind = 5 } 'Trophy' { $kind = 9 }
            'Vehicle' { $kind = if ($id -ge 3220) { 8 } else { 0 } }
            default { $kind = 0 } } }
    $lines.Add(('	{{{0}, 0x{1:X4}, {2}, {3}, {4}, {5}, {6}}},' -f $id, $v, $game, $elem, $kind, $flags, (CStr $name)))
}
$header = @"
// GENERATED by tools/toys-to-life/Generate-ToysCatalogs.ps1 - do not edit by hand.
// Skylanders figure catalog: one entry per physical figure, keyed by (figure ID, variant ID).
// Fields: id, variant, release game (0 = derive at runtime), element (0 = unknown/none),
// kind (0 = derive at runtime), flags (1 = Giant, 2 = Trap Master), name.
// Factual metadata only, merged from Cemu's table (this repo), Dolphin's table and
// portalsync's figure_names/figure_details. $($lines.Count) entries.
"@
Write-Utf8 (Join-Path $nsyshid 'SkylanderCatalogData.inc') ($header + "`n" + ($lines -join "`n") + "`n")
"Skylanders: $($lines.Count) entries"

# ---------------------------------------------------------------- Disney Infinity
$inf = [IO.File]::ReadAllText((Join-Path $nsyshid 'Infinity.cpp'))
$groups = @{}; foreach ($g in Import-Csv (Join-Path $PSScriptRoot 'infinity-groups.csv')) { $groups[[uint32]$g.number] = $g }
$ilines = New-Object System.Collections.Generic.List[string]
foreach ($m in [regex]::Matches($inf, '\{0x([0-9A-Fa-f]+), \{(\d+), "([^"]+)"\}\}')) {
    $num = [Convert]::ToUInt32($m.Groups[1].Value, 16)
    $g = $groups[$num]
    $ilines.Add(('	{{{0}, {1}, {2}, {3}, {4}}},' -f $num, $m.Groups[2].Value, (CStr $m.Groups[3].Value), (CStr $(if ($g) { $g.group } else { '' })), (CStr $(if ($g) { $g.brand } else { '' }))))
}
$iheader = @"
// GENERATED by tools/toys-to-life/Generate-ToysCatalogs.ps1 - do not edit by hand.
// Disney Infinity catalog: figure number, game version (1-3), name, group (franchise for
// characters, disc type for power discs), brand (Disney / Pixar / Marvel / Star Wars).
// Numbers, versions and names: Cemu's Infinity table (this repo). Groups:
// tools/toys-to-life/infinity-groups.csv. $($ilines.Count) entries.
"@
Write-Utf8 (Join-Path $nsyshid 'InfinityCatalogData.inc') ($iheader + "`n" + ($ilines -join "`n") + "`n")
"Disney Infinity: $($ilines.Count) entries"
