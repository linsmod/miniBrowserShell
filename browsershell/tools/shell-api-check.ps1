# tools/shell-api-check.ps1 - the view-facing host table and the SQLite store.
#
# S1 of docs/task-shell-host-api.md: the shell hands every view a flat ShellHost
# table (data, resources, UI) and keeps history/bookmarks/session in
# <profile>/shell.db instead of rewriting whole text files.
#
# Cases, all headless (hidden shell, AGB_TEST_SHELL_API=1 runs the table once at
# startup):
#   1. a legacy profile (history.txt / bookmarks.txt / session.txt) is imported
#      into shell.db on first run; the table answers get/query/action.
#   2. the container key is read-only (a whole-blob write is the bug this
#      exists to prevent).
#   3. a second run reads the same rows back from the store (persistence), and
#      the navigation from run 1 is in the history.
#
#   pwsh -File tools\shell-api-check.ps1
param(
    [int]$AliveMs = 2500
)

$ErrorActionPreference = 'Stop'
$AliveMsDefault = $AliveMs
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-api-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
$profile = Join-Path $work 'profile'
New-Item -ItemType Directory -Force $profile | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body>shell api</body></html>' | Set-Content -Encoding UTF8 $page

# Legacy files, exactly the formats the pre-SQLite shell wrote.
'https://legacy.example/one' | Set-Content -Encoding UTF8 (Join-Path $profile 'history.txt')
"https://legacy.example/bm`tLegacy Bookmark" | Set-Content -Encoding UTF8 (Join-Path $profile 'bookmarks.txt')
'https://legacy.example/session' | Set-Content -Encoding UTF8 (Join-Path $profile 'session.txt')

function Run-Shell([string]$ProfileDir, [string]$Target, [string]$DownloadsDir,
                   [int]$AliveMs = $AliveMsDefault, [string]$Until,
                   [string]$HostAction,
                   [switch]$selfTest, [switch]$menu, [switch]$dialog, [switch]$appMenu) {
    if (-not $ProfileDir) { $ProfileDir = $profile }
    if (-not $Target) { $Target = 'file:///' + ($page -replace '\\', '/') }
    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    if ($DownloadsDir) { $env:AGB_TEST_DOWNLOADS_DIR = $DownloadsDir }
    if ($selfTest) { $env:AGB_TEST_SHELL_API = '1' }
    if ($menu) { $env:AGB_TEST_SHELL_MENU = '1' }
    if ($dialog) { $env:AGB_TEST_SHELL_DIALOG = '1' }
    if ($appMenu) { $env:AGB_TEST_APP_MENU = '1' }
    if ($HostAction) { $env:AGB_TEST_HOST_ACTION = $HostAction }
    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', $ProfileDir, $Target) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden

    try {
        if ($Until) {
            # Stop as soon as the line under test is there: a fixed sleep made
            # this script the slowest one in tools/.
            $deadline = (Get-Date).AddMilliseconds([Math]::Max($AliveMs, 8000))
            while ((Get-Date) -lt $deadline -and -not $shell.HasExited) {
                if ((Test-Path $log) -and
                    (Get-Content $log -Tail 300 |
                        Where-Object { $_ -match "pid=$($shell.Id)" -and $_ -match $Until })) {
                    break
                }
                Start-Sleep -Milliseconds 120
            }
            $alive = -not $shell.HasExited
        } else {
            Start-Sleep -Milliseconds $AliveMs
            $alive = -not $shell.HasExited
        }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_SHELL_API, Env:AGB_TEST_SHELL_MENU,
            Env:AGB_TEST_SHELL_DIALOG, Env:AGB_TEST_APP_MENU,
            Env:AGB_TEST_DOWNLOADS_DIR, Env:AGB_TEST_HOST_ACTION -ErrorAction SilentlyContinue
    }

    $lines = @()
    if (Test-Path $log) {
        $lines = @(Get-Content $log | Select-Object -Skip $before |
            Where-Object { $_ -match "pid=$($shell.Id)" })
    }

    return [pscustomobject]@{ Alive = $alive; Lines = $lines }
}

$problems = @()

