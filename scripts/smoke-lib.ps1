# Shared helpers for the packaged-artifact gates (package.ps1 / install.ps1).
# Both run an exe from *inside a folder* with Qt's bin dir removed from PATH, so a
# missing DLL or plugin cannot be hidden by the machine that built it.
# ASCII-only on purpose: PowerShell 5.1 mis-encodes non-ASCII scripts.

function LastLine {
    param([string]$Path)
    (Get-Content -Path $Path -Encoding UTF8 | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne "" } | Select-Object -Last 1)
}

function Invoke-AnkiSmoke {
    param([string]$Dir, [string]$QtBin)

    $stamp = Get-Date -Format "yyyyMMddHHmmssfff"
    $dataDir = Join-Path $env:TEMP ("anki-qt-smoke-" + $stamp)
    $logPath = Join-Path $env:TEMP ("anki-qt-smoke-" + $stamp + ".log")
    if (Test-Path $dataDir) { Remove-Item -Recurse -Force $dataDir }
    if (Test-Path $logPath) { Remove-Item -Force $logPath }
    $abs = (Resolve-Path $Dir).Path

    $savedPath = $env:PATH
    $savedData = $env:ANKI_QT_SMOKE_DIR
    $env:PATH = ((($savedPath -split ';') | Where-Object { $_ -and $_.TrimEnd('\') -ne $QtBin }) -join ';')
    if ($env:PATH -match [regex]::Escape($QtBin)) { throw "could not strip $QtBin from PATH" }
    $env:ANKI_QT_SMOKE_DIR = $dataDir
    try {
        $proc = Start-Process -FilePath (Join-Path $abs "anki-qt-smoke.exe") `
            -WorkingDirectory $abs `
            -RedirectStandardOutput $logPath -RedirectStandardError "$logPath.err" `
            -NoNewWindow -PassThru -Wait
    } finally {
        $env:PATH = $savedPath
        if ($null -ne $savedData) { $env:ANKI_QT_SMOKE_DIR = $savedData } else { Remove-Item "Env:ANKI_QT_SMOKE_DIR" -ErrorAction SilentlyContinue }
    }
    # The collection the smoke wrote is not evidence - the log is, and it lives
    # alongside this dir. A chain runs the smoke 3+ times, so keeping the throwaway
    # libraries is unbounded litter in %TEMP%.
    if (Test-Path $dataDir) { Remove-Item -Recurse -Force $dataDir -ErrorAction SilentlyContinue }
    return [pscustomobject]@{ Exit = $proc.ExitCode; Log = $logPath; Err = "$logPath.err" }
}

function Test-AnkiGuiLaunch {
    # The shipped GUI is a separate WIN32 executable; it additionally needs the
    # style/icon/image plugins and a real window. ANKI_QT_COL_DIR points at a
    # throwaway dir so this never touches a collection the user actually reviews from.
    param([string]$Dir, [string]$QtBin, [int]$Seconds = 6)

    $guiDir = Join-Path $env:TEMP ("anki-qt-gui-" + (Get-Date -Format "yyyyMMddHHmmssfff"))
    $abs = (Resolve-Path $Dir).Path
    $savedPath = $env:PATH
    $savedCol = $env:ANKI_QT_COL_DIR
    $gui = $null
    try {
        $env:PATH = ((($savedPath -split ';') | Where-Object { $_ -and $_.TrimEnd('\') -ne $QtBin }) -join ';')
        if ($env:PATH -match [regex]::Escape($QtBin)) { throw "could not strip $QtBin from PATH" }
        $env:ANKI_QT_COL_DIR = $guiDir
        $gui = Start-Process -FilePath (Join-Path $abs "anki-qt.exe") -WorkingDirectory $abs -PassThru
        Start-Sleep -Seconds $Seconds
        if ($gui.HasExited) { throw "anki-qt.exe exited with $($gui.ExitCode) - this folder is missing something the GUI needs" }
        Write-Host "  anki-qt.exe alive after ${Seconds}s (pid $($gui.Id))"
    } finally {
        if ($null -ne $gui -and -not $gui.HasExited) { Stop-Process -Id $gui.Id -Force }
        $env:PATH = $savedPath
        if ($null -ne $savedCol) { $env:ANKI_QT_COL_DIR = $savedCol } else { Remove-Item "Env:ANKI_QT_COL_DIR" -ErrorAction SilentlyContinue }
        # A forced kill leaves the WebView2 child holding this dir for a moment; deleting
        # silently would just litter TEMP on every run, so retry briefly and say so if stuck.
        for ($try = 0; $try -lt 8; $try++) {
            if (-not (Test-Path $guiDir)) { break }
            Start-Sleep -Milliseconds 500
            Remove-Item -Recurse -Force $guiDir -ErrorAction SilentlyContinue
        }
        if (Test-Path $guiDir) { Write-Host "  note: $guiDir is still locked - delete it later" }
    }
}
