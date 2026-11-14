# miniblink 132 非控件（离屏）集成

最后核对：2026-11-15 · 引擎 `mb132_x64.dll`（FileVersion `132.20250707.0.0`，SHA-256 `2B7C2F6BB1D7F8EC31D81ED1C676DA1AA66CF66D8C5FD7569626456384A40433`）
· 实测环境 Windows 11（10.0.26300），显示缩放 125%

结论：**支持**。`mbCreateWebView()` 创建的是"没有真窗口"的 webview，
渲染结果通过回调交出（BGRA 位图 / HDC / 共享纹理），输入通过 `mbFire*Event` 注入，
宿主自己拥有窗口、合成与绘制。引擎不创建任何子窗口，宿主甚至可以用零个 HWND。

本文件只描述**现在是什么**，数字都来自本机实测（见文末「验证」）；涉及的文件与行号在文中直接引用。

## 1. 两条集成路径

| | 控件方式（本项目 MiniShell 当前用法） | 非控件方式（本文） |
|---|---|---|
| 创建 | `mbCreateWebWindow(MB_WINDOW_TYPE_CONTROL, parent, ...)` | `mbCreateWebView()` |
| 窗口归属 | 引擎创建子 HWND，宿主把父窗口给它 | 宿主自己的窗口/纹理/画布，引擎不建窗口 |
| 绘制 | 引擎画进自己的子窗口 | 引擎画进内部位图，回调交给宿主 |
| 输入 | 引擎子窗口自己处理 `WM_*` | 宿主把 `WM_*` 翻译成 `mbFire*Event` |
| 适合 | Win32 桌面程序、嵌入现有窗口体系 | 自绘 UI、游戏、多后端渲染、无窗口宿主 |

`mb.h` 里两条路径的入口相邻：`mbCreateWebView`（`browsershell/src/mb.h:898`）、
`mbCreateWebWindow/Ex/CustomWindow`（`mb.h:902-904`）。窗口类型枚举 `MB_WINDOW_TYPE_POPUP /
MB_WINDOW_TYPE_TRANSPARENT / MB_WINDOW_TYPE_CONTROL` 在 `mb.h:637`。

## 2. 相关 DLL 导出（实测）

`mb132_x64.dll` 一共导出 251 个 `mb*` 函数（PE 导出表解析，`mb.h` 里的宏列表与之一致）。
非控件集成实际只用其中一小撮，全部确认存在：

| 导出 | `mb.h` | 作用 |
|---|---|---|
| `mbCreateWebView` | 898 | 创建无窗口 webview |
| `mbDestroyWebView` | 901 | 销毁 |
| `mbSetHandle` | 973 | 把宿主 HWND 告诉引擎（可选，见 §3） |
| `mbSetHandleOffset` | 974 | 绘制偏移（宿主坐标系与引擎不重合时） |
| `mbSetAutoDrawToHwnd` | 907 | 引擎是否自己把画面 blit 到 HWND；离屏时传 `FALSE` |
| `mbResize` | 1014 | 设定位图尺寸（宿主负责调用） |
| `mbOnPaintUpdated` | 1022 | 脏矩形 + HDC 回调 |
| `mbOnPaintBitUpdated` | 1023 | 脏矩形 + BGRA 位图回调 |
| `mbOnAcceleratedPaint` | 1024 | 共享纹理回调（硬件加速路径，未实测） |
| `mbGetLockedViewDC` / `mbUnlockViewDC` | 1078-1079 | 主动取内部 DIB 的 DC（必须配对） |
| `mbFireMouseEvent` | 1061 | 鼠标移动/按下/抬起/双击 |
| `mbFireMouseWheelEvent` | 1063 | 滚轮 |
| `mbFireKeyDown/Up/PressEvent` | 1064-1066 | 键盘 |
| `mbFireWindowsMessage` | 1067 | 转发任意窗口消息（IME、光标） |
| `mbSetFocus` / `mbKillFocus` | 1069-1070 | 键盘焦点 |
| `mbGetCaretRect` | 908 | 光标（caret）矩形 |
| `mbGetCursorInfoType` | 993 | 引擎判定的鼠标指针类型（本机离屏下恒为 -1，见 §8） |
| `mbSetZoomFactor` / `mbGetZoomFactor` | 996-997 | 缩放（离屏下还影响布局宽度，见 §6） |
| `mbSetHeadlessEnabled` | 968 | 关掉渲染，纯逻辑用 |

