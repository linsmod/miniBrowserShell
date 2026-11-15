# tools/backend-abi-check.ps1 - a backend built for an older ABI is refused.
#
# The crash this locks (2026-11-15): agaveengine.dll was still built against
# ABI 1 (45 table entries), while the shell had grown a 46th (set_host). The
# first tab called entry 46 of the shorter table and the process died inside
# agave_webview_set_host with an ACCESS_VIOLATION before anything was painted.
#
# tools/backend-abi/old_abi.c is exactly that DLL: a 45-entry table that reports
# abi_version 1. The loader must read the version, refuse the module, say why and
# fall back to the built-in engine, and the shell must keep working afterwards.
#
# Headless: hidden window, no desktop interaction. Needs vcvars64.bat to compile
# the fake DLL; without it the check reports SKIP and exits 0.
#
#   pwsh -File tools\backend-abi-check.ps1

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }
$src = Join-Path $PSScriptRoot 'backend-abi\old_abi.c'
if (-not (Test-Path $src)) { throw "fake backend source not found: $src" }
$log = Join-Path $root 'build-msvc\Release\shell.log'

$vcvars = Get-ChildItem 'C:\Program Files\Microsoft Visual Studio',
    'C:\Program Files (x86)\Microsoft Visual Studio' `
    -Filter 'vcvars64.bat' -Recurse -ErrorAction SilentlyContinue |
    Select-Object -First 1
if (-not $vcvars) {
    'SKIP: vcvars64.bat not found, cannot build the ABI 1 test backend'
    exit 0
}

$work = Join-Path $env:TEMP ('mb-abi-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null
$dll = Join-Path $work 'oldabi.dll'
$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body>abi check</body></html>' | Set-Content -Encoding UTF8 $page
$problems = @()

try {
    # /I the adapter header: the fake table only needs the layout and the info
    # struct, and it must come from this tree so it can never drift.
    $include = Join-Path $root 'src'
    $build = cmd /c "`"$($vcvars.FullName)`" && cl /nologo /LD /O2 /W3 `"$src`" /I `"$include`" /Fe:`"$dll`" /Fo:`"$work\\`" 2>&1"
    if (-not (Test-Path $dll)) {
        'FAIL: could not build the ABI 1 test backend'
        $build | Select-Object -Last 8 | ForEach-Object { '   ' + $_ }
        exit 1
    }

    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_SHELL_BACKEND_DLL = $dll
    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                        ('file:///' + ($page -replace '\\', '/'))) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden
    try {
        Start-Sleep -Milliseconds 2000
        if ($shell.HasExited) { $problems += "the shell exited (code $($shell.ExitCode))" }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_BACKEND_DLL -ErrorAction SilentlyContinue
    }

    $lines = if (Test-Path $log) { Get-Content $log | Select-Object -Skip $before } else { @() }
    $mine = $lines | Where-Object { $_ -match "pid=$($shell.Id)" }
    $text = $mine -join "`n"

    if ($text -notmatch 'backend dll: .*abi=1') {
        $problems += 'the DLL was never loaded, so the version was not read'
    }
    if ($text -notmatch 'was built for abi 1, rebuild it for abi 2') {
        $problems += 'the old ABI was not reported'
    }
    if ($text -notmatch 'falling back to the built-in engine') {
        $problems += 'no fallback to the built-in engine'
    }
    if ($text -match 'backend dll: .*oldabi\.dll \(pid=') {
        $problems += 'the ABI 1 table was accepted'
    }
    if ($text -notmatch 'tab create index=\d+') {
        $problems += 'no tab was created after the fallback'
    }

    $crash = Get-ChildItem $work -Filter 'agb_crash*.txt' -ErrorAction SilentlyContinue
    if ($crash) { $problems += "crashed: $($crash[0].Name)" }
} finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: a backend built for ABI 1 is refused with a reason, and the shell falls back to its engine'
exit 0
