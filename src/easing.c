/*
 * Cardboard Engine - easing curves, tweens and tween sequences.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <ctype.h>
#include <math.h>

static float ease_in_back(float t)
{
    const float c1 = 1.70158f;
    const float c3 = c1 + 1.0f;
    return c3 * t * t * t - c1 * t * t;
}

static float ease_out_back(float t)
{
    const float c1 = 1.70158f;
    const float c3 = c1 + 1.0f;
    float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

static float ease_out_bounce(float t)
{
    const float n1 = 7.5625f;
    const float d1 = 2.75f;
    if (t < 1.0f / d1)
        return n1 * t * t;
    if (t < 2.0f / d1) {
        t -= 1.5f / d1;
        return n1 * t * t + 0.75f;
    }
    if (t < 2.5f / d1) {
        t -= 2.25f / d1;
        return n1 * t * t + 0.9375f;
    }
    t -= 2.625f / d1;
    return n1 * t * t + 0.984375f;
}

static float ease_out_elastic(float t)
{
    if (t <= 0.0f)
        return 0.0f;
    if (t >= 1.0f)
        return 1.0f;
    const float c4 = (2.0f * CE_PI) / 3.0f;
    return powf(2.0f, -10.0f * t) * sinf((t * 10.0f - 0.75f) * c4) + 1.0f;
}

static float ease_in_elastic(float t)
{
    if (t <= 0.0f)
        return 0.0f;
    if (t >= 1.0f)
        return 1.0f;
    const float c4 = (2.0f * CE_PI) / 3.0f;
    return -powf(2.0f, 10.0f * t - 10.0f) * sinf((t * 10.0f - 10.75f) * c4);
}

float ce_ease(ce_easing easing, float t)
{
    t = ce_clampf(t, 0.0f, 1.0f);
    switch (easing) {
    case CE_EASE_LINEAR: return t;
    case CE_EASE_IN_QUAD: return t * t;
    case CE_EASE_OUT_QUAD: return 1.0f - (1.0f - t) * (1.0f - t);
    case CE_EASE_IN_OUT_QUAD:
        return t < 0.5f ? 2.0f * t * t : 1.0f - powf(-2.0f * t + 2.0f, 2.0f) * 0.5f;
    case CE_EASE_IN_CUBIC: return t * t * t;
    case CE_EASE_OUT_CUBIC: {
        float u = 1.0f - t;
        return 1.0f - u * u * u;
    }
    case CE_EASE_IN_OUT_CUBIC:
        return t < 0.5f ? 4.0f * t * t * t
                        : 1.0f - powf(-2.0f * t + 2.0f, 3.0f) * 0.5f;
    case CE_EASE_IN_SINE: return 1.0f - cosf(t * CE_PI * 0.5f);
    case CE_EASE_OUT_SINE: return sinf(t * CE_PI * 0.5f);
    case CE_EASE_IN_OUT_SINE: return -(cosf(CE_PI * t) - 1.0f) * 0.5f;
    case CE_EASE_SMOOTHSTEP: return t * t * (3.0f - 2.0f * t);
    case CE_EASE_SMOOTHERSTEP: return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    case CE_EASE_IN_BACK: return ease_in_back(t);
    case CE_EASE_OUT_BACK: return ease_out_back(t);
    case CE_EASE_IN_OUT_BACK: {
        const float c2 = 1.70158f * 1.525f;
        if (t < 0.5f)
            return (powf(2.0f * t, 2.0f) * ((c2 + 1.0f) * 2.0f * t - c2)) * 0.5f;
        float u = 2.0f * t - 2.0f;
        return (u * u * ((c2 + 1.0f) * u + c2) + 2.0f) * 0.5f;
    }
    case CE_EASE_OUT_BOUNCE: return ease_out_bounce(t);
    case CE_EASE_IN_BOUNCE: return 1.0f - ease_out_bounce(1.0f - t);
    case CE_EASE_OUT_ELASTIC: return ease_out_elastic(t);
    case CE_EASE_IN_ELASTIC: return ease_in_elastic(t);
    case CE_EASE_IN_QUART: return t * t * t * t;
    case CE_EASE_OUT_QUART: {
        float u = 1.0f - t;
        return 1.0f - u * u * u * u;
    }
    case CE_EASE_IN_OUT_QUART:
        return t < 0.5f ? 8.0f * t * t * t * t
                        : 1.0f - powf(-2.0f * t + 2.0f, 4.0f) * 0.5f;
    case CE_EASE_IN_QUINT: return t * t * t * t * t;
    case CE_EASE_OUT_QUINT: {
        float u = 1.0f - t;
        return 1.0f - u * u * u * u * u;
    }
    case CE_EASE_IN_OUT_QUINT:
        return t < 0.5f ? 16.0f * t * t * t * t * t
                        : 1.0f - powf(-2.0f * t + 2.0f, 5.0f) * 0.5f;
    case CE_EASE_IN_EXPO:
        return t <= 0.0f ? 0.0f : powf(2.0f, 10.0f * t - 10.0f);
    case CE_EASE_OUT_EXPO:
        return t >= 1.0f ? 1.0f : 1.0f - powf(2.0f, -10.0f * t);
    case CE_EASE_IN_OUT_EXPO:
        if (t <= 0.0f)
            return 0.0f;
        if (t >= 1.0f)
            return 1.0f;
        return t < 0.5f ? powf(2.0f, 20.0f * t - 10.0f) * 0.5f
                        : (2.0f - powf(2.0f, -20.0f * t + 10.0f)) * 0.5f;
    case CE_EASE_IN_CIRC:
        return 1.0f - sqrtf(1.0f - t * t);
    case CE_EASE_OUT_CIRC: {
        float u = t - 1.0f;
        return sqrtf(1.0f - u * u);
    }
    case CE_EASE_IN_OUT_CIRC:
        if (t < 0.5f)
            return (1.0f - sqrtf(1.0f - 4.0f * t * t)) * 0.5f;
        return (sqrtf(1.0f - powf(-2.0f * t + 2.0f, 2.0f)) + 1.0f) * 0.5f;
    case CE_EASE_IN_OUT_BOUNCE:
        if (t < 0.5f)
            return (1.0f - ease_out_bounce(1.0f - 2.0f * t)) * 0.5f;
        return (1.0f + ease_out_bounce(2.0f * t - 1.0f)) * 0.5f;
    case CE_EASE_IN_OUT_ELASTIC:
        if (t <= 0.0f)
            return 0.0f;
        if (t >= 1.0f)
            return 1.0f;
        {
            const float c5 = (2.0f * CE_PI) / 4.5f;
            if (t < 0.5f)
                return -(powf(2.0f, 20.0f * t - 10.0f) *
                         sinf((20.0f * t - 11.125f) * c5)) * 0.5f;
            return (powf(2.0f, -20.0f * t + 10.0f) *
                    sinf((20.0f * t - 11.125f) * c5)) * 0.5f + 1.0f;
        }
    case CE_EASE_STEP: return t < 0.5f ? 0.0f : 1.0f;
    case CE_EASE_COUNT: break;
    }
    return t;
}

float ce_ease_lerp(ce_easing easing, float from, float to, float t)
{
    return ce_lerpf(from, to, ce_ease(easing, t));
}

int ce_ease_count(void)
{
    return (int)CE_EASE_COUNT;
}

static const char *const EASE_NAMES[] = {
    "linear",        "in_quad",      "out_quad",      "in_out_quad",
    "in_cubic",      "out_cubic",    "in_out_cubic",  "in_sine",
    "out_sine",      "in_out_sine",  "smoothstep",    "smootherstep",
    "in_back",       "out_back",     "in_out_back",   "out_bounce",
    "in_bounce",     "out_elastic",  "in_elastic",    "in_quart",
    "out_quart",     "in_out_quart", "in_quint",      "out_quint",
    "in_out_quint",  "in_expo",      "out_expo",      "in_out_expo",
    "in_circ",       "out_circ",     "in_out_circ",   "in_out_bounce",
    "in_out_elastic","step",
};

const char *ce_ease_name(ce_easing easing)
{
    int index = (int)easing;
    if (index < 0 || index >= (int)CE_EASE_COUNT)
        return EASE_NAMES[0];
    return EASE_NAMES[index];
}

static bool equals_ignore_case(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool ce_ease_from_name(const char *name, ce_easing *out)
{
    if (name == NULL || *name == '\0')
        return false;
    if (strncmp(name, "CE_EASE_", 8) == 0)
        name += 8;
    else if (strncmp(name, "ce_ease_", 8) == 0)
        name += 8;
    else if (strncmp(name, "ease_", 5) == 0)
        name += 5;
    for (int i = 0; i < (int)CE_EASE_COUNT; ++i) {
        if (equals_ignore_case(name, EASE_NAMES[i])) {
            if (out != NULL)
                *out = (ce_easing)i;
            return true;
        }
    }
    return false;
}

ce_easing ce_ease_mirror(ce_easing easing)
{
    switch (easing) {
    case CE_EASE_IN_QUAD: return CE_EASE_OUT_QUAD;
    case CE_EASE_OUT_QUAD: return CE_EASE_IN_QUAD;
    case CE_EASE_IN_CUBIC: return CE_EASE_OUT_CUBIC;
    case CE_EASE_OUT_CUBIC: return CE_EASE_IN_CUBIC;
    case CE_EASE_IN_SINE: return CE_EASE_OUT_SINE;
    case CE_EASE_OUT_SINE: return CE_EASE_IN_SINE;
    case CE_EASE_IN_BACK: return CE_EASE_OUT_BACK;
    case CE_EASE_OUT_BACK: return CE_EASE_IN_BACK;
    case CE_EASE_IN_BOUNCE: return CE_EASE_OUT_BOUNCE;
    case CE_EASE_OUT_BOUNCE: return CE_EASE_IN_BOUNCE;
    case CE_EASE_IN_ELASTIC: return CE_EASE_OUT_ELASTIC;
    case CE_EASE_OUT_ELASTIC: return CE_EASE_IN_ELASTIC;
    case CE_EASE_IN_QUART: return CE_EASE_OUT_QUART;
    case CE_EASE_OUT_QUART: return CE_EASE_IN_QUART;
    case CE_EASE_IN_QUINT: return CE_EASE_OUT_QUINT;
    case CE_EASE_OUT_QUINT: return CE_EASE_IN_QUINT;
    case CE_EASE_IN_EXPO: return CE_EASE_OUT_EXPO;
    case CE_EASE_OUT_EXPO: return CE_EASE_IN_EXPO;
    case CE_EASE_IN_CIRC: return CE_EASE_OUT_CIRC;
    case CE_EASE_OUT_CIRC: return CE_EASE_IN_CIRC;
    case CE_EASE_LINEAR:
    case CE_EASE_IN_OUT_QUAD:
    case CE_EASE_IN_OUT_CUBIC:
    case CE_EASE_IN_OUT_SINE:
    case CE_EASE_SMOOTHSTEP:
    case CE_EASE_SMOOTHERSTEP:
    case CE_EASE_IN_OUT_BACK:
    case CE_EASE_IN_OUT_QUART:
    case CE_EASE_IN_OUT_QUINT:
    case CE_EASE_IN_OUT_EXPO:
    case CE_EASE_IN_OUT_CIRC:
    case CE_EASE_IN_OUT_BOUNCE:
    case CE_EASE_IN_OUT_ELASTIC:
    case CE_EASE_STEP: return easing;
    default: return CE_EASE_LINEAR;
    }
}

/* --- single tweens ------------------------------------------------------- */

