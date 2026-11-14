# tools/address-uiedit-check.ps1 - the offscreen address field (B2.4), fake engine.
#
# AGB_SHELL_UI_EDIT=1 moves the address pill onto UiTextEdit: the native EDIT is
# hidden, the shell keeps the keyboard, and WM_CHAR/WM_KEYDOWN are forwarded into
# the field (typing, arrows, Enter = submit, Esc = cancel). With the real engine
# that focus handover still wedges a hidden shell (issues/ui-edit-focus-deadlock.md),
# so this check runs it on the fake engine: the UI path is identical, nothing
# loads.
#
# Typing is posted as WM_CHAR (no desktop input); the shell logs the submit and
# the navigation it started.
#
#   pwsh -File tools\address-uiedit-check.ps1
param(
    [int]$WaitMs = 4000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = Join-Path $root 'build-msvc\Release\shell.log'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-uiedit-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$first = Join-Path $work 'a.html'
$second = Join-Path $work 'b.html'
'<!DOCTYPE html><html><head><title>first</title></head><body>one</body></html>' | Set-Content -Encoding UTF8 $first
'<!DOCTYPE html><html><head><title>second</title></head><body>two</body></html>' | Set-Content -Encoding UTF8 $second

$url = 'file:///' + ($second -replace '\\', '/')
$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_SHELL_NO_ENGINE = '1'
$env:AGB_SHELL_UI_EDIT = '1'
$env:AGB_TEST_UI_EDIT = $url
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($first -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden

try {
    Start-Sleep -Milliseconds $WaitMs

    $lines = @()
    if (Test-Path $log) {
        $lines = @(Get-Content $log | Select-Object -Skip $before)
    }

    $alive = -not $shell.HasExited
    $submitted = @($lines | Where-Object { $_ -match 'address ui-edit submit: ' })
    $navigated = @($lines | Where-Object { $_ -match 'navigate \(enter\) url=' })
    $crash = Get-ChildItem (Join-Path $work 'agb_crash*.txt') -ErrorAction SilentlyContinue

    if (-not $alive) {
        "FAIL: the shell exited with $($shell.ExitCode)"
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }
    if ($crash) {
        'FAIL: the address field crashed the shell'
        Get-Content $crash.FullName | Select-Object -First 10
        exit 1
    }
    if ($submitted.Count -eq 0) {
        'FAIL: Enter did not submit the typed address'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }
    if ($navigated.Count -eq 0 -or $navigated[-1] -notmatch [regex]::Escape($url)) {
        'FAIL: the submitted text did not reach navigateActive()'
        $lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
        exit 1
    }

    "submitted: $($submitted[-1].Trim())"
    "navigated: $($navigated[-1].Trim())"
    'PASS: typing into the offscreen address field reaches navigation'
    exit 0
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NO_ENGINE, Env:AGB_SHELL_UI_EDIT, Env:AGB_TEST_UI_EDIT -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