## 3. 生命周期与最小骨架

顺序（每一步都已在探针里跑过）：

1. `mbInit(NULL)` —— 所有 API 之前，且后续调用都在同一线程。
2. `mbCreateWebView()` —— 得到 `mbWebView`，此时没有任何窗口。**没有 HWND 也能正常渲染**（实测）。
3. 注册回调：`mbOnPaintBitUpdated` / `mbOnPaintUpdated` / `mbOnDocumentReady` /
   `mbOnLoadingFinish` / `mbOnJsQuery`（按需）。
4. `mbSetHandle(view, hwnd)` —— 可选。传了只影响引擎把哪些消息当成"自己的"、
   以及 `mbSetAutoDrawToHwnd(TRUE)` 时往哪 blit。**不传也能拿到完整画面和输入**（实测 `nohwnd`）。
5. `mbSetAutoDrawToHwnd(view, FALSE)` —— 宿主自己上屏时设 `FALSE`，否则引擎还会把同一帧 blit 到
   `mbSetHandle` 给的 HWND，多一次无用绘制。
6. `mbResize(view, w, h)` —— 位图尺寸，宿主在窗口尺寸变化时调用。首次加载前再
   `mbSetZoomFactor(view, 1.0f)` 一次可以让初始布局除以 dpr（见 §6；这个调用与高 DPI 支持函数无关）。
7. `mbLoadURL` / `mbLoadHtmlWithBaseUrl`。
8. 跑自己的消息循环（`PeekMessage/DispatchMessage`；纯 GUI-less 宿主可以只 `Sleep` 轮询，
   但字体/网络/定时器都依赖消息泵，仍建议有循环）。
9. `mbDestroyWebView` → `mbUninit`。销毁前必须等加载终止回调，见 §8。

```c
#include <windows.h>
#include "mb.h" /* browsershell/src/mb.h */

static mbWebView g_view;
static int g_w = 800, g_h = 600;

/* 位图回调：BGRA、自上而下、只在回调期间有效，必须当场拷走 */
static void MB_CALL_TYPE onPaintBit(mbWebView v, void* param, const void* buffer,
                                    const mbRect* r, int width, int height)
{
    (void)v; (void)param; (void)r;
    /* buffer = width*height*4，行序 top-down，字节序 B,G,R,A */
    uploadToMyTexture(buffer, width, height);
}

/* HDC 回调：直接 BitBlt 到自己的 DC */
static void MB_CALL_TYPE onPaintHdc(mbWebView v, void* param, const HDC hdc,
                                    int x, int y, int cx, int cy)
{
    (void)v; (void)param;
    BitBlt(g_backDc, x, y, cx, cy, hdc, x, y, SRCCOPY);
}

int main(void)
{
    mbInit(NULL);
    g_view = mbCreateWebView();
    mbSetAutoDrawToHwnd(g_view, FALSE);
    mbOnPaintBitUpdated(g_view, onPaintBit, NULL);
    mbOnPaintUpdated(g_view, onPaintHdc, NULL);   /* HDC 与位图二选一即可 */
    mbResize(g_view, g_w, g_h);
    mbLoadURL(g_view, "https://example.com/");

    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        renderFrame();
    }
}
```

`uploadToMyTexture` / `g_backDc` / `renderFrame` 是宿主侧的占位（上传纹理、后台 DC、合成一帧），
不属于 miniblink API。

