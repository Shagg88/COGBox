# CogBox: assemble the player archive (COGBox-<version>.7z + .sha256; Shagg 11-14: 7z only, no zip) from the launcher and
# the four ports' builds.
# Run on the PC: pwsh -File cogbox\tools\package_cogbox.ps1 [-Version 0.1.0] [-Out <folder>] [-WhatIf]
# The .7z and its .sha256 land in COGBox-Project\releases\<version>\; the
# unpacked working copy is built in Gears2-Native\out\pack\. A new build of the same version replaces the old files.
# Nothing of the games goes in: the script refuses to pack any .xex / .xexp / .iso / disc folder, and only copies the
# files named in the lists below (never a whole build folder, so test exes, logs, saves and shader caches stay out).
param(
  [string]$Version = '',
  [string]$Out = '',
  [switch]$WhatIf,
  [switch]$NoNormalCode,  # ignored since 0.6.3 (no "-normal" exes ship any more); still accepted so older job scripts run
  # -Variant noavx2 (28 Nov plan, unused since Shagg 29 Nov: 0.7.0 is ONE download, every game built for x86-64-v2 = no
  # AVX2 needed): packs each game's baseline build (GN_CPU_ARCH=x86-64, its build folder + '-noavx2') as
  # COGBox-<version>-noavx2.7z into releases\<version>\noavx2\ (its own SHA256SUMS.txt). The updater only takes
  # "COGBox-<version>.7z", so it never picks this file.
  [ValidateSet('', 'noavx2')][string]$Variant = ''
)
$ErrorActionPreference = 'Stop'
$docs = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSCommandPath)))   # ...\COGBox-Project (the project folder)
$cogbox = Split-Path -Parent (Split-Path -Parent $PSCommandPath)                                          # ...\Gears2-Native\cogbox

# ---- What goes in ---------------------------------------------------------------------------------------------------
# Each port: the folder it goes to in the zip, the build it comes from; the exe and every DLL beside it go in (the SDK
# runtime - rexruntime.dll, or rexruntimerd.dll + TracyClientrd.dll in the debug-info SDK builds Gears 3 uses - the
# shader compiler and the vendor upscalers; Windows looks for DLLs next to the exe). Never .pdb, logs or old exes.
$needDlls = @('dxcompiler.dll', 'dxil.dll')   # plus a rexruntime*.dll, checked below
$ports = @(
  @{ to = 'Gears2\port-tu6';  from = "$docs\Gears2-Native\build\Release-tu6";       exe = 'gow2.exe' },
  # 0.4.0 (Shagg): title updates are required, so the Gears 2 / Gears 3 disc builds (port-disc) no longer ship
  @{ to = 'Gears3\port-tu6';  from = "$docs\Gears3-Native\build\Release-tu6";       exe = 'gow3.exe' },
  @{ to = 'Judgment\port';    from = "$docs\GearsJ-Native\build\Release";           exe = 'gowj.exe' },
  # 0.3.0: Gears 1. Its build has no upscaler or shader-compiler DLLs of its own (noShared): it uses shared\ like the
  # others, so those five files are checked and taken from the other builds only.
  @{ to = 'Gears1\port';      from = "$docs\Gears1-Native\build\Release";           exe = 'gow1.exe'; noShared = $true }
)
# Licences: CogBox's own (fonts, Dear ImGui, SDL3, miniz, stb), each project's LICENSE and THIRD_PARTY_NOTICES.md, and
# the licence files found at the top of each SDK whose code or DLLs ship.
$projects = @('Gears2-Native', 'Gears3-Native', 'GearsJ-Native', 'Gears1-Native')
# 0.4.9 (deps049): the vendor SDK versions the games build with (cmake/gn_deps.cmake) - their licence folders, and below
# a check that every port ships exactly those DLLs (a stale build folder would otherwise ship the old ones).
$tpd = "$docs\Gears2-Native\third_party"
# 0.7.0: the Agility SDK folder the builds take (cmake/gn_deps.cmake: 1.620.2 when it is there, else 1.620.1) - the
# packer pins the same one, or every build would fail the check below once 1.620.2 has been fetched (review of eddbfd07)
$agility = if (Test-Path -LiteralPath "$tpd\agility-sdk-1.620.2\build\native\bin\x64\D3D12Core.dll") { 'agility-sdk-1.620.2' } else { 'agility-sdk-1.620.1' }
# Review B: the notices and README name 1.620.2 - a build PC without that folder would ship 1.620.1 under them
$agilityFellBack = $agility -ne 'agility-sdk-1.620.2'
$sdks = @('rexglue-sdk', 'dlss-sdk', 'fidelityfx-sdk', 'dxc-1.9.2609', 'antilag2-sdk', 'nvapi', 'streamline-sdk', $agility)
$pinned = [ordered]@{
  'D3D12\D3D12Core.dll' = "$tpd\$agility\build\native\bin\x64\D3D12Core.dll"   # must match the exe's D3D12SDKVersion 620 (1.620.x)
  'dxcompiler.dll'       = "$tpd\dxc-1.9.2609\bin\x64\dxcompiler.dll"
  'dxil.dll'             = "$tpd\dxc-1.9.2609\bin\x64\dxil.dll"
}
$launcherSdl = '3.4.20'   # SDL3.dll beside CogBox.exe (SDL3-devel-3.4.20-mingw, the one build.sh links)

