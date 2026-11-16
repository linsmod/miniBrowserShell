/*
 * ui_dialog.c - alert / confirm / prompt as a shell-drawn layered popup.
 *
 * Non-modal by construction: uiDialogShow() returns as soon as the panel is on
 * screen; the answer arrives through UI_DIALOG_MSG_DONE on the owner window and
 * uiDialogDeliver() runs the completion there. The prompt reuses UiTextEdit, so
 * typing, selection and the caret behave exactly like the address bar.
 */

#include <windows.h>
#include <windowsx.h>
#include <stdlib.h>
#include <string.h>

#include "ui_dialog.h"
#include "ui_paint.h"
#include "ui_paint_gdiplus.h"
#include "ui_textedit.h"
#include "agb_log.h"
/* Transitional (P4): this popup's window procedure moves into the platform, and
 * until then it borrows the platform's key translation instead of switching on
 * virtual keys itself. */
#include "platform_win32.h"

#define UI_DIALOG_CLASS L"AgaveShellDialogPopup"
/* Private: the popup closes itself from a message (never from a mouse handler). */
#define UI_DIALOG_MSG_CLOSE (WM_APP + 0x73)

typedef struct {
    const UiTheme* theme;
    HWND  hwnd;
    HWND  owner;
    HWND  previous_focus;
    int   kind;                 /* 0 alert, 1 confirm, 2 prompt */
    char  text[512];
    UiTextEdit edit;
    int   hot;                  /* 0 none, 1 ok, 2 cancel */
    int   done;
    /* 0 in a hidden run: built and driven by messages, never put on screen. */
    int   visible;
    int   accepted;
    int   width;
    int   height;
    int   win_x;
    int   win_y;
    HDC   memdc;
    HBITMAP dib;
    HGDIOBJ old_bitmap;
    void* bits;
} UiDialog;

static UiDialog* g_dialog;
static int g_dialogClassReady;

static void (*g_asyncDone)(void* ctx, const char* text);
static void* g_asyncCtx;
static char  g_lastText[UI_TEXTEDIT_CAP];
static int   g_lastAccepted;

/* --- layout --------------------------------------------------------------- */

static void dialogLayout(UiDialog* d, RECT* field, RECT* ok, RECT* cancel)
{
    int margin = uiThemeScale(d->theme, 16);
    int pad = uiThemeScale(d->theme, 18);
    int buttonW = uiThemeScale(d->theme, 88);
    int buttonH = uiThemeScale(d->theme, 32);
    int buttonsY;

    d->width = uiThemeScale(d->theme, 420);
    d->height = uiThemeScale(d->theme, d->kind == 2 ? 190 : 160);

    buttonsY = d->height - margin - buttonH;

    field->left = pad;
    field->top = pad + uiThemeScale(d->theme, 58);
    field->right = d->width - pad;
    field->bottom = field->top + uiThemeScale(d->theme, 30);

    ok->left = d->width - pad - buttonW;
    ok->top = buttonsY;
    ok->right = ok->left + buttonW;
    ok->bottom = buttonsY + buttonH;

    cancel->left = ok->left - uiThemeScale(d->theme, 8) - buttonW;
    cancel->top = buttonsY;
    cancel->right = cancel->left + buttonW;
    cancel->bottom = buttonsY + buttonH;
}

/* --- rendering ------------------------------------------------------------ */