可运行的等价实现（C#/PowerShell，不需要编译器）见 `browsershell/tools/offscreen-probe.ps1`，
它只用 `mb132_x64.dll`，`-Case basic|input|resize|nohwnd|autodraw|dpi|scale`。

## 4. 拿画面的三种方式

### 4.1 `mbOnPaintBitUpdated`（推荐给自绘后端）

```c
typedef void (MB_CALL_TYPE* mbPaintBitUpdatedCallback)(
    mbWebView webView, void* param, const void* buffer,
    const mbRect* r, int width, int height);
```

实测（400×300 的 view，页面上 200×100 的红块）：

- `buffer` 是整幅图，不是只有脏区；`width/height` 是整幅尺寸（= 上一次 `mbResize`）。
- 像素格式 BGRA，行序自上而下（红块落在第 0..124 行），一行 `width*4` 字节。
- `r` 是本次脏矩形 `{x, y, w, h}`，只想上传局部时用它。
- 指针只在回调内有效，必须当场 `memcpy`/上传纹理；回调返回后再读是未定义行为。
- 回调在**调用 `mbInit` 的那个线程**上执行（实测同一线程 ID），不需要再 marshal。
- 一次页面提交通常只有 1-2 次回调，不是每帧；页面不动就不回调。

### 4.2 `mbOnPaintUpdated`（HDC，GDI 宿主最省事）

```c
typedef void (MB_CALL_TYPE* mbPaintUpdatedCallback)(
    mbWebView webView, void* param, const HDC hdc, int x, int y, int cx, int cy);
```

`hdc` 是引擎内部 DIB 的 DC，脏矩形 `(x,y,cx,cy)`，直接
`BitBlt(dstDc, x, y, cx, cy, hdc, x, y, SRCCOPY)` 即可。本机实测回调确实触发，
`GetPixel` 在 `(10,10)` 读到 `0x0000FF`（红），与位图回调一致。

### 4.3 `mbGetLockedViewDC` / `mbUnlockViewDC`（随时抓帧）

需要"现在就要一帧"（例如没有回调时的定时合成）时用：

```c
HDC dc = mbGetLockedViewDC(view);
/* 读像素 / BitBlt */
mbUnlockViewDC(view);   /* 必须配对，否则引擎内部锁不释放 */
```

实测返回非空 DC，`GetPixel` 读到正确颜色。文档也明确要求配对调用。

### 4.4 `mbOnAcceleratedPaint`（硬件加速，未实测）

签名 `(webView, param, int type, const mbRect* dirtyRects, size_t count, void* sharedHandle)`，
导出存在，但官方文档把硬件加速列为"开发中"；本机探针**没有**验证它。用之前先自己试，
并准备 `mbOnPaintBitUpdated` 兜底。

### 4.5 一次性抓图 / 打印

不需要回调也能出图：`mbUtilScreenshot`、`mbGetWindowScreenshotSync`、
`mbUtilPrintToBitmap`、`mbUtilPrintToPdf`、`mbUtilPrint`，都在导出表里，离屏 view 同样可用。

## 5. 输入

### 5.1 坐标是**设备像素**，不是 CSS 像素

实测（125% 缩放，位图 400×300）：`mbFireMouseEvent(view, WM_LBUTTONDOWN, 75, 150, ...)`
命中的是页面里 CSS 坐标 `(60,120)` 的元素；用 CSS 坐标 `(60,120)` 去 fire，命中的是
`(48,96)` 的位置。比例正好 1.25。所以：

- 宿主输入坐标 → 乘以 `devicePixelRatio`（或除以自己的显示缩放）后再 fire。
- 页面里 `MouseEvent.clientX/clientY` 是 CSS 像素。
- `mbGetCaretRect` 返回的也是设备像素（实测 `23,140 3x10`）。

### 5.2 鼠标

