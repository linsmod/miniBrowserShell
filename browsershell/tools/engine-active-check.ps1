# tools/engine-active-check.ps1 - the UI names the engine that is actually used.
#
# Regression for the engine menu / About showing the *preference* instead of the
# backend serving pages: with a refused backend (e.g. an older ABI) the host
# falls back to the built-in engine, but the menu kept the refused row checked
# and printed its raw id on the Engine row while another engine rendered pages.
# The startup log also claimed the refused DLL was the view backend.
#
# Headless: hidden shell + AGB_TEST_APP_MENU (opens the app menu off-screen and
# cancels it), no desktop interaction.
#
#   pwsh -File tools\engine-active-check.ps1
param(
    [int]$AliveMs = 1800
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

function Run-Case([string]$name, [hashtable]$envVars) {
    $work = Join-Path $env:TEMP ('mb-engact-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    $profile = Join-Path $work 'profile'
    New-Item -ItemType Directory -Force $profile | Out-Null

    $page = Join-Path $work 'page.html'
    '<!DOCTYPE html><html><body>engine active check</body></html>' | Set-Content -Encoding UTF8 $page
    # Not a PE image: LoadLibrary fails with error 193, so the refusal path runs
    # without needing a compiler or a stale engine DLL.
    $bogus = Join-Path $work 'bogus.dll'
    'not a dll' | Set-Content -Encoding ASCII $bogus

    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_TEST_APP_MENU = '1'
    foreach ($key in $envVars.Keys) {
        Set-Item -Path "Env:$key" -Value ($envVars[$key].Replace('{BOGUS}', $bogus).Replace('{WORK}', $work))
    }
    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', $profile,
                        ('file:///' + ($page -replace '\\', '/'))) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden

    try {
        Start-Sleep -Milliseconds $AliveMs
        $alive = -not $shell.HasExited
        $lines = @()
        if (Test-Path $log) {
            $lines = @(Get-Content $log | Select-Object -Skip $before |
                Where-Object { $_ -match "pid=$($shell.Id)" })
        }
        return [pscustomobject]@{
            Name = $name
            Alive = $alive
            Lines = $lines
            Text = ($lines -join "`n")
        }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        foreach ($key in @('AGB_SHELL_HIDDEN', 'AGB_TEST_APP_MENU', 'AGB_SHELL_BACKEND_DLL',
                           'AGB_SHELL_BACKEND', 'AGB_SHELL_NULL')) {
            Remove-Item "Env:$key" -ErrorAction SilentlyContinue
        }
        Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    }
}

$problems = @()

# 1. A selected backend that cannot be loaded is refused; the built-in engine
#    does the work, and both the log and the menu say so.
$one = Run-Case 'refused backend' @{ AGB_SHELL_BACKEND_DLL = '{BOGUS}' }
if (-not $one.Alive) { $problems += 'refused backend: the shell exited' }
if ($one.Text -notmatch 'falling back to the built-in engine') {
    $problems += 'refused backend: no fallback to the built-in engine'
}
if ($one.Text -notmatch 'view backend: engine \(built-in, selected backend refused:') {
    $problems += 'refused backend: the startup log does not report the effective built-in engine'
}
if ($one.Text -notmatch 'engine menu: active=builtin check=builtin') {
    $problems += 'refused backend: the engine menu does not show the active built-in engine'
}
if ($one.Text -notmatch 'refused=cannot load the DLL') {
    $problems += 'refused backend: the menu does not explain the refused selection'
}

# 2. A backend DLL that loads keeps the check mark and the log on itself.
$two = Run-Case 'null backend' @{ AGB_SHELL_NULL = '1' }
if (-not $two.Alive) { $problems += 'null backend: the shell exited' }
if ($two.Text -notmatch 'view backend: null \(') {
    $problems += 'null backend: the startup log does not name the null backend'
}
if ($two.Text -notmatch 'engine menu: active=dll check=null pref=engine') {
    $problems += 'null backend: the engine menu does not check the null backend'
}
if ($two.Text -match 'refused=') {
    $problems += 'null backend: a refused backend was reported for a healthy load'
}

# 3. Plain built-in start: no fallback wording, built-in row checked.
$three = Run-Case 'built-in' @{}
if (-not $three.Alive) { $problems += 'built-in: the shell exited' }
if ($three.Text -notmatch 'view backend: engine \(built-in\) \(pid=') {
    $problems += 'built-in: the startup log does not name the built-in engine'
}
if ($three.Text -notmatch 'engine menu: active=builtin check=builtin pref=engine \(pid=') {
    $problems += 'built-in: the engine menu does not check the built-in engine'
}
if ($three.Text -match 'refused=') {
    $problems += 'built-in: a refusal was reported on a normal start'
}

"refused backend: log+menu name the built-in fallback"
"null backend:    log+menu name the null backend"
"built-in:        log+menu name the built-in engine"

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the engine menu and the startup log describe the backend actually serving pages'
exit 0