static void dialogRender(UiDialog* d)
{
    RECT field;
    RECT ok;
    RECT cancel;
    POINT destination;
    SIZE size;
    POINT source = { 0, 0 };
    BLENDFUNCTION blend;
    HDC screen;
    UiPainter* p;
    UiRect r;

    if (!d || !d->memdc)
        return;

    dialogLayout(d, &field, &ok, &cancel);

    p = uiPaintBeginHdc(d->memdc, d->theme, d->width, d->height);

    if (!p)
        return;

    r = uiRectMake(0, 0, d->width, d->height);
    uiFillRoundRect(p, r, uiThemeScale(d->theme, 12), d->theme->menu_bg);
    uiStrokeRoundRect(p, r, uiThemeScale(d->theme, 12), d->theme->menu_border, 1.0f);

    r = uiRectMake(uiThemeScale(d->theme, 18), uiThemeScale(d->theme, 16),
                   d->width - uiThemeScale(d->theme, 36),
                   uiThemeScale(d->theme, 26));
    uiText(p, d->text, r, d->theme->font_ui, d->theme->text, UI_ALIGN_LEFT);

    if (d->kind == 2) {
        UiRect box = uiRectMake(field.left, field.top, field.right - field.left,
                                field.bottom - field.top);

        uiFillRoundRect(p, box, uiThemeScale(d->theme, 6), d->theme->window);
        uiStrokeRoundRect(p, box, uiThemeScale(d->theme, 6), d->theme->border,
                          1.0f);
        uiTextEditPaint(&d->edit, p, d->theme, d->theme->font_ui, box, "",
                        d->theme->text, d->theme->hover, 1);
    }

    {
        UiRect okRect = uiRectMake(ok.left, ok.top, ok.right - ok.left,
                                   ok.bottom - ok.top);
        UiRect cancelRect = uiRectMake(cancel.left, cancel.top,
                                       cancel.right - cancel.left,
                                       cancel.bottom - cancel.top);

        uiFillRoundRect(p, okRect, uiThemeScale(d->theme, 6),
                        d->hot == 1 ? d->theme->accent : d->theme->menu_hover);
        uiText(p, "OK", okRect, d->theme->font_ui,
               d->hot == 1 ? d->theme->window : d->theme->text, UI_ALIGN_CENTER);

        if (d->kind != 0) {
            uiFillRoundRect(p, cancelRect, uiThemeScale(d->theme, 6),
                            d->hot == 2 ? d->theme->menu_hover : d->theme->menu_bg);
            uiText(p, "Cancel", cancelRect, d->theme->font_ui, d->theme->text,
                   UI_ALIGN_CENTER);
        }
    }

    uiPaintEnd(p);

    destination.x = d->win_x;
    destination.y = d->win_y;
    size.cx = d->width;
    size.cy = d->height;

    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    screen = GetDC(NULL);
    UpdateLayeredWindow(d->hwnd, screen, &destination, &size, d->memdc, &source,
                        0, &blend, ULW_ALPHA);
    ReleaseDC(NULL, screen);
}

/* --- lifecycle ------------------------------------------------------------ */

