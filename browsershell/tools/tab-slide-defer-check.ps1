# tools/tab-slide-defer-check.ps1 - a pointer leave during the close/slide
# animation must not re-flow the row halfway through it: the leave is deferred
# until the strip's geometry animation finishes, then the unfreeze re-flow runs.
#
# Headless: the real pointer is never touched. AGB_TEST_CLOSE_TAB_MS fires the
# close, AGB_TEST_SLIDE_LEAVE_MS (40 ms) moves the synthetic cursor out while the
# 150 ms close animation is still running, and the timer tick that finishes the
# close performs the pending relayout.
#
#   pwsh -File tools\tab-slide-defer-check.ps1
param(
    [int]$Timeout = 10000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-slide-defer-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body>close slide defer check</body></html>' | Set-Content -Encoding UTF8 $page

$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_TEST_CLOSE_TAB_MS = '300'
$env:AGB_TEST_CLOSE_CHIP = '1'
$env:AGB_TEST_SLIDE_LEAVE_MS = '40'
$env:AGB_TEST_EXTRA_TABS = '2'
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($page -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden

try {
    $deadline = (Get-Date).AddMilliseconds($Timeout)
    $lines = @()

    while ((Get-Date) -lt $deadline) {
        if (Test-Path $log) {
            $all = @(Get-Content $log | Select-Object -Skip $before)
            $lines = @($all | Where-Object { $_ -match "pid=$($shell.Id)" })
        }
        if (@($lines | Where-Object { $_ -match 'close slide: animation settled, relayout with 200 ms hold' }).Count -gt 0) { break }
        if ($shell.HasExited) { break }
        Start-Sleep -Milliseconds 100
    }

    if ($shell.HasExited) {
        "FAIL: the shell died during the close slide (exit $($shell.ExitCode))"
        $lines | Select-Object -Last 15 | ForEach-Object { "  $_" }
        exit 1
    }

    $leaveAt = -1
    $deferAt = -1
    $closeAt = -1
    $relayoutAt = -1
    for ($i = 0; $i -lt $lines.Count; ++$i) {
        $line = $lines[$i]
        if ($leaveAt -lt 0 -and $line -match 'test: fake cursor leaves the tab strip') { $leaveAt = $i }
        if ($deferAt -lt 0 -and $line -match 'close slide: pointer left during animation, defer relayout') { $deferAt = $i }
        if ($closeAt -lt 0 -and $line -match 'tab close index=') { $closeAt = $i }
        if ($relayoutAt -lt 0 -and $line -match 'close slide: animation settled, relayout with 200 ms hold') { $relayoutAt = $i }
    }

    if ($leaveAt -lt 0) { 'FAIL: the synthetic cursor never left the tab strip'; $lines | Select-Object -Last 15 | ForEach-Object { "  $_" }; exit 1 }
    if ($deferAt -lt 0) { 'FAIL: the leave during the animation was not deferred'; $lines | Select-Object -Last 15 | ForEach-Object { "  $_" }; exit 1 }
    if ($relayoutAt -lt 0) { 'FAIL: the deferred relayout never ran'; $lines | Select-Object -Last 15 | ForEach-Object { "  $_" }; exit 1 }
    if ($closeAt -lt 0 -or $deferAt -gt $closeAt -or $closeAt -gt $relayoutAt) {
        "FAIL: wrong order leave=$leaveAt defer=$deferAt close=$closeAt relayout=$relayoutAt (want leave < defer < close < relayout)"
        $lines | Select-Object -Last 15 | ForEach-Object { "  $_" }
        exit 1
    }

    'pointer leave deferred during the close animation, unfreeze reflow holds 200 ms inside its animation, then moves after the tab was removed'
    'PASS: a leave during the slide does not retarget the close animation'
    exit 0
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_CLOSE_TAB_MS, Env:AGB_TEST_CLOSE_CHIP, Env:AGB_TEST_SLIDE_LEAVE_MS, Env:AGB_TEST_EXTRA_TABS -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}