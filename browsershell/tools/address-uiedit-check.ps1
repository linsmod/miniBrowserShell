# tools/address-uiedit-check.ps1 - the offscreen address field (B2.4), fake engine.
#
# AGB_SHELL_UI_EDIT=1 moves the address pill onto UiTextEdit: the native EDIT is
# hidden, the shell keeps the keyboard, and WM_CHAR/WM_KEYDOWN are forwarded into
# the field (typing, arrows, Enter = submit, Esc = cancel); clicking the pill
# places the caret and dragging selects. With the real engine that focus handover
# still wedges a hidden shell (issues/ui-edit-focus-deadlock.md), so this check
# runs on the fake engine: the UI path is identical, nothing loads.
#
# Cases:
#   1. type a URL (the activation selected the old one) + Enter -> it replaces
#      the address and reaches navigateActive().
#   2. click the right end of the pill first, then type "Z" + Enter -> the caret
#      the click placed is used, so the old URL stays and "Z" is appended.
#
# Typing/clicking is posted as window messages (no desktop input).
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

function Run-Case([string]$name, [string]$typed, [switch]$click, [string]$compose = '') {
    $work = Join-Path $env:TEMP ('mb-uiedit-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Force $work | Out-Null

    $first = Join-Path $work 'a.html'
    $second = Join-Path $work 'b.html'
    '<!DOCTYPE html><html><head><title>first</title></head><body>one</body></html>' | Set-Content -Encoding UTF8 $first
    '<!DOCTYPE html><html><head><title>second</title></head><body>two</body></html>' | Set-Content -Encoding UTF8 $second

    if ($typed -eq '<second>') { $typed = 'file:///' + ($second -replace '\\', '/') }
    $startUrl = 'file:///' + ($first -replace '\\', '/')

    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_SHELL_NO_ENGINE = '1'
    $env:AGB_SHELL_UI_EDIT = '1'
    if ($typed) { $env:AGB_TEST_UI_EDIT = $typed }
    if ($compose) { $env:AGB_TEST_UI_EDIT_COMPOSE = $compose }
    if ($click) { $env:AGB_TEST_UI_EDIT_CLICK = '1' }

    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', (Join-Path $work 'profile'), $startUrl) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden

    try {
        Start-Sleep -Milliseconds $WaitMs

        $lines = @()
        if (Test-Path $log) {
            $lines = @(Get-Content $log | Select-Object -Skip $before)
        }

        $alive = -not $shell.HasExited
        $submitted = @($lines | Where-Object { $_ -match 'address ui-edit submit: ' })
        $crash = Get-ChildItem (Join-Path $work 'agb_crash*.txt') -ErrorAction SilentlyContinue

        if (-not $alive) { throw "${name}: the shell exited with $($shell.ExitCode)" }
        if ($crash) { throw "${name}: the address field crashed the shell" }
        if ($submitted.Count -eq 0) { throw "${name}: Enter did not submit the typed address" }

        $text = ($submitted[-1] -replace '.*address ui-edit submit: ', '') -replace ' \(pid=\d+\)$', ''

        return [pscustomobject]@{
            Name = $name
            Text = $text
            StartUrl = $startUrl
            Typed = $typed
            Lines = $lines
        }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NO_ENGINE, Env:AGB_SHELL_UI_EDIT, Env:AGB_TEST_UI_EDIT, Env:AGB_TEST_UI_EDIT_CLICK, Env:AGB_TEST_UI_EDIT_COMPOSE -ErrorAction SilentlyContinue
        Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    }
}

$problems = @()

try {
    $typedCase = Run-Case 'typed' '<second>'
} catch {
    "FAIL: $_"
    exit 1
}

if ($typedCase.Text -ne $typedCase.Typed) {
    $problems += "typed: submitted '$($typedCase.Text)' instead of '$($typedCase.Typed)'"
}
if (@($typedCase.Lines | Where-Object { $_ -match 'navigate \(enter\) url=' }).Count -eq 0) {
    $problems += 'typed: the submitted text did not reach navigateActive()'
}

try {
    $clickCase = Run-Case 'click' 'Z' -click
} catch {
    "FAIL: $_"
    exit 1
}

if ($clickCase.Text -ne ($clickCase.StartUrl + 'Z')) {
    $problems += "click: submitted '$($clickCase.Text)' instead of '<start>Z'"
}

try {
    $imeCase = Run-Case 'ime' '' -compose 'abc'
} catch {
    "FAIL: $_"
    exit 1
}

if ($imeCase.Text -ne 'abc') {
    $problems += "ime: the committed composition submitted '$($imeCase.Text)' instead of 'abc'"
}

"typed: '$($typedCase.Text)'"
"click: '$($clickCase.Text)'"
"ime:   '$($imeCase.Text)'"

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    $typedCase.Lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
    exit 1
}

'PASS: typing and clicking in the offscreen address field reach navigation'
exit 0
