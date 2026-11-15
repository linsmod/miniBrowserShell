# tools/newtab-slot-check.ps1 - a new tab goes to the right end of the strip.
#
# Closing a middle tab leaves a sparse slot, and "+" / Ctrl+T used to fill that
# hole, so the new tab appeared between its neighbours. AGB_TEST_CLOSE_TAB_MS
# closes the active tab (the startup tab at slot 0), then AGB_TEST_NEW_TAB_MS
# opens a tab through createTab() - the same call the button and the shortcut
# use - and the log must show it one past the rightmost slot. Headless: the
# window is never shown and no input is synthesized.
#
#   pwsh -File tools\newtab-slot-check.ps1
param(
    [int]$Timeout = 15000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-newtab-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body>new tab slot check</body></html>' | Set-Content -Encoding UTF8 $page

$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

# Four tabs: the startup tab stays active at slot 0 (extra-tabs hook keeps it),
# then slots 1-3. The close timer clears slot 0, leaving the hole the new tab
# must NOT reuse; the right end is slot 3, so the new tab belongs at slot 4.
$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_TEST_EXTRA_TABS = '3'
$env:AGB_TEST_CLOSE_TAB_MS = '700'
$env:AGB_TEST_NEW_TAB_MS = '1400'
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($page -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden

try {
    $null = $shell.WaitForExit(4000)

    $lines = @()
    if (Test-Path $log) {
        $lines = @(Get-Content $log | Select-Object -Skip $before |
            Where-Object { $_ -match "pid=$($shell.Id)" })
    }

    $closeAt = -1
    $newAt = -1
    for ($i = 0; $i -lt $lines.Count; ++$i) {
        if ($closeAt -lt 0 -and $lines[$i] -match 'test: closing the active tab') { $closeAt = $i }
        if ($newAt -lt 0 -and $lines[$i] -match 'test: opening a new tab') { $newAt = $i }
    }

    if ($closeAt -lt 0) {
        'FAIL: the close hook never ran'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }
    if ($newAt -lt 0 -or $newAt -lt $closeAt) {
        'FAIL: the new-tab hook never ran after the close'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }

    $newTab = @($lines | Select-Object -Skip $newAt |
        Where-Object { $_ -match 'tab create index=' } | Select-Object -First 1)

    if ($newTab.Count -eq 0) {
        'FAIL: the new tab was never created'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }
    if ($newTab[0] -notmatch 'tab create index=4 ') {
        'FAIL: the new tab went to slot ' +
            ($newTab[0] -replace '.*tab create index=(\d+).*', '$1') +
            ' instead of the right end (4)'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }

    "new tab after a leftmost close: $($newTab[0].Trim())"
    'PASS: a new tab is appended at the right end of the strip'
    exit 0
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_EXTRA_TABS, Env:AGB_TEST_CLOSE_TAB_MS, Env:AGB_TEST_NEW_TAB_MS -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