void ce_tween_start(ce_tween *tween, float duration, float delay, ce_easing easing,
                    bool loop, bool ping_pong)
{
    if (tween == NULL)
        return;
    memset(tween, 0, sizeof(*tween));
    tween->duration = duration > 0.0f ? duration : 0.0f;
    tween->delay = delay > 0.0f ? delay : 0.0f;
    tween->easing = easing;
    tween->active = true;
    tween->finished = false;
    tween->loop = loop;
    tween->ping_pong = ping_pong;
}

void ce_tween_stop(ce_tween *tween)
{
    if (tween != NULL)
        tween->active = false;
}

/* Raw (pre-easing) progress at a point in time: wraps for loops and folds
 * back for ping-pong. */
static float tween_raw_at(const ce_tween *tween, float time)
{
    float elapsed = time - tween->delay;
    if (elapsed <= 0.0f)
        return 0.0f;
    if (tween->duration <= 0.0f) {
        if (tween->ping_pong)
            return (tween->loop || elapsed < 0.0001f) ? 1.0f : 0.0f;
        return 1.0f;
    }
    float duration = tween->duration;
    float cycle = tween->ping_pong ? duration * 2.0f : duration;
    float local;
    if (tween->loop) {
        local = fmodf(elapsed, cycle);
        if (local < 0.0f)
            local += cycle;
    } else {
        if (elapsed >= cycle)
            local = cycle;
        else
            local = elapsed;
    }
    if (tween->ping_pong) {
        if (local <= duration)
            return local / duration;
        if (!tween->loop && local >= cycle)
            return 0.0f;
        return (cycle - local) / duration;
    }
    return ce_minf(local / duration, 1.0f);
}