```c
mbFireMouseEvent(view, WM_MOUSEMOVE,   x, y, flags);
mbFireMouseEvent(view, WM_LBUTTONDOWN, x, y, MB_LBUTTON);
mbFireMouseEvent(view, WM_LBUTTONUP,   x, y, 0);
mbFireMouseWheelEvent(view, x, y, -WHEEL_DELTA, 0);   /* delta 同 WM_MOUSEWHEEL */
```

`message` 直接用 Win32 `WM_*` 值（`MB_MSG_*` 枚举就是同一批常量，`mb.h:96-108`），
`flags` 用 `MB_SHIFT/MB_CONTROL/MB_LBUTTON/MB_RBUTTON/MB_MBUTTON`（`mb.h:83-89`）。
实测一次 down+up 就把输入框 focus 上了，页面收到 `click`。

### 5.3 键盘

```c
mbSetFocus(view);                                   /* 不调这个，按键不进页面 */
mbFireKeyDownEvent(view, VK_A, 0, 0);
mbFireKeyPressEvent(view, 'a', 0, 0);               /* 字符输入走这个，参数是 charCode */
mbFireKeyUpEvent(view, VK_A, 0, 0);
```

实测：`mbSetFocus` + 三个事件后，页面输入框 `value` 变成 `a`（页面用 `input` 事件回报）。
`flags` 用 `MB_REPEAT / MB_EXTENDED`。失去焦点要 `mbKillFocus`。

### 5.4 IME / 光标消息

`mbFireWindowsMessage(view, hwnd, msg, wParam, lParam, &result)` 把任意窗口消息交给引擎，
官方文档明确说离屏模式下光标消息、`WM_IME_STARTCOMPOSITION` 等走这里。
本机只验证了它能调用不崩、对 `WM_SETCURSOR` 无副作用，**IME 提交没有实测**（需要真实输入法）。

### 5.5 拖拽 / 右键菜单

`mbSetDragDropEnable`、`mbSetDragEnable` 先关掉，否则引擎会尝试吞宿主消息；
右键菜单 `mbSetContextMenuEnabled(FALSE)` + 宿主自己弹（本项目控件模式的经验同样适用）。

## 6. DPI 与缩放（有坑，实测数字）

先说结论：**和高 DPI 支持函数无关**。进程什么都不设、`SetProcessDPIAware()`、
`SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`、`mbEnableHighDPISupport()`
（放在 `mbInit` 前 / `mbInit` 后 / `mbCreateWebView` 后）——七种组合测下来
`devicePixelRatio`、`innerWidth`、着色像素数完全一样（dpr 1.25、`innerWidth` = 位图宽、
200×100 红块 31250 px）。`mbEnableHighDPISupport` 在这个 DLL 上对离屏 view 的布局没有可观测影响。

真正的现象是**首次布局没有除以 devicePixelRatio**：

| 时机 | dpr | `innerWidth` | 200×100 红块着色 |
|---|---|---|---|
| `mbCreateWebView` → `mbResize(400,300)` → 首次加载 | 1.25 | 400 | 250×125 = 31250（按 1.25 画，右下被裁） |
| 首次加载**前**调 `mbSetZoomFactor(v)`（v = 0.5 / 1.0 / 1.25 / 2.0 结果完全一样） | 1.25 | **320** | 250×125 |
| 首次加载后做一次**尺寸不同**的 `mbResize` | 1.25 | 新宽/1.25（400→320，320→256） | 按 1.25 |
| 首次加载后 `mbSetZoomFactor(f)` 再重新加载 | **变成 f** | 400/f | f=1.0→20000（1:1）；f=1.25→48672（≈1.5625²，画两次）；f=2→超屏被裁 |

读法：

- `innerWidth` = 位图宽、着色却按 1.25 倍，意味着页面以为有 400 CSS px，实际只有 320 装得进画面：
  右边和下边被裁掉——这就是本项目 `AGENTS.md` 里同源的 DPI 问题。
