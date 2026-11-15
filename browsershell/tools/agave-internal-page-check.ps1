# tools/agave-internal-page-check.ps1 - a DLL backend can show the shell's
# internal pages.
#
# The shell does not intercept minishell:// itself: a view fetches the default
# content with host->res() and renders it however it likes
# (docs/design-shell-host-api.md 3.4). The agave adapter used to skip that step
# and forwarded "minishell://newtab" straight to libagave, which has no such
# scheme handler - the view then sat at libagave's "AGAVE LOCAL RENDERER"
# placeholder forever, which looked exactly like a rendering bug.
#
# This drives the deployed backend DLL (build-msvc/Release/agaveengine.dll) and
# asserts the two pages that work: the page content comes from host->res(), the
# page's own script runs (it asks the shell for the theme) and the surface is
# not the empty placeholder. Headless throughout.
#
# SKIPs (exit 0) when agaveengine.dll is not next to the exe (this check is
# about the external backend, not about the shell's own build), and when the
# loaded DLL reports an older ABI - the loader refuses it by design, and that
# DLL is rebuilt in its own repository (AGW_ABI_VERSION in src/agave_webview.h).
#
# NOT covered: minishell://settings. It crashes inside libagave on any styled
# page - reproducible with agave's own agave_view_host.exe, no MiniShell code
# involved. See issues/agave-settings-page-av.md.
#
#   pwsh -File tools\agave-internal-page-check.ps1

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }
$dll = Join-Path $root 'build-msvc\Release\agaveengine.dll'
if (-not (Test-Path $dll)) {
    'SKIP: agaveengine.dll is not next to the exe, nothing to drive'
    exit 0
}
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
$problems = @()

function Run-Case([string]$url, [int]$minLen, [switch]$expectsMessage) {
    $work = Join-Path $env:TEMP ('mb-agave-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Force $work | Out-Null
    $shot = Join-Path $work 'view.png'
    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_SHELL_BACKEND = 'agaveengine'
    $env:AGB_TEST_NULL_DUMP = $shot
    $env:AGB_TEST_NULL_DUMP_MS = '2000'
    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', (Join-Path $work 'profile'), $url) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden
    try {
        Start-Sleep -Milliseconds 4200
        if ($shell.HasExited) { $script:problems += "$url : the shell exited" }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_BACKEND,
            Env:AGB_TEST_NULL_DUMP, Env:AGB_TEST_NULL_DUMP_MS -ErrorAction SilentlyContinue
    }

    $lines = if (Test-Path $log) { Get-Content $log | Select-Object -Skip $before } else { @() }
    $text = ($lines | Where-Object { $_ -match "pid=$($shell.Id)" }) -join "`n"

    # The deployed agaveengine.dll is built in another repository. When the host
    # ABI grew past it, the loader refuses the table (by design: indexing a
    # shorter table is an access violation) and falls back to the engine - so
    # this check cannot run until that DLL is rebuilt. Report SKIP, not FAIL.
    if ($text -match 'was built for abi (\d+), rebuild it for abi (\d+)') {
        $script:skipReason = "agaveengine.dll was built for abi $($Matches[1]), the host speaks abi $($Matches[2])"
        return
    }

    # "internal page <url> len=NNN (host->res <blob>)" is the adapter telling us
    # it fetched the page from the shell instead of handing the URL to the engine.
    if ($text -notmatch [regex]::Escape("internal page $url len=")) {
        $script:problems += "$url : the view never asked the host for the page"
    } elseif ($text -match "internal page $url len=(\d+)") {
        $len = [int]$Matches[1]
        if ($len -lt $minLen) { $script:problems += "$url : page is only $len bytes" }
    }
    if ($expectsMessage -and $text -notmatch 'host:get:') {
        $script:problems += "$url : the page's script never ran (no host:get request)"
    }

    $crash = Get-ChildItem $work -Filter 'agb_crash*.txt' -ErrorAction SilentlyContinue
    if ($crash) { $script:problems += "$url : crashed ($($crash[0].Name))" }

    # The placeholder libagave paints for a view with no document is a flat dark
    # surface; a real page has text and boxes. 5 KB of PNG is a low bar that a
    # blank frame never reaches (the empty one measures ~1.5 KB here).
    if (-not (Test-Path $shot)) {
        $script:problems += "$url : no surface dump"
    } elseif ((Get-Item $shot).Length -lt 5000) {
        $script:problems += "$url : surface looks empty ($((Get-Item $shot).Length) bytes)"
    }

    "$url ok" | Out-Null
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

$skipReason = $null
Run-Case -url 'minishell://newtab' -minLen 2000 -expectsMessage
if (-not $skipReason) { Run-Case -url 'minishell://downloads' -minLen 500 }

'NOTE: minishell://settings is not checked - it crashes inside libagave, see issues/agave-settings-page-av.md'

if ($skipReason) {
    "SKIP: $skipReason - rebuild that backend for the current ABI"
    exit 0
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the agave backend renders the internal pages from host->res() and the page script talks to the shell'
exit 0
