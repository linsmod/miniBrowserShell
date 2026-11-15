# tools/page-input-check.ps1 - the shell forwards pointer and key input to the page.
#
# B7 P2 makes the shell the only window: the page becomes a layer, so the view
# stops receiving Win32 messages and has to be handed the events
# (agave_webview_input_mouse / _key / _ime, ABI 3). Until MiniShellViewHost is
# removed (P2b.3) that path is only reachable through AGB_TEST_PAGE_INPUT; this
# check drives it with AGB_TEST_PAGE_CLICK, which posts a click at the content
# area's centre plus one WM_CHAR per character of AGB_TEST_PAGE_KEYS to the shell
# window - exactly what a real pointer and keyboard deliver once the page has no
# window of its own.
#
# The page reports what its own listeners saw back through the host route
# ("host:report:pageinput|..."), so a pass means the event reached the document,
# not just the adapter.
#
#   pwsh -File tools\page-input-check.ps1
param(
    [int]$Timeout = 15000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-pageinput-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
@'
<!DOCTYPE html>
<html><head><title>page input check</title></head>
<body style="margin:0;height:100vh">
<div style="width:100%;height:100%">page</div>
<script>
function report(text) {
  if (window.agavePostMessage) window.agavePostMessage('host:report:pageinput|' + text);
}
document.addEventListener('click', function (e) { report('click ' + e.clientX + ',' + e.clientY); });
document.addEventListener('keydown', function (e) { report('keydown ' + e.keyCode); });
document.addEventListener('keypress', function (e) { report('keypress ' + e.charCode); });
</script>
</body></html>
'@ | Set-Content -Encoding UTF8 $page

$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_TEST_PAGE_INPUT = '1'
$env:AGB_TEST_PAGE_CLICK = '1'
$env:AGB_TEST_PAGE_KEYS = 'ab'
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($page -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden

$problems = @()

function Read-New {
    if (-not (Test-Path $log)) { return @() }
    return @(Get-Content $log | Select-Object -Skip $before |
        Where-Object { $_ -match "pid=$($shell.Id)" })
}

function Wait-Log {
    param([string]$Pattern, [int]$TimeoutMs = $Timeout)
    $deadline = (Get-Date).AddMilliseconds($TimeoutMs)
    while ((Get-Date) -lt $deadline) {
        if (@(Read-New | Where-Object { $_ -match $Pattern }).Count -gt 0) { return $true }
        if ($shell.HasExited) { break }
        Start-Sleep -Milliseconds 100
    }
    return $false
}

try {
    # Both proofs: the adapter forwarded, and the document's own listener fired.
    $null = Wait-Log 'page input landed: click'
    $null = Wait-Log 'page input landed: keypress'

    $lines = Read-New
    $text = $lines -join "`n"

    if ($shell.HasExited) {
        $problems += "the shell exited (code $($shell.ExitCode))"
    }

    if ($text -notmatch 'test: page click at (\d+),(\d+)') {
        $problems += 'the headless click hook never ran'
    }

    if ($text -notmatch 'page input: mouse msg=0x201') {
        $problems += 'the mouse press was not forwarded to the view'
    }
    if ($text -notmatch 'page input: mouse msg=0x200') {
        $problems += 'the mouse move was not forwarded to the view'
    }
    if ($text -notmatch 'page input: key msg=0x102') {
        $problems += 'the typed characters were not forwarded to the view'
    }

    if ($text -notmatch 'page input landed: click (\d+),(\d+)') {
        $problems += 'the page never saw the click'
    } else {
        $cx = [int]$Matches[1]
        $cy = [int]$Matches[2]
        if ($cx -le 0 -or $cy -le 0) {
            $problems += "the click arrived at page-local $cx,$cy (expected inside the page)"
        }
    }

    if ($text -notmatch 'page input landed: keypress 97') {
        $problems += "the page never saw the typed 'a'"
    }

    $crash = Get-ChildItem $work -Filter 'agb_crash*.txt' -ErrorAction SilentlyContinue
    if ($crash) { $problems += "crashed: $($crash[0].Name)" }

    $click = @($lines | Where-Object { $_ -match 'page input landed: click' } | Select-Object -Last 1)
    $key = @($lines | Where-Object { $_ -match 'page input landed: keypress' } | Select-Object -Last 1)
    "page input: forward=$(($lines | Where-Object { $_ -match 'page input: (mouse|key) ' }).Count) landed=$(($click.Count + $key.Count))"
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_PAGE_INPUT, Env:AGB_TEST_PAGE_CLICK,
        Env:AGB_TEST_PAGE_KEYS -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: a click and typed keys posted to the shell window reach the page through the view input entries'
exit 0
