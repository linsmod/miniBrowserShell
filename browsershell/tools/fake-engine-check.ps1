# tools/fake-engine-check.ps1 - the shell boots and keeps running without the engine.
#
# AGB_SHELL_NO_ENGINE=1 replaces every tab's control with a plain child window
# (no miniblink, nothing loads). That is the development mode for UI work such as
# the offscreen address field: the real control's focus handover deadlocks with a
# hidden shell (see issues/ui-edit-focus-deadlock.md).
#
# Headless: hidden shell, a local page URL (never loaded), no desktop input.
#
#   pwsh -File tools\fake-engine-check.ps1
param(
    [int]$AliveMs = 3000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = Join-Path $root 'build-msvc\Release\shell.log'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-fake-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body>fake engine</body></html>' | Set-Content -Encoding UTF8 $page

$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_SHELL_NO_ENGINE = '1'
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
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
    $fake = @($lines | Where-Object { $_ -match 'fake view hwnd=' })
    $crash = Get-ChildItem (Join-Path $work 'agb_crash*.txt') -ErrorAction SilentlyContinue

    if (-not $alive) {
        "FAIL: the shell exited with $($shell.ExitCode) in fake-engine mode"
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }
    if ($fake.Count -eq 0) {
        'FAIL: no fake view was created'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }
    if ($crash) {
        'FAIL: fake-engine mode crashed'
        Get-Content $crash.FullName | Select-Object -First 10
        exit 1
    }

    "fake-engine shell alive after $AliveMs ms; $($fake.Count) fake view(s)"
    'PASS: the shell runs its UI without miniblink'
    exit 0
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NO_ENGINE -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
