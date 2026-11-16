/*
 * ui_event.h - the input contract between the platform layer and the UI.
 *
 * Nothing here knows Win32: the platform layer (platform_win32.c, see
 * docs/task-platform-boundary.md) turns messages into these values, and the UI
 * components plus the shell's business code only ever see these. That is what
 * lets `ui/` and `shell_app` stay free of WM_* / HWND.
 *
 * A platform message becomes at most one of:
 *
 *   UiPointerEvent   mouse and wheel, shell client coordinates
 *   UiKeyEvent       one key, business key code (`UiKey`) plus modifiers
 *   UiImeEvent       composition text the platform already resolved
 *
 * Commands the host runs (open a tab, reload, zoom) are not here: they are
 * `UI_CMD_*` (ui_command.h) and the shortcut table's `SC_*` (main.c), because a
 * command is a decision, not an input.
 */

#ifndef AGAVE_UI_EVENT_H
#define AGAVE_UI_EVENT_H

/* Modifier bits, one definition for the whole tree. Exact masks matter to the
 * shortcut table: Ctrl+T and Ctrl+Shift+T are different bindings. */
#define UI_MOD_CTRL  0x01u
#define UI_MOD_SHIFT 0x02u
#define UI_MOD_ALT   0x04u

/* Buttons held while the event was produced (not "the button this event is
 * about": a move during a selection drag carries UI_BUTTON_LEFT). Same reason
 * as the modifiers: the platform reads them off the message, the receivers
 * never ask the keyboard or the OS. */
#define UI_BUTTON_LEFT   0x01u
#define UI_BUTTON_RIGHT  0x02u
#define UI_BUTTON_MIDDLE 0x04u

/* What a pointer message means. */
typedef enum {
    UI_POINTER_NONE = 0,
    UI_POINTER_MOVE,
    UI_POINTER_DOWN,
    UI_POINTER_UP,
    UI_POINTER_DBLCLK,
    UI_POINTER_WHEEL,
    /* The pointer left the window (or the area that reports it): x, y are -1.
     * The platform resolves a leave that never really left (crossing onto a
     * child, a capture-driven non-client leave) into a MOVE at the cursor
     * position, so this means "really gone". */
    UI_POINTER_LEAVE
} UiPointerKind;

typedef struct {
    int kind;       /* UiPointerKind */
    int button;     /* 0 none, 1 left, 2 right, 3 middle */
    unsigned mods;  /* UI_MOD_* held at the time of the event */
    unsigned held;  /* UI_BUTTON_* held at the time of the event */
    int x, y;       /* shell client coordinates (device pixels) */
    int wheel;      /* wheel delta as the platform delivered it: multiples of
                     * 120 are one notch, positive is away from the user. Kept
                     * in platform units (a precision touchpad reports 30) so
                     * the page sees exactly what the OS sent. */
    int nonclient;  /* 1 when it came from the non-client area (caption buttons,
                     * which the chrome owns but a click elsewhere in the window
                     * must not be confused with) */
} UiPointerEvent;

/* Business key codes: what the shortcut table and the text fields switch on.
 * The virtual-key mapping lives in the platform layer. */
typedef enum {
    UI_KEY_NONE = 0,
    UI_KEY_CHAR,        /* `text` carries the UTF-16 code unit */
    UI_KEY_LEFT,
    UI_KEY_RIGHT,
    UI_KEY_UP,
    UI_KEY_DOWN,
    UI_KEY_HOME,
    UI_KEY_END,
    UI_KEY_PRIOR,
    UI_KEY_NEXT,
    UI_KEY_BACKSPACE,
    UI_KEY_DELETE,
    UI_KEY_INSERT,
    UI_KEY_RETURN,
    UI_KEY_ESCAPE,
    UI_KEY_TAB,
    UI_KEY_SPACE,
    UI_KEY_F1,
    UI_KEY_F2,
    UI_KEY_F3,
    UI_KEY_F4,
    UI_KEY_F5,
    UI_KEY_F6,
    UI_KEY_F7,
    UI_KEY_F8,
    UI_KEY_F9,
    UI_KEY_F10,
    UI_KEY_F11,
    UI_KEY_F12
} UiKey;

typedef struct {
    UiKey    key;   /* UI_KEY_CHAR for typed text */
    unsigned mods;  /* UI_MOD_* */
    unsigned text;  /* UTF-16 code unit when key == UI_KEY_CHAR, else 0 */
    int      down;  /* 1 press, 0 release */
} UiKeyEvent;

/* IME composition, already resolved by the platform layer (no Imm* or GCS_*
 * leaks past it). */
typedef enum {
    UI_IME_START = 0,
    UI_IME_UPDATE,
    UI_IME_END
} UiImePhase;

typedef struct {
    int         phase;     /* UiImePhase */
    const char* utf8;      /* composition string, or "" on UI_IME_END */
    unsigned    committed; /* 1 when this event also commits the text */
    int         caret_x;   /* caret in field coordinates, for the candidate window */
    int         caret_y;
} UiImeEvent;

#endif /* AGAVE_UI_EVENT_H */
