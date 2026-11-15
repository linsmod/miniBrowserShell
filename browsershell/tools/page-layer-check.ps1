# tools/page-layer-check.ps1 - the page really is a layer in the shell's surface.
#
# B7 P2 removed the page window: the engine paints into its own DIB and the
# shell composites it as a layer (paintShell -> paintPageLayer). A hidden window
# gets no WM_PAINT, so AGB_TEST_SHELL_DUMP=<png> renders exactly the two layers
# paintShell draws (chrome, then page) into one surface.
#
# The page is a solid red document: its centre must be red (the page layer is
# there and opaque) and the toolbar strip must not be (the page did not paint
# over the chrome). Both are read from the dumped PNG.
#
#   pwsh -File tools\page-layer-check.ps1
param(
    [int]$Timeout = 15000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

$work = Join-Path $env:TEMP ('mb-layer-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body style="margin:0;background:#ff0000;height:100vh">page layer</body></html>' |
    Set-Content -Encoding UTF8 $page

$png = Join-Path $work 'shell.png'
$before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_TEST_SHELL_DUMP = $png
$shell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $work 'profile'),
                    ('file:///' + ($page -replace '\\', '/'))) `
    -WorkingDirectory $work -PassThru -WindowStyle Hidden

$problems = @()

try {
    $deadline = (Get-Date).AddMilliseconds($Timeout)
    while ((Get-Date) -lt $deadline) {
        if (Test-Path $png) { break }
        if ($shell.HasExited) { break }
        Start-Sleep -Milliseconds 100
    }

    Start-Sleep -Milliseconds 200

    if (-not (Test-Path $png)) {
        $problems += 'no composited surface was dumped'
    } else {
        Add-Type -AssemblyName System.Drawing
        $img = [System.Drawing.Bitmap]::FromFile($png)

        try {
            $w = $img.Width
            $h = $img.Height

            # Centre of the content area, well below the toolbar.
            $pagePx = $img.GetPixel([int]($w / 2), [int]($h * 0.6))
            $chromePx = $img.GetPixel([int]($w / 2), 12)

            "surface ${w}x${h}: page=$($pagePx.R),$($pagePx.G),$($pagePx.B) chrome=$($chromePx.R),$($chromePx.G),$($chromePx.B)"

            if ($pagePx.R -lt 200 -or $pagePx.G -gt 60 -or $pagePx.B -gt 60) {
                $problems += "the page layer is missing or not opaque ($($pagePx.R),$($pagePx.G),$($pagePx.B))"
            }

            if ($chromePx.R -gt 200 -and $chromePx.G -lt 60) {
                $problems += 'the page layer painted over the chrome'
            }
        } finally {
            $img.Dispose()
        }
    }

    $lines = if (Test-Path $log) { Get-Content $log | Select-Object -Skip $before } else { @() }
    $text = ($lines | Where-Object { $_ -match "pid=$($shell.Id)" }) -join "`n"

    if ($text -notmatch 'test: shell surface \d+x\d+ .*ok=1') {
        $problems += 'the compositor dump failed'
    }

    if ($shell.HasExited) {
        $problems += "the shell exited (code $($shell.ExitCode))"
    }

    $crash = Get-ChildItem $work -Filter 'agb_crash*.txt' -ErrorAction SilentlyContinue
    if ($crash) { $problems += "crashed: $($crash[0].Name)" }
} finally {
    if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_SHELL_DUMP -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the page is composited into the shell surface and does not paint over the chrome'
exit 0