# ---- Checks first ---------------------------------------------------------------------------------------------------
$problems = @()
if ($agilityFellBack) { $problems += "third_party\agility-sdk-1.620.2 is missing - the builds fell back to 1.620.1, but licenses\Microsoft-DirectX-redist-NOTICE.txt and the README name 1.620.2 (fetch it and rebuild)" }
$launcher = Join-Path $cogbox 'build'
foreach ($f in 'CogBox.exe', 'SDL3.dll') { if (-not (Test-Path (Join-Path $launcher $f))) { $problems += "missing launcher file: $launcher\$f" } }
if (Test-Path (Join-Path $launcher 'dxgi.dll')) { $problems += "a dxgi.dll beside the launcher would ship: $launcher\dxgi.dll (never - Shagg's rule)" }   # 28 Nov review
if (-not $Version) {
  $m = Select-String -Path (Join-Path $cogbox 'src\app.h') -Pattern '#define COGBOX_VERSION "([0-9.]+)"' | Select-Object -First 1
  if ($m) { $Version = $m.Matches[0].Groups[1].Value } else { $problems += 'no version (src\app.h COGBOX_VERSION)' }
}
# 0.7.0 (28 Nov reviews: everything still said 0.6.9): the launcher that ships must be built from this version
$lvExe = (Get-Item -LiteralPath (Join-Path $launcher 'CogBox.exe') -ErrorAction SilentlyContinue).VersionInfo.ProductVersion
if ($Version -and "$lvExe".Trim() -ne $Version) { $problems += "launcher CogBox.exe says version '$lvExe', the archive is '$Version' - rebuild the launcher from this source" }
if ($Variant -eq 'noavx2') { foreach ($p in $ports) { $p.from = "$($p.from)-noavx2" } }
foreach ($p in $ports) {
  if (-not (Test-Path (Join-Path $p.from $p.exe))) { $problems += "missing port: $($p.from)\$($p.exe)" }
  else {
    # the exe's own CPU level text (cpu_check.cpp "gn_cpu_level=" GN_CPU_LEVEL; the launcher's blocked_by_cpu reads it):
    # 0.7.0 (Shagg 29 Nov: one download for every CPU): the archive takes x86-64-v2 (SSE4.2) exes only - an AVX2 (v3) exe
    # would be refused by the launcher on a CPU without AVX2; -Variant noavx2 (unused since) takes baseline exes
    $txt = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes((Join-Path $p.from $p.exe)))
    $lv = @([regex]::Matches($txt, 'gn_cpu_level=([0-9A-Za-z-]+)') | ForEach-Object { $_.Groups[1].Value } | Select-Object -Unique)
    $wantLv = if ($Variant -eq 'noavx2') { 'x86-64' } else { 'x86-64-v2' }
    if ($lv.Count -ne 1 -or $lv[0] -ne $wantLv) { $problems += "$($p.from)\$($p.exe) is built for CPU level '$($lv -join ', ')' - this archive needs '$wantLv'" }
  }
  if (-not (Test-Path (Join-Path $p.from 'D3D12\D3D12Core.dll'))) { $problems += "no D3D12\D3D12Core.dll beside $($p.from)\$($p.exe) (Agility SDK, 0.2.0)" }
  foreach ($f in $needDlls) { if ($p.noShared -and $f -eq 'dxcompiler.dll') { continue }; if (-not (Test-Path (Join-Path $p.from $f))) { $problems += "missing next to $($p.to): $($p.from)\$f" } }
  if (-not @(Get-ChildItem -LiteralPath $p.from -Filter 'rexruntime*.dll' -File -ErrorAction SilentlyContinue).Count) { $problems += "no rexruntime*.dll in $($p.from)" }
  # 0.7.0 (28 Nov reviews A / B: the build folders still held 0.6.9's runtime 073, the test packages had 075 copied in by
  # hand): each port's rexruntime.dll must be the runtime named in runtime.sha256 beside this script (080 = 075 + SDK
  # patches 132-135 + 137). A new runtime means a new line, committed.
  $rtList = Join-Path (Split-Path -Parent $PSCommandPath) 'runtime.sha256'
  $rtWant = if (Test-Path -LiteralPath $rtList) { @(Get-Content -LiteralPath $rtList | ForEach-Object { if ($_ -match '^\s*([0-9a-fA-F]{64})\s+\*?rexruntime\.dll') { $Matches[1].ToLower() } }) } else { @() }
  if (-not $rtWant.Count) { $problems += "missing or empty $rtList (the runtime this release ships)" }
  else {
    $rtHave = Join-Path $p.from 'rexruntime.dll'
    $rtSha = if (Test-Path -LiteralPath $rtHave) { (Get-FileHash -LiteralPath $rtHave -Algorithm SHA256).Hash.ToLower() } else { '' }
    if ($rtWant -notcontains $rtSha) { $problems += "$rtHave is not the runtime runtime.sha256 names (sha256 '$rtSha') - copy the runtime this release ships (work\release-prep\rexruntime-<number>.dll) there" } }
  # Review B: the exe must be built against THIS runtime's headers (patches 138 / 139 changed XEvent and Presenter; an exe
  # built against the 080 headers beside the 081 DLL - or the other way round - passed, the packer only hashed the DLL).
  # runtime.sha256 names texts only an exe built against these headers holds: lines '# exe-needs: <text>'.
  $exeNeeds = if (Test-Path -LiteralPath $rtList) { @(Get-Content -LiteralPath $rtList | ForEach-Object { if ($_ -match '^\s*#\s*exe-needs:\s*(.+?)\s*$') { $Matches[1] } }) } else { @() }
  $exeFile = Join-Path $p.from $p.exe
  if ($exeNeeds.Count -and (Test-Path -LiteralPath $exeFile)) {
    $exeRaw = [IO.File]::ReadAllBytes($exeFile)
    $exeA = [Text.Encoding]::GetEncoding(28591).GetString($exeRaw); $exeU = [Text.Encoding]::Unicode.GetString($exeRaw); $exeRaw = $null
    foreach ($needText in $exeNeeds) { if (-not ($exeA.Contains($needText) -or $exeU.Contains($needText))) { $problems += "$exeFile lacks '$needText' - it was not built against the headers of the runtime runtime.sha256 names (rebuild the game after the prefix got that runtime's headers)" } }
    $exeA = $null; $exeU = $null }
}
# 0.6.3 (Shagg 11-15): no "-normal" exes. 0.5.0 - 0.6.2 shipped a second build of each game without the faster
# recompiler option (<stem>-normal.exe, from tools\build_normal_code.ps1, now removed), which the launcher fell back to
# after two crashes in a row; it engaged twice and crashed the same way both times. Only <exe> ships; an old
# <stem>-normal.exe in a player's folder is moved to _old-files by the launcher (stale_files.cpp: not in SHA256SUMS.txt).
if ($NoNormalCode) { Write-Host '  note: -NoNormalCode is ignored (0.6.3: no -normal exes are packed at all)' }
foreach ($p in $ports) {
  foreach ($k in $pinned.Keys) {
    $f = Join-Path $p.from $k
    if (-not (Test-Path -LiteralPath $f)) { if (-not ($p.noShared -and $k -in 'dxcompiler.dll')) { $problems += "missing next to $($p.to): $k" }; continue }
    if (-not (Test-Path -LiteralPath $pinned[$k])) { $problems += "no SDK copy to compare $k with: $($pinned[$k])"; continue }
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $f).Hash -ne (Get-FileHash -Algorithm SHA256 -LiteralPath $pinned[$k]).Hash) {
      $problems += "$($p.to)\$k is not the 0.4.9 SDK's copy (file version $((Get-Item -LiteralPath $f).VersionInfo.FileVersion)) - rebuild" }
  }
}
$sdlv = (Get-Item -LiteralPath (Join-Path $launcher 'SDL3.dll') -ErrorAction SilentlyContinue).VersionInfo.ProductVersion
if (($sdlv -replace '[ ,]+', '.') -notlike "$launcherSdl*") { $problems += "launcher SDL3.dll is $sdlv, not $launcherSdl" }
# FFmpeg: the DLL names (library majors) must be the ones licenses\FFmpeg-NOTICE.txt names (LGPL: the source we name)
$ffNotice = Get-Content -Raw (Join-Path $cogbox 'licenses\FFmpeg-NOTICE.txt')
foreach ($f in @(Get-ChildItem $launcher -Filter 'av*-*.dll' -ErrorAction SilentlyContinue)) { if (-not $ffNotice.Contains($f.Name)) { $problems += "launcher $($f.Name) is not the FFmpeg build licenses\FFmpeg-NOTICE.txt describes" } }
# 0.6.3: 0.6.2 shipped silent - its CogBox.exe asked for avcodec-61.dll / avutil-59.dll (built against FFmpeg 7's headers)
# beside FFmpeg 9.0.2's avcodec-63.dll / avutil-61.dll. The exe names the DLLs it loads ('cogbox-ffmpeg-dlls: ...'); they must
# be exactly the av*.dll files beside it, which are packaged. Checked here, before anything is written (review r47).
$exeBytes = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes((Join-Path $launcher 'CogBox.exe')))
$haveFf = @(Get-ChildItem $launcher -Filter 'av*-*.dll' -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
$m = [regex]::Match($exeBytes, 'cogbox-ffmpeg-dlls: (avcodec-\d+\.dll) (avutil-\d+\.dll)')
if (-not $m.Success) { $problems += 'launcher CogBox.exe does not name the FFmpeg DLLs it loads (built without FFmpeg, or from a source before 0.6.3) - the library music cannot be checked' }
else {
  $wantFf = @($m.Groups[1].Value, $m.Groups[2].Value)
  foreach ($n in $wantFf) { if ($haveFf -notcontains $n) { $problems += "launcher CogBox.exe loads $n, but beside it are $($haveFf -join ', ') - the library music would be silent (rebuild CogBox.exe with FFMPEG_DIR set to the FFmpeg those DLLs come from)" } }
  foreach ($n in $haveFf) { if ($wantFf -notcontains $n) { $problems += "launcher $n is beside CogBox.exe, which does not load it (it loads $($wantFf -join ', '))" } }
  if (-not ($problems -match 'FFmpeg|av[a-z]+-\d+\.dll')) { Write-Host "  library music: CogBox.exe loads $($wantFf -join ' + '), both beside it" } }
# 0.2.2 (Shagg: developer tools never ship): no profiler, debug runtime, symbols or test program in any port folder, and
# no shipped program may load Tracy (TracyClient*.dll opens a network port; antivirus flags it, GitHub #24).
# 0.6.6: Intel's upscaler and frame generation are dropped - their DLLs (the first three names) left in an old build folder must not ship
# 28 Nov (review): never a dxgi.dll beside a game (the MFG Unlocker's - Shagg's rule; Windows has its own)
$deny = '^(dxgi\.dll|libxess\.dll|libxess_fg\.dll|libxell\.dll|TracyClient.*\.dll|rexruntimerd\.dll|rexgpu-.*rd\.dll|.*\.pdb|.*\.ilk|.*\.exp|.*\.lib|gn_tests\.exe|.*\.pre.*|.*\.old-.*|.*\.bak)$'
foreach ($p in $ports) {
  if (-not (Test-Path $p.from)) { continue }
  foreach ($f in @(Get-ChildItem -LiteralPath $p.from -File -Filter *.dll -ErrorAction SilentlyContinue)) {
    if ($f.Name -match $deny) { $problems += "developer file would ship: $($p.from)\$($f.Name)" }
  }
  foreach ($f in @(Get-ChildItem -LiteralPath $p.from -File -Filter *.dll -ErrorAction SilentlyContinue) + @(Get-Item -LiteralPath (Join-Path $p.from $p.exe) -ErrorAction SilentlyContinue)) {
    if ($f -and [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($f.FullName)).Contains('TracyClient')) { $problems += "loads Tracy: $($f.FullName)" }
  }
}
# Job 642: the chapter recipe packs (launcher: <COGBox>\recipes\recipes-<exe>.rcp, job 630) and the keyboard prompt
# overlays (<COGBox>\prompts\keyboard\*.overlay, job 629) - no game data, our own lists and drawings.
$recipeSrc = Join-Path $launcher 'recipes'   # the copies the launcher uses on this PC (same files as work\recipes)
foreach ($g in 'gow2', 'gow3', 'gowj', 'gow1') { if (-not (Test-Path (Join-Path $recipeSrc "recipes-$g.rcp"))) { $problems += "missing recipe pack: $recipeSrc\recipes-$g.rcp" } }
# 0.7.0 (Shagg 28 Nov 18:13: the test packages and this folder still held the 29 Oct packs, not the checked 0.7.0 ones): the
# four packs must be exactly the ones named in recipe-packs.sha256 beside this script (one '<sha256>  recipes-<exe>.rcp' line
# each; today the b2397x packs, sweep-1127\recipes-2397x-20261127-114523). A new pack set means a new list, committed.
$packList = Join-Path (Split-Path -Parent $PSCommandPath) 'recipe-packs.sha256'
if (-not (Test-Path -LiteralPath $packList)) { $problems += "missing $packList (the recipe packs this release may ship)" }
else {
  $packWant = @{}
  foreach ($ln in @(Get-Content -LiteralPath $packList)) { if ($ln -match '^\s*([0-9a-fA-F]{64})\s+\*?(recipes-[a-z0-9]+\.rcp)\s*$') { $packWant[$Matches[2]] = $Matches[1].ToLower() } }
  foreach ($g in 'gow2', 'gow3', 'gowj', 'gow1') {
    $n = "recipes-$g.rcp"; $f = Join-Path $recipeSrc $n
    if (-not $packWant.ContainsKey($n)) { $problems += "recipe-packs.sha256 does not name $n"; continue }
    if (Test-Path -LiteralPath $f) {
      $h = (Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLower()
      if ($h -ne $packWant[$n]) { $problems += "recipe pack $f is not the one recipe-packs.sha256 names (sha256 $h) - an old pack would ship" } } } }
$promptSrc = Join-Path $launcher 'prompts\keyboard'
if (-not @(Get-ChildItem -LiteralPath $promptSrc -Filter *.overlay -File -ErrorAction SilentlyContinue).Count) { $problems += "no keyboard prompt overlays in $promptSrc" }
# 0.3.7 (PR #117): the controller prompt glyphs (Kenney, CC0). Every port looks next to its exe, then one and two folders
# up (prompt_overlay_compositor.cpp ResolveGlyphsDir); all ports are <game>\<port>\, so one copy at the zip's top level,
# assets\glyphs\, serves them all.
$glyphSrc = Join-Path (Split-Path -Parent $cogbox) 'assets\glyphs'
foreach ($f in 'LICENSE.txt', 'xbox\a.png') { if (-not (Test-Path (Join-Path $glyphSrc $f))) { $problems += "missing glyph file: $glyphSrc\$f" } }
# 0.4.8: NVIDIA DLSS frame generation (Streamline 2.14.16, commit 371a409). The port loads sl.interposer.dll from its own
# folder after checking NVIDIA's signature (dlss_framegen.cpp), and the launcher offers the DLSS-G choices only when all
# six files are beside the exe (gears_settings.cpp dlss_fg_present). The production (not development) binaries of the
# Streamline release go beside every port exe built with Streamline (GN_WITH_STREAMLINE: it names sl.interposer.dll).
# They are copied byte for byte - never patched (the user-name pass below skips them) - and each must carry a valid
# Authenticode signature from NVIDIA, or nothing is packed.
$slDir = "$docs\Gears2-Native\third_party\streamline-release\bin\x64"
$slFiles = @('sl.interposer.dll', 'sl.common.dll', 'sl.dlss_g.dll', 'sl.reflex.dll', 'sl.pcl.dll', 'nvngx_dlssg.dll')
$slLicenses = @('nvngx_dlss.license.txt', 'reflex.license.txt')   # NVIDIA RTX SDKs licence (nvngx_*), Reflex SDK licence
$slPattern = '^(sl\..*|nvngx_.*)\.dll$'
foreach ($p in $ports) { $p.dlssg = $false }
foreach ($p in $ports) {
  $e = Join-Path $p.from $p.exe
  if (Test-Path $e) { $p.dlssg = [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes($e)).Contains('sl.interposer.dll') }
}
if (@($ports | Where-Object { $_.dlssg }).Count) {
  foreach ($f in $slFiles + $slLicenses) { if (-not (Test-Path (Join-Path $slDir $f))) { $problems += "missing Streamline file: $slDir\$f" } }
  foreach ($f in $slFiles) {
    $fp = Join-Path $slDir $f
    if (-not (Test-Path $fp)) { continue }
    $sig = Get-AuthenticodeSignature -LiteralPath $fp
    if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'O="?NVIDIA Corporation') { $problems += "not validly signed by NVIDIA: $fp ($($sig.Status))" }
  }
}
# cleanup049: every .exe / .dll any earlier release shipped must be in src\stale_known.h, or the launcher being packed
# can't recognise it as COGBox's own when this release is unzipped over that one (stale_files.cpp). The lists: the
# SHA256SUMS.txt inside every archive in releases\<version>\ (finals, re-spins *.zip.old-* / *.zip.NNNN, test and rc
# builds), a SHA256SUMS*.txt kept beside them, and cogbox\test\stale_releases\*.txt. A hash missing from the header:
# the header is regenerated here and the packing FAILS - rebuild CogBox.exe (it compiles the header in) and pack again.
$knownFile = Join-Path $cogbox 'src\stale_known.h'
$known = @{}
foreach ($km in [regex]::Matches((Get-Content -Raw -LiteralPath $knownFile), '"([0-9a-f]{64})"')) { $known[$km.Groups[1].Value] = 1 }
$past = @{}   # STRING keys: hash -> where it was seen first
$pastLists = 0
function Add-PastSums([string]$text, [string]$from) {
  foreach ($ln in ($text -split "`n")) {
    $ln = $ln.Trim()
    if ($ln -match '^([0-9a-fA-F]{64})\s+\*?(.+\.(exe|dll))$') { $hh = $Matches[1].ToLower(); if (-not $past.ContainsKey($hh)) { $past["$hh"] = "${from}: $($Matches[2])" } }
  }
}
foreach ($f in @(Get-ChildItem -LiteralPath (Join-Path $cogbox 'test\stale_releases') -Filter '*.txt' -File -ErrorAction SilentlyContinue)) { Add-PastSums (Get-Content -Raw -LiteralPath $f.FullName) "test\stale_releases\$($f.Name)"; $pastLists++ }
$relRoot = Join-Path $docs 'releases'
$unread = @()
$sevenZip = @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe", (Join-Path $PSScriptRoot '..\..\third_party\7zip\7z.exe')) |
  Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
foreach ($relDir in @(Get-ChildItem -LiteralPath $relRoot -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -ne $Version })) {
  foreach ($f in @(Get-ChildItem -LiteralPath $relDir.FullName -Filter 'SHA256SUMS*.txt' -File -Recurse -Depth 2 -ErrorAction SilentlyContinue)) { Add-PastSums (Get-Content -Raw -LiteralPath $f.FullName) $f.FullName; $pastLists++ }
  foreach ($arc in @(Get-ChildItem -LiteralPath $relDir.FullName -File | Where-Object { $_.Name -match '^COGBox-.*\.zip(\.old-\d+|\.\d+)?$' })) {
    try {
      $za0 = [IO.Compression.ZipFile]::OpenRead($arc.FullName)
      $ent = @($za0.Entries | Where-Object { $_.FullName -match '(^|/)SHA256SUMS\.txt$' }) | Select-Object -First 1
      if ($ent) { $rs = New-Object IO.StreamReader($ent.Open()); Add-PastSums $rs.ReadToEnd() $arc.FullName; $rs.Dispose(); $pastLists++ } else { $unread += "$($arc.FullName) (no SHA256SUMS.txt inside)" }
      $za0.Dispose()
    } catch { $unread += "$($arc.FullName) ($($_.Exception.Message))" }
  }
  # 0.6.2 on: releases are .7z only - their SHA256SUMS.txt is read with 7-Zip (the copy beside each is read above too)
  foreach ($arc in @(Get-ChildItem -LiteralPath $relDir.FullName -File | Where-Object { $_.Name -match '^COGBox-[0-9.]+(-noavx2)?\.7z(\.old-\d+|\.\d+)?$' })) {
    if (-not $sevenZip) { $unread += "$($arc.FullName) (no 7z.exe)"; continue }
    $txt = (& $sevenZip e -so -bd $arc.FullName 'SHA256SUMS.txt' 2>$null) -join "`n"
    if ($LASTEXITCODE -eq 0 -and $txt) { Add-PastSums $txt $arc.FullName; $pastLists++ } else { $unread += "$($arc.FullName) (no SHA256SUMS.txt inside)" }
  }
}
$uncovered = @($past.Keys | Where-Object { -not $known.ContainsKey($_) } | Sort-Object)
Write-Host "  old-files check: $pastLists past file lists, $($past.Count) program-file hashes, $($uncovered.Count) not in stale_known.h"
foreach ($u in $unread) { Write-Host "  note: couldn't read a past release's file list: $u" }
if ($uncovered.Count) {
  $all = @(@($known.Keys) + $uncovered | Sort-Object -Unique)
  $hdr = @('// GENERATED: the SHA-256 of every .exe / .dll in the SHA256SUMS.txt of each published COGBox release (and each re-spin,',
           '// test and rc build archived in releases\). stale_files.cpp only moves an unlisted program file whose hash is in here',
           '// (or in a list a later COGBox saved in _old-files\shipped\). Regenerated by tools\package_cogbox.ps1 (cleanup049) or',
           '// tools/stale_known_gen.sh.', '#pragma once', 'static const char *const kKnownOldProgramHashes[] = {') + ($all | ForEach-Object { "    `"$_`"," }) + @('};')
  foreach ($u in ($uncovered | Select-Object -First 10)) { Write-Host "    not covered: $u  ($($past[$u]))" }
  # to-do list 25 Nov: a dry run changes nothing (it used to rewrite stale_known.h and then say "nothing written")
  if ($WhatIf) { $problems += "src\stale_known.h is missing $($uncovered.Count) program file(s) of past releases - a real run would add them (dry run: not written)" }
  else {
    [IO.File]::WriteAllText($knownFile, ($hdr -join "`n") + "`n")
    $problems += "src\stale_known.h was missing $($uncovered.Count) program file(s) of past releases: regenerated - commit it, rebuild CogBox.exe and package again" }
}
if ($problems.Count) { $problems | ForEach-Object { Write-Host "PROBLEM: $_" }; Write-Host 'RESULT: FAIL (nothing written)'; exit 1 }

$name = if ($Variant) { "COGBox-$Version-$Variant" } else { "COGBox-$Version" }
if (-not $Out) { $Out = if ($Variant) { Join-Path $docs "releases\$Version\$Variant" } else { Join-Path $docs "releases\$Version" } }
$stage = Join-Path (Split-Path -Parent $cogbox) "out\pack\$name"
Write-Host "Packing $name into $Out"
# to-do list 25 Nov: refused before anything is written - an existing archive of this version (never overwritten) and no 7-Zip
$sz = Join-Path $Out "$name.7z"
if (-not $sevenZip) { Write-Host 'PROBLEM: no 7z.exe (Program Files\7-Zip or third_party\7zip) - no .7z made'; Write-Host 'RESULT: FAIL (nothing written)'; exit 1 }
if (Test-Path -LiteralPath $sz) { Write-Host "PROBLEM: ${sz} already exists"; Write-Host 'RESULT: FAIL (nothing written)'; exit 1 }
if ($WhatIf) {
  foreach ($p in $ports) { Write-Host "  $($p.to)  <=  $($p.from) ($($p.exe) + $(@(Get-ChildItem -LiteralPath $p.from -Filter *.dll -File).Count) DLLs)" }
  Write-Host 'RESULT: WHATIF (nothing written)'; exit 0
}
# a new build of the same version replaces the old one (Shagg: always put / replace new builds in COGBox-Releases)
if (Test-Path $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Force $stage | Out-Null
New-Item -ItemType Directory -Force $Out | Out-Null

# ---- Copy -----------------------------------------------------------------------------------------------------------
Copy-Item (Join-Path $launcher 'CogBox.exe'), (Join-Path $launcher 'SDL3.dll') $stage
# The library music's XMA decoder (FFmpeg, LGPL 2.1, separate DLLs; licenses\FFmpeg-*.txt): checked above (0.6.3) - the
# DLLs CogBox.exe loads must be beside it, so they are always packaged.
$ff = @(Get-ChildItem $launcher -Filter 'av*-*.dll' -ErrorAction SilentlyContinue)
if ($ff.Count -ge 2) { $ff | Copy-Item -Destination $stage } else { throw 'no avcodec / avutil DLLs in cogbox\build: the library music would be silent' }
# GitHub #151: 0.4.1 - 0.4.3 shipped a CogBox.exe built without FFmpeg (no headers in that clone), so the library was
# silent although the DLLs were there. A launcher built that way is no longer packaged.
$exeText = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes((Join-Path $launcher 'CogBox.exe')))
if ($exeText.Contains('built without FFmpeg') -or -not $exeText.Contains('avcodec_find_decoder')) {
  throw 'CogBox.exe was built without FFmpeg (no library music) - rebuild it with FFMPEG_DIR set (cogbox\build.sh)' }
Copy-Item (Join-Path $cogbox 'README.txt') $stage
# 0.7.0 (Shagg 29 Nov): RecompLauncher's recomplauncher.json beside CogBox.exe - it starts CogBox.exe (--play <game>), never a
# game exe directly. Only RecompLauncher reads it. Missing or not JSON = stop.
$rlj = Join-Path $cogbox 'recomplauncher.json'
if (-not (Test-Path $rlj)) { throw 'cogbox\recomplauncher.json is missing' }
try { $rlParsed = Get-Content -Raw -LiteralPath $rlj | ConvertFrom-Json } catch { throw "cogbox\recomplauncher.json is not valid JSON: $($_.Exception.Message)" }
$rlProg = @($rlParsed.start.program); $rlArgs = @($rlParsed.games | ForEach-Object { $_.args[0] })
if ($rlProg.Count -ne 1 -or $rlProg[0] -ne 'CogBox.exe' -or @($rlArgs | Where-Object { $_ -ne '--play' }).Count) { throw 'cogbox\recomplauncher.json must start CogBox.exe (our launcher) and every game with --play, never a game program' }
Copy-Item $rlj $stage
# Launcher translations (0.2.0): cogbox\lang\<code>.txt -> lang\ beside CogBox.exe.
$langSrc = Join-Path $cogbox 'lang'
if (Test-Path $langSrc) { $langDst = Join-Path $stage 'lang'; New-Item -ItemType Directory -Force $langDst | Out-Null; Copy-Item (Join-Path $langSrc '*.txt') $langDst } else { throw 'cogbox\lang is missing' }
# Job 642: recipe packs and keyboard prompts beside CogBox.exe.
$rd = Join-Path $stage 'recipes'; New-Item -ItemType Directory -Force $rd | Out-Null
foreach ($g in 'gow2', 'gow3', 'gowj', 'gow1') { Copy-Item (Join-Path $recipeSrc "recipes-$g.rcp") $rd }
$pd = Join-Path $stage 'prompts\keyboard'; New-Item -ItemType Directory -Force $pd | Out-Null
Copy-Item (Join-Path $promptSrc '*.overlay') $pd
$gd = Join-Path $stage 'assets'; New-Item -ItemType Directory -Force $gd | Out-Null
Copy-Item -LiteralPath $glyphSrc -Destination $gd -Recurse   # -> assets\glyphs\ (LICENSE.txt + one folder per style)
Copy-Item -LiteralPath (Join-Path (Split-Path -Parent $cogbox) 'assets\sounds') -Destination $gd -Recurse   # -> assets\sounds\ (achievement popup sound, replaceable)
Copy-Item -LiteralPath (Join-Path (Split-Path -Parent $cogbox) 'assets\fonts') -Destination $gd -Recurse    # -> assets\fonts\ (Inter for the achievement popups + its OFL licence)
Copy-Item (Join-Path (Split-Path -Parent $cogbox) 'LICENSE') (Join-Path $stage 'LICENSE.txt')
# legal050 (0.5.0): the legal notice, privacy and contributing texts from the repository root, beside CogBox.exe (the welcome
# notice's "Read more" opens LEGAL.md there). Missing = stop: the notice points to it.
foreach ($f in 'LEGAL.md', 'PRIVACY.md', 'CONTRIBUTING.md') { $src = Join-Path $docs $f; if (-not (Test-Path $src)) { throw "missing $f in $docs (legal050)" }; Copy-Item $src (Join-Path $stage $f) }
$lic = Join-Path $stage 'licenses'; New-Item -ItemType Directory -Force $lic | Out-Null
Copy-Item (Join-Path $cogbox 'licenses\*') $lic
Copy-Item (Join-Path $glyphSrc 'LICENSE.txt') (Join-Path $lic 'Kenney-Input-Prompts-LICENSE.txt')
foreach ($pr in $projects) {
  foreach ($f in 'LICENSE', 'THIRD_PARTY_NOTICES.md') {
    $src = Join-Path "$docs\$pr" $f
    if (Test-Path $src) { Copy-Item $src (Join-Path $lic "$pr-$f$(if ($f -eq 'LICENSE') { '.txt' })") } else { Write-Host "note: no $pr\$f" }
  }
}
foreach ($sdk in $sdks) {
  $dir = "$docs\Gears2-Native\third_party\$sdk"
  if (-not (Test-Path $dir)) { Write-Host "note: SDK folder not found: $sdk"; continue }
  $found = @(Get-ChildItem -LiteralPath $dir -File -Recurse -Depth 2 -ErrorAction SilentlyContinue |
             Where-Object { $_.Name -match '^(LICENSE|LICENCE|COPYING|NOTICE)' -or $_.Name -match '^license\.(md|txt)$' -or $_.Name -match 'license.*\.(md|txt|rtf|pdf)$' } |
             # 0.2.2: only licences, and only of what ships - not a licence checker's config, the test framework, the
             # build tools or the profiler (none of them is in the zip)
             Where-Object { $_.Extension -ne '.cfg' -and $_.FullName -notmatch '\\thirdparty\\(catch2|tracy)\\' -and $_.FullName -notmatch '\\tools\\binutils\\' })
  if (-not $found.Count) { Write-Host "note: no licence file found in $sdk - add it by hand" }
  # job 530: each SDK in its own folder, keeping the path inside it - many files are just "LICENSE", and a flat folder let
  # them overwrite each other (and hid which bundled library a licence belongs to)
  foreach ($f in $found) {
    $rel = $f.FullName.Substring($dir.Length).TrimStart('\')
    $dst = Join-Path (Join-Path $lic $sdk) $rel
    New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
    Copy-Item $f.FullName $dst -Force
    if ((Get-Content -LiteralPath $f.FullName -TotalCount 5 -ErrorAction SilentlyContinue) -match 'GNU (LESSER |LIBRARY )?GENERAL PUBLIC LICENSE') { Write-Host "  licence note: GPL-family text: $sdk\$rel" }
  }
}
# The upscaler and shader-compiler DLLs that are byte-identical in every build go in once, in shared\ (Shagg 20:27,
# option 1); COGBox puts that folder on each game's PATH and passes --gow2_dxc_dir. Checked in job 487 (all three games
# start with FSR from this layout).
# 0.4.9 (shared049, docs/plan-049-shared-dlls.md): also NVIDIA DLSS (nvngx_dlss.dll: the game's NGX looks beside the exe,
# then in shared\), dxil.dll (DXC loads it beside dxcompiler.dll), the AMD Vulkan DLLs (by name: shared\ is on the PATH,
# else gn_shared_dlls loads the loader from shared\) and NVIDIA Streamline (the game takes the whole set from shared\).
# They were byte-identical in all four 0.4.8 port folders: ~315 MiB less unpacked. Still beside each exe: the exe,
# rexruntime.dll / rexgpu-xenos.dll (load-time imports: Windows looks only beside the exe, System32 and PATH) and
# D3D12\D3D12Core.dll (the exe's D3D12SDKPath is relative to the exe).
$sharedNames = @('amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll', 'amd_fidelityfx_framegeneration_dx12.dll', 'dxcompiler.dll',
                 'dxil.dll', 'nvngx_dlss.dll', 'amd_fidelityfx_loader_vk.dll', 'amd_fidelityfx_framegeneration_vk.dll')
$sharedOptional = @('amd_fidelityfx_upscaler_vk.dll')   # fsr049: shared when the builds have it (all the same), else a note
$sh = Join-Path $stage 'shared'; New-Item -ItemType Directory -Force $sh | Out-Null
foreach ($n in $sharedNames + $sharedOptional) {
  $needed = @($ports | Where-Object { -not ($_.noShared -and $n -in 'dxcompiler.dll', 'amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll', 'amd_fidelityfx_framegeneration_dx12.dll') })
  $copies = @($ports | ForEach-Object { Join-Path $_.from $n } | Where-Object { Test-Path $_ })
  $hashes = @($copies | ForEach-Object { (Get-FileHash -Algorithm SHA256 -LiteralPath $_).Hash } | Sort-Object -Unique)
  if ($n -in $sharedOptional -and -not $copies.Count) { Write-Host "  note: no build has $n - not shipped"; continue }
  $missing = @($needed | Where-Object { -not (Test-Path (Join-Path $_.from $n)) })
  if (($missing.Count -and $n -notin $sharedOptional) -or $hashes.Count -ne 1) { Write-Host "PROBLEM: $n is missing from a build or differs between builds ($($copies.Count) copies, $($hashes.Count) versions) - it can't be shared"; Write-Host 'RESULT: FAIL'; exit 1 }
  Copy-Item $copies[0] $sh
}
# 0.5.0 (RC6-3): DXVK is no longer shipped - Gears of War PC refuses to start with its files (the switch is gone)
# NVIDIA Streamline: once, in shared\, from the release folder (signature checked above)
if (@($ports | Where-Object { $_.dlssg }).Count) { foreach ($f in $slFiles) { Copy-Item (Join-Path $slDir $f) $sh -Force } }
foreach ($p in $ports) {
  $dst = Join-Path $stage $p.to; New-Item -ItemType Directory -Force $dst | Out-Null
  Copy-Item (Join-Path $p.from $p.exe) $dst
  Get-ChildItem -LiteralPath $p.from -Filter *.dll -File | Where-Object { ($sharedNames + $sharedOptional + $slFiles) -notcontains $_.Name } | ForEach-Object { Copy-Item $_.FullName $dst }
  # 0.2.0 (#9): the Agility SDK's D3D12Core.dll in D3D12\ beside each game (the exe's D3D12SDKPath points there)
  $ag = Join-Path $p.from 'D3D12\D3D12Core.dll'
  New-Item -ItemType Directory -Force (Join-Path $dst 'D3D12') | Out-Null; Copy-Item $ag (Join-Path $dst 'D3D12')
  # 0.4.8 put the Streamline runtime and the AMD Vulkan DLLs here; 0.4.9 (shared049): in shared\ (above)
}
if (@($ports | Where-Object { $_.dlssg }).Count) {
  $sld = Join-Path $lic 'streamline-release'; New-Item -ItemType Directory -Force $sld | Out-Null
  foreach ($f in $slLicenses) { Copy-Item (Join-Path $slDir $f) $sld }
  Write-Host "  NVIDIA Streamline (DLSS-G) in shared\ for: $(($ports | Where-Object { $_.dlssg } | ForEach-Object { $_.to }) -join ', ')"
}

# ---- lic049 (Shagg 2026-11-08): every game folder and shared\ get their own full copy of licenses\ (text only, small), so
# the licence texts travel with the DLLs they cover. COGBox's own MIT licence goes in as licenses\COGBox-LICENSE.txt too.
# The update cleanup never moves these: stale_files.cpp only looks at .exe / .dll, upgrade_cleanup.cpp only at settings.ini
# and shadercache\, and the updater overwrites them like any other file of the release.
Copy-Item (Join-Path $stage 'LICENSE.txt') (Join-Path $lic 'COGBox-LICENSE.txt')
$licHomes = @('shared') + @($ports | ForEach-Object { Split-Path $_.to -Parent } | Sort-Object -Unique)
foreach ($lh in $licHomes) {
  $lhDir = Join-Path $stage $lh; New-Item -ItemType Directory -Force $lhDir | Out-Null
  Copy-Item -LiteralPath $lic -Destination (Join-Path $lhDir 'licenses') -Recurse -Force
}
# The check: each licences folder exists, and every shipped .exe / .dll has its licence texts in the licenses\ of its own
# top folder (game folder, shared\, or the release root). A DLL with no rule here fails the package: add its licence.
$licRules = [ordered]@{
  '^(cogbox|gow1|gow2|gow3|gowj)\.exe$'           = @('COGBox-LICENSE.txt')
  '^(rexruntime|rexgpu-xenos)\.dll$'             = @('rexglue-sdk\LICENSE', 'Xenia-LICENSE.txt', 'FFmpeg-NOTICE.txt', 'FFmpeg-LGPL-2.1.txt')
  '^(avcodec|avutil)-\d+\.dll$'                  = @('FFmpeg-NOTICE.txt', 'FFmpeg-LGPL-2.1.txt')
  '^sdl3\.dll$'                                  = @('SDL3-LICENSE.txt')
  '^d3d12core\.dll$'                             = @("$agility\LICENSE.txt", 'Microsoft-DirectX-redist-NOTICE.txt')
  '^(dxcompiler|dxil)\.dll$'                     = @('dxc-1.9.2609\LICENSE-MS.txt', 'Microsoft-DirectX-redist-NOTICE.txt')
  '^nvngx_dlss(g)?\.dll$'                        = @('dlss-sdk\LICENSE.txt', 'NVIDIA-Streamline-DLSS-G-NOTICE.txt')
  '^sl\..+\.dll$'                                = @('streamline-sdk\license.txt', 'streamline-release\reflex.license.txt', 'NVIDIA-Streamline-DLSS-G-NOTICE.txt')
  '^amd_fidelityfx_.+\.dll$'                     = @('AMD-FidelityFX-SDK-LICENSE.md')
}
$licProblems = @()
foreach ($lh in @('') + $licHomes) {
  $lhLic = if ($lh) { Join-Path (Join-Path $stage $lh) 'licenses' } else { $lic }
  if (-not (Test-Path -LiteralPath $lhLic)) { $licProblems += "no licenses\ folder in $(if ($lh) { $lh } else { 'the release root' })" }
}
foreach ($pf in @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Extension -in '.exe', '.dll' })) {
  $pfRel = $pf.FullName.Substring($stage.TrimEnd('\').Length + 1)
  $pfTop = if ($pfRel.Contains('\')) { $pfRel.Split('\')[0] } else { '' }
  $pfLic = if ($pfTop) { Join-Path (Join-Path $stage $pfTop) 'licenses' } else { $lic }
  $rule = @($licRules.Keys | Where-Object { $pf.Name.ToLower() -match $_ }) | Select-Object -First 1
  if (-not $rule) { $licProblems += "$pfRel has no licence rule in package_cogbox.ps1 - add its licence texts and a rule"; continue }
  foreach ($need in $licRules[$rule]) {
    if (-not @(Get-ChildItem -Path (Join-Path $pfLic $need) -File -ErrorAction SilentlyContinue).Count) { $licProblems += "$pfRel : $need missing from $pfLic" }
  }
}
if ($licProblems.Count) { $licProblems | ForEach-Object { Write-Host "PROBLEM: $_" }; Write-Host 'RESULT: FAIL'; exit 1 }
Write-Host "  check: licenses\ in the root, shared\ and $(($licHomes | Where-Object { $_ -ne 'shared' }) -join ', '); every .exe / .dll has its licence texts beside it"

# ---- Your Windows user name out of the programs (Shagg 20:19 "1. Yes"). The compiler writes source folders such as
# C:/Users/<name>/Documents/... into the programs for error messages; the copies in the zip get the same number of
# letters ("user1" for a five-letter name) instead, so nothing else in the files moves. The PC's own builds are untouched.
$un = $env:USERNAME
if (-not ('CogBoxPack' -as [type])) {
  Add-Type -TypeDefinition @'
public static class CogBoxPack {
  // same-length, case-insensitive (ASCII letters) replacement of every occurrence; returns how many
  public static int Swap(byte[] d, byte[] lo, byte[] up, byte[] with) {
    int n = 0;
    for (int i = 0; i + lo.Length <= d.Length; i++) {
      int j = 0;
      while (j < lo.Length && (d[i + j] == lo[j] || d[i + j] == up[j])) j++;
      if (j == lo.Length) { for (j = 0; j < with.Length; j++) d[i + j] = with[j]; n++; i += lo.Length - 1; }
    }
    return n;
  }
}
'@
}
# 0.6.6 (review #6): a one- or two-letter name used to skip both the replacement and the check. A short name can't be
# searched for alone (it is in every program by chance), so it is searched for as the folder the compiler writes:
# Users\<name>\ and Users/<name>/ - the same number of letters swapped in, as for longer names.
# 0.7.0 (review A S11): a longer name is matched only as a folder too (\<name>\ and /<name>/), never bare - a bare match
# rewrote unrelated text that merely contains those letters (for example a web address in Dear ImGui) and could touch
# bytes of programs other people built. Signed programs (Microsoft's D3D12 runtime, NVIDIA's DLLs) are never rewritten.
$pairs = @()
if ($un -and $un.Length -ge 3) {
  $r = ('user' + ('1' * 40)).Substring(0, $un.Length)
  # review C (C8): mixed separators too (\name/ and /name\), and a path that ends at the name (followed by a 0 byte)
  foreach ($s1 in '\', '/') { foreach ($s2 in '\', '/', "`0") { $pairs += ,@("$s1$un$s2", "$s1$r$s2") } }
}
elseif ($un) {
  $r = ('u' * $un.Length)
  foreach ($sep in '\', '/') { $pairs += ,@("Users$sep$un$sep", "Users$sep$r$sep") }
}
if ($pairs.Count) {
  # NVIDIA's signed DLLs are never rewritten (a changed byte breaks the signature the port checks); nor any signed file
  foreach ($f in @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Extension -in '.exe', '.dll' -and $_.Name -notmatch $slPattern })) {
    $sig = $null; try { $sig = (Get-AuthenticodeSignature -LiteralPath $f.FullName -ErrorAction Stop).Status } catch { }
    if ("$sig" -eq 'Valid') { continue }
    $b = [IO.File]::ReadAllBytes($f.FullName); $n = 0
    foreach ($enc in @([Text.Encoding]::ASCII, [Text.Encoding]::Unicode)) {
      foreach ($pr in $pairs) { $n += [CogBoxPack]::Swap($b, $enc.GetBytes($pr[0].ToLower()), $enc.GetBytes($pr[0].ToUpper()), $enc.GetBytes($pr[1])) }
    }
    if ($n) { [IO.File]::WriteAllBytes($f.FullName, $b); Write-Host "  user name replaced $n time(s) in $($f.FullName.Substring($stage.Length + 1))" }
  }
  # the check: the name must be gone from every file in the package
  $left = @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Name -notmatch $slPattern } | Where-Object { $t = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($_.FullName)); $u = [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes($_.FullName)); @($pairs | Where-Object { $t -match [regex]::Escape($_[0]) -or $u -match [regex]::Escape($_[0]) }).Count -or $t -match [regex]::Escape($env:COMPUTERNAME) -or $u -match [regex]::Escape($env:COMPUTERNAME) })   # -match ignores case; both names in both encodings
  if ($left.Count) { $left | ForEach-Object { Write-Host "PROBLEM: the user or PC name is still in $($_.FullName)" }; Write-Host 'RESULT: FAIL'; exit 1 }
  # review C (C8): the name on its own (4+ letters), anywhere: a FAIL in our own programs (the ports, the launcher, the
  # runtime - built here, so any copy is ours), a NOTE with its surroundings in other files (a vendor DLL can hold the
  # same letters by chance). Both encodings, any case.
  if ($un -and $un.Length -ge 4) {
    $own = '^(CogBox|gow[123j]|rexruntime|rexgpu[-\w]*)\.(exe|dll)$'; $bareFail = @()
    foreach ($f in @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Extension -in '.exe', '.dll' -and $_.Name -notmatch $slPattern })) {
      $by = [IO.File]::ReadAllBytes($f.FullName)
      foreach ($tx in @([Text.Encoding]::ASCII.GetString($by), [Text.Encoding]::Unicode.GetString($by))) {
        $noted = $false
        foreach ($m in [regex]::Matches($tx, [regex]::Escape($un), 'IgnoreCase')) {
          $a = [Math]::Max(0, $m.Index - 24); $ctx = ($tx.Substring($a, [Math]::Min(56, $tx.Length - $a)) -replace '[^\x20-\x7E]', '.') -replace [regex]::Escape($un), '<name>'
          # review C R2-4 / R3-2: a FAIL only where it reads like a path (a \ or / just before it); fixed texts such
          # as github.com/Shagg88/COGBox or a help text naming its author are a NOTE (a 'Shagg' build account must pack)
          $pre = if ($m.Index -gt 0) { $tx[$m.Index - 1] } else { ' ' }; 
          $pathLike = ($pre -eq '\' -or $pre -eq '/') -and -not ($tx.Substring([Math]::Max(0, $m.Index - 19), [Math]::Min(19, $m.Index)) -match 'github\.com/$')
          if ($f.Name -match $own -and $pathLike) { $bareFail += $f.Name; Write-Host "PROBLEM: the user name in a path in $($f.Name): '$ctx'"; break }
          if (-not $noted) { $noted = $true; Write-Host "  NOTE: the user name's letters in $($f.Name) (not a path, not changed): '$ctx'" } } } }
    if ($bareFail.Count) { Write-Host 'RESULT: FAIL'; exit 1 }
  }
  Write-Host '  check: no user name or PC name left in any file of the package'
}

