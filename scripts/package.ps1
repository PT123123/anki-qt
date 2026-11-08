# Packages anki-qt into out/dist/anki-qt, then proves the dist is self-contained by
# running anki-qt-smoke.exe from inside it with Qt's bin directory removed from PATH.
#
# Invoke through just (it wraps Launch-VsDevShell.ps1):  just package
# This file is intentionally ASCII-only: PowerShell 5.1 mis-encodes non-ASCII scripts.

param(
    [string]$Build = "out/build-rel",
    [string]$Dist = "out/dist/anki-qt",
    [string]$Qt = "C:/Qt/6.8.3/msvc2022_64",
    [ValidateSet("release", "debug")][string]$Backend = "release",
    [switch]$SkipCargo,
    [switch]$SkipSmoke
)

$ErrorActionPreference = "Stop"
$started = Get-Date

. (Join-Path $PSScriptRoot "smoke-lib.ps1")

function Step([string]$m) { Write-Host "== $m" }

if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    throw "cl.exe is not on PATH - run 'just package', which enters Launch-VsDevShell first."
}

$cxxDll = "../anki-desktop/out/rust/$Backend/anki_cxx.dll"

if (-not $SkipCargo) {
    Step "cargo build --$Backend"
    Push-Location backend
    & cargo build "--$Backend"
    $cargoExit = $LASTEXITCODE
    Pop-Location
    if ($cargoExit -ne 0) { throw "cargo build failed with $cargoExit" }
}
if (-not (Test-Path $cxxDll)) { throw "missing $cxxDll" }

