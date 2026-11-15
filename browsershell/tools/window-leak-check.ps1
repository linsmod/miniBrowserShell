# tools/window-leak-check.ps1 - a headless run must not put a window on the desktop.
#
# The suite runs while the user is working. Every shell surface that used to be
# a real popup (host menu, shell dialog, status bubble, inspect mark, tab
# search) is built and driven by messages in a hidden run, but it must not be
# *shown*: a menu or a dialog flashing over whatever the user is doing is the
# one thing a headless test must never do.
#
# The check starts a hidden shell that opens the host menu and the dialog
# surface through their own test hooks (AGB_TEST_SHELL_MENU /
# AGB_TEST_SHELL_DIALOG), samples EnumWindows for visible top-level windows
# owned by that process, and requires zero. The log must also say both surfaces
# stayed off-screen.
#
#   pwsh -File tools\window-leak-check.ps1
param(
    [int]$SampleMs = 3000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class ShellWindowProbe {
    delegate bool EnumProc(IntPtr hwnd, IntPtr param);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc fn, IntPtr param);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr hwnd, out int pid);
    [DllImport("user32.dll")] static extern int GetClassName(IntPtr hwnd, StringBuilder name, int size);

    public static List<string> Visible(int pid) {
        var found = new List<string>();
        EnumWindows((hwnd, param) => {
            int owner;
            GetWindowThreadProcessId(hwnd, out owner);
            if (owner == pid && IsWindowVisible(hwnd)) {
                var name = new StringBuilder(256);
                GetClassName(hwnd, name, name.Capacity);
                found.Add(name.ToString());
            }
            return true;
        }, IntPtr.Zero);
        return found;
    }
}
'@

$work = Join-Path $env:TEMP ('mb-wleak-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><head><title>window leak check</title></head><body>page</body></html>' |
    Set-Content -Encoding UTF8 $page

$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_TEST_SHELL_MENU = '1'
$env:AGB_TEST_SHELL_DIALOG = '1'
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($page -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden

$problems = @()
$visible = @{}

try {
    $deadline = (Get-Date).AddMilliseconds($SampleMs)

    while ((Get-Date) -lt $deadline -and -not $shell.HasExited) {
        foreach ($name in [ShellWindowProbe]::Visible($shell.Id)) {
            $visible[$name] = 1
        }

        Start-Sleep -Milliseconds 50
    }

    if ($visible.Count -gt 0) {
        $problems += "visible window(s) on the desktop: " + (($visible.Keys | Sort-Object) -join ', ')
    }

    if ($shell.HasExited) {
        $problems += "the shell exited while the surfaces were up (exit $($shell.ExitCode))"
    }

    $lines = if (Test-Path $log) { Get-Content $log | Select-Object -Skip $before } else { @() }
    $text = ($lines | Where-Object { $_ -match "pid=$($shell.Id)" }) -join "`n"

    if ($text -notmatch 'menu popup: off-screen run') {
        $problems += 'the host menu was not reported as off-screen'
    }
    if ($text -notmatch 'dialog popup: off-screen run') {
        $problems += 'the dialog surface was not reported as off-screen'
    }

    $crash = Get-ChildItem $work -Filter 'agb_crash*.txt' -ErrorAction SilentlyContinue
    if ($crash) { $problems += "crashed: $($crash[0].Name)" }
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_SHELL_MENU,
        Env:AGB_TEST_SHELL_DIALOG -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the host menu and the dialog surface stayed off the desktop in a hidden run'
exit 0
