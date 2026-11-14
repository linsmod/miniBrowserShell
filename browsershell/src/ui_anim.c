/*
 * ui_anim.c - segment interpolation and the ease-out curve.
 */

#include "ui_anim.h"

#include <stdlib.h>

/* Default length for the shell's chrome animations: long enough to read as
 * motion, short enough not to sit in front of the user's click. */
#define UI_ANIM_MS 150

/* AGB_ANIM_SLOW / the settings page: 1 = normal, 0 = off (instant), 10/100 =
 * stretched for inspection. Process wide, read once until the page changes it. */
static int g_anim_scale;
static int g_anim_scale_read;

int uiAnimSlowFactor(void)
{
    if (!g_anim_scale_read) {
        const char* value = getenv("AGB_ANIM_SLOW");

        g_anim_scale = value ? atoi(value) : 1;
        if (g_anim_scale < 0)
            g_anim_scale = 1;

        g_anim_scale_read = 1;
    }

    return g_anim_scale;
}

void uiAnimSetSlowFactor(int factor)
{
    if (factor < 0)
        factor = 0;
    if (factor > 1000)
        factor = 1000;

    g_anim_scale = factor;
    g_anim_scale_read = 1;
}

static int animScale(void)
{
    return uiAnimSlowFactor();
}

static float easeOutCubic(float t)
{
    float u = 1.0f - t;

    return 1.0f - u * u * u;
}

static float lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* Returns the eased progress 0..1 for `now`, and 1 once the segment ended. */
static float progress(unsigned t0, int duration, unsigned now)
{
    unsigned elapsed;
    float span;
    float t;

    if (duration <= 0)
        return 1.0f;

    elapsed = (now > t0) ? now - t0 : 0;
    span = (float)duration * (float)animScale();

    /* factor 0 = animations off: land on the target in the same frame. */
    if (span <= 0.0f)
        return 1.0f;

    t = (float)elapsed / span;

    if (t > 1.0f)
        t = 1.0f;

    return easeOutCubic(t);
}

void uiAnimInit(UiAnimValue* a, float value)
{
    if (!a)
        return;

    a->value = value;
    a->from = value;
    a->target = value;
    a->t0 = 0;
    a->duration_ms = UI_ANIM_MS;
    a->active = 0;
}

void uiAnimTarget(UiAnimValue* a, float target, unsigned now_ms)
{
    if (!a)
        return;

    /* Restart from where the value is now: a retarget mid-flight must not
     * jump, it just bends the curve. */
    a->from = a->value;
    a->target = target;
    a->t0 = now_ms;

    if (a->from == target) {
        a->active = 0;
        return;
    }

    a->active = 1;
}

int uiAnimTick(UiAnimValue* a, unsigned now_ms)
{
    float t;

    if (!a || !a->active)
        return 0;

    t = progress(a->t0, a->duration_ms, now_ms);

    if (t >= 1.0f) {
        a->value = a->target;
        a->active = 0;
        return 0;
    }

    a->value = lerp(a->from, a->target, t);

    return 1;
}

int uiAnimActive(const UiAnimValue* a)
{
    return a ? a->active : 0;
}

void uiAnimRectInit(UiAnimRect* r, float x, float y, float w, float h)
{
    if (!r)
        return;

    r->x = r->fx = r->tx = x;
    r->y = r->fy = r->ty = y;
    r->w = r->fw = r->tw = w;
    r->h = r->fh = r->th = h;
    r->t0 = 0;
    r->duration_ms = UI_ANIM_MS;
    r->active = 0;
}

void uiAnimRectTarget(UiAnimRect* r, float x, float y, float w, float h,
                      unsigned now_ms)
{
    if (!r)
        return;

    r->fx = r->x;
    r->fy = r->y;
    r->fw = r->w;
    r->fh = r->h;

    r->tx = x;
    r->ty = y;
    r->tw = w;
    r->th = h;
    r->t0 = now_ms;

    r->active = (r->fx != x || r->fy != y || r->fw != w || r->fh != h);
}

int uiAnimRectTick(UiAnimRect* r, unsigned now_ms)
{
    float t;

    if (!r || !r->active)
        return 0;

    t = progress(r->t0, r->duration_ms, now_ms);

    if (t >= 1.0f) {
        r->x = r->tx;
        r->y = r->ty;
        r->w = r->tw;
        r->h = r->th;
        r->active = 0;
        return 0;
    }

    r->x = lerp(r->fx, r->tx, t);
    r->y = lerp(r->fy, r->ty, t);
    r->w = lerp(r->fw, r->tw, t);
    r->h = lerp(r->fh, r->th, t);

    return 1;
}

int uiAnimRectActive(const UiAnimRect* r)
{
    return r ? r->active : 0;
}

void uiAnimRectInts(const UiAnimRect* r, int* x, int* y, int* w, int* h)
{
    if (!r)
        return;

    if (x)
        *x = (int)(r->x + 0.5f);
    if (y)
        *y = (int)(r->y + 0.5f);
    if (w)
        *w = (int)(r->w + 0.5f);
    if (h)
        *h = (int)(r->h + 0.5f);
}
