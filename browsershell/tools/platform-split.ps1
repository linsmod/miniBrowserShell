# 平台边界拆分清单（P2）：用 tools/funcmap.py 产出 CSV 与逐字搬运草稿。
#
#   pwsh -File tools\platform-split.ps1
#   pwsh -File tools\platform-split.ps1 -Source ..\temp\funcmap\main-pre-p2.c
#
# 产出（都在 temp\funcmap\, 不入库）：
#   platform.csv            源文件全部函数定义/声明 + 一级依赖 + in_target 标记
#   platform-extern.csv     目标函数用到的外部符号（win32 / other）
#   platform_win32.draft.c  进入目标文件的函数逐字拷贝（源文件顺序）
#
# seeds = 决定进入 platform_win32.c 的函数；stays = 虽然被它们调用、但留在
# main.c（之后改为 ShellPlatform 回调或 extern 桥）的函数。改这两张表就改了
# 拆分方案，CSV 与草稿随之更新。
#
# 这张表描述的是 P2 开始前的拆分方案。代码搬完之后这些函数已不在 main.c，
# 要复核清单就对搬迁前的版本跑（git show <rev>:browsershell/src/main.c），
# 否则 funcmap 会报 missing。

param(
    [string]$Source = 'src\main.c'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$seeds = @(
    'registerShellWindowClass',
    'shellProc',
    'shellProcInner',
    'paintShell',
    'paintCacheFree',
    'paintChromeToDc',
    'paintFindOverlayToDc',
    'paintStatusOverlayToDc',
    'dumpChromeShot',
    'dumpShellSurface',
    'shellFrameBorder',
    'applyWindowFrame',
    'updateWindowRegion'
) -join ','

$stays = @(
    # 窗口创建的业务部分：平台只负责 HWND，chrome/字段/tab 仍在这里装配
    'createShellWindow',
    # 光标几何：WM_MOUSELEAVE / WM_NCMOUSELEAVE 的判定（P3a 已随鼠标一起搬进平台，
    # 留在表里只为能对 P2 之前的版本复现清单）
    'cursorInClient', 'cursorInWindow',
    # 标签 / 导航 / 会话（平台只发回调）
    'focusPage', 'releasePageFocus', 'shellStateInit', 'saveSession', 'loadSession',
    'syncChrome', 'syncTabsDeviceScale', 'layoutAll', 'updateStatus', 'syncTabVisibility',
    'setActiveTab', 'cancelWarmSwitch', 'finishWarmSwitch', 'countUsedTabs', 'closeTab',
    'shellCheckCloseSlide', 'onPageMessage', 'showHangPrompt', 'createTab',
    'navGuardTick', 'showTabMenu', 'menuTestOpen', 'tabSearchClickTest',
    'settingsReply', 'showMainMenu', 'windowForHwnd',
    # 覆盖层 / 页面层（paintShell 通过回调取）
    'paintPageLayer', 'paintOverlays', 'syncFieldBackgrounds', 'invalidateChromeDirty',
    'armChromeAnimation', 'invalidateStatusOverlay', 'invalidateFindOverlay',
    # 字段编辑（P3/P4）
    'addressFieldMouse', 'addressFieldKey', 'addressFieldIme', 'addressFieldComposition',
    'focusAddressField', 'closeAddressField', 'focusFindField', 'findFieldMouse',
    'findFieldKey', 'findFieldIme', 'applyEditFonts',
    # 页面输入转发（P3）
    'pageForwardMouse', 'pageForwardKey', 'pageForwardIme',
    # chrome 命令 / 主题
    'handleShellCommand', 'shellThemeKind', 'rethemeShellWindow',
    'toggleFind', 'zoomStep', 'setZoom', 'updateToolbarState',
    'isFindRingPart', 'enterFindRingPart', 'stopActive',
    # 菜单 / 对话框 / 标签搜索 popup（P4）
    'closeTabSearchPopup', 'toggleTabSearchPopup', 'inspectStop',
    # 探针 / 离屏 / handoff（P5）
    'probeRun', 'probeUsage', 'uiShotMain', 'parseShellArgv', 'applySystemColorScheme',
    'profileKeyInit', 'createHandoffWindow', 'handoffClient', 'handoffProbeMain',
    'handleShortcut', 'dumpNullSurface', 'testParseMods', 'testParseVk'
) -join ','

$out = Join-Path $root 'temp\funcmap'
$input = if ([System.IO.Path]::IsPathRooted($Source)) { $Source } else { Join-Path $root $Source }

python (Join-Path $PSScriptRoot 'funcmap.py') $input `
    --out (Join-Path $out 'platform.csv') `
    --extern-out (Join-Path $out 'platform-extern.csv') `
    --emit-out (Join-Path $out 'platform_win32.draft.c') `
    --seed $seeds --stay $stays