$one = Run-Shell -selfTest -Until 'shell-api: popup error'
if (-not $one.Alive) { $problems += 'first run: the shell exited' }

$text = ($one.Lines -join "`n")

if ($text -notmatch 'store: imported 1 legacy history entries') {
    $problems += 'first run: the legacy history was not imported'
}
if ($text -notmatch 'shell-api: get theme -> \d+ "') {
    $problems += 'first run: the table did not answer settings.theme'
}
if ($text -notmatch 'shell-api: set container \(should be read-only\) -> -2') {
    $problems += 'first run: writing the settings container was not refused'
}
if ($text -notmatch 'shell-api: query history -> \d+ \[.*legacy\.example/one') {
    $problems += 'first run: history query did not return the imported entry'
}
if ($text -notmatch 'shell-api: query bookmarks -> \d+') {
    $problems += 'first run: bookmarks query failed'
}
if ($text -notmatch 'shell-api: action session\.save -> 0') {
    $problems += 'first run: session.save failed'
}
if ($text -notmatch 'shell-api: res settings\.html -> [1-9]\d+') {
    $problems += 'first run: res() did not return the settings page blob'
}
if ($text -notmatch 'shell-api: res downloads\.html -> [1-9]\d+') {
    $problems += 'first run: res() did not return the downloads page blob'
}
if ($text -notmatch 'shell-api: query downloads -> 2 \[\]') {
    $problems += 'first run: the download list is not served empty'
}
if ($text -notmatch 'shell-api: panel downloads -> 0') {
    $problems += 'first run: panel(SHELL_PANEL_DOWNLOADS) failed'
}
if ($text -notmatch 'shell-api: popup error -> 0') {
    $problems += 'first run: popup() failed'
}
if ($text -notmatch 'shell-api: downloads page actions=1') {
    $problems += 'first run: the downloads page has no action helper'
}
if (-not (Test-Path (Join-Path $profile 'shell.db'))) {
    $problems += 'first run: shell.db was not created'
}

$two = Run-Shell -Until 'bookmarks: 1 loaded from the store'
if (-not $two.Alive) { $problems += 'second run: the shell exited' }

$text2 = ($two.Lines -join "`n")

if ($text2 -notmatch 'history: \d+ loaded from the store') {
    $problems += 'second run: history was not loaded from the store'
}
if ($text2 -notmatch 'bookmarks: 1 loaded from the store') {
    $problems += 'second run: the bookmark did not survive the restart'
}

# The host menu is asynchronous: showing it must return before it is dismissed.
$three = Run-Shell -menu -Until 'test: menu done'
if (-not $three.Alive) { $problems += 'menu run: the shell exited' }
$text3 = ($three.Lines -join "`n")
if ($text3 -notmatch 'test: menu show -> 0') { $problems += 'menu: the host menu was not shown' }
if ($text3 -notmatch 'test: after show') { $problems += 'menu: showing the menu blocked the caller' }
if ($text3 -notmatch 'test: menu done id=0') { $problems += 'menu: the completion never ran' }
if ($text3 -notmatch 'host menu: \d+ items, 1 submenus') {
    $problems += 'menu: the submenu was not built'
}
if ($text3 -notmatch '(?s)test: after show.*test: menu done') {
    $problems += 'menu: the completion ran before the show call returned (still modal?)'
}

# The dialog surface follows the same rule (and reports cancellation as NULL).
$four = Run-Shell -dialog -Until 'test: dialog done'
if (-not $four.Alive) { $problems += 'dialog run: the shell exited' }
$text4 = ($four.Lines -join "`n")
if ($text4 -notmatch 'test: dialog show -> 0') { $problems += 'dialog: the dialog was not shown' }
if ($text4 -notmatch 'test: after dialog show') { $problems += 'dialog: showing the dialog blocked the caller' }
if ($text4 -notmatch 'test: dialog done text=\(cancelled\)') {
    $problems += 'dialog: cancelling did not deliver NULL to the completion'
}
if ($text4 -notmatch '(?s)test: after dialog show.*test: dialog done') {
    $problems += 'dialog: the completion ran before the show call returned'
}

