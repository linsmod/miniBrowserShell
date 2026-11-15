/* view_dispatch.c - the public agave_webview_* API forwards to the selected
 * backend's table (view_ops.h). Keep this file free of engine/UI details. */

#include "view_ops.h"

static const AgaveViewOps* ops(void)
{
    return agaveViewOps();
}

AGW_API AgaveWebView* agave_webview_create(void* parent, int x, int y, int width, int height, const AgaveWebViewCallback* callbacks, void* user)
{
    return (ops()->create)(parent, x, y, width, height, callbacks, user);
}

AGW_API void agave_webview_destroy(AgaveWebView* view)
{
    (ops()->destroy)(view);
}

AGW_API AgaveWebView* agave_webview_create_popup(AgaveWebView* from, const char* url)
{
    return (ops()->create_popup)(from, url);
}

AGW_API void agave_webview_set_user(AgaveWebView* view, void* user)
{
    (ops()->set_user)(view, user);
}

AGW_API void agave_webview_set_rect(AgaveWebView* view, int x, int y, int width, int height)
{
    (ops()->set_rect)(view, x, y, width, height);
}

AGW_API void* agave_webview_hwnd(AgaveWebView* view)
{
    return (ops()->hwnd)(view);
}

AGW_API void agave_webview_navigate(AgaveWebView* view, const char* url)
{
    (ops()->navigate)(view, url);
}

AGW_API void agave_webview_load_html(AgaveWebView* view, const char* html, const char* base_url)
{
    (ops()->load_html)(view, html, base_url);
}

AGW_API void agave_webview_back(AgaveWebView* view)
{
    (ops()->back)(view);
}

AGW_API void agave_webview_forward(AgaveWebView* view)
{
    (ops()->forward)(view);
}

AGW_API void agave_webview_reload(AgaveWebView* view)
{
    (ops()->reload)(view);
}

AGW_API void agave_webview_reload_hard(AgaveWebView* view)
{
    (ops()->reload_hard)(view);
}

AGW_API void agave_webview_interrupt(AgaveWebView* view)
{
    (ops()->interrupt)(view);
}

AGW_API int agave_webview_busy(AgaveWebView* view, int minMs)
{
    return (ops()->busy)(view, minMs);
}

AGW_API void agave_webview_stop(AgaveWebView* view)
{
    (ops()->stop)(view);
}

AGW_API int agave_webview_eval(AgaveWebView* view, const char* script)
{
    return (ops()->eval)(view, script);
}

AGW_API int agave_webview_editor_command(AgaveWebView* view, const char* command)
{
    return (ops()->editor_command)(view, command);
}

AGW_API int agave_webview_fetch(AgaveWebView* view, const char* url, AgaveWebViewFetchFn done, void* user)
{
    return (ops()->fetch)(view, url, done, user);
}

AGW_API void agave_webview_set_zoom(AgaveWebView* view, int percent)
{
    (ops()->set_zoom)(view, percent);
}

AGW_API int agave_webview_zoom(AgaveWebView* view)
{
    return (ops()->zoom)(view);
}

AGW_API void agave_webview_set_resize_edge(AgaveWebView* view, int pixels)
{
    (ops()->set_resize_edge)(view, pixels);
}

AGW_API void agave_webview_set_device_scale(AgaveWebView* view, int percent)
{
    (ops()->set_device_scale)(view, percent);
}

AGW_API int agave_webview_device_scale(AgaveWebView* view)
{
    return (ops()->device_scale)(view);
}

AGW_API void agave_webview_set_visible(AgaveWebView* view, int visible)
{
    (ops()->set_visible)(view, visible);
}

AGW_API void agave_webview_request_frame(AgaveWebView* view)
{
    (ops()->request_frame)(view);
}

AGW_API int agave_webview_has_frame(AgaveWebView* view)
{
    return (ops()->has_frame)(view);
}

AGW_API const char* agave_webview_url(AgaveWebView* view)
{
    return (ops()->url)(view);
}

AGW_API const char* agave_webview_title(AgaveWebView* view)
{
    return (ops()->title)(view);
}

AGW_API int agave_webview_paint_to(AgaveWebView* view, void* hdc, int width, int height)
{
    return (ops()->paint_to)(view, hdc, width, height);
}

AGW_API void agave_webview_set_focus(AgaveWebView* view)
{
    (ops()->set_focus)(view);
}

AGW_API void agave_webview_kill_focus(AgaveWebView* view)
{
    (ops()->kill_focus)(view);
}

AGW_API int agave_webview_context_command(AgaveWebView* view, int item_id)
{
    return (ops()->context_command)(view, item_id);
}

AGW_API void agave_webview_set_input_capture(AgaveWebView* view, int enabled, AgaveWebViewInputFn fn, void* user)
{
    (ops()->set_input_capture)(view, enabled, fn, user);
}

AGW_API void agave_webview_set_probe_modifiers(unsigned modifiers)
{
    (ops()->set_probe_modifiers)(modifiers);
}

AGW_API int agave_webview_post_message(AgaveWebView* view, const char* message)
{
    return (ops()->post_message)(view, message);
}

AGW_API int agave_webview_has_document(AgaveWebView* view)
{
    return (ops()->has_document)(view);
}

AGW_API int agave_webview_search(AgaveWebView* view, const char* text, int forward, int case_sensitive)
{
    return (ops()->search)(view, text, forward, case_sensitive);
}

AGW_API int agave_webview_can_back(AgaveWebView* view)
{
    return (ops()->can_back)(view);
}

AGW_API int agave_webview_can_forward(AgaveWebView* view)
{
    return (ops()->can_forward)(view);
}

AGW_API void agave_webview_set_user_agent(AgaveWebView* view, const char* user_agent)
{
    (ops()->set_user_agent)(view, user_agent);
}

AGW_API void agave_webview_set_download_dir(AgaveWebView* view, const char* directory)
{
    (ops()->set_download_dir)(view, directory);
}

AGW_API void agave_webview_cancel_download(AgaveWebView* view, int id)
{
    (ops()->cancel_download)(view, id);
}

AGW_API void agave_webview_set_log(const char* path_or_null)
{
    (ops()->set_log)(path_or_null);
}

AGW_API void agave_webview_set_profile_dir(const char* utf8_dir)
{
    (ops()->set_profile_dir)(utf8_dir);
}

AGW_API void agave_webview_shutdown(void)
{
    (ops()->shutdown)();
}


AGW_API int agave_webview_input_mouse(AgaveWebView* view, unsigned msg, int x, int y,
                                      unsigned keys, unsigned mods, int wheel)
{
    return (ops()->input_mouse)(view, msg, x, y, keys, mods, wheel);
}

AGW_API void agave_webview_input_key(AgaveWebView* view, unsigned msg, unsigned vk,
                                     unsigned mods)
{
    (ops()->input_key)(view, msg, vk, mods);
}

AGW_API int agave_webview_input_ime(AgaveWebView* view, void* owner, unsigned msg,
                                    unsigned wp, long lp)
{
    return (ops()->input_ime)(view, owner, msg, wp, lp);
}


AGW_API void agave_webview_set_host(AgaveWebView* view, const ShellHost* host)
{
    /* A backend built before set_host has a shorter table; indexing it would
     * call whatever memory follows (that was a real crash). The loader refuses
     * such a DLL, and this guard covers anything else. */
    if (!agaveViewSupportsHost())
        return;

    (ops()->set_host)(view, host);
}
