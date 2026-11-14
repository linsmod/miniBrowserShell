# offscreen-probe.ps1 - verify miniblink's "no control" (windowless/offscreen) integration path
# with nothing but mb132_x64.dll. No shell, no visible window: the host window is created
# hidden and never shown, so it is safe to run while the user is on the desktop.
#
#   pwsh -File offscreen-probe.ps1 -Case basic
#   pwsh -File offscreen-probe.ps1 -Case input
#   pwsh -File offscreen-probe.ps1 -Case resize
#   pwsh -File offscreen-probe.ps1 -Case nohwnd
#   pwsh -File offscreen-probe.ps1 -Case autodraw
#   pwsh -File offscreen-probe.ps1 -Case hidpi -HiDpi enable-before-init   # DPI 感知对照
#   pwsh -File offscreen-probe.ps1 -Case zoomf -Zoom 1.25                 # 加载后设 zoom
#   pwsh -File offscreen-probe.ps1 -Case scale -Zoom 1.0                  # 加载前设 zoom
#   pwsh -File offscreen-probe.ps1 -Case resizeafter                      # 加载后 resize 再加载
#   pwsh -File offscreen-probe.ps1 -Case resizeonly                       # 加载后只 resize
#
# Exit codes: 0 pass, 3 assertion failed, 4 crash/exception, 5 dll not found.
#
# What each case proves (see docs/arch-mb-offscreen.md):
#   basic    mbCreateWebView + mbSetHandle(hwnd) + mbSetAutoDrawToHwnd(FALSE) +
#            mbOnPaintBitUpdated/mbOnPaintUpdated deliver real BGRA pixels at the size
#            passed to mbResize, without the engine owning a child window.
#   input    offscreen hit testing: mbFireMouseEvent moves/clicks, mbFireKeyDownEvent +
#            mbFireKeyPressEvent type into a focused input, mbGetCaretRect reports.
#            The page reports through mbQuery/mbOnJsQuery (the prelude-free way to get
#            data out of the view: mbGetGlobalExecByFrame returns 0 in this build).
#   resize   mbResize changes the offscreen bitmap size (paint callback w/h follow).
#   nohwnd   mbCreateWebView works with no HWND at all (mbSetHandle never called).
#   autodraw mbSetAutoDrawToHwnd(TRUE) keeps paint callbacks; it only controls whether
#            the engine also blits into the HWND itself.
#   hidpi    DPI awareness / mbEnableHighDPISupport make no difference to the layout
#            mismatch (seven combinations, identical results). -HiDpi picks the variant.
#   scale    mbSetZoomFactor called BEFORE the first load fixes the initial layout
#            (innerWidth = bitmap/dpr); the factor value is ignored (0.5..2.0 identical).
#   zoomf    mbSetZoomFactor called AFTER load changes devicePixelRatio itself and
#            double-scales the painting - do not use it as a DPI fix.
#   resizeafter / resizeonly
#            a real size change after load also fixes the layout; a same-size
#            mbResize does not (no relayout, no resize event).
param(
    [ValidateSet('basic', 'input', 'resize', 'nohwnd', 'autodraw', 'dpi', 'scale', 'hidpi', 'zoomf', 'resizeafter', 'resizeonly')]
    [string]$Case = 'basic',
    [double]$Zoom = 1.0,
    [ValidateSet('none', 'enable-before-init', 'enable-after-init', 'enable-after-create', 'aware', 'aware-v2', 'aware-v2-enable')]
    [string]$HiDpi = 'none',
    [string]$Dll = '',
    [int]$Width = 400,
    [int]$Height = 300
)

$ErrorActionPreference = 'Stop'

if (-not $Dll) {
    foreach ($candidate in @(
            (Join-Path $PSScriptRoot 'mb132_x64.dll'),
            (Join-Path $PSScriptRoot '..\mb132_x64.dll'),
            (Join-Path $PSScriptRoot '..\..\mb132_x64.dll'))) {
        if (Test-Path $candidate) { $Dll = $candidate; break }
    }
}
if (-not $Dll -or -not (Test-Path $Dll)) { Write-Host 'mb132_x64.dll not found'; exit 5 }
$Dll = (Resolve-Path $Dll).Path
if ([IntPtr]::Size -ne 8) { throw 'run under 64-bit PowerShell (x64 DLL)' }

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