float ce_tween_update(ce_tween *tween, float dt)
{
    if (tween == NULL)
        return 0.0f;
    if (tween->active && dt > 0.0f) {
        tween->elapsed += dt;
        if (tween->duration <= 0.0f) {
            if (tween->elapsed >= tween->delay) {
                if (tween->loop) {
                    tween->elapsed = tween->delay;
                } else {
                    tween->finished = true;
                    tween->active = false;
                }
            }
        } else if (!tween->loop) {
            float total = tween->delay + tween->duration * (tween->ping_pong ? 2.0f : 1.0f);
            if (tween->elapsed >= total) {
                tween->elapsed = total;
                tween->finished = true;
                tween->active = false;
            }
        }
    }
    return ce_tween_value(tween);
}

float ce_tween_value(const ce_tween *tween)
{
    if (tween == NULL)
        return 0.0f;
    return ce_ease(tween->easing, tween_raw_at(tween, tween->elapsed));
}

float ce_tween_progress(const ce_tween *tween)
{
    if (tween == NULL)
        return 0.0f;
    return tween_raw_at(tween, tween->elapsed);
}

bool ce_tween_active(const ce_tween *tween)
{
    return tween != NULL && tween->active;
}

bool ce_tween_finished(const ce_tween *tween)
{
    return tween != NULL && tween->finished;
}

