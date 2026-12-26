# tools/agave-assets-check.ps1 - the agave backend refuses to run without its
# JS runtime scripts (prelude.js / polyfills.js / internal.js).
#
# libagave only prints "[agave] prelude.js not found" and keeps going; pages then
# lose the window event facade, listeners never fire and hover/input look broken
# while the engine still renders. agaveengine.dll's AgaveBackendInfo::check_deps
# now reports the missing script so the shell loader refuses the DLL and falls
# back to the built-in engine instead of exposing a half-dead backend.
#
# Checks:
#   1. the deployed Release payload carries non-empty prelude.js, polyfills.js
#      and internal.js (in Release\agave\ when that dir exists - libagave treats
#      it as authoritative - otherwise next to minishell.exe);
#   2. a host directory with no scripts is refused ("missing or empty
#      prelude.js"), and with prelude/polyfills present but internal.js missing
#      is still refused ("missing or empty internal.js");
#   3. a normal hidden run of the deployed Release backend loads without any
#      "[agave] ... not found / without the window prelude" warning.
#
# Headless throughout; SKIPs when agaveengine.dll is not deployed.
#   pwsh -File tools\agave-assets-check.ps1

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$release = Join-Path $root 'build-msvc\Release'
$exe = Join-Path $release 'minishell.exe'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }
$dll = Join-Path $release 'agaveengine.dll'
if (-not (Test-Path $dll)) {
    'SKIP: agaveengine.dll is not next to the exe, nothing to check'
    exit 0
}

$problems = @()
$scripts = @('prelude.js', 'polyfills.js', 'internal.js')
$agaveDir = Join-Path $release 'agave'
$hasAgaveDir = Test-Path -LiteralPath $agaveDir -PathType Container

# --- 1. deployed payload ------------------------------------------------
foreach ($name in $scripts) {
    $path = if ($hasAgaveDir) { Join-Path $agaveDir $name } else { Join-Path $release $name }
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        $problems += "deployed script missing: $path"
    } elseif ((Get-Item -LiteralPath $path).Length -le 0) {
        $problems += "deployed script is empty: $path"
    }
}

$envVarsToClear = 'AGB_PRELUDE', 'AGB_POLYFILLS', 'AGB_INTERNAL'
$savedEnv = @{}
foreach ($name in $envVarsToClear) {
    $savedEnv[$name] = [Environment]::GetEnvironmentVariable($name)
    Remove-Item "Env:$name" -ErrorAction SilentlyContinue
}

function Restore-CheckEnv {
    foreach ($name in $envVarsToClear) {
        if ($null -ne $savedEnv[$name] -and $savedEnv[$name] -ne '') {
            [Environment]::SetEnvironmentVariable($name, $savedEnv[$name])
        } else {
            Remove-Item "Env:$name" -ErrorAction SilentlyContinue
        }
    }
    foreach ($name in 'AGB_SHELL_HIDDEN', 'AGB_SHELL_BACKEND', 'AGB_LOG_FILE') {
        Remove-Item "Env:$name" -ErrorAction SilentlyContinue
    }
}

try {
    # --- 2. missing scripts are refused ----------------------------------
    $work = Join-Path $env:TEMP ('mb-agave-assets-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Force $work | Out-Null
    Copy-Item -LiteralPath $exe -Destination $work
    Copy-Item -LiteralPath $dll -Destination $work
    Copy-Item -LiteralPath (Join-Path $release 'antjsb.dll') -Destination $work

    function Invoke-MissingCase([string]$label, [string]$expect) {
        $log = Join-Path $work "shell-$label.log"
        $profileDir = Join-Path $work "profile-$label"
        $oldPath = $env:PATH
        $env:PATH = "$release;$oldPath"
        try {
            $env:AGB_SHELL_HIDDEN = '1'
            $env:AGB_SHELL_BACKEND = 'agaveengine'
            $env:AGB_LOG_FILE = $log
            $shell = Start-Process -FilePath (Join-Path $work 'minishell.exe') `
                -ArgumentList @('--userdata', $profileDir, 'about:blank') `
                -WorkingDirectory $work -PassThru -WindowStyle Hidden
            try {
                Start-Sleep -Milliseconds 1200
                if ($shell.HasExited) { $script:problems += "$label : the shell exited" }
            } finally {
                if (-not $shell.HasExited) {
                    Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue
                }
            }
        } finally {
            $env:PATH = $oldPath
        }

        $text = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
        foreach ($needle in @($expect,
                                'falling back to the built-in engine',
                                'selected backend refused')) {
            if ($text -notmatch [regex]::Escape($needle)) {
                $script:problems += "$label : log lacks '$needle'"
            }
        }
        $crash = Get-ChildItem $work -Filter 'agb_crash*.txt' -ErrorAction SilentlyContinue
        if ($crash) { $script:problems += "$label : crashed ($($crash[0].Name))" }
    }

    Invoke-MissingCase 'no-scripts' 'cannot run: missing or empty prelude.js'

    # prelude + polyfills present, internal.js still absent: must still refuse.
    foreach ($name in 'prelude.js', 'polyfills.js') {
        $src = if ($hasAgaveDir) { Join-Path $agaveDir $name } else { Join-Path $release $name }
        if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src -Destination $work }
    }
    Invoke-MissingCase 'no-internal' 'cannot run: missing or empty internal.js'
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue

    # --- 3. deployed Release run loads cleanly ---------------------------
    $work = Join-Path $env:TEMP ('mb-agave-ok-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Force $work | Out-Null
    $log = Join-Path $work 'shell.log'
    $errFile = Join-Path $work 'stderr.txt'
    $outFile = Join-Path $work 'stdout.txt'
    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_SHELL_BACKEND = 'agaveengine'
    $env:AGB_LOG_FILE = $log
    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', (Join-Path $work 'profile'), 'minishell://newtab') `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden `
        -RedirectStandardError $errFile -RedirectStandardOutput $outFile
    try {
        Start-Sleep -Milliseconds 2200
        if ($shell.HasExited) { $problems += "deployed : the shell exited early" }
    } finally {
        if (-not $shell.HasExited) {
            Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue
        }
    }

    $logText = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
    $errText = if (Test-Path $errFile) { Get-Content $errFile -Raw } else { '' }
    if ($logText -notmatch [regex]::Escape('view backend: agaveengine')) {
        $problems += 'deployed : the agave backend was never selected'
    }
    if ($logText -notmatch [regex]::Escape('internal page minishell://newtab')) {
        $problems += 'deployed : the internal page was not served'
    }
    foreach ($bad in @('not found', 'without the window prelude', 'without internal.js')) {
        if ($errText -match ('\[agave\][^\r\n]*' + [regex]::Escape($bad))) {
            $problems += "deployed : libagave still warned '$bad'"
        }
    }
    $crash = Get-ChildItem $work -Filter 'agb_crash*.txt' -ErrorAction SilentlyContinue
    if ($crash) { $problems += "deployed : crashed ($($crash[0].Name))" }
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
} finally {
    Restore-CheckEnv
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: agave runtime scripts are deployed non-empty, missing/empty ones refuse the backend, and the Release run loads without missing-script warnings'
exit 0