#ifndef AGAVE_VIEW_OPS_H
#define AGAVE_VIEW_OPS_H

#include "agave_webview.h"

/* One table per view backend: the engine (framebuffer, view_ops.c) and
 * NullEngineOps (null_view.c). Each entry matches agave_webview_<name>() one
 * for one. */
typedef struct AgaveViewOps {
    AgaveWebView* (*create)(void* parent, int x, int y, int width, int height, const AgaveWebViewCallback* callbacks, void* user);
    void (*destroy)(AgaveWebView* view);
    AgaveWebView* (*create_popup)(AgaveWebView* from, const char* url);
    void (*set_user)(AgaveWebView* view, void* user);
    void (*set_rect)(AgaveWebView* view, int x, int y, int width, int height);
    void* (*hwnd)(AgaveWebView* view);
    void (*navigate)(AgaveWebView* view, const char* url);
    void (*load_html)(AgaveWebView* view, const char* html, const char* base_url);
    void (*back)(AgaveWebView* view);
    void (*forward)(AgaveWebView* view);
    void (*reload)(AgaveWebView* view);
    void (*reload_hard)(AgaveWebView* view);
    void (*interrupt)(AgaveWebView* view);
    int (*busy)(AgaveWebView* view, int minMs);
    void (*stop)(AgaveWebView* view);
    int (*eval)(AgaveWebView* view, const char* script);
    int (*editor_command)(AgaveWebView* view, const char* command);
    int (*fetch)(AgaveWebView* view, const char* url, AgaveWebViewFetchFn done, void* user);
    void (*set_zoom)(AgaveWebView* view, int percent);
    int (*zoom)(AgaveWebView* view);
    void (*set_resize_edge)(AgaveWebView* view, int pixels);
    void (*set_device_scale)(AgaveWebView* view, int percent);
    int (*device_scale)(AgaveWebView* view);
    void (*set_visible)(AgaveWebView* view, int visible);
    void (*request_frame)(AgaveWebView* view);
    int (*has_frame)(AgaveWebView* view);
    const char* (*url)(AgaveWebView* view);
    const char* (*title)(AgaveWebView* view);
    int (*paint_to)(AgaveWebView* view, void* hdc, int width, int height);
    void (*set_focus)(AgaveWebView* view);
    void (*kill_focus)(AgaveWebView* view);
    int (*context_command)(AgaveWebView* view, int item_id);
    void (*set_input_capture)(AgaveWebView* view, int enabled, AgaveWebViewInputFn fn, void* user);
    void (*set_probe_modifiers)(unsigned modifiers);
    int (*post_message)(AgaveWebView* view, const char* message);
    int (*has_document)(AgaveWebView* view);
    int (*search)(AgaveWebView* view, const char* text, int forward, int case_sensitive);
    int (*can_back)(AgaveWebView* view);
    int (*can_forward)(AgaveWebView* view);
    void (*set_user_agent)(AgaveWebView* view, const char* user_agent);
    void (*set_download_dir)(AgaveWebView* view, const char* directory);
    void (*cancel_download)(AgaveWebView* view, int id);
    void (*set_log)(const char* path_or_null);
    void (*set_profile_dir)(const char* utf8_dir);
    void (*shutdown)(void);
} AgaveViewOps;

extern const AgaveViewOps agaveEngineViewOps;
/* NullEngineOps: the full view API with no engine behind it (null_view.c). */
extern const AgaveViewOps agaveNullViewOps;

const AgaveViewOps* agaveViewOps(void);

#endif /* AGAVE_VIEW_OPS_H */
