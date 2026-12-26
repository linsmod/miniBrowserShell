/*
 * ui_anim.h - the animation primitives: a current value that chases a target.
 *
 * Pure math, no clock of its own: the caller passes `now_ms` so a headless test
 * can step time and assert the middle frames, and so every animation in the
 * shell shares one timer instead of each owning one.
 *
 * Shape: a segment has a start, a target, a start time and a duration. Setting
 * a new target mid-flight restarts the segment from wherever the value is, so
 * retargeting never jumps. Easing is ease-out cubic: fast first, settles.
 */

#ifndef AGAVE_UI_ANIM_H
#define AGAVE_UI_ANIM_H

typedef struct {
    float    value;
    float    from;
    float    target;
    unsigned t0;
    int      duration_ms;
    int      active;
} UiAnimValue;

typedef struct {
    float    x, y, w, h;          /* current */
    float    fx, fy, fw, fh;      /* start of the current segment */
    float    tx, ty, tw, th;      /* target */
    unsigned t0;
    int      duration_ms;
    int      active;
} UiAnimRect;

/* Snap to a value, idle. */
void uiAnimInit(UiAnimValue* a, float value);
/* Start moving towards `target` from the current value. */
void uiAnimTarget(UiAnimValue* a, float target, unsigned now_ms);
/* Advance to `now_ms`; returns 1 while still moving. */
int  uiAnimTick(UiAnimValue* a, unsigned now_ms);
int  uiAnimActive(const UiAnimValue* a);

void uiAnimRectInit(UiAnimRect* r, float x, float y, float w, float h);
void uiAnimRectTarget(UiAnimRect* r, float x, float y, float w, float h,
                      unsigned now_ms);
/* Same, but the rect holds its start values for `delay_ms` before moving.
 * Keeps the delay inside the animation so the frame timer stays armed. */
void uiAnimRectTargetDelayed(UiAnimRect* r, float x, float y, float w, float h,
                             unsigned now_ms, int delay_ms);
int  uiAnimRectTick(UiAnimRect* r, unsigned now_ms);
int  uiAnimRectActive(const UiAnimRect* r);
/* Rounded device-pixel rect for painting/hit testing. */
void uiAnimRectInts(const UiAnimRect* r, int* x, int* y, int* w, int* h);

/* Playback speed for every animation. 1 = authored duration, 0.1 = ten times
 * slower, 10 = ten times faster. Controls may author different durations; the
 * speed scales all of them. */
float uiAnimSpeed(void);
void  uiAnimSetSpeed(float speed);

#endif /* AGAVE_UI_ANIM_H */
