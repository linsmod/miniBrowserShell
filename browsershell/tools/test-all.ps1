# tools/test-all.ps1 - the whole headless regression suite, in parallel.
#
# Every script here is already headless (hidden shell / --probe / --ui-shot) and
# uses its own profile directory, so they can run at the same time. Each script
# also gets its own log file (<exe>\logs\<script>.log, through AGB_LOG_FILE):
# with one shared shell.log the "skip the lines that were there before I
# started" offset drifted as other scripts appended, so a script could miss its
# own lines (tabsearch-live-check failed only in parallel runs). Servers
# (dlserver/hangserver) are started by the scripts that need them.
#
#   pwsh -File tools\test-all.ps1                 # all of them, 4 at a time
#   pwsh -File tools\test-all.ps1 -Jobs 6
#   pwsh -File tools\test-all.ps1 -Only shell-api-check,context-menu-check
#   pwsh -File tools\test-all.ps1 -List
#
# Exit code: 0 when every script passed, 1 when any failed (or timed out).
param(
    [int]$Jobs = 4,
    [string]$Only = '',
    [int]$TimeoutSec = 240,
    [switch]$List
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

# Grouped by what they cover. Helpers (probe.ps1, screenshot.ps1, gen-*.ps1),
# the deliberate engine-bug repro and the servers are not part of the suite.
$suite = @(
    'settings-check',
    'settings-restore-check',
    'newtab-check',
    'newtab-open-check',
    'newtab-slot-check',
    'startup-check',
    'tabsearch-check',
    'tabsearch-live-check',
    'tab-close-slide-check',
    'tab-slide-defer-check',
    'last-tab-close-check',
    'window-frame-check',
    'address-uiedit-check',
    'shortcut-check',
    'shell-api-check',
    'context-menu-check',
    'null-engine-check',
    'crash-report-check',
    'inspect-check',
    'zoom-check',
    'scale-check',
    'layered-dib-check',
    'navguard-check',
    'favicon-check',
    'window-leak-check',
    'page-input-check',
    'page-layer-check',
    'find-layer-check',
    'backend-abi-check',
    'engine-active-check',
    'agave-internal-page-check',
    'agave-assets-check',
    'boundary-check',
    'lite-unit'
)

if ($List) {
    $suite | ForEach-Object { "tools\$_.ps1" }
    return
}

if ($Only) {
    $wanted = @($Only -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    $unknown = @($wanted | Where-Object { $suite -notcontains $_ })
    if ($unknown.Count -gt 0) {
        throw "not in the suite: $($unknown -join ', ')"
    }
    $suite = @($suite | Where-Object { $wanted -contains $_ })
}

$missing = @($suite | Where-Object { -not (Test-Path (Join-Path $root "tools\$_.ps1")) })
if ($missing.Count -gt 0) {
    throw "missing scripts: $($missing -join ', ')"
}

$started = Get-Date

# One log per script, named after it. The directory has to exist before the
# shell opens the file (the logger does not create parents).
$logDir = Join-Path $root 'build-msvc\Release\logs'
New-Item -ItemType Directory -Force $logDir | Out-Null

$results = $suite | ForEach-Object -ThrottleLimit $Jobs -Parallel {
    $name = $_
    $file = Join-Path $using:root "tools\$name.ps1"
    $out = Join-Path $env:TEMP ("test-all-$name-" + [guid]::NewGuid().ToString('N').Substring(0, 6) + ".txt")
    $err = "$out.err"
    $watch = [Diagnostics.Stopwatch]::StartNew()

    # Inherited by the script and by every shell it starts.
    $env:AGB_LOG_FILE = Join-Path $using:logDir "$name.log"

    $process = Start-Process -FilePath 'pwsh' `
        -ArgumentList @('-NoProfile', '-File', $file) `
        -PassThru -NoNewWindow -RedirectStandardOutput $out -RedirectStandardError $err

    if (-not $process.WaitForExit($using:TimeoutSec * 1000)) {
        Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
        $code = 124   # the shell's own "timed out" convention
    } else {
        $code = $process.ExitCode
    }

    $watch.Stop()

    # A failing script's last line is often a log line, not its verdict: keep a
    # copy of the whole output so the failure can be read afterwards.
    if ($code -ne 0) {
        Copy-Item $out (Join-Path $using:logDir "$name.out.txt") -Force -ErrorAction SilentlyContinue
        Copy-Item $err (Join-Path $using:logDir "$name.err.txt") -Force -ErrorAction SilentlyContinue
    }

    $tail = ''
    if (Test-Path $out) {
        $tail = (@(Get-Content $out) | Where-Object { $_.Trim() } | Select-Object -Last 3) -join ' | '
    }
    if (-not $tail -and (Test-Path $err)) {
        $tail = (@(Get-Content $err) | Where-Object { $_.Trim() } | Select-Object -Last 3) -join ' | '
    }
    Remove-Item $out, $err -Force -ErrorAction SilentlyContinue

    [pscustomobject]@{
        Script = $name
        Exit   = $code
        Sec    = [math]::Round($watch.Elapsed.TotalSeconds, 1)
        Tail   = "$tail"
    }
}

# ForEach-Object -Parallel returns in completion order: show the suite order.
$ordered = foreach ($name in $suite) { $results | Where-Object { $_.Script -eq $name } }
$ordered | Format-Table Script, Exit, Sec, Tail -AutoSize -Wrap

# A test shell that outlived its script holds minishell.exe and makes the next
# build fail with LNK1104. They only ever run against temp profiles (mb-*), so
# anything still alive with such a --userdata is ours to stop.
$strays = @(Get-CimInstance Win32_Process -Filter "Name = 'minishell.exe'" `
    -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -match 'Temp\\mb-' })
foreach ($stray in $strays) {
    Stop-Process -Id $stray.ProcessId -Force -ErrorAction SilentlyContinue
}
if ($strays.Count -gt 0) {
    "killed $($strays.Count) stray test shell(s): " +
        (@($strays | ForEach-Object { $_.ProcessId }) -join ', ')
}

$elapsed = [math]::Round(((Get-Date) - $started).TotalSeconds, 1)
$failed = @($ordered | Where-Object { $_.Exit -ne 0 })
$slowest = @($ordered | Sort-Object Sec -Descending | Select-Object -First 3 |
    ForEach-Object { "$($_.Script) $($_.Sec)s" }) -join ', '

if ($failed.Count -gt 0) {
    "FAIL: $($failed.Count)/$($ordered.Count) scripts failed in ${elapsed}s: " +
        (@($failed | ForEach-Object { "$($_.Script) (exit $($_.Exit))" }) -join ', ')
    "slowest: $slowest"
    exit 1
}

"PASS: $($ordered.Count)/$($ordered.Count) scripts in ${elapsed}s (jobs=$Jobs; slowest: $slowest)"
exit 0
