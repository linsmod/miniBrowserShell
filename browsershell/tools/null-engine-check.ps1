# tools/null-engine-check.ps1 - the view backend switch, and NullEngineOps.
#
# AGB_SHELL_NULL=1 (or the saved "engine=null" preference) selects
# NullEngineOps (src/null_view.c): the whole view API with no engine, no window
# and no network. The shell paints that surface itself, so the page area is the
# branded "Null View" panel that lists every call the shell made into the view
# API - the reference for whoever writes the next engine.
#
# Cases:
#   1. AGB_SHELL_NULL=1        -> null backend, no page window, surface renders.
#   2. saved engine=null       -> same, the setting survives a restart.
#   3. saved engine=offline    -> still the null backend (old pref name).
#   4. saved engine=engine     -> the real engine, still no page window (its
#                                 frame is a layer in the shell, B7 P2).
#
# Headless: hidden shell, a local page URL, no desktop input. The page surface is
# dumped through the same paint path the window uses (AGB_TEST_NULL_DUMP).
#
#   pwsh -File tools\null-engine-check.ps1
param(
    [int]$AliveMs = 2000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

# Enumeration is passive: nothing is shown, moved or clicked.
Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class Win {
    public delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc proc, IntPtr param);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumProc proc, IntPtr param);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassNameW(IntPtr hwnd, StringBuilder name, int count);

    public static IntPtr FindShell(uint pid) {
        IntPtr found = IntPtr.Zero;
        EnumWindows(delegate (IntPtr hwnd, IntPtr param) {
            uint winPid;
            GetWindowThreadProcessId(hwnd, out winPid);
            if (winPid != pid) return true;
            StringBuilder name = new StringBuilder(64);
            GetClassNameW(hwnd, name, name.Capacity);
            if (name.ToString() == "MiniShellWindow") { found = hwnd; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    /* No backend has a page window any more: the shell paints every frame.
     * Counting them is how the old architecture would show up again. */
    public static int CountPageWindows(IntPtr parent) {
        int count = 0;
        EnumChildWindows(parent, delegate (IntPtr hwnd, IntPtr param) {
            StringBuilder name = new StringBuilder(64);
            GetClassNameW(hwnd, name, name.Capacity);
            if (name.ToString() == "MiniShellViewHost") count++;
            return true;
        }, IntPtr.Zero);
        return count;
    }
}
'@

function Run-Case([string]$name, [string]$prefs, [switch]$envNull, [switch]$damageProbe) {
    $work = Join-Path $env:TEMP ('mb-null-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    $profile = Join-Path $work 'profile'
    New-Item -ItemType Directory -Force $profile | Out-Null

    $page = Join-Path $work 'page.html'
    '<!DOCTYPE html><html><body>null engine</body></html>' | Set-Content -Encoding UTF8 $page
    $png = Join-Path $work 'null.png'

    if ($prefs) { Set-Content -Encoding ASCII (Join-Path $profile 'prefs.txt') $prefs }

    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_TEST_NULL_DUMP = $png
    $env:AGB_TEST_BACKEND_INFO = '1'
    if ($envNull) { $env:AGB_SHELL_NULL = '1' }
    if ($damageProbe) {
        # Dump first (clears fbDirty), then the page click at 1500 ms must make
        # nullengine report on_damage without any focus change.
        $env:AGB_TEST_NULL_DUMP_MS = '1000'
        $env:AGB_TEST_PAGE_INPUT = '1'
        $env:AGB_TEST_PAGE_CLICK = '1'
    }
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
        $nullBackend = @($lines | Where-Object { $_ -match 'view backend: null' })
        $nullCalls = @($lines | Where-Object { $_ -match 'null engine: ' })
        $created = @($lines | Where-Object { $_ -match 'tab create index=' })
        $surface = @($lines | Where-Object { $_ -match 'test: null surface .*ok=1' })
        $depsFail = @($lines | Where-Object { $_ -match 'cannot run: ' })
        $infos = @($lines | Where-Object { $_ -match 'backend info: ' })
        $damage = @($lines | Where-Object { $_ -match 'page damage: ' })
        $fallback = @($lines | Where-Object { $_ -match 'falling back to the built-in engine' })
        $crash = Get-ChildItem (Join-Path $work 'agb_crash*.txt') -ErrorAction SilentlyContinue
        $pngBytes = if (Test-Path $png) { (Get-Item $png).Length } else { 0 }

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
            NullBackend = $nullBackend.Count
            NullCalls = $nullCalls.Count
            Tabs = $created.Count
            Surface = $surface.Count
            PngBytes = $pngBytes
            Infos = $infos.Count
            DepsFail = $depsFail.Count
            Fallback = $fallback.Count
            PageWindows = ([Win]::CountPageWindows([Win]::FindShell([uint32]$shell.Id)))
            Damage = $damage.Count
        }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NULL, Env:AGB_TEST_NULL_DUMP,
            Env:AGB_TEST_BACKEND_INFO, Env:AGB_TEST_BACKEND_DEPS_FAIL, Env:AGB_TEST_NULL_DUMP_MS,
            Env:AGB_TEST_PAGE_INPUT, Env:AGB_TEST_PAGE_CLICK -ErrorAction SilentlyContinue
        Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    }
}

$problems = @()

$one = Run-Case 'env null' '' -envNull -damageProbe
if (-not $one) { exit 1 }
if ($one.NullBackend -lt 1) { $problems += 'env null: the null backend was not selected' }
if ($one.NullCalls -lt 1) { $problems += 'env null: the null engine was never called' }
if ($one.Damage -lt 1) { $problems += 'env null: page input did not report on_damage to the host' }
if ($one.PageWindows -ne 0) { $problems += "env null: $($one.PageWindows) page window(s) existed" }
if ($one.Infos -lt 1) { $problems += 'env null: no backend reported its own name/version' }
if ($one.Surface -lt 1 -or $one.PngBytes -lt 5000) {
    $problems += "env null: the page surface did not render ($($one.Surface) dump(s), $($one.PngBytes) bytes)"
}

$two = Run-Case 'saved engine=null' "engine=null`n"
if (-not $two) { exit 1 }
if ($two.NullBackend -lt 1) { $problems += 'saved engine=null: the null backend was not selected' }
if ($two.PageWindows -ne 0) { $problems += "saved engine=null: $($two.PageWindows) page window(s) existed" }

$three = Run-Case 'saved engine=offline' "engine=offline`n"
if (-not $three) { exit 1 }
if ($three.NullBackend -lt 1) { $problems += 'saved engine=offline: the old preference name no longer maps to null' }

$four = Run-Case 'saved engine=engine' "engine=engine`n"
if (-not $four) { exit 1 }
if ($four.NullBackend -ne 0) { $problems += 'saved engine=engine: the null backend was selected' }
if ($four.NullCalls -ne 0) { $problems += 'saved engine=engine: the null engine was called' }
if ($four.Tabs -lt 1) { $problems += 'saved engine=engine: no tab was created' }
# The engine paints into the shell's backing store too (B7 P2): no page window.
if ($four.PageWindows -ne 0) { $problems += "saved engine=engine: $($four.PageWindows) page window(s) existed" }

# Dependency check: the backend's own check_deps() runs right after loading; a
# failure must be named and the host must fall back instead of showing a blank
# page. The null engine can be told to fail on purpose for this case only.
$env:AGB_TEST_BACKEND_DEPS_FAIL = '1'
$five = Run-Case 'deps failure' '' -envNull
Remove-Item Env:AGB_TEST_BACKEND_DEPS_FAIL -ErrorAction SilentlyContinue
if (-not $five) { exit 1 }
if ($five.DepsFail -lt 1) { $problems += 'deps failure: the backend reason was never logged' }
if ($five.Fallback -lt 1) { $problems += 'deps failure: the host did not fall back to the built-in engine' }
if ($five.PageWindows -ne 0) { $problems += "deps failure: $($five.PageWindows) page window(s) existed" }

"env null:            null-log=$($one.NullBackend) calls=$($one.NullCalls) page-windows=$($one.PageWindows) surface=$($one.PngBytes)B damage=$($one.Damage)"
"saved engine=null:   null-log=$($two.NullBackend) page-windows=$($two.PageWindows)"
"saved engine=offline:null-log=$($three.NullBackend) (old name still works)"
"saved engine=engine: null-log=$($four.NullBackend) page-windows=$($four.PageWindows) tabs=$($four.Tabs)"
"deps failure:        reason-log=$($five.DepsFail) fallback=$($five.Fallback) page-windows=$($five.PageWindows)"

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: null engine selection works from the env and the preference, paints its surface, and owns no page window'
exit 0