# The same freshness rule applies to the Rust side. -SkipCargo reuses whatever dll
# sits in the shared target-dir; if backend/src moved after it was linked, the
# package would pair new C++ service/method indexes with a bridge that has no
# handler for them, and the smoke would still PASS because it never calls them.
$rustSources = @(Get-ChildItem -Recurse -File -Include *.rs -Path backend/src) + @(Get-Item backend/Cargo.toml)
$newestRust = ($rustSources | Sort-Object LastWriteTime -Descending | Select-Object -First 1)
$dllItem = Get-Item $cxxDll
if ($dllItem.LastWriteTime -lt $newestRust.LastWriteTime) {
    throw ("anki_cxx.dll ({0}) is older than {1} ({2}) - drop -SkipCargo and let cargo rebuild the bridge" -f `
        $dllItem.LastWriteTime, $newestRust.FullName, $newestRust.LastWriteTime)
}

Step "cmake configure (Release) -> $Build"
# Splat, not inline: PowerShell passes a token that looks like a parameter
# (-DVAR=value) verbatim, so "-DCMAKE_PREFIX_PATH=$Qt" reaches cmake as the
# literal string "$Qt".
$cmakeArgs = @('-S', '.', '-B', $Build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', "-DCMAKE_PREFIX_PATH=$Qt")
& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed with $LASTEXITCODE" }

Step "cmake build -> anki-qt.exe + anki-qt-smoke.exe"
& cmake --build $Build --target anki-qt anki-qt-smoke
if ($LASTEXITCODE -ne 0) { throw "cmake build failed with $LASTEXITCODE" }

# Freshness, asked of the build system itself: after the build above, ninja must have
# nothing left to do for the two packaged targets. The mtime-vs-source-list version of
# this gate was wrong: src/main.cpp is not an input of anki-qt-smoke.exe, so the B7
# settings edit (2026-11-05 18:46) reded the gate on a tree ninja had just correctly
# relinked. Ninja's graph knows each target's real inputs (headers, generated MOC, the
# vendored WebView2 SDK), so it can answer per target. -n is a dry run: it prints the
# commands it would run instead of running them.
if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) {
    throw "ninja is not on PATH - run 'just package', which enters Launch-VsDevShell first."
}
Step "freshness: ninja must have no work left for the packaged targets"
$dry = @(& ninja -C $Build -n anki-qt anki-qt-smoke 2>&1 | ForEach-Object { "$_" })
# Flatten before matching. On an array, -notmatch is a *filter*: it returns the
# elements that do not match, so the always-present "ninja: Entering directory" line
# made this throw on a tree that had just printed "no work to do" (2026-11-05 19:38,
# PACKAGE_EXIT=1 with the passing text quoted inside the failure message).
$dryText = $dry -join "`n"
if ($dryText -notmatch 'no work to do') {
    throw ("ninja still has work for the packaged targets, so the exe about to be shipped is not current:`n{0}" -f $dryText)
}
Write-Host "  ninja: no work to do (anki-qt + anki-qt-smoke both current)"

Step "assemble $Dist"
if (Test-Path $Dist) { Remove-Item -Recurse -Force $Dist }
New-Item -ItemType Directory -Force -Path $Dist | Out-Null
Copy-Item "$Build/anki-qt.exe" $Dist
Copy-Item "$Build/anki-qt-smoke.exe" $Dist
Copy-Item $cxxDll "$Dist/anki_cxx.dll"
Copy-Item "third_party/webview2-sdk/build/native/x64/WebView2Loader.dll" $Dist

Step "windeployqt (release)"
foreach ($exe in @("$Dist/anki-qt.exe", "$Dist/anki-qt-smoke.exe")) {
    # Qt 6.8 deploys vc_redist.x64.exe unless told not to; the CRT DLLs copied
    # below are what a portable build needs, and the installer is 25 MB of fat.
    & "$Qt/bin/windeployqt.exe" --release --no-compiler-runtime --no-translations --no-system-d3d-compiler --no-opengl-sw $exe
    if ($LASTEXITCODE -ne 0) { throw "windeployqt failed on $exe with $LASTEXITCODE" }
}

# --compiler-runtime would drop a 25 MB vc_redist installer in the folder; the
# CRT DLLs next to the exe are what a portable build actually needs, and
# Launch-VsDevShell tells us where they are.
Step "copy the VC runtime DLLs into the dist"
if (-not ${env:VCToolsRedistDir}) { throw "VCToolsRedistDir is unset - run 'just package' (it enters Launch-VsDevShell)" }
$crtDir = Join-Path ${env:VCToolsRedistDir} "x64/Microsoft.VC143.CRT"
if (-not (Test-Path $crtDir)) { throw "no VC143 CRT redist under $crtDir" }
foreach ($dll in (Get-ChildItem $crtDir -Filter *.dll)) {
    Copy-Item $dll.FullName $Dist
    Write-Host ("  {0}" -f $dll.Name)
}

$files = Get-ChildItem -Recurse -File -Path $Dist
$bytes = ($files | Measure-Object -Property Length -Sum).Sum
Step ("dist: {0} files, {1:N1} MB" -f $files.Count, ($bytes / 1MB))
foreach ($f in ($files | Sort-Object -Property Length -Descending | Select-Object -First 10)) {
    Write-Host ("  {0,9:N0} KB  {1}" -f ($f.Length / 1KB), $f.FullName.Substring((Resolve-Path $Dist).Path.Length + 1))
}
foreach ($needed in @("anki_cxx.dll", "WebView2Loader.dll", "platforms\qwindows.dll", "Qt6Multimedia.dll")) {
    if (-not (Test-Path (Join-Path $Dist $needed))) { throw "dist is missing $needed" }
}
# windeployqt drops the multimedia backends here; without one, cards render but
# never make a sound, which the smoke below is able to detect.
$mmPlugins = @(Get-ChildItem (Join-Path $Dist "multimedia") -Filter *.dll -ErrorAction SilentlyContinue)
if ($mmPlugins.Count -eq 0) { throw "dist has no multimedia plugin under multimedia\" }
Write-Host ("  multimedia plugins: {0}" -f (($mmPlugins | ForEach-Object { $_.Name }) -join ", "))

if ($SkipSmoke) {
    Step "smoke skipped"
    return
}

$qtBin = (Resolve-Path "$Qt/bin").Path.TrimEnd('\')

Step "smoke from the dist folder, Qt bin stripped from PATH"
$run = Invoke-AnkiSmoke -Dir $Dist -QtBin $qtBin
Write-Host (Get-Content -Path $run.Log -Raw -Encoding UTF8)
if ((Test-Path $run.Err) -and (Get-Content -Path $run.Err -Raw)) {
    Write-Host ("stderr: " + (Get-Content -Path $run.Err -Raw))
}
if ($run.Exit -ne 0) { throw "smoke exited with $($run.Exit)" }
$verdict = LastLine -Path $run.Log
if ($verdict -ne "PASS") { throw "smoke log's last line is '$verdict', expected PASS" }

# A smoke that cannot fail proves nothing: the same exe, same stripped PATH, one
# packaged file removed at a time. Both must exit non-zero.
Step "control: the smoke fails on an incomplete dist"
$controlDir = Join-Path $env:TEMP ("anki-qt-control-" + (Get-Date -Format "yyyyMMddHHmmssfff"))
Copy-Item -Recurse (Resolve-Path $Dist).Path $controlDir
foreach ($missing in @("anki_cxx.dll", "platforms\qwindows.dll")) {
    $victim = Join-Path $controlDir $missing
    if (-not (Test-Path $victim)) { throw "control setup: $missing is not in the copied dist" }
    Remove-Item -Force $victim
    $bad = Invoke-AnkiSmoke -Dir $controlDir -QtBin $qtBin
    if ($bad.Exit -eq 0) { throw "control: smoke PASSED without $missing (last line '$(LastLine $bad.Log)')" }
    Write-Host ("  without {0}: exit {1}, last line '{2}'" -f $missing, $bad.Exit, (LastLine $bad.Log))
    Copy-Item (Join-Path (Resolve-Path $Dist).Path $missing) $victim
}

# The audio check in the smoke must be able to fail too. Make it green first
# (the plain run above), then take the multimedia backends out and re-run.
$mmDir = Join-Path $controlDir "multimedia"
if (-not (Test-Path $mmDir)) { throw "control setup: multimedia\ is not in the copied dist" }
$mmStash = Join-Path $env:TEMP ("anki-qt-mm-" + (Get-Date -Format "yyyyMMddHHmmssfff"))
Move-Item $mmDir $mmStash
$deaf = Invoke-AnkiSmoke -Dir $controlDir -QtBin $qtBin
if ($deaf.Exit -eq 0) {
    Move-Item $mmStash $mmDir
    throw "control: smoke PASSED without the multimedia plugins (last line '$(LastLine $deaf.Log)')"
}
Write-Host ("  without multimedia\: exit {0}, last line '{1}'" -f $deaf.Exit, (LastLine $deaf.Log))
Move-Item $mmStash $mmDir

Remove-Item -Recurse -Force $controlDir

Step "gui: anki-qt.exe must still be alive 6s after launching from the dist"
Test-AnkiGuiLaunch -Dir $Dist -QtBin $qtBin -Seconds 6

Step "dist verified: $Dist"