float ce_tween_lerp(const ce_tween *tween, float from, float to)
{
    return ce_lerpf(from, to, ce_tween_value(tween));
}

ce_v3 ce_tween_lerp_v3(const ce_tween *tween, ce_v3 from, ce_v3 to)
{
    return ce_v3_lerp(from, to, ce_tween_value(tween));
}

ce_color ce_tween_lerp_color(const ce_tween *tween, ce_color from, ce_color to)
{
    float t = ce_tween_value(tween);
    return ce_color_make(ce_lerpf(from.r, to.r, t), ce_lerpf(from.g, to.g, t),
                         ce_lerpf(from.b, to.b, t), ce_lerpf(from.a, to.a, t));
}

void ce_tween_set_duration(ce_tween *tween, float duration)
{
    if (tween == NULL)
        return;
    tween->duration = isfinite(duration) && duration > 0.0f ? duration : 0.0f;
}

void ce_tween_set_delay(ce_tween *tween, float delay)
{
    if (tween == NULL)
        return;
    tween->delay = isfinite(delay) && delay > 0.0f ? delay : 0.0f;
}

void ce_tween_set_easing(ce_tween *tween, ce_easing easing)
{
    if (tween != NULL)
        tween->easing = easing;
}

void ce_tween_set_flags(ce_tween *tween, bool loop, bool ping_pong)
{
    if (tween == NULL)
        return;
    tween->loop = loop;
    tween->ping_pong = ping_pong;
}

void ce_tween_restart(ce_tween *tween)
{
    if (tween == NULL)
        return;
    tween->elapsed = 0.0f;
    tween->finished = false;
    tween->active = true;
}

