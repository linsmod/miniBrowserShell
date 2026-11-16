# tools/find-layer-check.ps1 - the find bar is a layer on the page, not a window.
#
# B7 P3 removed the find bar's child window: the card is painted into the shell's
# surface above the page (`paintOverlays`). A hidden window gets no WM_PAINT, so
# AGB_TEST_SHELL_DUMP renders the compositor's own output; the page is a solid
# green document, so every non-green pixel inside the content area is an overlay.
#
# Two runs: with the find bar closed the content area is all page (no stray
# overlay), with it open the card is there (thousands of non-green pixels).
#
#   pwsh -File tools\find-layer-check.ps1
param(
    [int]$Timeout = 15000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

Add-Type -AssemblyName System.Drawing

# Non-page pixels inside the content area. The toolbar occupies the top ~100 px
# (at 125% scaling), so everything below 140 px is page or overlay.
function Measure-OverlayPixels([string]$png) {
    $img = [System.Drawing.Bitmap]::FromFile($png)

    try {
        $count = 0
        $w = $img.Width
        $h = $img.Height

        for ($y = 140; $y -lt $h - 4; $y += 2) {
            for ($x = 4; $x -lt $w - 4; $x += 2) {
                $px = $img.GetPixel($x, $y)

                # The page is #00c000 (0,192,0): allow the antialiasing band.
                if (-not ($px.R -lt 40 -and $px.G -gt 150 -and $px.B -lt 40)) {
                    $count++
                }
            }
        }

        return $count
    } finally {
        $img.Dispose()
    }
}

$work = Join-Path $env:TEMP ('mb-findlayer-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null

$page = Join-Path $work 'page.html'
'<!DOCTYPE html><html><body style="margin:0;background:#00c000;height:100vh">find layer</body></html>' |
    Set-Content -Encoding UTF8 $page
$url = 'file:///' + ($page -replace '\\', '/')

function Run-Case([string]$tag, [bool]$withFind) {
    $shot = Join-Path $work "$tag.png"

    if (Test-Path $shot) { Remove-Item $shot -Force }

    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_TEST_SHELL_DUMP = $shot
    Remove-Item Env:AGB_SHELL_FIND -ErrorAction SilentlyContinue

    if ($withFind) { $env:AGB_SHELL_FIND = '1' }

    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', (Join-Path $work "profile-$tag"), $url) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden

    try {
        $deadline = (Get-Date).AddMilliseconds($Timeout)

        while ((Get-Date) -lt $deadline) {
            if (Test-Path $shot) { break }
            if ($shell.HasExited) { break }
            Start-Sleep -Milliseconds 100
        }

        Start-Sleep -Milliseconds 150

        if (-not (Test-Path $shot)) {
            return @{ problems = @("${tag}: no composited surface"); pixels = 0 }
        }

        return @{ problems = @(); pixels = (Measure-OverlayPixels $shot) }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_TEST_SHELL_DUMP, Env:AGB_SHELL_FIND -ErrorAction SilentlyContinue
    }
}

$problems = @()

try {
    $closed = Run-Case 'closed' $false
    $open = Run-Case 'open' $true

    $problems += $closed.problems
    $problems += $open.problems

    "content overlay pixels: closed=$($closed.pixels) open=$($open.pixels)"

    # A closed find bar leaves the page alone; 200 sampled pixels (out of
    # ~200k samples) is noise from the page's own antialiasing.
    if ($closed.pixels -gt 200) {
        $problems += "something is painted over the page with the find bar closed ($($closed.pixels) samples)"
    }

    # The card is ~400x40 device px: 2 px sampling makes that ~4000 samples.
    if ($open.pixels -lt 800) {
        $problems += "the find card was not painted into the surface ($($open.pixels) samples)"
    }
} finally {
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    exit 1
}

'PASS: the find card is a layer in the shell surface (and nothing else covers the page)'
exit 0
