# tools/context-menu-check.ps1 - the shell's context menus are non-modal now.
#
# The three context menus (tab strip, page, inspect) used to run
# uiMenuHostRun's nested loop. They now use the same async popup as the app
# menu: the call returns with the popup on screen and the choice arrives in the
# shell's message handling. This script proves the order "open -> after open ->
# choice" and that the chosen row still does its job.
#
# Headless: AGB_TEST_*_MENU opens a menu from the message loop and
# AGB_TEST_MENU_PICK=<id> picks a row inside it, so the real mouse is never
# touched (ui_menu_host runs the same session-click path a click takes).
#
#   pwsh -File tools\context-menu-check.ps1
param(
    [int]$AliveMs = 2500
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-menu-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
$profile = Join-Path $work 'profile'
New-Item -ItemType Directory -Force $profile | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body><a href="https://example.com/link">link</a></body></html>' |
    Set-Content -Encoding UTF8 $page
$target = 'file:///' + ($page -replace '\\', '/')

function Run-Shell([hashtable]$Env, [string]$Until, [int]$TimeoutMs = 8000) {
    $env:AGB_SHELL_HIDDEN = '1'
    foreach ($key in $Env.Keys) { Set-Item -Path ("Env:" + $key) -Value $Env[$key] }

    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', $profile, $target) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden

    try {
        $deadline = (Get-Date).AddMilliseconds([Math]::Max($TimeoutMs, $AliveMs))
        while ((Get-Date) -lt $deadline -and -not $shell.HasExited) {
            if ((Test-Path $log) -and
                (Get-Content $log -Tail 300 |
                    Where-Object { $_ -match "pid=$($shell.Id)" -and $_ -match $Until })) {
                break
            }
            Start-Sleep -Milliseconds 120
        }
        $alive = -not $shell.HasExited
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN -ErrorAction SilentlyContinue
        foreach ($key in $Env.Keys) { Remove-Item ("Env:" + $key) -ErrorAction SilentlyContinue }
    }

    $lines = @()
    if (Test-Path $log) {
        # Filter by pid over the recent tail: slicing by line count drops lines
        # when another (killed) run flushes into the same shared log.
        $lines = @(Get-Content $log -Tail 500 |
            Where-Object { $_ -match "pid=$($shell.Id)" })
    }

    return [pscustomobject]@{ Alive = $alive; Lines = $lines }
}

$problems = @()

# 1. Tab strip menu: Duplicate (52). The duplicate has to appear on the log,
#    and the "after open" line has to come before the choice.
$tab = Run-Shell -Until 'tab duplicate' -Env @{
    AGB_TEST_EXTRA_TABS = '2'; AGB_TEST_TAB_MENU = '0'; AGB_TEST_MENU_PICK = '52'
}
$text = ($tab.Lines -join "`n")
if ($text -notmatch 'tab menu open index=0') { $problems += 'tab menu: never opened' }
if ($text -notmatch 'test: after tab menu') { $problems += 'tab menu: opening it blocked the caller' }
if ($text -notmatch 'tab menu choice=52') { $problems += 'tab menu: the choice never arrived' }
if ($text -notmatch 'tab duplicate index=0') { $problems += 'tab menu: Duplicate did not run' }
if ($text -notmatch '(?s)test: after tab menu.*tab menu choice') {
    $problems += 'tab menu: the choice ran before the open call returned (still modal?)'
}

# 2. Page menu: Open link in new tab (5). The fake context uses the current
#    page's own URL as the "link", so the test stays offline.
$pageMenu = Run-Shell -Until 'tab create index=1' -Env @{
    AGB_TEST_PAGE_MENU = '1'; AGB_TEST_MENU_PICK = '5'
}
$text = ($pageMenu.Lines -join "`n")
if ($text -notmatch 'context menu open at 12,12 link=file:///') {
    $problems += 'page menu: never opened with the link context'
}
if ($text -notmatch 'test: after page menu') { $problems += 'page menu: opening it blocked the caller' }
if ($text -notmatch 'context menu at .* choice=5') { $problems += 'page menu: the choice never arrived' }
if ($text -notmatch 'tab create index=1 .*url=file:///.*page\.html') {
    $problems += 'page menu: "Open link in new tab" did not navigate'
}
if ($text -notmatch '(?s)test: after page menu.*context menu at .* choice=5') {
    $problems += 'page menu: the choice ran before the open call returned'
}

# 3. Inspect menu: Exit inspect (43).
$inspect = Run-Shell -Until 'inspect off' -Env @{
    AGB_TEST_INSPECT_MENU = '1'; AGB_TEST_MENU_PICK = '43'
}
$text = ($inspect.Lines -join "`n")
if ($text -notmatch 'inspect menu open') { $problems += 'inspect menu: never opened' }
if ($text -notmatch 'test: after inspect menu') { $problems += 'inspect menu: opening it blocked the caller' }
if ($text -notmatch 'inspect menu choice=43') { $problems += 'inspect menu: the choice never arrived' }
if ($text -notmatch 'inspect off \(menu\)') { $problems += 'inspect menu: Exit inspect did not stop it' }
if ($text -notmatch '(?s)test: after inspect menu.*inspect menu choice') {
    $problems += 'inspect menu: the choice ran before the open call returned'
}

$crash = Get-ChildItem $work -Filter 'agb_crash*.txt' -ErrorAction SilentlyContinue
if ($crash) {
    $problems += "crashed: $($crash[0].Name)"
    Get-Content $crash[0].FullName | Select-Object -First 12 | ForEach-Object { "  $_" }
}

Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the tab, page and inspect menus return immediately and their choices still run'
exit 0
