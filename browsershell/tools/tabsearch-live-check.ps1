# tools/tabsearch-live-check.ps1 - the open tab search list follows new tabs.
#
# Regression: the popup was filled once when it opened and never updated, so a
# tab opened (or closed, or retitled) while it was up kept the old list - and
# activating a row could reach a slot that no longer held that tab. With many
# tabs the stale snapshot also fed the painter's text arena with pointers that
# did not match the rows.
#
# Headless: AGB_SHELL_HIDDEN keeps the layered popup off the desktop,
# AGB_TEST_TABSEARCH opens it at startup, AGB_TEST_EXTRA_TABS gives it three
# tabs to list, and AGB_TEST_NEW_TAB_MS opens a fourth through createTab() -
# the same path Ctrl+T uses.
#
#   pwsh -File tools\tabsearch-live-check.ps1
param(
    [int]$Timeout = 15000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-tslive-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><head><title>tab search live check</title></head><body>x</body></html>' |
    Set-Content -Encoding UTF8 $page

$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_TEST_TABSEARCH = '1'
$env:AGB_TEST_EXTRA_TABS = '2'
$env:AGB_TEST_NEW_TAB_MS = '1200'
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($page -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden

try {
    # Poll for the refresh line instead of waiting a fixed 4 s: in the parallel
    # suite (25 shells) a cold start plus the 1.2 s new-tab timer did not always
    # fit in that window, and the check failed only there. $Timeout bounds it.
    $deadline = [DateTime]::UtcNow.AddMilliseconds($Timeout)
    $lines = @()
    $openedCount = -1
    $wantCount = -1

    while ($true) {
        $lines = @()
        if (Test-Path $log) {
            $lines = @(Get-Content $log | Select-Object -Skip $before |
                Where-Object { $_ -match "pid=$($shell.Id)" })
        }

        # A title arriving after the popup opened legitimately refreshes the
        # same count (e.g. 3 -> 3); wait for the new tab's own refresh (N -> N+1).
        foreach ($line in $lines) {
            if ($openedCount -lt 0 -and $line -match 'tab search: open \(tabs=(\d+)') {
                $openedCount = [int]$Matches[1]
                $wantCount = $openedCount + 1
            }
        }
        if ($wantCount -gt 0 -and ($lines | Where-Object { $_ -match "tab search: refresh items=$wantCount\b" })) { break }
        if ($shell.HasExited) { break }
        if ([DateTime]::UtcNow -ge $deadline) { break }

        Start-Sleep -Milliseconds 100
    }

    $openLine = $null
    $refreshLine = $null
    foreach ($line in $lines) {
        if (-not $openLine -and $line -match 'tab search: open \(tabs=(\d+)') { $openLine = $line }
    }
    if ($wantCount -gt 0) {
        foreach ($line in $lines) {
            if ($line -match "tab search: refresh items=$wantCount\b") { $refreshLine = $line; break }
        }
    }

    if (-not $openLine) {
        'FAIL: the popup never opened'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }
    if (-not $refreshLine) {
        'FAIL: the list never refreshed to include the new tab'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }

    $refreshCount = $wantCount

    if ($refreshCount -ne $openedCount + 1) {
        "FAIL: the popup listed $openedCount tabs at open, then $refreshCount after one more"
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }

    "tab search: opened with $openedCount tabs, refreshed to $refreshCount"
    'PASS: the open tab list follows tabs created while it is up'
    exit 0
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_TABSEARCH, Env:AGB_TEST_EXTRA_TABS, Env:AGB_TEST_NEW_TAB_MS -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
