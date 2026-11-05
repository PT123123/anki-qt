# Archive out/dist/anki-qt into out/zip/<name>.zip (+ .sha256), prove the zip is both
# COMPLETE (every file hashes the same after a round-trip) and SUFFICIENT (the copied
# app runs from the extracted folder with Qt's bin stripped from PATH), then install it
# to -Target and repeat the run proof there.
#
# It never builds: run 'just package' first. ASCII-only - PowerShell 5.1 mis-encodes
# non-ASCII scripts.
#
#   just install                                  # -> %LOCALAPPDATA%\Programs\anki-qt
#   just install -Target C:\somewhere\anki-qt     # same code path, different folder
#   just install -SkipInstall                     # archive + verify only

param(
    [string]$Dist = "out/dist/anki-qt",
    [string]$ZipDir = "out/zip",
    [string]$Qt = "C:/Qt/6.8.3/msvc2022_64",
    [string]$Target = (Join-Path $env:LOCALAPPDATA "Programs\anki-qt"),
    [switch]$SkipInstall
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "smoke-lib.ps1")

function Step([string]$m) { Write-Host "== $m" }
function HashOf([string]$p) { (Get-FileHash -Path $p -Algorithm SHA256).Hash }

$qtBin = (Resolve-Path "$Qt/bin").Path.TrimEnd('\')

if (-not (Test-Path $Dist)) { throw "no $Dist - run 'just package' first" }
$distRoot = (Resolve-Path $Dist).Path
foreach ($needed in @("anki-qt.exe", "anki-qt-smoke.exe", "anki_cxx.dll", "WebView2Loader.dll", "platforms\qwindows.dll")) {
    if (-not (Test-Path (Join-Path $distRoot $needed))) { throw "dist is missing $needed - 'just package' did not finish" }
}

Step "provenance"
Push-Location $PSScriptRoot
$rev = (& git rev-parse --short HEAD 2>$null) -join ""
$dirty = ((& git status --porcelain 2>$null) -join "") -ne ""
Pop-Location
if (-not $rev) { throw "git rev-parse failed - the archive name needs a commit id" }
$stamp = Get-Date -Format "yyyyMMdd-HHmm"
$name = "anki-qt-" + $rev + $(if ($dirty) { "-dirty" } else { "" }) + "-" + $stamp
Write-Host ("  commit {0}{1}" -f $rev, $(if ($dirty) { " (working tree dirty)" } else { "" }))

if (-not (Test-Path $ZipDir)) { New-Item -ItemType Directory -Force -Path $ZipDir | Out-Null }
$zipPath = Join-Path (Resolve-Path $ZipDir).Path ($name + ".zip")

Step "zip -> $name.zip"
# The folder itself goes in, so the archive unpacks into anki-qt/ instead of
# scattering DLLs into whatever directory the user extracts into.
Compress-Archive -Path $distRoot -DestinationPath $zipPath -Force
$zipHash = HashOf $zipPath
Set-Content -Path ($zipPath + ".sha256") -Value ("{0}  {1}" -f $zipHash, (Split-Path $zipPath -Leaf)) -Encoding Ascii
$zipItem = Get-Item $zipPath
Step ("  {0:N1} MB  sha256 {1}" -f ($zipItem.Length / 1MB), $zipHash)

Step "round-trip: extract and hash every file"
$extractRoot = Join-Path $env:TEMP ("anki-qt-unzip-" + $stamp)
if (Test-Path $extractRoot) { Remove-Item -Recurse -Force $extractRoot }
Expand-Archive -Path $zipPath -DestinationPath $extractRoot
$unzipped = Join-Path $extractRoot "anki-qt"
if (-not (Test-Path $unzipped)) { throw "zip did not contain anki-qt/ at its root" }

$srcFiles = @(Get-ChildItem -Recurse -File -Path $distRoot)
$dstFiles = @(Get-ChildItem -Recurse -File -Path $unzipped)
if ($dstFiles.Count -ne $srcFiles.Count) {
    throw ("file count changed through the zip: dist {0}, extracted {1}" -f $srcFiles.Count, $dstFiles.Count)
}
$mismatch = 0
foreach ($f in $srcFiles) {
    $rel = $f.FullName.Substring($distRoot.Length + 1)
    $mate = Join-Path $unzipped $rel
    if (-not (Test-Path $mate)) { throw "zip is missing $rel" }
    if ((HashOf $f.FullName) -ne (HashOf $mate)) {
        $mismatch++
        Write-Host "  hash differs: $rel"
    }
}
if ($mismatch -gt 0) { throw "$mismatch file(s) differ after the zip round-trip" }
Step ("  {0} files identical, {1:N1} MB extracted" -f $srcFiles.Count, ((($dstFiles | Measure-Object -Property Length -Sum).Sum) / 1MB))

Step "sufficiency: run the smoke from the extracted folder"
$run = Invoke-AnkiSmoke -Dir $unzipped -QtBin $qtBin
if ($run.Exit -ne 0) { throw "smoke exited with $($run.Exit) from the extracted folder" }
$verdict = LastLine -Path $run.Log
if ($verdict -ne "PASS") { throw "extracted copy's smoke log ends with '$verdict', expected PASS" }
Write-Host "  PASS"

if ($SkipInstall) {
    Step "install skipped (-SkipInstall)"
    Remove-Item -Recurse -Force $extractRoot -ErrorAction SilentlyContinue
    return
}

Step "install -> $Target"
if (Test-Path $Target) {
    # Moved aside, not deleted: this folder may hold the previous build someone is
    # still testing, and a bad install should stay one rename away from being undone.
    $quarantine = Join-Path (Split-Path $Target -Parent) (".quarantine-anki-qt-" + (Get-Date -Format "yyyyMMddHHmmss"))
    Move-Item -Path $Target -Destination $quarantine
    Write-Host "  previous install moved to $quarantine"
}
New-Item -ItemType Directory -Force -Path (Split-Path $Target -Parent) | Out-Null
Copy-Item -Recurse $unzipped $Target

Step "run proof from the installed folder"
$installed = Invoke-AnkiSmoke -Dir $Target -QtBin $qtBin
if ($installed.Exit -ne 0) { throw "installed smoke exited with $($installed.Exit)" }
$installedVerdict = LastLine -Path $installed.Log
if ($installedVerdict -ne "PASS") { throw "installed smoke log ends with '$installedVerdict', expected PASS" }
Write-Host "  smoke PASS"
Test-AnkiGuiLaunch -Dir $Target -QtBin $qtBin -Seconds 6

# The extracted copy was only a stand-in for "the folder that lands on another
# machine"; the zip and $Target are the artifacts worth keeping.
Remove-Item -Recurse -Force $extractRoot -ErrorAction SilentlyContinue

Step ("installed: {0}  ({1} MB zip, sha256 {2})" -f $Target, ([math]::Round($zipItem.Length / 1MB, 1)), $zipHash.Substring(0, 16))
Step ("launch: {0}" -f (Join-Path $Target "anki-qt.exe"))
