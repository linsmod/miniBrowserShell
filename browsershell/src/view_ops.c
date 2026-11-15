/*
 * view_ops.c - the two backend tables, and the one place that picks one.
 *
 * The engine table lives here because its implementations (mb_view.c) are
 * declared in view_impl.h. The null table owns its own file (null_view.c) and
 * exports itself, so adding an op touches one table instead of two.
 */

#include "view_ops.h"
#include "view_backend.h"
#include "view_impl.h"

/* The engine table: the framebuffer implementation in mb_view.c. */
const AgaveViewOps agaveEngineViewOps = {
    mbv_create,
    mbv_destroy,
    mbv_create_popup,
    mbv_set_user,
    mbv_set_rect,
    mbv_hwnd,
    mbv_navigate,
    mbv_load_html,
    mbv_back,
    mbv_forward,
    mbv_reload,
    mbv_reload_hard,
    mbv_interrupt,
    mbv_busy,
    mbv_stop,
    mbv_eval,
    mbv_editor_command,
    mbv_fetch,
    mbv_set_zoom,
    mbv_zoom,
    mbv_set_resize_edge,
    mbv_set_device_scale,
    mbv_device_scale,
    mbv_set_visible,
    mbv_request_frame,
    mbv_has_frame,
    mbv_url,
    mbv_title,
    mbv_paint_to,
    mbv_set_focus,
    mbv_kill_focus,
    mbv_context_command,
    mbv_set_input_capture,
    mbv_set_probe_modifiers,
    mbv_post_message,
    mbv_has_document,
    mbv_search,
    mbv_can_back,
    mbv_can_forward,
    mbv_set_user_agent,
    mbv_set_download_dir,
    mbv_cancel_download,
    mbv_set_log,
    mbv_set_profile_dir,
    mbv_shutdown,
};

const AgaveViewOps* agaveViewOps(void)
{
    return viewBackendCurrent() == VIEW_BACKEND_NULL ? &agaveNullViewOps
                                                    : &agaveEngineViewOps;
}
