# tools/shortcut-check.ps1 - keyboard shortcuts run the command they are bound to.
#
# The shortcut table (src/ui_shortcut.h) maps a virtual key plus an *exact*
# modifier mask to a shell command. A posted key carries no modifier state, so
# this test uses the AGB_TEST_KEY / AGB_TEST_MODS seam: it forces one modifier
# mask for one injected WM_KEYDOWN. Nothing touches the real keyboard, the
# window is never shown and the view backend is the offline stub.
#
# Three cases, one process each:
#   ctrl+T       -> navigate (ctrl+t) url=minishell://newtab
#   ctrl+shift+A -> tab search: open (tabs=N)   [exact mask, not plain ctrl]
#   ctrl+shift+T -> tab reopen url=...          [after a close]
#
#   pwsh -File tools\shortcut-check.ps1
param(
    [int]$Timeout = 6000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-shortcut-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body>shortcut check</body></html>' | Set-Content -Encoding UTF8 $page
$pageUrl = 'file:///' + ($page -replace '\\', '/')

# Runs one case: start the hidden shell with the given extra env, post one key,
# return the log lines that belong to that process.
function Invoke-KeyCase {
    param(
        [string]$Name,
        [string]$Key,
        [string]$Mods,
        [int]$KeyMs = 700,
        [hashtable]$Extra = @{}
    )

    $profileDir = Join-Path $work ('profile-' + $Name)
    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_SHELL_NULL = '1'
    $env:AGB_TEST_KEY = $Key
    $env:AGB_TEST_MODS = $Mods
    $env:AGB_TEST_KEY_MS = "$KeyMs"
    foreach ($k in $Extra.Keys) { Set-Item -Path "Env:$k" -Value $Extra[$k] }

    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', $profileDir, $pageUrl) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden

    try {
        $null = $shell.WaitForExit($KeyMs + 1400)
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        foreach ($k in $Extra.Keys) { Remove-Item "Env:$k" -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NULL, Env:AGB_TEST_KEY,
            Env:AGB_TEST_MODS, Env:AGB_TEST_KEY_MS -ErrorAction SilentlyContinue
    }

    $lines = @()
    if (Test-Path $log) {
        $lines = @(Get-Content $log | Select-Object -Skip $before |
            Where-Object { $_ -match "pid=$($shell.Id)" })
    }

    $posted = @($lines | Where-Object { $_ -match 'test: posting key' })
    if ($posted.Count -eq 0) {
        "FAIL ($Name): the key was never posted"
        $lines | Select-Object -Last 12 | ForEach-Object { "  $_" }
        return $null
    }

    return $lines
}

$failed = 0

# --- ctrl+T: a new tab, through the same createTab path the "+" uses --------
$lines = Invoke-KeyCase -Name 'ctrl-t' -Key 'T' -Mods 'ctrl'
if ($null -ne $lines) {
    $hit = @($lines | Where-Object { $_ -match 'navigate \(ctrl\+t\) url=minishell://newtab' })
    if ($hit.Count -eq 0) {
        'FAIL (ctrl-t): ctrl+T did not navigate to the new tab page'
        $lines | Select-Object -Last 12 | ForEach-Object { "  $_" }
        $failed++
    } else {
        "ctrl+T -> $($hit[0].Trim())"
    }
} else { $failed++ }

# --- ctrl+shift+A: tab search must see the shift, plain ctrl+A must not -----
$lines = Invoke-KeyCase -Name 'ctrl-shift-a' -Key 'A' -Mods 'ctrl+shift'
if ($null -ne $lines) {
    $hit = @($lines | Where-Object { $_ -match 'tab search: open \(tabs=' })
    if ($hit.Count -eq 0) {
        'FAIL (ctrl-shift-a): ctrl+shift+A did not open tab search'
        $lines | Select-Object -Last 12 | ForEach-Object { "  $_" }
        $failed++
    } else {
        "ctrl+shift+A -> $($hit[0].Trim())"
    }
} else { $failed++ }

$lines = Invoke-KeyCase -Name 'ctrl-a' -Key 'A' -Mods 'ctrl'
if ($null -ne $lines) {
    $hit = @($lines | Where-Object { $_ -match 'tab search: open \(tabs=' })
    if ($hit.Count -ne 0) {
        'FAIL (ctrl-a): plain ctrl+A opened tab search (the mask is not exact)'
        $lines | Select-Object -Last 12 | ForEach-Object { "  $_" }
        $failed++
    } else {
        'ctrl+A -> no tab search, as expected'
    }
} else { $failed++ }

# --- ctrl+shift+T: reopen the tab the previous close dropped ---------------
# Two tabs, close one, then the shortcut: the reopen path logs the URL.
$lines = Invoke-KeyCase -Name 'ctrl-shift-t' -Key 'T' -Mods 'ctrl+shift' -KeyMs 1400 `
    -Extra @{ AGB_TEST_EXTRA_TABS = '1'; AGB_TEST_CLOSE_TAB_MS = '600' }
if ($null -ne $lines) {
    $hit = @($lines | Where-Object { $_ -match 'tab reopen url=' })
    if ($hit.Count -eq 0) {
        'FAIL (ctrl-shift-t): ctrl+shift+T did not reopen the closed tab'
        $lines | Select-Object -Last 12 | ForEach-Object { "  $_" }
        $failed++
    } else {
        "ctrl+shift+T -> $($hit[0].Trim())"
    }
} else { $failed++ }

Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue

if ($failed -gt 0) {
    "FAIL: $failed shortcut case(s) did not behave"
    exit 1
}

'PASS: ctrl+T, ctrl+shift+A, ctrl+A and ctrl+shift+T run exactly their bindings'
exit 0
