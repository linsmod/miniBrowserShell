# tools/boundary-check.ps1 - the platform boundary as a ratchet (static, no shell).
#
# Rules (docs/task-platform-boundary.md, "测试能力归属" and every slice's 验收):
#
#   - ui/ never names a platform message, a virtual key, the mouse-button mask,
#     the keyboard state, capture or window creation. The platform layer turns
#     those into UiPointerEvent / UiKeyEvent first, so `ui/` only ever sees
#     business events.
#   - main.c's platform surface only shrinks. Every boundary slice moves code
#     out of it, so the numbers below are an upper bound; a slice that moves
#     code must lower them, and nothing may raise them.
#
# The baseline is what is left today, not a target: popups (P4) and the probe
# (P5) still live in ui_* / main.c. Raising a number means the boundary leaked
# and needs a reason in the task document.
#
# Comment-only lines are ignored (they may name WM_* while explaining why it is
# not there any more).
#
#   pwsh -File tools\boundary-check.ps1
#
# Exit code: 0 when every file is at or below its bound, 1 otherwise.

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

# file -> highest number of platform symbols allowed (0 when not listed)
$uiBaseline = @{
    'ui_tabsearch.c' = 32   # P4: its own popup window and its own keys
    'ui_dialog.c'    = 22   # P4
    'ui_menu_host.c' = 16   # P4
    'ui_menu.c'      = 10   # P4
    'ui_textedit.c'  = 10   # P3b: key handling still switches on VK_*
    'ui_chrome.c'    = 1    # the --ui-shot offscreen executor
    'ui_chrome.h'    = 1
    'ui_dialog.h'    = 1
    'ui_menu_host.h' = 1
}

# main.c: lines naming a platform message. Counted as lines, not occurrences:
# the point is how much of the file still speaks Win32.
$mainBaseline = 113

$pattern = 'WM_[A-Z]|VK_[A-Z0-9]|MK_[A-Z]|GetKeyState|CreateWindow|SetCapture|SetFocus'

function Measure-Code($path, $regex, [switch]$Lines) {
    $code = Get-Content $path | Where-Object {
        $t = $_.Trim()
        $t -ne '' -and -not $t.StartsWith('//') -and -not $t.StartsWith('*') -and
            -not $t.StartsWith('/*')
    }

    $hits = $code | Select-String -Pattern $regex -AllMatches

    if ($Lines) {
        return @($hits).Count
    }

    $sum = ($hits | ForEach-Object { $_.Matches.Count } | Measure-Object -Sum).Sum
    if (-not $sum) { return 0 }
    return [int]$sum
}

$problems = @()

foreach ($file in (Get-ChildItem (Join-Path $root 'src\ui_*.c'), (Join-Path $root 'src\ui_*.h'))) {
    $name = $file.Name
    $bound = if ($uiBaseline.ContainsKey($name)) { $uiBaseline[$name] } else { 0 }
    $count = Measure-Code $file.FullName $pattern

    if ($count -gt $bound) {
        $problems += "${name}: $count platform symbols (bound $bound)"
    }
}

$main = Measure-Code (Join-Path $root 'src\main.c') 'WM_[A-Z]' -Lines
if ($main -gt $mainBaseline) {
    $problems += "main.c: $main lines name WM_* (bound $mainBaseline)"
}

if ($problems.Count -gt 0) {
    "FAIL: the platform boundary leaked:"
    $problems | ForEach-Object { "  $_" }
    "Move the code into src\platform_win32.c, or lower the bound in this script"
    "if a slice moved it out (docs/task-platform-boundary.md)."
    exit 1
}

"PASS: ui/ stays inside its bounds and main.c names WM_* on $main lines (bound $mainBaseline)"
exit 0
