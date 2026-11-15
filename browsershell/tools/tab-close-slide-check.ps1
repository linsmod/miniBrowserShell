# tools/tab-close-slide-check.ps1 - clicking a tab's X slides the row, so the
# next tab's X lands under the pointer; the widths re-flow only once the pointer
# leaves the tab strip.
#
# Headless: the real pointer is never touched. AGB_TEST_CLOSE_CHIP puts a
# synthetic cursor on the active tab's close chip before closing it, then
# AGB_TEST_CLOSE_TAB_MS' timer moves that cursor out of the strip and posts a
# mouse move, which is what ends the slide. Extra tabs keep the window alive.
#
#   pwsh -File tools\tab-close-slide-check.ps1
param(
    [int]$Timeout = 15000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-slide-check-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body>close slide check</body></html>' | Set-Content -Encoding UTF8 $page

$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_TEST_CLOSE_TAB_MS = '900'
$env:AGB_TEST_CLOSE_CHIP = '3'
$env:AGB_TEST_EXTRA_TABS = '3'
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($page -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden
$childId = $shell.Id

try {
    $deadline = (Get-Date).AddMilliseconds($Timeout)
    $lines = @()
    $all = @()

    while ((Get-Date) -lt $deadline) {
        if (Test-Path $log) {
            $all = @(Get-Content $log | Select-Object -Skip $before)
            $lines = @($all | Where-Object { $_ -match "pid=$childId" })
        }
        if (@($lines | Where-Object { $_ -match 'close slide: pointer left' }).Count -gt 0) { break }
        if ($shell.HasExited) { break }
        Start-Sleep -Milliseconds 150
    }

    $closed = @($all | Where-Object { $_ -match 'tab close index=' })
    $deferred = @($lines | Where-Object { $_ -match 'tab close: next tab .* collapsing' })
    $landed = @($lines | Where-Object { $_ -match 'close landed: active=(\d+) chip=\d+,\d+ cursor=\d+,\d+ hover_close=(\d+) hit=(\d+)' })
    $ended = @($lines | Where-Object { $_ -match 'close slide: pointer left' })

    if ($shell.HasExited) {
        "FAIL: the shell died during the close slide (exit $($shell.ExitCode))"
        exit 1
    }
    if ($closed.Count -lt 3) {
        "FAIL: the test closed only $($closed.Count) tabs"
        exit 1
    }
    if ($deferred.Count -lt 3) {
        'FAIL: the deferred close (next tab selected, old one collapsing) did not run three times'
        $lines | Select-Object -Last 12 | ForEach-Object { "  $_" }
        exit 1
    }

    # The point of the whole thing: after the animation the active tab's X is
    # under the pointer, so the same spot closes the next tab too.
    if ($landed.Count -lt 3) {
        "FAIL: only $($landed.Count) closes reported where the X landed (want 3)"
        $lines | Select-Object -Last 12 | ForEach-Object { "  $_" }
        exit 1
    }
    $bad = @($landed | Where-Object {
        $null = $_ -match 'active=(\d+) .*hover_close=(-?\d+) hit=(-?\d+)'
        ($Matches[1] -ne $Matches[2]) -or ($Matches[1] -ne $Matches[3])
    })
    if ($bad.Count -gt 0) {
        "FAIL: the X did not land under the pointer: $($bad[0])"
        exit 1
    }

    "three closes: next tab selected first, old one collapsing, X lands under the pointer"
    'PASS: closing the active tab hands the selection over before it disappears'
    exit 0
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_CLOSE_TAB_MS, Env:AGB_TEST_CLOSE_CHIP, Env:AGB_TEST_EXTRA_TABS -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

