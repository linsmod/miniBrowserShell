# tools/address-uiedit-check.ps1 - the offscreen address field (B2.4), offline backend.
#
# AGB_SHELL_UI_EDIT=1 moves the address pill onto UiTextEdit: the native EDIT is
# hidden, the shell keeps the keyboard, and WM_CHAR/WM_KEYDOWN are forwarded into
# the field (typing, arrows, Enter = submit, Esc = cancel); clicking the pill
# places the caret and dragging selects. With the real engine that focus handover
# still wedges a hidden shell (issues/ui-edit-focus-deadlock.md), so this check
# runs on the offline backend: the UI path is identical, nothing loads.
#
# Cases:
#   1. type a URL (the activation selected the old one) + Enter -> it replaces
#      the address and reaches navigateActive().
#   2. click the right end of the pill first, then type "Z" + Enter -> the caret
#      the click placed is used, so the old URL stays and "Z" is appended.
#   3. drag from the left of the pill to its right end: uiTextEditDrag ->
#      measurePrefix, the path that once crashed GDI+ (issues/INDEX.md).
#   4. IME composition committed into the field.
#   5. Ctrl+V pastes from the (in-process test) clipboard.
#   6. Right-click on the pill opens Cut/Copy/Paste/Select all; Paste inserts.
#
# Typing/clicking is posted as window messages (no desktop input).
#
#   pwsh -File tools\address-uiedit-check.ps1
param(
    [int]$WaitMs = 4000
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc\Release\minishell.exe'
$log = if ($env:AGB_LOG_FILE) { $env:AGB_LOG_FILE } else { Join-Path $root 'build-msvc\Release\shell.log' }
if (-not (Test-Path $exe)) { throw "minishell.exe not found: $exe" }

function Run-Case([string]$name, [string]$typed, [switch]$click, [switch]$drag, [string]$compose = '', [string]$paste = '', [switch]$rightclick) {
    $work = Join-Path $env:TEMP ('mb-uiedit-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Force $work | Out-Null

    $first = Join-Path $work 'a.html'
    $second = Join-Path $work 'b.html'
    '<!DOCTYPE html><html><head><title>first</title></head><body>one</body></html>' | Set-Content -Encoding UTF8 $first
    '<!DOCTYPE html><html><head><title>second</title></head><body>two</body></html>' | Set-Content -Encoding UTF8 $second

    if ($typed -eq '<second>') { $typed = 'file:///' + ($second -replace '\\', '/') }
    $startUrl = 'file:///' + ($first -replace '\\', '/')

    $before = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

    $env:AGB_SHELL_HIDDEN = '1'
    $env:AGB_SHELL_NULL = '1'
    $env:AGB_SHELL_UI_EDIT = '1'
    if ($typed) { $env:AGB_TEST_UI_EDIT = $typed }
    if ($compose) { $env:AGB_TEST_UI_EDIT_COMPOSE = $compose }
    if ($click) { $env:AGB_TEST_UI_EDIT_CLICK = '1' }
    if ($drag) { $env:AGB_TEST_UI_EDIT_DRAG = '1' }
    if ($paste) { $env:AGB_TEST_UI_EDIT_PASTE = $paste }
    if ($rightclick) {
        $env:AGB_TEST_UI_EDIT_RIGHTCLICK = '1'
        $env:AGB_TEST_MENU_PICK = '62'
    }

    $shell = Start-Process -FilePath $exe `
        -ArgumentList @('--userdata', (Join-Path $work 'profile'), $startUrl) `
        -WorkingDirectory $work -PassThru -WindowStyle Hidden

    try {
        Start-Sleep -Milliseconds $WaitMs

        $lines = @()
        if (Test-Path $log) {
            $lines = @(Get-Content $log | Select-Object -Skip $before)
        }

        $alive = -not $shell.HasExited
        $submitted = @($lines | Where-Object { $_ -match 'address ui-edit submit: ' })
        $crash = Get-ChildItem (Join-Path $work 'agb_crash*.txt') -ErrorAction SilentlyContinue

        if (-not $alive) { throw "${name}: the shell exited with $($shell.ExitCode)" }
        if ($crash) { throw "${name}: the address field crashed the shell" }

        if ($rightclick) {
            $text = ($lines -join "`n")
            if ($text -notmatch 'right click on address pill') {
                throw "${name}: the address pill context menu never opened"
            }
            if ($text -notmatch 'address menu paste ok') {
                throw "${name}: the context menu Paste row did not paste"
            }
            return [pscustomobject]@{
                Name = $name
                Text = ''
                StartUrl = $startUrl
                Typed = $paste
                Lines = $lines
            }
        }

        if ($submitted.Count -eq 0) { throw "${name}: Enter did not submit the typed address" }

        $text = ($submitted[-1] -replace '.*address ui-edit submit: ', '') -replace ' \(pid=\d+\)$', ''

        return [pscustomobject]@{
            Name = $name
            Text = $text
            StartUrl = $startUrl
            Typed = $typed
            Lines = $lines
        }
    } finally {
        if (-not $shell.HasExited) { Stop-Process -Id $shell.Id -Force -ErrorAction SilentlyContinue }
        Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NULL, Env:AGB_SHELL_UI_EDIT, Env:AGB_TEST_UI_EDIT, Env:AGB_TEST_UI_EDIT_CLICK, Env:AGB_TEST_UI_EDIT_COMPOSE, Env:AGB_TEST_UI_EDIT_DRAG, Env:AGB_TEST_UI_EDIT_PASTE, Env:AGB_TEST_UI_EDIT_RIGHTCLICK, Env:AGB_TEST_MENU_PICK -ErrorAction SilentlyContinue
        Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    }
}

$problems = @()

try {
    $typedCase = Run-Case 'typed' '<second>'
} catch {
    "FAIL: $_"
    exit 1
}

if ($typedCase.Text -ne $typedCase.Typed) {
    $problems += "typed: submitted '$($typedCase.Text)' instead of '$($typedCase.Typed)'"
}
if (@($typedCase.Lines | Where-Object { $_ -match 'navigate \(enter\) url=' }).Count -eq 0) {
    $problems += 'typed: the submitted text did not reach navigateActive()'
}

try {
    $clickCase = Run-Case 'click' 'Z' -click
} catch {
    "FAIL: $_"
    exit 1
}

if ($clickCase.Text -ne ($clickCase.StartUrl + 'Z')) {
    $problems += "click: submitted '$($clickCase.Text)' instead of '<start>Z'"
}

# Drag-select: the GDI+ crash path (uiTextEditDrag -> measurePrefix) has to stay
# alive, and the submitted text must be the typed URL, not a fragment.
try {
    $dragCase = Run-Case 'drag' '<second>' -drag
} catch {
    "FAIL: $_"
    exit 1
}

if ($dragCase.Text -ne $dragCase.Typed) {
    $problems += "drag: submitted '$($dragCase.Text)' instead of '$($dragCase.Typed)'"
}
if (@($dragCase.Lines | Where-Object { $_ -match 'test: address drag' }).Count -eq 0) {
    $problems += 'drag: the drag never reached the text edit'
}

try {
    $imeCase = Run-Case 'ime' '' -compose 'abc'
} catch {
    "FAIL: $_"
    exit 1
}

if ($imeCase.Text -ne 'abc') {
    $problems += "ime: the committed composition submitted '$($imeCase.Text)' instead of 'abc'"
}

$pasteUrl = 'file:///' + (Join-Path $env:TEMP 'not-used.html')
try {
    $pasteCase = Run-Case 'paste' '' -paste $pasteUrl
} catch {
    "FAIL: $_"
    exit 1
}

if ($pasteCase.Text -ne $pasteUrl) {
    $problems += "paste: Ctrl+V submitted '$($pasteCase.Text)' instead of '$pasteUrl'"
}

try {
    $menuCase = Run-Case 'rightclick' '' -paste $pasteUrl -rightclick
} catch {
    "FAIL: $_"
    exit 1
}

"typed: '$($typedCase.Text)'"
"click: '$($clickCase.Text)'"
"drag:  '$($dragCase.Text)'"
"ime:   '$($imeCase.Text)'"
"paste: '$($pasteCase.Text)'"
"menu:  $($menuCase.Name) Paste"

# Caret/ink alignment: the caret is painted from UiTextEdit's measured prefix
# width while glyphs come from the painter's DrawString format. They have to
# share the same metric (no hidden GDI+ string-format padding), or the caret
# drifts away from the end of a long address.
$caretWork = Join-Path $env:TEMP ('mb-caret-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $caretWork | Out-Null
$caretUrl = 'https://example.com/some/long/path/to/check/caret-alignment.html'
$caretShot = Join-Path $caretWork 'chrome.png'
$caretLog = Join-Path $caretWork 'shell.log'
$savedLogFile = $env:AGB_LOG_FILE
$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_SHELL_NULL = '1'
$env:AGB_SHELL_UI_EDIT = '1'
$env:AGB_TEST_CARET_BLINK_MS = '60000'
$env:AGB_TEST_UI_EDIT = $caretUrl
$env:AGB_TEST_UI_EDIT_NO_SUBMIT = '1'
$env:AGB_TEST_CHROME_SHOT = $caretShot
$env:AGB_LOG_FILE = $caretLog
$caretShell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $caretWork 'profile'), 'about:blank') `
    -WorkingDirectory $caretWork -PassThru -WindowStyle Hidden

try {
    $caretDeadline = (Get-Date).AddMilliseconds($WaitMs + 1000)
    while ((Get-Date) -lt $caretDeadline -and -not $caretShell.HasExited) {
        if (Test-Path $caretShot) {
            $len1 = (Get-Item $caretShot).Length
            Start-Sleep -Milliseconds 120
            if ($len1 -gt 0 -and (Get-Item $caretShot).Length -eq $len1) { break }
        }
        Start-Sleep -Milliseconds 100
    }
    if (-not (Test-Path $caretShot)) { throw 'caret: chrome shot was not written' }
    Add-Type -AssemblyName System.Drawing.Common
    $bmp = [System.Drawing.Bitmap]::new($caretShot)
    $caretX = -1
    $caretTop = 0
    $caretBot = 0
    for ($x = 100; $x -lt $bmp.Width - 50; $x++) {
        $run = 0
        $maxRun = 0
        $runStart = 0
        $bestStart = 0
        for ($y = 0; $y -lt [Math]::Min(220, $bmp.Height); $y++) {
            $c = $bmp.GetPixel($x, $y)
            if ($c.R -gt 150 -and $c.G -gt 150 -and $c.B -gt 150) {
                if ($run -eq 0) { $runStart = $y }
                $run++
                if ($run -gt $maxRun) { $maxRun = $run; $bestStart = $runStart }
            } else { $run = 0 }
        }
        if ($maxRun -ge 16) { $caretX = $x; $caretTop = $bestStart; $caretBot = $bestStart + $maxRun - 1 }
    }
    if ($caretX -lt 0) {
        $problems += 'caret: no vertical caret column found in the address pill'
    } else {
        $lastInk = -1
        for ($x = 100; $x -lt $caretX; $x++) {
            for ($y = $caretTop; $y -le $caretBot; $y++) {
                $c = $bmp.GetPixel($x, $y)
                if ($c.R -gt 150 -and $c.G -gt 150 -and $c.B -gt 150) { $lastInk = $x; break }
            }
        }
        $gap = $caretX - $lastInk
        "caret: x=$caretX last-ink=$lastInk gap=$gap"
        if ($lastInk -lt 0 -or $gap -lt 1 -or $gap -gt 8) {
            $problems += "caret: drawn at x=$caretX but the last glyph ink ends at x=$lastInk (gap=$gap, want 1..8)"
        }
    }
    $bmp.Dispose()
} catch {
    $problems += "caret: $_"
} finally {
    if (-not $caretShell.HasExited) { Stop-Process -Id $caretShell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NULL, Env:AGB_SHELL_UI_EDIT, Env:AGB_TEST_UI_EDIT, Env:AGB_TEST_UI_EDIT_NO_SUBMIT, Env:AGB_TEST_CHROME_SHOT, Env:AGB_TEST_CARET_BLINK_MS -ErrorAction SilentlyContinue
    if ($savedLogFile) { $env:AGB_LOG_FILE = $savedLogFile } else { Remove-Item Env:AGB_LOG_FILE -ErrorAction SilentlyContinue }
    Remove-Item -Recurse -Force $caretWork -ErrorAction SilentlyContinue
}

# Caret blink: the offscreen field's caret is a shell-owned blink phase; with a
# short test interval the timer must alternate the phase (and the alignment
# case above freezes it visible with a long interval so pixels are stable).
$blinkWork = Join-Path $env:TEMP ('mb-caret-blink-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $blinkWork | Out-Null
$blinkLog = Join-Path $blinkWork 'shell.log'
$savedLogFile = $env:AGB_LOG_FILE
$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_SHELL_NULL = '1'
$env:AGB_SHELL_UI_EDIT = '1'
$env:AGB_TEST_UI_EDIT = 'abc'
$env:AGB_TEST_UI_EDIT_NO_SUBMIT = '1'
$env:AGB_TEST_CARET_BLINK_MS = '120'
$env:AGB_TEST_CARET_LOG = '1'
$env:AGB_LOG_FILE = $blinkLog
$blinkShell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $blinkWork 'profile'), 'about:blank') `
    -WorkingDirectory $blinkWork -PassThru -WindowStyle Hidden

try {
    $blinkDeadline = (Get-Date).AddMilliseconds($WaitMs + 1000)
    $blinkText = ''
    while ((Get-Date) -lt $blinkDeadline -and -not $blinkShell.HasExited) {
        if (Test-Path $blinkLog) {
            $blinkText = Get-Content -Raw $blinkLog
            $onSeen = ([regex]::Matches($blinkText, 'test: caret blink on')).Count
            $offSeen = ([regex]::Matches($blinkText, 'test: caret blink off')).Count
            if ($onSeen -ge 2 -and $offSeen -ge 1) { break }
        }
        Start-Sleep -Milliseconds 80
    }
    $onCount = ([regex]::Matches($blinkText, 'test: caret blink on')).Count
    $offCount = ([regex]::Matches($blinkText, 'test: caret blink off')).Count
    "caret: blink on=$onCount off=$offCount"
    if ($onCount -lt 1 -or $offCount -lt 1) {
        $problems += "caret: blink timer did not alternate (on=$onCount off=$offCount)"
    }
} catch {
    $problems += "caret blink: $_"
} finally {
    if (-not $blinkShell.HasExited) { Stop-Process -Id $blinkShell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NULL, Env:AGB_SHELL_UI_EDIT, Env:AGB_TEST_UI_EDIT, Env:AGB_TEST_UI_EDIT_NO_SUBMIT, Env:AGB_TEST_CARET_BLINK_MS, Env:AGB_TEST_CARET_LOG -ErrorAction SilentlyContinue
    if ($savedLogFile) { $env:AGB_LOG_FILE = $savedLogFile } else { Remove-Item Env:AGB_LOG_FILE -ErrorAction SilentlyContinue }
    Remove-Item -Recurse -Force $blinkWork -ErrorAction SilentlyContinue
}

# Case 4: the find bar's query field runs on the same offscreen component.
$findWork = Join-Path $env:TEMP ('mb-find-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $findWork | Out-Null
$findPage = Join-Path $findWork 'page.html'
'<!DOCTYPE html><html><body>alpha beta alpha</body></html>' | Set-Content -Encoding UTF8 $findPage
$findBefore = if (Test-Path $log) { (Get-Content $log).Count } else { 0 }

$env:AGB_SHELL_HIDDEN = '1'
$env:AGB_SHELL_NULL = '1'
$env:AGB_SHELL_UI_EDIT = '1'
$env:AGB_SHELL_FIND = '1'
$env:AGB_TEST_FIND_TEXT = 'alpha'
$findShell = Start-Process -FilePath $exe `
    -ArgumentList @('--userdata', (Join-Path $findWork 'profile'),
                    ('file:///' + ($findPage -replace '\\', '/'))) `
    -WorkingDirectory $findWork -PassThru -WindowStyle Hidden

try {
    Start-Sleep -Milliseconds $WaitMs

    $findLines = @(Get-Content $log | Select-Object -Skip $findBefore)
    $searched = @($findLines | Where-Object { $_ -match "find text='alpha' forward=1" })

    if ($searched.Count -eq 0) {
        $problems += 'find: typing in the offscreen find field never ran the search'
    }

    "find:  $($searched.Count) search(es)"
} finally {
    if (-not $findShell.HasExited) { Stop-Process -Id $findShell.Id -Force -ErrorAction SilentlyContinue }
    Remove-Item Env:AGB_SHELL_HIDDEN, Env:AGB_SHELL_NULL, Env:AGB_SHELL_UI_EDIT, Env:AGB_SHELL_FIND, Env:AGB_TEST_FIND_TEXT -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force $findWork -ErrorAction SilentlyContinue
}

if ($problems.Count -gt 0) {
    'FAIL: ' + ($problems -join '; ')
    $typedCase.Lines | Select-Object -Last 10 | ForEach-Object { "  $_" }
    exit 1
}

'PASS: typing and clicking in the offscreen address field reach navigation'
exit 0