# ---- Nothing of the games, and checksums ------------------------------------------------------------------------------
$bad = @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Extension -in '.xex', '.xexp', '.iso', '.xiso' -or $_.FullName -match '\\(game|extracted|user|logs|shadercache)\\' })
if ($bad.Count) { $bad | ForEach-Object { Write-Host "PROBLEM: game or player file in the package: $($_.FullName)" }; Write-Host 'RESULT: FAIL'; exit 1 }
$sums = @()
foreach ($f in @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Extension -in '.exe', '.dll' })) {
  $h = (Get-FileHash -Algorithm SHA256 -LiteralPath $f.FullName).Hash.ToLower()
  $sums += "$h  $($f.FullName.Substring($stage.Length + 1))"
}
Set-Content (Join-Path $stage 'SHA256SUMS.txt') $sums
# 0.7.0 (review B N3): CONTENTS.sha256 = every file of the release, programs and data (SHA256SUMS.txt keeps the programs
# only: the stale-file and past-release checks read it). The updater's start-up check (update.cpp release_whole) reads it
# to tell an update cut short from a whole release.
$all = @()
foreach ($f in @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Name -ne 'CONTENTS.sha256' })) {
  $h = (Get-FileHash -Algorithm SHA256 -LiteralPath $f.FullName).Hash.ToLower()
  $all += "$h  $($f.FullName.Substring($stage.Length + 1))"
}
Set-Content (Join-Path $stage 'CONTENTS.sha256') $all
# Shagg 11-14: no zip any more (0.6.2 on) - the .7z is the one archive (COGBox's updater reads .7z first, then .zip)
# 0.4.9 review: the .7z (smaller download; COGBox's updater reads it too). Solid blocks bounded at 64 MB (-ms=64m), so the
# launcher never has to unpack more than one 64 MB block in memory per file it extracts (archive7z.cpp refuses blocks over
# 512 MB). The same switches as the ship checklist; 7-Zip from Program Files or third_party\7zip.
# to-do list 25 Nov: the archive, its .sha256 and the loose SHA256SUMS.txt are made and checked in a pending folder beside
# the release and only then moved in together - a refused or failed pack leaves the release folder as it was (0.6.9 put
# the new SHA256SUMS.txt beside an older archive first, and a failed 7z left the final name taken). A failed pending
# folder is kept (renamed .failed-...) for a look, never deleted.
$pending = Join-Path $Out ('.pending-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $pending | Out-Null
function Fail-Pack([string]$why) {
  Write-Host "PROBLEM: $why"
  try { Rename-Item -LiteralPath $pending ((Split-Path -Leaf $pending) -replace '^\.pending-', '.failed-') -ErrorAction Stop } catch { }
  Write-Host "RESULT: FAIL (the release folder is unchanged; the attempt is in $($pending -replace '\\\.pending-', '\.failed-'))"; exit 1 }
$cand = Join-Path $pending "$name.7z"
$szOut = @(& $sevenZip a -t7z -m0=lzma2 -mx=9 -mfb=64 -md=256m -ms=64m -mqs=on -mmt=on -bd -y $cand (Join-Path $stage '*') 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $cand)) { $szOut | Select-Object -Last 15 | ForEach-Object { Write-Host "    $_" }; Fail-Pack "7z exit $LASTEXITCODE" }
$szt = @(& $sevenZip t -bd $cand 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) { $szt | Select-Object -Last 10 | ForEach-Object { Write-Host "    $_" }; Fail-Pack '7z t failed on the new .7z' }
$sh = (Get-FileHash -Algorithm SHA256 -LiteralPath $cand).Hash.ToLower()
$mb7 = [Math]::Round((Get-Item $cand).Length / 1MB)
if ($mb7 -ge 2000) { Fail-Pack "over GitHub's 2 GB limit for one release file ($mb7 MB)" }
Set-Content "$cand.sha256" "$sh  $name.7z"
Copy-Item -LiteralPath (Join-Path $stage 'SHA256SUMS.txt') (Join-Path $pending 'SHA256SUMS.txt') -Force   # cleanup049: the next release's old-files check reads it
if (Test-Path -LiteralPath $sz) { Fail-Pack "${sz} appeared while packing" }
# the archive last: a .7z in the release folder means its .sha256 and SHA256SUMS.txt are already there
Move-Item -LiteralPath (Join-Path $pending 'SHA256SUMS.txt') (Join-Path $Out 'SHA256SUMS.txt') -Force
Move-Item -LiteralPath "$cand.sha256" "$sz.sha256" -Force
Move-Item -LiteralPath $cand $sz
Remove-Item -LiteralPath $pending   # (empty now: only our own folder)
Write-Host "7z: $sz ($mb7 MB, solid blocks <= 64 MB), SHA-256 $sh"
Write-Host 'RESULT: PASS'
# END-OF-JOB
