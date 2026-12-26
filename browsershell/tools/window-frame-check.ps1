# tools/window-frame-check.ps1 - the page is full-bleed, and the window edges
# still resize.
#
# The shell window is a DWM-extended-frame window: its client area covers the
# whole window, so the resize border is an area inside the client that the
# shell's WM_NCHITTEST turns into HTLEFT/HTBOTTOM/... The page is a layer in
# that client area (B7 P2): there is no child window that could take the strip,
# so the hit test always ends at the shell. Rendering gives up no pixels.
#
# The window starts hidden (AGB_SHELL_HIDDEN), so nothing appears on screen.
#
#   pwsh -File tools\window-frame-check.ps1
param(
    [int]$Timeout = 10000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class Win {
    public delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc proc, IntPtr param);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumProc proc, IntPtr param);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassNameW(IntPtr hwnd, StringBuilder name, int count);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }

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

    public static IntPtr LargestChild(IntPtr parent) {
        IntPtr best = IntPtr.Zero;
        long bestArea = 0;
        EnumChildWindows(parent, delegate (IntPtr hwnd, IntPtr param) {
            RECT r;
            if (!GetWindowRect(hwnd, out r)) return true;
            long area = (long)(r.Right - r.Left) * (r.Bottom - r.Top);
            if (area > bestArea) { bestArea = area; best = hwnd; }
            return true;
        }, IntPtr.Zero);
        return best;
    }

    /* WM_NCHITTEST = 0x0084, lParam = screen x/y. */
    public static int HitTest(IntPtr hwnd, int x, int y) {
        IntPtr lp = (IntPtr)((y << 16) | (x & 0xFFFF));
        return (int)SendMessage(hwnd, 0x0084, IntPtr.Zero, lp);
    }
}
'@

$work = Join-Path $env:TEMP ('mb-frame-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null
$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body style="margin:0">frame check</body></html>' | Set-Content -Encoding UTF8 $page

$env:AGB_SHELL_HIDDEN = '1'
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($page -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden
$childId = $shell.Id
$problems = @()

try {
    $deadline = (Get-Date).AddMilliseconds($Timeout)
    $hwnd = [IntPtr]::Zero
    while ((Get-Date) -lt $deadline) {
        $hwnd = [Win]::FindShell([uint32]$childId)
        if ($hwnd -ne [IntPtr]::Zero) { break }
        if ($shell.HasExited) { break }
        Start-Sleep -Milliseconds 100
    }

    if ($hwnd -eq [IntPtr]::Zero) {
        "FAIL: no MiniShellWindow for pid $childId"
        exit 1
    }

    Start-Sleep -Milliseconds 1200

    $wr = New-Object Win+RECT
    $null = [Win]::GetWindowRect($hwnd, [ref]$wr)
    $width = $wr.Right - $wr.Left
    $height = $wr.Bottom - $wr.Top

    # The page is a layer, not a child window (B7 P2): the whole client area,
    # resize strip included, belongs to the shell window and its WM_NCHITTEST
    # decides. A child window here would mean the old architecture came back.
    $view = [Win]::LargestChild($hwnd)
    if ($view -ne [IntPtr]::Zero) {
        $name = New-Object System.Text.StringBuilder 64
        $null = [Win]::GetClassNameW($view, $name, $name.Capacity)
        $problems += "a child window is still there ($($name.ToString()))"
    } else {
        'page window: none (the page is a layer)'
    }

    $midX = $wr.Left + [int]($width / 2)
    $midY = $wr.Top + [int]($height / 2)

    # The window's own hit test turns the edge strip into resize borders (1 px
    # inside the window edge) and keeps HTCLIENT in the middle, where the page
    # is painted.
    $leftHit = [Win]::HitTest($hwnd, $wr.Left + 1, $midY)
    $bottomHit = [Win]::HitTest($hwnd, $midX, $wr.Bottom - 1)
    $clientHit = [Win]::HitTest($hwnd, $midX, $midY)
    $stripHit = [Win]::HitTest($hwnd, $midX, $wr.Top + 20)
    if ($leftHit -ne 10) { $problems += "window left edge hit test returned $leftHit instead of HTLEFT" }
    if ($bottomHit -ne 15) { $problems += "window bottom edge hit test returned $bottomHit instead of HTBOTTOM" }
    if ($clientHit -ne 1) { $problems += "window content hit test returned $clientHit instead of HTCLIENT" }
    if ($stripHit -ne 2) { $problems += "empty tab-strip hit test returned $stripHit instead of HTCAPTION" }
    "window hit test: left=$leftHit bottom=$bottomHit content=$clientHit strip=$stripHit"
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the page is full-bleed and the window resize edges win the hit test'
exit 0