- 同尺寸的 `mbResize(400,300)` 不会触发重排（页面连 `resize` 事件都收不到）；只有真实尺寸变化才修布局。
- **不要用"加载后调 `mbSetZoomFactor`"来修 DPI**：它真的会把 dpr 改成 f，内容再按 dpr×f 画两次，
  `f=1.0` 还会把系统的 125% 丢掉，变成 1:1。
- 可用的两种修法：① 首次 `mbLoad*` **之前**调一次 `mbSetZoomFactor`（值被忽略，只触发一次重新计算）；
  ② 首次加载完成后做一次真实尺寸变化的 `mbResize`。
- 页面脚本的 ready 上报可能早于布局，偶尔读到 `innerWidth=0`；判断时以 `resize` 事件或第二次读取为准。

## 7. 与控件模式的差异速查

| 能力 | 控件模式 | 非控件模式 |
|---|---|---|
| 引擎建窗口 | 是（CONTROL/POPUP/TRANSPARENT） | 否 |
| `mbShowWindow` | 需要 | 无意义 |
| 上屏 | 引擎负责 | 宿主从回调/DC 取帧 |
| 输入 | 引擎处理 `WM_*` | 宿主 `mbFire*Event`，坐标乘 dpr |
| 焦点 | 引擎窗口焦点 | 宿主 `mbSetFocus/mbKillFocus` |
| IME | 引擎窗口自己收 | `mbFireWindowsMessage` 转发 |
| 鼠标指针形状 | 引擎设置真实 cursor | `mbGetCursorInfoType` 不可用（恒 -1），宿主自己判 |
| 透明背景 | `MB_WINDOW_TYPE_TRANSPARENT` / `mbSetTransparent` | `mbSetTransparent(view, TRUE)`，位图 alpha 是否可依赖未验证 |
| 内存/性能 | 多一个 HWND 与一次 blit | 少一次 blit，但每帧上传纹理的成本在宿主 |

## 8. 已知坑（全部有实测或本仓库踩坑记录）

- **请求在途时 `mbDestroyWebView` 会崩**：网络完成回调进已释放的 view，`mb132_x64.dll+0x5e666f`
  读 `[0xF0]` 直接 AV。必须等 `mbOnLoadingFinish`（已提交）或 `mbOnLoadUrlFail`（未提交）再销毁。
  最小复现：`browsershell/tools/repro-destroy-inflight.ps1`。
- **`mbGetCursorInfoType` 在离屏下恒为 -1**：链接上移动、转发 `WM_SETCURSOR` 都是 -1。
  宿主自己判指针形状（例如对光标位置 `elementFromPoint` 取 `computedStyle.cursor`）。
- **`mbRunJs` 别在文档 ready 之前发**，会打到已换掉的 frame 上崩；用
  `mbOnDocumentReady`/`mbOnLoadingFinish` 之后发。
- **`mbGetGlobalExecByFrame` 在本 DLL 上返回 0**（JS 返回值读不出来）。要拿页面数据用
  `mbOnJsQuery` + 页面 `mbQuery(...)`，这是本项目 prelude 的做法；`mbRunJs` 的 callback 里
  `es` 也是空。实测 confirm：探针就是靠 `mbQuery` 把 `dpr/innerWidth/focus/input` 报出来的。
- **`mbOnDocumentReady` 对很快的页面可能不触发**：控件模式下本项目就踩过，所以
  loadingFinish 时若没 ready 要自己补注入；离屏同理，别把它当唯一信号。
- **`mbOnNetGetFavicon` 是空实现**（DLL 只存回调），favicon 要自己取。
- **`mbNetCreateWebUrlRequest` 的 mime 不能传 NULL**，会 AV。
- **`mbNetStartUrlRequest` 恒返回 1**，不是 request id，拿它去 cancel 会崩。
- **`mbSetAutoDrawToHwnd(TRUE/FALSE)` 不改变回调是否触发**（实测两边都回调）；
  它只决定引擎是否额外往 HWND 画。别用"回调有没有来"判断这个开关。
