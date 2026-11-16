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
 *   UiKeyEvent       one key, physical key identity (`UiKey`) plus modifiers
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

/* What a pointer message means. */
typedef enum {
    UI_POINTER_NONE = 0,
    UI_POINTER_MOVE,
    UI_POINTER_DOWN,
    UI_POINTER_UP,
    UI_POINTER_DBLCLK,
    UI_POINTER_WHEEL,
    UI_POINTER_LEAVE     /* the pointer left the window (no coordinates) */
} UiPointerKind;

typedef struct {
    int kind;      /* UiPointerKind */
    int button;    /* 0 none, 1 left, 2 right, 3 middle */
    unsigned mods; /* UI_MOD_* held at the time of the event */
    int x, y;      /* shell client coordinates (device pixels) */
    int wheel;     /* wheel delta as the platform delivered it: multiples of
                    * 120 are one notch, positive is away from the user. Kept
                    * in platform units (a precision touchpad reports 30) so
                    * the page sees exactly what the OS sent. */
    int nonclient; /* the press landed on a caption button: a chrome click and
                    * nothing else. Transitional: it disappears when the hit
                    * chain becomes the router (docs/task-platform-boundary.md,
                    * P3c). */
} UiPointerEvent;

/* The physical key space: one entry per key the platform can report, modelled
 * on the web standard's KeyboardEvent.code (US-layout positions, so the same
 * key is the same value on every layout).
 *
 * This is deliberately the *physical* identity, not the character: NumpadAdd
 * and Equal are different keys even though both produce '+', and F13 or the
 * media keys exist here even though no shell command uses them. Anything the
 * page should keep seeing needs an entry (the platform cannot round-trip a key
 * it has no name for, see platformKeyModelOk()).
 *
 * The character a key produces is UiKeyEvent::text, because it depends on
 * layout, shift and dead keys - which the OS resolves, not us. */
