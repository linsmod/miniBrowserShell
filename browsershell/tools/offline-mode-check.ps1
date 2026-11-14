# tools/offline-mode-check.ps1 - the view backend switch: env, persisted pref.
#
# AGB_SHELL_OFFLINE=1 (or the saved "engine=offline" preference, which is what the
# settings page and the app menu write) replaces every tab's control with a plain
# child window: no miniblink, nothing loads. The shell's tab / chrome / focus /
# address-field path still runs, which is the development mode for UI work such
# as the offscreen address field (issues/ui-edit-focus-deadlock.md).
#
# Cases:
#   1. env switch on -> offline view, shell alive.
#   2. saved engine=offline, no env -> offline view (the setting survives a restart).
#   3. saved engine=engine -> no offline view, real engine path boots.
#
# Headless: hidden shell, a local page URL, no desktop input.
#
#   pwsh -File tools\offline-mode-check.ps1
param(
    [int]$AliveMs = 3000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = Join-Path $root 'build-msvc\Release\shell.log'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

function Run-Case([string]$name, [string]$prefs, [switch]$envSwitch) {
    $work = Join-Path $env:TEMP ('mb-fake-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    $profile = Join-Path $work 'profile'
    New-Item -ItemType Directory -Force $profile | Out-Null

    $page = Join-Path $work 'page.html'
    '<!DOCTYPE html><html><body>offline mode</body></html>' | Set-Content -Encoding UTF8 $page

    if ($prefs) { Set-Content -Encoding ASCII (Join-Path $profile 'prefs.txt') $prefs }

    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    if ($envSwitch) { $env:AGB_SHELL_OFFLINE = '1' }
    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', $profile,
                        ('file:///' + ($page -replace '\\', '/'))) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden

    try {
        Start-Sleep -Milliseconds $AliveMs

        $lines = @()
        if (Test-Path $log) {
            $lines = @(Get-Content $log | Select-Object -Skip $before |
                Where-Object { $_ -match "pid=$($shell.Id)" })
        }

        $alive = -not $shell.HasExited
        $offline = @($lines | Where-Object { $_ -match 'offline view hwnd=' })
        $created = @($lines | Where-Object { $_ -match 'tab create index=' })
        $crash = Get-ChildItem (Join-Path $work 'agb_crash*.txt') -ErrorAction SilentlyContinue

        if (-not $alive) {
            "FAIL ${name}: the shell exited with $($shell.ExitCode)"
            $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
            return $false
        }
        if ($crash) {
            "FAIL ${name}: crashed"
            Get-Content $crash.FullName | Select-Object -First 10
            return $false
        }

        return [pscustomobject]@{
            Name = $name
            Offline = $offline.Count
            Tabs = $created.Count
        }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN -ErrorAction SilentlyContinue
        Remove-Item Env:AGB_SHELL_OFFLINE -ErrorAction SilentlyContinue
        Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    }
}

$problems = @()

$one = Run-Case 'env switch' '' -envSwitch
if (-not $one) { exit 1 }
if ($one.Offline -lt 1) { $problems += 'env switch: no offline view was created' }

$two = Run-Case 'saved engine=offline' "engine=offline`n"
if (-not $two) { exit 1 }
if ($two.Offline -lt 1) { $problems += 'saved engine=offline: no offline view was created' }

$three = Run-Case 'saved engine=engine' "engine=engine`n"
if (-not $three) { exit 1 }
if ($three.Offline -ne 0) { $problems += 'saved engine=engine: an offline view was created' }
if ($three.Tabs -lt 1) { $problems += 'saved engine=engine: no tab was created' }

"env switch: $($one.Offline) offline view(s)"
"saved engine=offline: $($two.Offline) offline view(s)"
"saved engine=engine: $($three.Offline) offline view(s), $($three.Tabs) tab(s)"

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the engine switch works from the env and from the saved preference'
exit 0