# The shell's own app menu uses the same async host (no nested loop).
$five = Run-Shell -appMenu -Until 'app menu choice'
if (-not $five.Alive) { $problems += 'app menu run: the shell exited' }
$text5 = ($five.Lines -join "`n")
if ($text5 -notmatch 'app menu open') { $problems += 'app menu: never opened' }
if ($text5 -notmatch 'test: after app menu') { $problems += 'app menu: opening it blocked the caller' }
if ($text5 -notmatch 'app menu choice=0') { $problems += 'app menu: the choice never arrived' }
if ($text5 -notmatch '(?s)test: after app menu.*app menu choice') {
    $problems += 'app menu: the choice ran before the open call returned'
}

# Downloads: the list is in <profile>/shell.db and survives a restart. The
# self-test runs before a download finishes, so a second run over the same
# profile is the one that asks the store.
$port = Get-Random -Minimum 21000 -Maximum 30000
$dlProfile = Join-Path $work 'dl-profile'
New-Item -ItemType Directory -Force $dlProfile | Out-Null
$dlDir = Join-Path $work 'downloads'
$server = Start-Process -FilePath 'pwsh' -ArgumentList @('-NoProfile', '-File',
    (Join-Path $root 'tools\dlserver.ps1'), '-Port', "$port", '-Seconds', '30') `
    -PassThru -WindowStyle Hidden

try {
    Start-Sleep -Milliseconds 800

    $d1 = Run-Shell -ProfileDir $dlProfile -DownloadsDir $dlDir -AliveMs 9000 `
        -Until 'downloads: finish' `
        -Target "http://127.0.0.1:$port/file.bin"
    if (-not $d1.Alive) { $problems += 'download run: the shell exited' }

    $d2 = Run-Shell -ProfileDir $dlProfile -DownloadsDir $dlDir -selfTest -Until 'shell-api: popup error'
    $text6 = ($d2.Lines -join "`n")
    if ($text6 -notmatch 'downloads: 1 loaded from the store \(0 interrupted\)') {
        $problems += 'downloads: the finished job was not loaded from the store'
    }
    if ($text6 -notmatch "shell-api: query downloads -> \d+ \[\{\`"id\`":\d+,\`"state\`":2,\`"url\`":\`"http://127\.0\.0\.1:$port/file\.bin\`"") {
        $problems += 'downloads: the restarted query did not show the finished job'
    }

    # The page->shell action route (S4's first slice). The row was loaded from
    # the store, so it has no live view to cancel: UNSUPPORTED is the honest
    # answer, and the route itself is what this checks.
    $d3 = Run-Shell -ProfileDir $dlProfile -DownloadsDir $dlDir `
        -HostAction 'downloads.cancel|{"id":1}' -Until 'host action:'
    $text8 = ($d3.Lines -join "`n")
    if ($text8 -notmatch 'host action: downloads\.cancel -> -5') {
        $problems += 'host action: the page route did not reach the downloads action'
    }

    # A job still running when the process dies cannot be resumed: the next run
    # must say interrupted instead of a permanent "Downloading".
    $slowProfile = Join-Path $work 'slow-profile'
    New-Item -ItemType Directory -Force $slowProfile | Out-Null
    $d3 = Run-Shell -ProfileDir $slowProfile -DownloadsDir (Join-Path $work 'downloads-slow') `
        -AliveMs 1500 -Target "http://127.0.0.1:$port/slow.bin"
    if (-not $d3.Alive) { $problems += 'slow download run: the shell exited' }

    $d4 = Run-Shell -ProfileDir $slowProfile -DownloadsDir (Join-Path $work 'downloads-slow') -selfTest -Until 'shell-api: popup error'
    $text7 = ($d4.Lines -join "`n")
    if ($text7 -notmatch 'downloads: 1 loaded from the store \(1 interrupted\)') {
        $problems += 'downloads: the killed job was not marked interrupted'
    }
    if ($text7 -notmatch '"state":5') {
        $problems += 'downloads: the interrupted job was not reported as state 5'
    }
} finally {
    if (-not $server.HasExited) {
        Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue
    }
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

'PASS: the host table answers data queries, refuses container writes, and the store survives a restart'
exit 0
