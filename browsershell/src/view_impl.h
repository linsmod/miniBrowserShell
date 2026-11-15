#ifndef AGAVE_VIEW_IMPL_H
#define AGAVE_VIEW_IMPL_H

#include "agave_webview.h"

/* The engine backend: the framebuffer implementation of the view API
 * (mb_view.c). NullEngineOps lives in null_view.c and owns its own table. */
AGW_API AgaveWebView* mbv_create(void* parent, int x, int y, int width, int height, const AgaveWebViewCallback* callbacks, void* user);
AGW_API void mbv_destroy(AgaveWebView* view);
AGW_API AgaveWebView* mbv_create_popup(AgaveWebView* from, const char* url);
AGW_API void mbv_set_user(AgaveWebView* view, void* user);
AGW_API void mbv_set_rect(AgaveWebView* view, int x, int y, int width, int height);
AGW_API void* mbv_hwnd(AgaveWebView* view);
AGW_API void mbv_navigate(AgaveWebView* view, const char* url);
AGW_API void mbv_load_html(AgaveWebView* view, const char* html, const char* base_url);
AGW_API void mbv_back(AgaveWebView* view);
AGW_API void mbv_forward(AgaveWebView* view);
AGW_API void mbv_reload(AgaveWebView* view);
AGW_API void mbv_reload_hard(AgaveWebView* view);
AGW_API void mbv_interrupt(AgaveWebView* view);
AGW_API int mbv_busy(AgaveWebView* view, int minMs);
AGW_API void mbv_stop(AgaveWebView* view);
AGW_API int mbv_eval(AgaveWebView* view, const char* script);
AGW_API int mbv_editor_command(AgaveWebView* view, const char* command);
AGW_API int mbv_fetch(AgaveWebView* view, const char* url, AgaveWebViewFetchFn done, void* user);
AGW_API void mbv_set_zoom(AgaveWebView* view, int percent);
AGW_API int mbv_zoom(AgaveWebView* view);
AGW_API void mbv_set_resize_edge(AgaveWebView* view, int pixels);
AGW_API void mbv_set_device_scale(AgaveWebView* view, int percent);
AGW_API int mbv_device_scale(AgaveWebView* view);
AGW_API void mbv_set_visible(AgaveWebView* view, int visible);
AGW_API void mbv_request_frame(AgaveWebView* view);
AGW_API int mbv_has_frame(AgaveWebView* view);
AGW_API const char* mbv_url(AgaveWebView* view);
AGW_API const char* mbv_title(AgaveWebView* view);
AGW_API int mbv_paint_to(AgaveWebView* view, void* hdc, int width, int height);
AGW_API void mbv_set_focus(AgaveWebView* view);
AGW_API void mbv_kill_focus(AgaveWebView* view);
AGW_API int mbv_context_command(AgaveWebView* view, int item_id);
AGW_API void mbv_set_input_capture(AgaveWebView* view, int enabled, AgaveWebViewInputFn fn, void* user);
AGW_API void mbv_set_probe_modifiers(unsigned modifiers);
AGW_API int mbv_post_message(AgaveWebView* view, const char* message);
AGW_API int mbv_has_document(AgaveWebView* view);
AGW_API int mbv_search(AgaveWebView* view, const char* text, int forward, int case_sensitive);
AGW_API int mbv_can_back(AgaveWebView* view);
AGW_API int mbv_can_forward(AgaveWebView* view);
AGW_API void mbv_set_user_agent(AgaveWebView* view, const char* user_agent);
AGW_API void mbv_set_download_dir(AgaveWebView* view, const char* directory);
AGW_API void mbv_cancel_download(AgaveWebView* view, int id);
AGW_API void mbv_set_log(const char* path_or_null);
AGW_API void mbv_set_profile_dir(const char* utf8_dir);
AGW_API void mbv_shutdown(void);
AGW_API void mbv_set_host(AgaveWebView* view, const ShellHost* host);
AGW_API int  mbv_input_mouse(AgaveWebView* view, unsigned msg, int x, int y,
                             unsigned keys, unsigned mods, int wheel);
AGW_API void mbv_input_key(AgaveWebView* view, unsigned msg, unsigned vk, unsigned mods);
AGW_API int  mbv_input_ime(AgaveWebView* view, void* owner, unsigned msg, unsigned wp, long lp);

#endif /* AGAVE_VIEW_IMPL_H */
