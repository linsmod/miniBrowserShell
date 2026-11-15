# tools/offline-mode-check.ps1 - the view backend switch: env, persisted pref.
#
# AGB_SHELL_OFFLINE=1 (or the saved "engine=offline" preference, which is what the
# settings page and the app menu write) replaces every tab's control with nothing
# at all: the page area is just the shell's own surface, so there is no engine and
# no child window (docs/design-compositor.md P2a). The shell's tab / chrome /
# focus / address-field path still runs, which is the development mode for UI work
# such as the offscreen address field (issues/ui-edit-focus-deadlock.md).
#
# Cases:
#   1. env switch on -> offline view, shell alive.
#   2. saved engine=offline, no env -> offline view (the setting survives a restart).
#   3. saved engine=engine -> no offline view, real engine path boots.
#
# Headless: hidden shell, a local page URL, no desktop input.
#
#   pwsh -File tools\offline-mode-check.ps1
param(
    [int]$AliveMs = 3000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = Join-Path $root 'build-msvc\Release\shell.log'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

# P2a (docs/design-compositor.md): an offline tab owns no page window at all, so
# the shell's own surface is the page area. Enumeration is passive - nothing is
# shown, moved or clicked.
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

    /* Page-host windows are either the framebuffer host or the old offline stub. */
    public static int CountPageWindows(IntPtr parent) {
        int count = 0;
        EnumChildWindows(parent, delegate (IntPtr hwnd, IntPtr param) {
            StringBuilder name = new StringBuilder(64);
            GetClassNameW(hwnd, name, name.Capacity);
            string cls = name.ToString();
            if (cls == "MiniShellViewHost" || cls == "MiniShellOfflineView") count++;
            return true;
        }, IntPtr.Zero);
        return count;
    }
}
'@

function Run-Case([string]$name, [string]$prefs, [switch]$envSwitch) {
    $work = Join-Path $env:TEMP ('mb-fake-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    $profile = Join-Path $work 'profile'
    New-Item -ItemType Directory -Force $profile | Out-Null

    $page = Join-Path $work 'page.html'
    '<!DOCTYPE html><html><body>offline mode</body></html>' | Set-Content -Encoding UTF8 $page

    if ($prefs) { Set-Content -Encoding ASCII (Join-Path $profile 'prefs.txt') $prefs }

    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    if ($envSwitch) { $env:AGB_SHELL_OFFLINE = '1' }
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
        $offline = @($lines | Where-Object { $_ -match 'offline view \(no window' })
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
            Offline = $offline.Count
            Tabs = $created.Count
            PageWindows = ([Win]::CountPageWindows([Win]::FindShell([uint32]$shell.Id)))
        }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN -ErrorAction SilentlyContinue
        Remove-Item Env:AGB_SHELL_OFFLINE -ErrorAction SilentlyContinue
        Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    }
}

$problems = @()

$one = Run-Case 'env switch' '' -envSwitch
if (-not $one) { exit 1 }
if ($one.Offline -lt 1) { $problems += 'env switch: no offline view was created' }
if ($one.PageWindows -ne 0) { $problems += "env switch: $($one.PageWindows) page window(s) existed" }

$two = Run-Case 'saved engine=offline' "engine=offline`n"
if (-not $two) { exit 1 }
if ($two.Offline -lt 1) { $problems += 'saved engine=offline: no offline view was created' }
if ($two.PageWindows -ne 0) { $problems += "saved engine=offline: $($two.PageWindows) page window(s) existed" }

$three = Run-Case 'saved engine=engine' "engine=engine`n"
if (-not $three) { exit 1 }
if ($three.Offline -ne 0) { $problems += 'saved engine=engine: an offline view was created' }
if ($three.Tabs -lt 1) { $problems += 'saved engine=engine: no tab was created' }
if ($three.PageWindows -lt 1) { $problems += 'saved engine=engine: the page has no host window' }

"env switch: $($one.Offline) offline view(s), $($one.PageWindows) page window(s)"
"saved engine=offline: $($two.Offline) offline view(s), $($two.PageWindows) page window(s)"
"saved engine=engine: $($three.Offline) offline view(s), $($three.PageWindows) page window(s), $($three.Tabs) tab(s)"

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the engine switch works from the env and from the saved preference, and an offline tab owns no page window'
exit 0