void ce_tween_finish(ce_tween *tween)
{
    if (tween == NULL)
        return;
    tween->loop = false;
    tween->ping_pong = false;
    tween->elapsed = tween->delay + tween->duration;
    tween->finished = true;
    tween->active = false;
}

void ce_tween_reset(ce_tween *tween)
{
    if (tween != NULL)
        memset(tween, 0, sizeof(*tween));
}

float ce_tween_remaining(const ce_tween *tween)
{
    if (tween == NULL || tween->finished || tween->duration <= 0.0f)
        return 0.0f;
    if (tween->loop) {
        float cycle = tween->duration * (tween->ping_pong ? 2.0f : 1.0f);
        float elapsed = tween->elapsed - tween->delay;
        if (elapsed < 0.0f)
            return cycle - elapsed;
        float local = fmodf(elapsed, cycle);
        if (local < 0.0f)
            local += cycle;
        return cycle - local;
    }
    float total = tween->delay + tween->duration * (tween->ping_pong ? 2.0f : 1.0f);
    return total > tween->elapsed ? total - tween->elapsed : 0.0f;
}

/* --- tween sequences ----------------------------------------------------- */

void ce_tween_seq_init(ce_tween_seq *seq)
{
    if (seq == NULL)
        return;
    memset(seq, 0, sizeof(*seq));
    seq->index = -1;
}

bool ce_tween_seq_add(ce_tween_seq *seq, float duration, float delay, ce_easing easing)
{
    if (seq == NULL || seq->count < 0 || seq->count >= CE_TWEEN_SEQ_MAX_STEPS)
        return false;
    if (!isfinite(duration) || !isfinite(delay))
        return false;
    ce_tween_seq_step *step = &seq->steps[seq->count];
    step->duration = duration > 0.0f ? duration : 0.0f;
    step->delay = delay > 0.0f ? delay : 0.0f;
    step->easing = easing;
    ++seq->count;
    return true;
}

void ce_tween_seq_start(ce_tween_seq *seq, bool loop, bool ping_pong)
{
    if (seq == NULL)
        return;
    if (seq->count < 0)
        seq->count = 0;
    if (seq->count > CE_TWEEN_SEQ_MAX_STEPS)
        seq->count = CE_TWEEN_SEQ_MAX_STEPS;
    seq->loop = loop;
    seq->ping_pong = ping_pong;
    seq->elapsed = 0.0f;
    seq->finished = false;
    if (seq->count == 0) {
        seq->active = false;
        seq->finished = true;
        seq->index = -1;
        seq->direction = 0;
        return;
    }
    seq->active = true;
    seq->index = 0;
    seq->direction = 1;
}

void ce_tween_seq_stop(ce_tween_seq *seq)
{
    if (seq != NULL)
        seq->active = false;
}

float ce_tween_seq_step_value(const ce_tween_seq *seq)
{
    if (seq == NULL || seq->index < 0 || seq->index >= seq->count)
        return 0.0f;
    const ce_tween_seq_step *step = &seq->steps[seq->index];
    float elapsed = seq->elapsed - step->delay;
    if (elapsed <= 0.0f)
        return 0.0f;
    if (step->duration <= 0.0f)
        return 1.0f;
    return ce_ease(step->easing, ce_clampf(elapsed / step->duration, 0.0f, 1.0f));
}

float ce_tween_seq_value(const ce_tween_seq *seq)
{
    if (seq == NULL || seq->count <= 0 || seq->index < 0 || seq->index >= seq->count)
        return 0.0f;
    float eased = ce_tween_seq_step_value(seq);
    float progress;
    if (seq->direction < 0)
        progress = (float)seq->index + (1.0f - eased);
    else
        progress = (float)seq->index + eased;
    return ce_clampf(progress / (float)seq->count, 0.0f, 1.0f);
}