typedef enum {
    UI_KEY_NONE = 0,

    /* letters, digits, and the punctuation row by position */
    UI_KEY_A, UI_KEY_B, UI_KEY_C, UI_KEY_D, UI_KEY_E, UI_KEY_F, UI_KEY_G,
    UI_KEY_H, UI_KEY_I, UI_KEY_J, UI_KEY_K, UI_KEY_L, UI_KEY_M, UI_KEY_N,
    UI_KEY_O, UI_KEY_P, UI_KEY_Q, UI_KEY_R, UI_KEY_S, UI_KEY_T, UI_KEY_U,
    UI_KEY_V, UI_KEY_W, UI_KEY_X, UI_KEY_Y, UI_KEY_Z,

    UI_KEY_0, UI_KEY_1, UI_KEY_2, UI_KEY_3, UI_KEY_4,
    UI_KEY_5, UI_KEY_6, UI_KEY_7, UI_KEY_8, UI_KEY_9,

    UI_KEY_BACKQUOTE, UI_KEY_MINUS, UI_KEY_EQUAL, UI_KEY_BRACKET_LEFT,
    UI_KEY_BRACKET_RIGHT, UI_KEY_BACKSLASH, UI_KEY_SEMICOLON, UI_KEY_QUOTE,
    UI_KEY_COMMA, UI_KEY_PERIOD, UI_KEY_SLASH, UI_KEY_INTL_BACKSLASH,
    /* positions Windows names by number only (no standard character) */
    UI_KEY_OEM_8, UI_KEY_OEM_AX,

    /* the numeric keypad: separate keys, never folded into the row above */
    UI_KEY_NUMPAD_0, UI_KEY_NUMPAD_1, UI_KEY_NUMPAD_2, UI_KEY_NUMPAD_3,
    UI_KEY_NUMPAD_4, UI_KEY_NUMPAD_5, UI_KEY_NUMPAD_6, UI_KEY_NUMPAD_7,
    UI_KEY_NUMPAD_8, UI_KEY_NUMPAD_9,
    UI_KEY_NUMPAD_MULTIPLY, UI_KEY_NUMPAD_ADD, UI_KEY_NUMPAD_SEPARATOR,
    UI_KEY_NUMPAD_SUBTRACT, UI_KEY_NUMPAD_DECIMAL, UI_KEY_NUMPAD_DIVIDE,

    /* editing and navigation */
    UI_KEY_BACKSPACE, UI_KEY_TAB, UI_KEY_ENTER, UI_KEY_ESCAPE, UI_KEY_SPACE,
    UI_KEY_LEFT, UI_KEY_RIGHT, UI_KEY_UP, UI_KEY_DOWN,
    UI_KEY_HOME, UI_KEY_END, UI_KEY_PAGE_UP, UI_KEY_PAGE_DOWN,
    UI_KEY_INSERT, UI_KEY_DELETE, UI_KEY_CLEAR,

    /* lock / system keys */
    UI_KEY_CAPS_LOCK, UI_KEY_NUM_LOCK, UI_KEY_SCROLL_LOCK, UI_KEY_PRINT_SCREEN,
    UI_KEY_PAUSE, UI_KEY_CONTEXT_MENU, UI_KEY_SLEEP, UI_KEY_HELP,
    UI_KEY_SELECT, UI_KEY_EXECUTE,

    /* function keys, all 24: F13+ still reach the page */
    UI_KEY_F1, UI_KEY_F2, UI_KEY_F3, UI_KEY_F4, UI_KEY_F5, UI_KEY_F6,
    UI_KEY_F7, UI_KEY_F8, UI_KEY_F9, UI_KEY_F10, UI_KEY_F11, UI_KEY_F12,
    UI_KEY_F13, UI_KEY_F14, UI_KEY_F15, UI_KEY_F16, UI_KEY_F17, UI_KEY_F18,
    UI_KEY_F19, UI_KEY_F20, UI_KEY_F21, UI_KEY_F22, UI_KEY_F23, UI_KEY_F24,

    /* modifiers, left and right */
    UI_KEY_SHIFT_LEFT, UI_KEY_SHIFT_RIGHT,
    UI_KEY_CONTROL_LEFT, UI_KEY_CONTROL_RIGHT,
    UI_KEY_ALT_LEFT, UI_KEY_ALT_RIGHT,
    UI_KEY_META_LEFT, UI_KEY_META_RIGHT,

    /* browser and media keys */
    UI_KEY_BROWSER_BACK, UI_KEY_BROWSER_FORWARD, UI_KEY_BROWSER_REFRESH,
    UI_KEY_BROWSER_STOP, UI_KEY_BROWSER_SEARCH, UI_KEY_BROWSER_FAVORITES,
    UI_KEY_BROWSER_HOME,
    UI_KEY_MEDIA_NEXT, UI_KEY_MEDIA_PREV, UI_KEY_MEDIA_STOP,
    UI_KEY_MEDIA_PLAY_PAUSE, UI_KEY_VOLUME_MUTE, UI_KEY_VOLUME_DOWN,
    UI_KEY_VOLUME_UP, UI_KEY_LAUNCH_MAIL, UI_KEY_LAUNCH_MEDIA,
    UI_KEY_LAUNCH_APP1, UI_KEY_LAUNCH_APP2,

    /* input the IME owns: forwarded as-is, never interpreted */
    UI_KEY_PROCESS, UI_KEY_PACKET,
    UI_KEY_IME_KANA, UI_KEY_IME_JUNJA, UI_KEY_IME_FINAL, UI_KEY_IME_HANJA,
    UI_KEY_IME_CONVERT, UI_KEY_IME_NONCONVERT, UI_KEY_IME_ACCEPT,
    UI_KEY_IME_MODECHANGE,

    /* one past the last real key: the platform checks its table against it */
    UI_KEY__COUNT
} UiKey;

typedef struct {
    UiKey    key;    /* physical key; UI_KEY_NONE for a text message */
    unsigned text;   /* the character: the UTF-16 code unit of a typed message
                      * (key == UI_KEY_NONE there), else 0. The OS resolved it
                      * from layout/shift, so it is not derived here. */
    unsigned mods;   /* UI_MOD_* */
    int      down;   /* 1 press, 0 release */
    int      typed;  /* 1 = text input (the keyboard produced a character);
                      * 0 = a key press/release, which is what commands and
                      * shortcuts react to */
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