static int dialogEnsureSurface(UiDialog* d, int width, int height)
{
    BITMAPINFO info;
    HDC screen;

    memset(&info, 0, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    screen = GetDC(NULL);
    d->memdc = CreateCompatibleDC(screen);
    d->dib = CreateDIBSection(d->memdc, &info, DIB_RGB_COLORS, &d->bits, NULL, 0);
    ReleaseDC(NULL, screen);

    if (!d->memdc || !d->dib) {
        if (d->memdc)
            DeleteDC(d->memdc);
        if (d->dib)
            DeleteObject(d->dib);
        d->memdc = NULL;
        d->dib = NULL;
        return 0;
    }

    d->old_bitmap = SelectObject(d->memdc, d->dib);
    d->width = width;
    d->height = height;
    return 1;
}

static void dialogFree(UiDialog* d)
{
    if (!d)
        return;

    if (d->memdc) {
        if (d->old_bitmap)
            SelectObject(d->memdc, d->old_bitmap);
        DeleteDC(d->memdc);
    }
    if (d->dib)
        DeleteObject(d->dib);

    free(d);
}

static void dialogDismiss(UiDialog* d, int accepted)
{
    if (!d || d->done)
        return;

    d->done = 1;
    d->accepted = accepted;

    if (d->hwnd)
        PostMessageW(d->hwnd, UI_DIALOG_MSG_CLOSE, 0, 0);
}

/* Tears the popup down and asks the owner to run the completion. The answer is
 * parked in file statics; uiDialogDeliver() reads it right after. */
static void dialogFinish(void)
{
    UiDialog* d = g_dialog;
    HWND owner;
    HWND previous;

    if (!d)
        return;

    g_lastAccepted = d->accepted;
    g_lastText[0] = 0;

    if (d->accepted && d->kind == 2) {
        _snprintf(g_lastText, sizeof(g_lastText), "%s", d->edit.text);
        g_lastText[sizeof(g_lastText) - 1] = 0;
    }

    owner = d->owner;
    previous = d->previous_focus;

    if (GetCapture() == d->hwnd)
        ReleaseCapture();

    g_dialog = NULL;
    DestroyWindow(d->hwnd);
    d->hwnd = NULL;

    if (previous && IsWindow(previous))
        SetFocus(previous);

    dialogFree(d);

    if (owner)
        PostMessageW(owner, UI_DIALOG_MSG_DONE, (WPARAM)g_lastAccepted, 0);
}

static LRESULT CALLBACK dialogProc(HWND hwnd, UINT message, WPARAM wParam,
                                   LPARAM lParam)
{
    UiDialog* d = g_dialog;

    if (!d || d->hwnd != hwnd)
        return DefWindowProcW(hwnd, message, wParam, lParam);

    switch (message) {
    case WM_MOUSEMOVE: {
        RECT field;
        RECT ok;
        RECT cancel;
        int x = GET_X_LPARAM(lParam);
        int y = GET_Y_LPARAM(lParam);
        int hot = 0;

        dialogLayout(d, &field, &ok, &cancel);

        if (x >= ok.left && x < ok.right && y >= ok.top && y < ok.bottom)
            hot = 1;
        else if (d->kind != 0 && x >= cancel.left && x < cancel.right &&
                 y >= cancel.top && y < cancel.bottom)
            hot = 2;

        if (hot != d->hot) {
            d->hot = hot;
            dialogRender(d);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        RECT field;
        RECT ok;
        RECT cancel;
        int x = GET_X_LPARAM(lParam);
        int y = GET_Y_LPARAM(lParam);

        dialogLayout(d, &field, &ok, &cancel);

        if (x >= ok.left && x < ok.right && y >= ok.top && y < ok.bottom) {
            dialogDismiss(d, 1);
        } else if (d->kind != 0 && x >= cancel.left && x < cancel.right &&
                   y >= cancel.top && y < cancel.bottom) {
            dialogDismiss(d, 0);
        } else if (d->kind == 2 && x >= field.left && x < field.right &&
                   y >= field.top && y < field.bottom) {
            uiTextEditClick(&d->edit, d->theme, d->theme->font_ui,
                            x - field.left - uiThemeScale(d->theme, 8),
                            (GetKeyState(VK_SHIFT) & 0x8000) != 0);
            dialogRender(d);
        }
        return 0;
    }

    case WM_LBUTTONUP:
        return 0;

    case WM_CHAR: {
        /* The key contract is the platform's (ui_event.h): borrow its
         * translation instead of switching on VK_* here. P4 moves this window
         * procedure into platform_win32.c; until then the popup asks. */
        UiKeyEvent key;

        platformKeyEvent(WM_CHAR, wParam, lParam, &key);

        if (d->kind == 2 &&
            uiTextEditKey(&d->edit, UI_KEY_NONE, key.text, key.mods) ==
                UI_TEXTEDIT_ACTION_CHANGED)
            dialogRender(d);
        return 0;
    }

    case WM_KEYDOWN: {
        UiKeyEvent key;

        platformKeyEvent(WM_KEYDOWN, wParam, lParam, &key);

        if (key.key == UI_KEY_ESCAPE) {
            dialogDismiss(d, 0);
            return 0;
        }
        if (key.key == UI_KEY_ENTER) {
            dialogDismiss(d, 1);
            return 0;
        }
        if (d->kind == 2 &&
            uiTextEditKey(&d->edit, key.key, 0, key.mods) !=
                UI_TEXTEDIT_ACTION_NONE)
            dialogRender(d);
        return 0;
    }

    case WM_ACTIVATEAPP:
        if (!wParam)
            dialogDismiss(d, 0);
        return 0;

    case WM_CAPTURECHANGED:
        /* An off-screen dialog (hidden run) never had the pointer: the system
         * releasing it is not "the user clicked away". */
        if (!d->done && d->visible && (HWND)lParam != hwnd)
            dialogDismiss(d, 0);
        return 0;

    case UI_DIALOG_MSG_CLOSE:
        dialogFinish();
        return 0;

    case WM_SETCURSOR:
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        return TRUE;

    case WM_ERASEBKGND:
        return 1;

    default:
        break;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

static int dialogClassReady(HINSTANCE instance)
{
    WNDCLASSEXW cls;

    if (g_dialogClassReady)
        return 1;

    memset(&cls, 0, sizeof(cls));
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = dialogProc;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
    cls.lpszClassName = UI_DIALOG_CLASS;

    if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return 0;

    g_dialogClassReady = 1;
    return 1;
}

int uiDialogShow(const UiTheme* theme, HWND owner, int kind, const char* text,
                 const char* initial, void (*done)(void* ctx, const char* text),
                 void* ctx)
{
    UiDialog* d;
    UiRect work;
    HMONITOR monitor;
    MONITORINFO info;
    HINSTANCE instance;
    int x;
    int y;

    if (!theme || !done)
        return 0;

    if (g_dialog)
        return 0;   /* one dialog at a time */

    d = (UiDialog*)calloc(1, sizeof(*d));

    if (!d)
        return 0;

    d->theme = theme;
    d->kind = kind < 0 ? 0 : (kind > 2 ? 2 : kind);
    d->owner = owner;
    d->done = 0;

    _snprintf(d->text, sizeof(d->text), "%s", text ? text : "");
    d->text[sizeof(d->text) - 1] = 0;

    uiTextEditInit(&d->edit);

    if (initial && initial[0])
        uiTextEditSetText(&d->edit, initial);

    uiTextEditSelectAll(&d->edit);

    {
        RECT field;
        RECT ok;
        RECT cancel;

        dialogLayout(d, &field, &ok, &cancel);
    }

    if (!dialogEnsureSurface(d, d->width, d->height)) {
        dialogFree(d);
        return 0;
    }

    instance = GetModuleHandleW(NULL);

    if (!dialogClassReady(instance)) {
        dialogFree(d);
        return 0;
    }

    monitor = MonitorFromWindow(owner && IsWindow(owner) ? owner
                                                         : GetForegroundWindow(),
                                MONITOR_DEFAULTTONEAREST);
    memset(&info, 0, sizeof(info));
    info.cbSize = sizeof(info);

    if (monitor && GetMonitorInfoW(monitor, &info)) {
        work = uiRectMake(info.rcWork.left, info.rcWork.top,
                          info.rcWork.right - info.rcWork.left,
                          info.rcWork.bottom - info.rcWork.top);
    } else {
        work = uiRectMake(0, 0, GetSystemMetrics(SM_CXSCREEN),
                          GetSystemMetrics(SM_CYSCREEN));
    }

    x = work.x + (work.w - d->width) / 2;
    y = work.y + (work.h - d->height) / 2;

    d->hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                              UI_DIALOG_CLASS, L"", WS_POPUP, x, y, d->width,
                              d->height, owner, NULL, instance, NULL);

    if (!d->hwnd) {
        dialogFree(d);
        return 0;
    }

    d->win_x = x;
    d->win_y = y;

    g_dialog = d;
    SetWindowLongPtrW(d->hwnd, GWLP_USERDATA, (LONG_PTR)d);

    d->previous_focus = GetFocus();

    /* Arm the completion before the window goes up: showing/focusing can lose
     * capture immediately in a hidden run, and the dialog would then close
     * before a callback was installed. */
    g_asyncDone = done;
    g_asyncCtx = ctx;

    dialogRender(d);
    d->visible = !uiHiddenRun();

    /* A headless run has no desktop window to dismiss this one, and showing it
     * would be a popup the user did not ask for. Messages still reach it, so a
     * test can drive the same path. */
    if (d->visible) {
        ShowWindow(d->hwnd, SW_SHOWNOACTIVATE);
        SetCapture(d->hwnd);
        SetFocus(d->hwnd);
    } else {
        agbLog(AGB_LOG_SHELL, "dialog popup: off-screen run, built but not shown (pid=%lu)",
               (unsigned long)GetCurrentProcessId());
    }

    return 1;
}

void uiDialogDeliver(void)
{
    void (*done)(void* ctx, const char* text) = g_asyncDone;
    void* ctx = g_asyncCtx;

    g_asyncDone = NULL;
    g_asyncCtx = NULL;

    if (done)
        done(ctx, g_lastAccepted ? g_lastText : NULL);
}

void uiDialogCancel(void)
{
    if (!g_dialog)
        return;

    dialogDismiss(g_dialog, 0);
}
