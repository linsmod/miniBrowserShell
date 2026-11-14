# tools/fake-engine-check.ps1 - the page engine switch: env, persisted pref.
#
# AGB_SHELL_NO_ENGINE=1 (or the saved "engine=fake" preference, which is what the
# settings page and the app menu write) replaces every tab's control with a plain
# child window: no miniblink, nothing loads. The shell's tab / chrome / focus /
# address-field path still runs, which is the development mode for UI work such
# as the offscreen address field (issues/ui-edit-focus-deadlock.md).
#
# Cases:
#   1. env switch on -> fake view, shell alive.
#   2. saved engine=fake, no env -> fake view (the setting survives a restart).
#   3. saved engine=miniblink -> no fake view, real engine path boots.
#
# Headless: hidden shell, a local page URL, no desktop input.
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

function Run-Case([string]$name, [string]$prefs, [switch]$envSwitch) {
    $work = Join-Path $env:TEMP ('mb-fake-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    $profile = Join-Path $work 'profile'
    New-Item -ItemType Directory -Force $profile | Out-Null

    $page = Join-Path $work 'page.html'
    '<!DOCTYPE html><html><body>fake engine</body></html>' | Set-Content -Encoding UTF8 $page

    if ($prefs) { Set-Content -Encoding ASCII (Join-Path $profile 'prefs.txt') $prefs }

    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    if ($envSwitch) { $env:AGB_SHELL_NO_ENGINE = '1' }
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
        $fake = @($lines | Where-Object { $_ -match 'fake view hwnd=' })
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
            Fake = $fake.Count
            Tabs = $created.Count
        }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN -ErrorAction SilentlyContinue
        Remove-Item Env:AGB_SHELL_NO_ENGINE -ErrorAction SilentlyContinue
        Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    }
}

$problems = @()

$one = Run-Case 'env switch' '' -envSwitch
if (-not $one) { exit 1 }
if ($one.Fake -lt 1) { $problems += 'env switch: no fake view was created' }

$two = Run-Case 'saved engine=fake' "engine=fake`n"
if (-not $two) { exit 1 }
if ($two.Fake -lt 1) { $problems += 'saved engine=fake: no fake view was created' }

$three = Run-Case 'saved engine=miniblink' "engine=miniblink`n"
if (-not $three) { exit 1 }
if ($three.Fake -ne 0) { $problems += 'saved engine=miniblink: a fake view was created' }
if ($three.Tabs -lt 1) { $problems += 'saved engine=miniblink: no tab was created' }

"env switch: $($one.Fake) fake view(s)"
"saved engine=fake: $($two.Fake) fake view(s)"
"saved engine=miniblink: $($three.Fake) fake view(s), $($three.Tabs) tab(s)"

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the engine switch works from the env and from the saved preference'
exit 0