float ce_tween_seq_update(ce_tween_seq *seq, float dt)
{
    if (seq == NULL)
        return 0.0f;
    if (!seq->active || !(dt > 0.0f))
        return ce_tween_seq_value(seq);
    if (seq->count <= 0 || seq->index < 0 || seq->index >= seq->count) {
        seq->active = false;
        seq->finished = true;
        return 0.0f;
    }
    float remaining = dt;
    /* Zero-length steps can cycle without consuming time; cap the number of
     * transitions per update so a looping zero-length sequence cannot spin. */
    int guard = seq->count * 4 + 8;
    while (remaining > 0.0f && seq->active && guard-- > 0) {
        const ce_tween_seq_step *step = &seq->steps[seq->index];
        float step_total = step->delay + step->duration;
        float left = step_total - seq->elapsed;
        if (remaining < left) {
            seq->elapsed += remaining;
            remaining = 0.0f;
            break;
        }
        remaining -= left > 0.0f ? left : 0.0f;
        if (seq->direction >= 0) {
            if (seq->index + 1 < seq->count) {
                ++seq->index;
                seq->elapsed = 0.0f;
            } else if (seq->ping_pong) {
                seq->direction = -1;
                seq->elapsed = 0.0f;
            } else if (seq->loop) {
                seq->index = 0;
                seq->elapsed = 0.0f;
            } else {
                seq->elapsed = step_total;
                seq->active = false;
                seq->finished = true;
            }
        } else {
            if (seq->index - 1 >= 0) {
                --seq->index;
                seq->elapsed = 0.0f;
            } else if (seq->loop) {
                seq->direction = 1;
                seq->index = 0;
                seq->elapsed = 0.0f;
            } else {
                seq->elapsed = step_total;
                seq->active = false;
                seq->finished = true;
            }
        }
    }
    return ce_tween_seq_value(seq);
}

int ce_tween_seq_index(const ce_tween_seq *seq)
{
    return seq != NULL ? seq->index : -1;
}

int ce_tween_seq_count(const ce_tween_seq *seq)
{
    return seq != NULL ? seq->count : 0;
}

bool ce_tween_seq_active(const ce_tween_seq *seq)
{
    return seq != NULL && seq->active;
}

bool ce_tween_seq_finished(const ce_tween_seq *seq)
{
    return seq != NULL && seq->finished;
}

float ce_tween_seq_duration(const ce_tween_seq *seq)
{
    if (seq == NULL)
        return 0.0f;
    float total = 0.0f;
    int count = seq->count < 0 ? 0
              : (seq->count > CE_TWEEN_SEQ_MAX_STEPS ? CE_TWEEN_SEQ_MAX_STEPS : seq->count);
    for (int i = 0; i < count; ++i)
        total += seq->steps[i].delay + seq->steps[i].duration;
    return total;
}

float ce_tween_seq_remaining(const ce_tween_seq *seq)
{
    if (seq == NULL || seq->finished || seq->index < 0 || seq->index >= seq->count)
        return 0.0f;
    const ce_tween_seq_step *current = &seq->steps[seq->index];
    float total = current->delay + current->duration;
    float left = total - seq->elapsed;
    if (left < 0.0f)
        left = 0.0f;
    float rest = 0.0f;
    if (seq->direction >= 0) {
        for (int i = seq->index + 1; i < seq->count; ++i)
            rest += seq->steps[i].delay + seq->steps[i].duration;
    } else {
        for (int i = seq->index - 1; i >= 0; --i)
            rest += seq->steps[i].delay + seq->steps[i].duration;
    }
    return left + rest;
}

float ce_tween_seq_lerp(const ce_tween_seq *seq, float from, float to)
{
    return ce_lerpf(from, to, ce_tween_seq_value(seq));
}

ce_v3 ce_tween_seq_lerp_v3(const ce_tween_seq *seq, ce_v3 from, ce_v3 to)
{
    return ce_v3_lerp(from, to, ce_tween_seq_value(seq));
}

ce_color ce_tween_seq_lerp_color(const ce_tween_seq *seq, ce_color from, ce_color to)
{
    float t = ce_tween_seq_value(seq);
    return ce_color_make(ce_lerpf(from.r, to.r, t), ce_lerpf(from.g, to.g, t),
                         ce_lerpf(from.b, to.b, t), ce_lerpf(from.a, to.a, t));
}