- 无窗口模式下 `mbSetHandle` 不是必需，但**传了更接近引擎预期**：焦点/IME/光标相关的
  消息路径都以它为目标。宿主没有 HWND（例如自绘框架）时先跑 `-Case nohwnd` 确认自己的场景。

## 9. 验证

探针：`browsershell/tools/offscreen-probe.ps1`（纯 `mb132_x64.dll`，宿主窗口始终隐藏，
不抢鼠标键盘，不截桌面）。

```powershell
cd browsershell\tools
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case basic   # 画面回调/尺寸/像素/线程
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case input   # 点击、键入、caret、cursor
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case resize  # mbResize 生效
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case nohwnd  # 完全没有 HWND
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case autodraw# 开关语义 + mbGetLockedViewDC
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case dpi     # 500x375 时的布局/位图关系
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case scale   # 加载前 mbSetZoomFactor：初始布局对齐
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case hidpi -HiDpi enable-before-init  # 高 DPI 函数对照（none/enable-before-init/enable-after-init/enable-after-create/aware/aware-v2/aware-v2-enable）
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case zoomf -Zoom 1.25                 # 加载后设 zoom：dpr 被改、画两次
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case resizeafter             # 加载后 resize + 重新加载
pwsh -NoProfile -File .\offscreen-probe.ps1 -Case resizeonly              # 加载后只 resize（同尺寸不算）
```

`hidpi` / `zoomf` / `resizeafter` / `resizeonly` 是**对照实验**，只打印数据、不做断言；
其余 7 个 case 断言。

本次结果（2026-11-15，`mb132_x64.dll` 见文首 SHA-256）：7 个 case 全部 `PASS`，
单次运行 3-8 秒。`basic` 的关键输出：

```text
ready dpr=1.25 inner=400x300
paintUpdated(hdc) calls=2  paintBitUpdated calls=2
last paint size=400x300  red pixels in last buffer=31250  red rows 0..124  (top-down)
paint callback thread=32016  host (calling) thread=32016  (same thread)
```

## 10. 未验证 / 能力缺口

- `mbOnAcceleratedPaint`（共享纹理 / 硬件加速）：只确认导出存在，未跑通。
- IME 合成（`WM_IME_*` 经 `mbFireWindowsMessage`）：没有真实输入法参与，未验证。
- 位图的 alpha 通道语义（能否直接做半透明合成）：未验证。
- 多实例并发（同进程多个 `mbCreateWebView`）：未验证；本项目控件模式是多 view 的，离屏应同理。
- 非 Windows 宿主：API 里只有 `mbCreateWebViewBindGtkWindow`（GTK 绑定），文件说明也写"目前仅支持 Windows"。
  想在 Linux/macOS 宿主里用，需要另行评估，不要假设可用。
- 拖动/触控（`mbSetTouchEnabled`、`mbSetSystemTouchEnabled`）：导出存在，未验证。
## 与 offline backend 的关系（2026-11-15）

外壳的视图后端由 `browsershell/src/view_backend.h` 选择：`engine`（现在的窗口控件）或
`offline`（每个标签一个普通子窗口，不创建引擎，不加载页面）。目前 `offline` 只是占位实现，
用来在没有引擎时开发、测试 UI。

本文验证的"无控件离屏渲染"是 `offline` 后端未来的正式实现：`mbCreateWebView` 不建窗口 +
`mbOnPaintBitUpdated` 收帧 + `mbFire*Event` 输入，正好接在这张后端表上。接入时把
`AgaveWebView` 的 45 个入口收进 vtable，让每个后端只实现一张表；顺序上先落离屏后端，
再考虑第二个引擎。