public static class MbOff
{
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int x, y, w, h; }
    [StructLayout(LayoutKind.Sequential)] public struct MSG {
        public IntPtr hwnd; public uint message; public IntPtr wParam; public IntPtr lParam;
        public uint time; public int ptX, ptY; public uint lPrivate;
    }

    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] public static extern bool SetDllDirectoryW(string p);
    [DllImport("kernel32.dll")] public static extern IntPtr GetModuleHandleW(IntPtr n);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern IntPtr CreateWindowExW(uint ex, string cls, string title, uint style,
        int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr param);
    [DllImport("user32.dll")] public static extern bool DestroyWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PeekMessageW(ref MSG m, IntPtr h, uint lo, uint hi, uint rm);
    [DllImport("user32.dll")] public static extern bool TranslateMessage(ref MSG m);
    [DllImport("user32.dll")] public static extern IntPtr DispatchMessageW(ref MSG m);
    [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc, int x, int y);

    // ---- exports used by the probe ----
    [DllImport("mb132_x64.dll")] public static extern void mbInit(IntPtr settings);
    [DllImport("mb132_x64.dll")] public static extern void mbUninit();
    [DllImport("mb132_x64.dll")] public static extern IntPtr mbCreateWebView();
    [DllImport("mb132_x64.dll")] public static extern void mbDestroyWebView(IntPtr v);
    [DllImport("mb132_x64.dll")] public static extern void mbSetHandle(IntPtr v, IntPtr hwnd);
    [DllImport("mb132_x64.dll")] public static extern void mbSetHandleOffset(IntPtr v, int x, int y);
    [DllImport("mb132_x64.dll")] public static extern void mbSetAutoDrawToHwnd(IntPtr v, int b);
    [DllImport("mb132_x64.dll")] public static extern void mbSetZoomFactor(IntPtr v, float f);
    [DllImport("mb132_x64.dll")] public static extern void mbEnableHighDPISupport();
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
    [DllImport("gdi32.dll")] public static extern int GetDeviceCaps(IntPtr dc, int index);
    [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr hwnd, IntPtr dc);
    [DllImport("mb132_x64.dll")] public static extern void mbResize(IntPtr v, int w, int h);
    [DllImport("mb132_x64.dll")] public static extern void mbLoadHtmlWithBaseUrl(IntPtr v, string html, string baseUrl);
    [DllImport("mb132_x64.dll")] public static extern void mbLoadURL(IntPtr v, string url);
    [DllImport("mb132_x64.dll")] public static extern void mbWake(IntPtr v);
    [DllImport("mb132_x64.dll")] public static extern void mbSetFocus(IntPtr v);
    [DllImport("mb132_x64.dll")] public static extern void mbKillFocus(IntPtr v);
    [DllImport("mb132_x64.dll")] public static extern int mbFireMouseEvent(IntPtr v, uint msg, int x, int y, uint flags);
    [DllImport("mb132_x64.dll")] public static extern int mbFireKeyDownEvent(IntPtr v, uint vk, uint flags, int sys);
    [DllImport("mb132_x64.dll")] public static extern int mbFireKeyUpEvent(IntPtr v, uint vk, uint flags, int sys);
    [DllImport("mb132_x64.dll")] public static extern int mbFireKeyPressEvent(IntPtr v, uint ch, uint flags, int sys);
    [DllImport("mb132_x64.dll")] public static extern int mbGetCursorInfoType(IntPtr v);
    [DllImport("mb132_x64.dll")] public static extern int mbFireWindowsMessage(IntPtr v, IntPtr hwnd, uint msg, IntPtr wparam, IntPtr lparam, out IntPtr result);
    [DllImport("mb132_x64.dll")] public static extern void mbGetCaretRect(IntPtr v, out RECT r);
    [DllImport("mb132_x64.dll")] public static extern int mbGetContentWidth(IntPtr v);
    [DllImport("mb132_x64.dll")] public static extern int mbGetContentHeight(IntPtr v);
    [DllImport("mb132_x64.dll")] public static extern IntPtr mbGetLockedViewDC(IntPtr v);
    [DllImport("mb132_x64.dll")] public static extern void mbUnlockViewDC(IntPtr v);

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    public delegate void PaintUpdatedCb(IntPtr v, IntPtr param, IntPtr hdc, int x, int y, int cx, int cy);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    public delegate void PaintBitCb(IntPtr v, IntPtr param, IntPtr buffer, ref RECT r, int width, int height);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    public delegate void DocReadyCb(IntPtr v, IntPtr param, IntPtr frame);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    public delegate void FinishCb(IntPtr v, IntPtr param, IntPtr frame, string url, int result, string reason);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    public delegate void JsQueryCb(IntPtr v, IntPtr param, IntPtr es, long queryId, int customMsg, IntPtr request);

    [DllImport("mb132_x64.dll")] public static extern void mbOnPaintUpdated(IntPtr v, PaintUpdatedCb cb, IntPtr p);
    [DllImport("mb132_x64.dll")] public static extern void mbOnPaintBitUpdated(IntPtr v, PaintBitCb cb, IntPtr p);
    [DllImport("mb132_x64.dll")] public static extern void mbOnDocumentReady(IntPtr v, DocReadyCb cb, IntPtr p);
    [DllImport("mb132_x64.dll")] public static extern void mbOnLoadingFinish(IntPtr v, FinishCb cb, IntPtr p);
    [DllImport("mb132_x64.dll")] public static extern void mbOnJsQuery(IntPtr v, JsQueryCb cb, IntPtr p);

    // ---- state ----
    static IntPtr view, host;
    static int dcPaints, bitPaints, dcRed, dcSamples, lastW, lastH;
    static int redInSnap, snapW, snapH, firstRedRow = -1, lastRedRow = -1;
    static uint paintThread;
    static string lastUrl = "", lastResult = "?";
    static volatile bool docReady;
    static byte[] snap = new byte[0];
    static List<string> reports = new List<string>();
    static PaintUpdatedCb puc = OnPaintUpdated;
    static PaintBitCb pbc = OnPaintBit;
    static DocReadyCb drc = OnDocReady;
    static FinishCb fcb = OnFinish;
    static JsQueryCb jqc = OnJsQuery;

    static void OnPaintUpdated(IntPtr v, IntPtr p, IntPtr hdc, int x, int y, int cx, int cy)
    {
        dcPaints++;
        // sample a grid inside the dirty rect; GetPixel returns COLORREF (0x00BBGGRR)
        int stepX = Math.Max(1, cx / 16), stepY = Math.Max(1, cy / 16);
        for (int yy = y + stepY / 2; yy < y + cy; yy += stepY)
            for (int xx = x + stepX / 2; xx < x + cx; xx += stepX)
            {
                uint c = GetPixel(hdc, xx, yy);
                dcSamples++;
                if ((c & 0xFFFFFF) == 0x0000FF) dcRed++;
            }
    }

    static void OnPaintBit(IntPtr v, IntPtr p, IntPtr buffer, ref RECT r, int width, int height)
    {
        bitPaints++;
        paintThread = GetCurrentThreadId();
        lastW = width; lastH = height;
        int bytes = width * height * 4;
        if (buffer == IntPtr.Zero || bytes <= 0 || bytes > 64 * 1024 * 1024) return;
        if (snap.Length != bytes) snap = new byte[bytes];
        Marshal.Copy(buffer, snap, 0, bytes);
        snapW = width; snapH = height;
        int red = 0;
        for (int i = 0; i + 3 < bytes; i += 4)
            if (snap[i] == 0 && snap[i + 1] == 0 && snap[i + 2] == 255) red++;
        redInSnap = red;
        firstRedRow = -1; lastRedRow = -1;
        for (int yy = 0; yy < height; yy++)
            for (int xx = 0; xx < width; xx++)
            {
                int i = (yy * width + xx) * 4;
                if (snap[i] == 0 && snap[i + 1] == 0 && snap[i + 2] == 255)
                {
                    if (firstRedRow < 0) firstRedRow = yy;
                    lastRedRow = yy;
                    break;
                }
            }
    }

    static void OnDocReady(IntPtr v, IntPtr p, IntPtr frame) { docReady = true; }
    static void OnFinish(IntPtr v, IntPtr p, IntPtr frame, string url, int result, string reason)
    {
        lastUrl = url ?? ""; lastResult = ((MBLoadingResult)result).ToString();
        if (!string.IsNullOrEmpty(reason)) lastResult += " " + reason;
    }
    static void OnJsQuery(IntPtr v, IntPtr p, IntPtr es, long queryId, int customMsg, IntPtr request)
    {
        string s = request == IntPtr.Zero ? "<null>" : (Marshal.PtrToStringUTF8(request) ?? "<null>");
        reports.Add(s);
    }
    enum MBLoadingResult { MB_LOADING_SUCCEEDED = 0, MB_LOADING_FAILED = 1, MB_LOADING_CANCELED = 2 }

    static void Pump(int ms)
    {
        MSG m = new MSG();
        long end = Environment.TickCount64 + ms;
        while (Environment.TickCount64 < end)
        {
            while (PeekMessageW(ref m, IntPtr.Zero, 0, 0, 1))
            { TranslateMessage(ref m); DispatchMessageW(ref m); }
            System.Threading.Thread.Sleep(2);
        }
    }

    // Page reports every interesting event through mbQuery -> mbOnJsQuery.
    const string HtmlHead = "<html><body style='margin:0;background:#ffffff'>" +
        "<div id=red style='width:200px;height:100px;background:COLOR'></div>" +
        "<input id=i style='margin:8px;width:180px;height:24px'>" +
        "<div style='height:40px'></div>" +
        "<a id=a href='javascript:void(0)' style='display:block;padding:10px'>link</a>" +
        "<script>" +
        "function report(t){ try{ mbQuery(0x1234, String(t), function(){}); }catch(e){} }" +
        "report('ready dpr='+window.devicePixelRatio+' inner='+innerWidth+'x'+innerHeight);" +
        "addEventListener('mousemove',function(e){report('move '+e.clientX+','+e.clientY)},true);" +
        "addEventListener('resize',function(){report('resize inner='+innerWidth+'x'+innerHeight)});" +
        "addEventListener('click',function(e){report('click '+e.clientX+','+e.clientY)},true);" +
        "document.getElementById('i').addEventListener('focus',function(){report('focus '+this.id)});" +
        "document.getElementById('i').addEventListener('input',function(){report('input '+this.value)});" +
        "document.getElementById('a').addEventListener('mouseover',function(){report('over #a')});" +
        "</script></body></html>";

    static string Html(string color) { return HtmlHead.Replace("COLOR", color); }

    static int Fail(string msg) { Console.WriteLine("FAIL: " + msg); Console.Out.Flush(); return 3; }
    static void Info(string msg) { Console.WriteLine("     " + msg); }
    static bool Saw(string prefix)
    {
        foreach (var r in reports) if (r.StartsWith(prefix)) return true;
        return false;
    }
    static string LastWith(string prefix)
    {
        string hit = "<none>";
        foreach (var r in reports) if (r.StartsWith(prefix)) hit = r;
        return hit;
    }

    // Common setup: hidden host window + viewless webview.
    static bool Setup(bool useHwnd, bool autoDraw, int w, int h)
    {
        mbInit(IntPtr.Zero);
        host = CreateWindowExW(0, "STATIC", "mb-offscreen-probe", 0x80000000u, 0, 0, w, h,
                               IntPtr.Zero, IntPtr.Zero, GetModuleHandleW(IntPtr.Zero), IntPtr.Zero);
        if (host == IntPtr.Zero) { Console.WriteLine("FAIL: CreateWindowEx failed"); return false; }
        view = mbCreateWebView();
        if (view == IntPtr.Zero) { Console.WriteLine("FAIL: mbCreateWebView returned NULL"); return false; }
        if (useHwnd) mbSetHandle(view, host);
        mbSetAutoDrawToHwnd(view, autoDraw ? 1 : 0);
        mbOnPaintUpdated(view, puc, IntPtr.Zero);
        mbOnPaintBitUpdated(view, pbc, IntPtr.Zero);
        mbOnDocumentReady(view, drc, IntPtr.Zero);
        mbOnLoadingFinish(view, fcb, IntPtr.Zero);
        mbOnJsQuery(view, jqc, IntPtr.Zero);
        mbResize(view, w, h);
        mbLoadHtmlWithBaseUrl(view, Html("#ff0000"), "http://offscreen.test/");
        long end = Environment.TickCount64 + 8000;
        while (!docReady && Environment.TickCount64 < end) Pump(50);
        Pump(600);
        return true;
    }

    static void Teardown()
    {
        if (view != IntPtr.Zero) mbDestroyWebView(view);
        view = IntPtr.Zero;
        if (host != IntPtr.Zero) DestroyWindow(host);
        host = IntPtr.Zero;
        mbUninit();
    }

    public static int Run(string c)
    {
        switch (c)
        {
        case "basic": return Basic();
        case "input": return Input();
        case "resize": return Resize();
        case "nohwnd": return NoHwnd();
        case "autodraw": return AutoDraw();
        case "dpi": return Dpi();
        case "scale": return Scale();
        case "hidpi": return HiDpi();
        case "zoomf": return Zoomf();
        case "resizeafter": return ResizeAfter();
        case "resizeonly": return ResizeOnly();
        }
        return 2;
    }

    // Is mbResize in device pixels? Ask for 500x375 (= 400x300 CSS at dpr 1.25).
    static int Dpi()
    {
        if (!Setup(true, false, 500, 375)) return 4;
        Info(LastWith("ready"));
        Info("requested 500x375 -> buffer " + lastW + "x" + lastH + " red=" + redInSnap +
             " content=" + mbGetContentWidth(view) + "x" + mbGetContentHeight(view));
        if (lastW != 500 || lastH != 375) return Fail("paint buffer did not take the requested size");
        Console.WriteLine("PASS dpi");
        Teardown();
        return 0;
    }

    // mbSetZoomFactor(1) is the only tested way to make layout and painting agree 1:1.
    // mbSetZoomFactor called BEFORE the first load: fixes the initial layout. The value is
    // ignored in this build (0.5/1.0/1.25/2.0 all report innerWidth=320, same pixels).
    static int Scale()
    {
        mbInit(IntPtr.Zero);
        host = CreateWindowExW(0, "STATIC", "mb-offscreen-probe", 0x80000000u, 0, 0, 400, 300,
                               IntPtr.Zero, IntPtr.Zero, GetModuleHandleW(IntPtr.Zero), IntPtr.Zero);
        view = mbCreateWebView();
        mbSetHandle(view, host);
        mbSetAutoDrawToHwnd(view, 0);
        mbOnPaintBitUpdated(view, pbc, IntPtr.Zero);
        mbOnDocumentReady(view, drc, IntPtr.Zero);
        mbOnJsQuery(view, jqc, IntPtr.Zero);
        mbResize(view, 400, 300);
        mbSetZoomFactor(view, zoomFactor);
        Pump(300);
        mbLoadHtmlWithBaseUrl(view, Html("#ff0000"), "http://offscreen.test/scale");
        long end = Environment.TickCount64 + 8000;
        while (!Saw("ready") && Environment.TickCount64 < end) Pump(50);
        Pump(600);
        Info("setZoom(" + zoomFactor.ToString("0.00") + ") before load: " + LastWith("ready") + "  buffer=" +
             lastW + "x" + lastH + " red=" + redInSnap);
        bool ok = Saw("ready dpr=1.25 inner=320x240") && redInSnap > 30000 && redInSnap < 32500;
        Console.WriteLine(ok ? "PASS scale" : "FAIL scale");
        Teardown();
        return ok ? 0 : 3;
    }

    // Does DPI awareness / mbEnableHighDPISupport explain the layout-vs-bitmap mismatch?
    static string hiDpiMode = "none";
    public static void SetHiDpi(string m) { hiDpiMode = m; }

    static int HiDpi()
    {
        switch (hiDpiMode)
        {
        case "enable-before-init": mbEnableHighDPISupport(); break;
        case "aware": SetProcessDPIAware(); break;
        case "aware-v2": SetProcessDpiAwarenessContext((IntPtr)(-4)); break;
        case "aware-v2-enable": SetProcessDpiAwarenessContext((IntPtr)(-4)); mbEnableHighDPISupport(); break;
        }
        mbInit(IntPtr.Zero);
        if (hiDpiMode == "enable-after-init") mbEnableHighDPISupport();
        host = CreateWindowExW(0, "STATIC", "mb-offscreen-probe", 0x80000000u, 0, 0, 400, 300,
                               IntPtr.Zero, IntPtr.Zero, GetModuleHandleW(IntPtr.Zero), IntPtr.Zero);
        view = mbCreateWebView();
        if (hiDpiMode == "enable-after-create") mbEnableHighDPISupport();
        mbSetHandle(view, host);
        mbSetAutoDrawToHwnd(view, 0);
        mbOnPaintBitUpdated(view, pbc, IntPtr.Zero);
        mbOnDocumentReady(view, drc, IntPtr.Zero);
        mbOnJsQuery(view, jqc, IntPtr.Zero);
        mbResize(view, 400, 300);   /* no mbSetZoomFactor: keep the default behaviour */
        mbLoadHtmlWithBaseUrl(view, Html("#ff0000"), "http://offscreen.test/hidpi");
        long end = Environment.TickCount64 + 8000;
        while (!docReady && Environment.TickCount64 < end) Pump(50);
        Pump(600);
        IntPtr screen = GetDC(IntPtr.Zero);
        int sysDpi = GetDeviceCaps(screen, 88 /*LOGPIXELSX*/);
        ReleaseDC(IntPtr.Zero, screen);
        Info("mode=" + hiDpiMode + "  sysDpi=" + sysDpi + "  " + LastWith("ready"));
        Info("buffer=" + lastW + "x" + lastH + "  red=" + redInSnap +
             "  content=" + mbGetContentWidth(view) + "x" + mbGetContentHeight(view));
        Console.WriteLine("DONE hidpi (informational, no assertion)");
        Teardown();
        return 0;
    }

    // What does mbSetZoomFactor do to layout vs bitmap? -Zoom picks the factor.
    static float zoomFactor = 1.0f;
    public static void SetZoom(float f) { zoomFactor = f; }

    static int Zoomf()
    {
        mbInit(IntPtr.Zero);
        host = CreateWindowExW(0, "STATIC", "mb-offscreen-probe", 0x80000000u, 0, 0, 400, 300,
                               IntPtr.Zero, IntPtr.Zero, GetModuleHandleW(IntPtr.Zero), IntPtr.Zero);
        view = mbCreateWebView();
        mbSetHandle(view, host);
        mbSetAutoDrawToHwnd(view, 0);
        mbOnPaintBitUpdated(view, pbc, IntPtr.Zero);
        mbOnDocumentReady(view, drc, IntPtr.Zero);
        mbOnJsQuery(view, jqc, IntPtr.Zero);
        mbResize(view, 400, 300);
        mbLoadHtmlWithBaseUrl(view, Html("#ff0000"), "http://offscreen.test/zoom1");
        long end = Environment.TickCount64 + 8000;
        while (!Saw("ready") && Environment.TickCount64 < end) Pump(50);
        Pump(600);
        Info("no zoom call:      " + LastWith("ready") + "  buffer=" + lastW + "x" + lastH + "  red=" + redInSnap);

        // now call the setter and reload, so the page reports the new layout
        reports.Clear();
        mbSetZoomFactor(view, zoomFactor);
        Pump(400);
        mbLoadHtmlWithBaseUrl(view, Html("#ff0000"), "http://offscreen.test/zoom2");
        end = Environment.TickCount64 + 8000;
        while (!Saw("ready") && Environment.TickCount64 < end) Pump(50);
        Pump(600);
        Info("zoom=" + zoomFactor.ToString("0.00") + " then reload: " + LastWith("ready") +
             "  buffer=" + lastW + "x" + lastH + "  red=" + redInSnap);
        Console.WriteLine("DONE zoomf (informational, no assertion)");
        Teardown();
        return 0;
    }

    // Does a resize after load also fix the layout/bitmap relation (no zoom call at all)?
    static int ResizeAfter()
    {
        if (!Setup(true, false, 400, 300)) return 4;
        Info("first load:   " + LastWith("ready") + "  buffer=" + lastW + "x" + lastH);
        reports.Clear();
        mbResize(view, 400, 300);
        Pump(500);
        mbLoadHtmlWithBaseUrl(view, Html("#ff0000"), "http://offscreen.test/resize2");
        long end = Environment.TickCount64 + 8000;
        while (!Saw("ready") && Environment.TickCount64 < end) Pump(50);
        Pump(600);
        Info("after resize: " + LastWith("ready") + "  buffer=" + lastW + "x" + lastH + " red=" + redInSnap);
        Console.WriteLine("DONE resizeafter (informational, no assertion)");
        Teardown();
        return 0;
    }

    // Same-size resize after load, no zoom, no reload: does the page see the scaled viewport?
    static int ResizeOnly()
    {
        if (!Setup(true, false, 400, 300)) return 4;
        Info("first load: " + LastWith("ready") + "  buffer=" + lastW + "x" + lastH);
        reports.Clear();
        mbResize(view, 400, 300);
        Pump(800);
        Info("after mbResize(400,300): " + LastWith("resize") + "  (buffer " + lastW + "x" + lastH + ")" +
             "  all: " + string.Join("; ", reports));
        reports.Clear();
        mbResize(view, 320, 200);
        Pump(800);
        Info("after mbResize(320,200): " + LastWith("resize") + "  (buffer " + lastW + "x" + lastH + ")" +
             "  all: " + string.Join("; ", reports));
        Console.WriteLine("DONE resizeonly (informational, no assertion)");
        Teardown();
        return 0;
    }

    static int Basic()
    {
        if (!Setup(true, false, 400, 300)) return 4;
        Info("docReady=" + docReady + " loadingFinish=" + lastResult + " url=" + lastUrl);
        Info(LastWith("ready"));
        Info("paintUpdated(hdc) calls=" + dcPaints + "  paintBitUpdated calls=" + bitPaints);
        Info("last paint size=" + lastW + "x" + lastH + "  red pixels in last buffer=" + redInSnap +
             "  red rows " + firstRedRow + ".." + lastRedRow + (firstRedRow <= 2 ? "  (top-down)" : "  (bottom-up?)"));
        Info("paint callback thread=" + paintThread + "  host (calling) thread=" + GetCurrentThreadId() +
             (paintThread == GetCurrentThreadId() ? "  (same thread)" : "  (different thread!)"));
        if (!docReady) return Fail("mbOnDocumentReady never fired");
        if (!Saw("ready dpr=")) return Fail("page script never reached mbQuery/mbOnJsQuery");
        if (bitPaints == 0) return Fail("mbOnPaintBitUpdated never fired");
        if (lastW != 400 || lastH != 300) return Fail("paint buffer size " + lastW + "x" + lastH + " != 400x300");
        if (redInSnap < 1000) return Fail("expected the 200x100 red block in the buffer, found " + redInSnap + " red pixels");
        Console.WriteLine("PASS basic");
        Teardown();
        return 0;
    }

    // One offscreen click at (x,y). mbFireMouseEvent coordinates are in the engine's
    // view space; the probe tries CSS and device pixels and reports which one hit.
    static void Click(int x, int y)
    {
        mbFireMouseEvent(view, 0x0200 /*WM_MOUSEMOVE*/, x, y, 0);
        Pump(80);
        mbFireMouseEvent(view, 0x0201 /*WM_LBUTTONDOWN*/, x, y, 1 /*MB_LBUTTON*/);
        mbFireMouseEvent(view, 0x0202 /*WM_LBUTTONUP*/, x, y, 0);
        Pump(250);
    }

    static int Input()
    {
        if (!Setup(true, false, 400, 300)) return 4;
        reports.Clear();
        mbSetFocus(view);
        Click(60, 120);
        Info("after click(60,120): " + LastWith("focus") + " | last reports: " + string.Join("; ", reports));
        if (!Saw("focus i")) { reports.Clear(); Click(75, 150); Info("after click(75,150): " + string.Join("; ", reports)); }
        string focusReport = LastWith("focus");
        mbFireKeyDownEvent(view, 0x41 /*A*/, 0, 0);
        mbFireKeyPressEvent(view, (uint)'a', 0, 0);
        mbFireKeyUpEvent(view, 0x41, 0, 0);
        Pump(400);
        string inputReport = LastWith("input");
        RECT cr; mbGetCaretRect(view, out cr);
        Info("caret rect = " + cr.x + "," + cr.y + " " + cr.w + "x" + cr.h);
        Info("cursor type over link = " + MouseOverLinkCursor());
        if (!Saw("focus i")) return Fail("offscreen click never focused the input");
        if (!Saw("input a")) return Fail("mbFireKey* events never reached the focused input");
        if (cr.w <= 0 || cr.h <= 0) return Fail("mbGetCaretRect returned an empty rect");
        Console.WriteLine("PASS input  (" + focusReport + " / " + inputReport + ")");
        Teardown();
        return 0;
    }

    static int MouseOverLinkCursor()
    {
        // link box: CSS y 180..~220 at dpr 1.25 -> device y ~225..275, x 0..~250
        mbFireMouseEvent(view, 0x0200, 60, 250, 0);
        Pump(200);
        int c1 = mbGetCursorInfoType(view);
        IntPtr lr;
        // WM_SETCURSOR: wParam = window, lParam = MAKELPARAM(HTCLIENT, WM_MOUSEMOVE)
        mbFireWindowsMessage(view, host, 0x0020, host, (IntPtr)(0x0200 << 16 | 1), out lr);
        Pump(200);
        int c2 = mbGetCursorInfoType(view);
        Info("cursor over link: after move=" + c1 + ", after WM_SETCURSOR=" + c2);
        return c1;
    }

    static int Resize()
    {
        if (!Setup(true, false, 400, 300)) return 4;
        int w0 = lastW, h0 = lastH;
        mbResize(view, 320, 200);
        Pump(800);
        Info("after mbResize(320,200): paint size " + w0 + "x" + h0 + " -> " + lastW + "x" + lastH +
             "  content=" + mbGetContentWidth(view) + "x" + mbGetContentHeight(view));
        if (lastW != 320 || lastH != 200) return Fail("paint buffer did not follow mbResize");
        Console.WriteLine("PASS resize");
        Teardown();
        return 0;
    }

    static int NoHwnd()
    {
        if (!Setup(false, false, 400, 300)) return 4;
        Info("without mbSetHandle: docReady=" + docReady + " paintBit calls=" + bitPaints +
             " size=" + lastW + "x" + lastH + " red=" + redInSnap);
        if (!docReady) return Fail("document never became ready without an HWND");
        if (bitPaints == 0) return Fail("no paint callbacks without an HWND");
        Console.WriteLine("PASS nohwnd");
        Teardown();
        return 0;
    }

    static int AutoDraw()
    {
        if (!Setup(true, true, 400, 300)) return 4;
        Info("autoDrawToHwnd=TRUE:  paintUpdated=" + dcPaints + " paintBit=" + bitPaints +
             " size=" + lastW + "x" + lastH + " red=" + redInSnap);
        if (bitPaints == 0) return Fail("paint callbacks stopped with autoDrawToHwnd=TRUE");
        // mbGetLockedViewDC is the other way to read the shared DIB
        IntPtr dc = mbGetLockedViewDC(view);
        uint px = dc == IntPtr.Zero ? 0 : GetPixel(dc, 10, 10);
        if (dc != IntPtr.Zero) mbUnlockViewDC(view);
        Info("mbGetLockedViewDC: 0x" + dc.ToInt64().ToString("x") + " pixel(10,10)=0x" + px.ToString("x6"));
        if (dc == IntPtr.Zero) return Fail("mbGetLockedViewDC returned NULL");
        Console.WriteLine("PASS autodraw");
        Teardown();
        return 0;
    }
}
'@

[void][MbOff]::SetDllDirectoryW((Split-Path $Dll -Parent))
Write-Host "case: $Case   hiDpi: $HiDpi   dll: $Dll"
$code = 4
try { [MbOff]::SetHiDpi($HiDpi); [MbOff]::SetZoom([float]$Zoom); $code = [MbOff]::Run($Case) } catch { Write-Host ("EXCEPTION: " + $_.Exception.Message) }
exit $code
