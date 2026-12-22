/*
 * Cardboard Engine - stereo bus effects: delay, chorus, distortion, 3-band EQ,
 * compressor, limiter and stereo width.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"
#include "audiofx.h"

#include <math.h>

static bool fx_finite(float value)
{
    return isfinite(value);
}


static float fx_field(float value, float fallback, float low, float high)
{
    if (!fx_finite(value))
        return fallback;
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

static float fx_db_to_gain(float db)
{
    return powf(10.0f, db / 20.0f);
}

static float fx_gain_to_db(float gain)
{
    return 20.0f * log10f(gain > 1e-9f ? gain : 1e-9f);
}

ce_audio_fx_params ce_audio_fx_params_default(ce_audio_fx_type type)
{
    ce_audio_fx_params p;
    memset(&p, 0, sizeof(p));
    p.mix = 1.0f;
    switch (type) {
    case CE_AUDIO_FX_DELAY:
        p.mix = 0.35f;
        p.delay_seconds = 0.35f;
        p.feedback = 0.35f;
        p.ping_pong = true;
        break;
    case CE_AUDIO_FX_CHORUS:
        p.mix = 0.5f;
        p.rate_hz = 0.6f;
        p.depth_ms = 3.0f;
        p.base_delay_ms = 12.0f;
        break;
    case CE_AUDIO_FX_DISTORTION:
        p.mix = 1.0f;
        p.drive = 4.0f;
        break;
    case CE_AUDIO_FX_EQ3:
        p.mix = 1.0f;
        p.low_gain_db = 0.0f;
        p.mid_gain_db = 0.0f;
        p.high_gain_db = 0.0f;
        p.low_hz = 250.0f;
        p.high_hz = 4000.0f;
        break;
    case CE_AUDIO_FX_COMPRESSOR:
        p.mix = 1.0f;
        p.threshold_db = -12.0f;
        p.ratio = 4.0f;
        p.attack_ms = 5.0f;
        p.release_ms = 100.0f;
        p.knee_db = 6.0f;
        p.makeup_db = 0.0f;
        break;
    case CE_AUDIO_FX_LIMITER:
        p.mix = 1.0f;
        p.ceiling_db = -0.5f;
        p.release_ms = 50.0f;
        break;
    case CE_AUDIO_FX_WIDTH:
        p.mix = 1.0f;
        p.width = 1.5f;
        break;
    default:
        break;
    }
    return p;
}

const char *ce_audio_fx_type_name(ce_audio_fx_type type)
{
    switch (type) {
    case CE_AUDIO_FX_DELAY:
        return "delay";
    case CE_AUDIO_FX_CHORUS:
        return "chorus";
    case CE_AUDIO_FX_DISTORTION:
        return "distortion";
    case CE_AUDIO_FX_EQ3:
        return "eq3";
    case CE_AUDIO_FX_COMPRESSOR:
        return "compressor";
    case CE_AUDIO_FX_LIMITER:
        return "limiter";
    case CE_AUDIO_FX_WIDTH:
        return "width";
    default:
        return "unknown";
    }
}

static ce_audio_fx_params fx_sanitize(ce_audio_fx_type type,
                                      const ce_audio_fx_params *source)
{
    ce_audio_fx_params d = ce_audio_fx_params_default(type);
    if (source == NULL)
        return d;
    ce_audio_fx_params p = *source;
    p.mix = fx_field(p.mix, d.mix, 0.0f, 1.0f);
    switch (type) {
    case CE_AUDIO_FX_DELAY:
        p.delay_seconds = fx_field(p.delay_seconds, d.delay_seconds, 0.001f, 2.0f);
        p.feedback = fx_field(p.feedback, d.feedback, 0.0f, 0.95f);
        p.ping_pong = source->ping_pong;
        break;
    case CE_AUDIO_FX_CHORUS:
        p.rate_hz = fx_field(p.rate_hz, d.rate_hz, 0.05f, 10.0f);
        p.depth_ms = fx_field(p.depth_ms, d.depth_ms, 0.0f, 20.0f);
        p.base_delay_ms = fx_field(p.base_delay_ms, d.base_delay_ms, 1.0f, 40.0f);
        break;
    case CE_AUDIO_FX_DISTORTION:
        p.drive = fx_field(p.drive, d.drive, 1.0f, 100.0f);
        break;
    case CE_AUDIO_FX_EQ3: {
        p.low_gain_db = fx_field(p.low_gain_db, 0.0f, -24.0f, 24.0f);
        p.mid_gain_db = fx_field(p.mid_gain_db, 0.0f, -24.0f, 24.0f);
        p.high_gain_db = fx_field(p.high_gain_db, 0.0f, -24.0f, 24.0f);
        p.low_hz = fx_field(p.low_hz, d.low_hz, 20.0f, 10000.0f);
        p.high_hz = fx_field(p.high_hz, d.high_hz, 20.0f, 20000.0f);
        if (p.high_hz < p.low_hz * 2.0f)
            p.high_hz = p.low_hz * 2.0f;
        if (p.high_hz > 20000.0f) {
            p.high_hz = 20000.0f;
            if (p.low_hz > p.high_hz * 0.5f)
                p.low_hz = p.high_hz * 0.5f;
        }
        break;
    }
    case CE_AUDIO_FX_COMPRESSOR:
        p.threshold_db = fx_field(p.threshold_db, d.threshold_db, -60.0f, 0.0f);
        p.ratio = fx_field(p.ratio, d.ratio, 1.0f, 40.0f);
        p.attack_ms = fx_field(p.attack_ms, d.attack_ms, 0.1f, 200.0f);
        p.release_ms = fx_field(p.release_ms, d.release_ms, 1.0f, 2000.0f);
        p.knee_db = fx_field(p.knee_db, d.knee_db, 0.0f, 24.0f);
        p.makeup_db = fx_field(p.makeup_db, d.makeup_db, 0.0f, 24.0f);
        break;
    case CE_AUDIO_FX_LIMITER:
        p.ceiling_db = fx_field(p.ceiling_db, d.ceiling_db, -24.0f, 0.0f);
        p.release_ms = fx_field(p.release_ms, d.release_ms, 1.0f, 2000.0f);
        break;
    case CE_AUDIO_FX_WIDTH:
        p.width = fx_field(p.width, d.width, 0.0f, 2.0f);
        break;
    default:
        break;
    }
    return p;
}

/* --- RBJ biquads --------------------------------------------------------- */

static void biquad_clear(ce_fx_biquad *filter)
{
    filter->z1[0] = filter->z1[1] = 0.0f;
    filter->z2[0] = filter->z2[1] = 0.0f;
}

static void biquad_set(ce_fx_biquad *filter, float b0, float b1, float b2,
                       float a0, float a1, float a2)
{
    float inv = 1.0f / a0;
    filter->b0 = b0 * inv;
    filter->b1 = b1 * inv;
    filter->b2 = b2 * inv;
    filter->a1 = a1 * inv;
    filter->a2 = a2 * inv;
}

static void biquad_identity(ce_fx_biquad *filter)
{
    filter->b0 = 1.0f;
    filter->b1 = 0.0f;
    filter->b2 = 0.0f;
    filter->a1 = 0.0f;
    filter->a2 = 0.0f;
}

static void biquad_low_shelf(ce_fx_biquad *filter, float hz, float gain_db, int rate)
{
    if (fabsf(gain_db) < 1e-4f) {
        biquad_identity(filter);
        return;
    }
    float A = powf(10.0f, gain_db / 40.0f);
    float w0 = 2.0f * CE_PI * hz / (float)rate;
    float cw = cosf(w0);
    float sw = sinf(w0);
    float alpha = sw * 0.5f * 1.41421356f; /* shelf slope S = 1 */
    float beta = 2.0f * sqrtf(A) * alpha;
    float a0 = (A + 1.0f) + (A - 1.0f) * cw + beta;
    float a1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * cw);
    float a2 = (A + 1.0f) + (A - 1.0f) * cw - beta;
    float b0 = A * ((A + 1.0f) - (A - 1.0f) * cw + beta);
    float b1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * cw);
    float b2 = A * ((A + 1.0f) - (A - 1.0f) * cw - beta);
    biquad_set(filter, b0, b1, b2, a0, a1, a2);
}

static void biquad_high_shelf(ce_fx_biquad *filter, float hz, float gain_db, int rate)
{
    if (fabsf(gain_db) < 1e-4f) {
        biquad_identity(filter);
        return;
    }
    float A = powf(10.0f, gain_db / 40.0f);
    float w0 = 2.0f * CE_PI * hz / (float)rate;
    float cw = cosf(w0);
    float sw = sinf(w0);
    float alpha = sw * 0.5f * 1.41421356f;
    float beta = 2.0f * sqrtf(A) * alpha;
    float a0 = (A + 1.0f) - (A - 1.0f) * cw + beta;
    float a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cw);
    float a2 = (A + 1.0f) - (A - 1.0f) * cw - beta;
    float b0 = A * ((A + 1.0f) + (A - 1.0f) * cw + beta);
    float b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cw);
    float b2 = A * ((A + 1.0f) + (A - 1.0f) * cw - beta);
    biquad_set(filter, b0, b1, b2, a0, a1, a2);
}

static void biquad_peaking(ce_fx_biquad *filter, float hz, float gain_db, float q,
                           int rate)
{
    if (fabsf(gain_db) < 1e-4f) {
        biquad_identity(filter);
        return;
    }
    float A = powf(10.0f, gain_db / 40.0f);
    float w0 = 2.0f * CE_PI * hz / (float)rate;
    float cw = cosf(w0);
    float sw = sinf(w0);
    float alpha = sw / (2.0f * q);
    float a0 = 1.0f + alpha / A;
    float a1 = -2.0f * cw;
    float a2 = 1.0f - alpha / A;
    float b0 = 1.0f + alpha * A;
    float b1 = -2.0f * cw;
    float b2 = 1.0f - alpha * A;
    biquad_set(filter, b0, b1, b2, a0, a1, a2);
}

static float biquad_run(const ce_fx_biquad *filter, ce_fx_biquad *state, int channel,
                        float x)
{
    ce_fx_biquad *s = state;
    float y = filter->b0 * x + s->z1[channel];
    s->z1[channel] = filter->b1 * x - filter->a1 * y + s->z2[channel];
    s->z2[channel] = filter->b2 * x - filter->a2 * y;
    return y;
}

static void fx_rebuild_filters(ce_audio_fx *fx)
{
    if (fx->type != CE_AUDIO_FX_EQ3)
        return;
    const ce_audio_fx_params *p = &fx->params;
    float low = p->low_hz;
    float high = p->high_hz;
    float mid = sqrtf(low * high);
    biquad_low_shelf(&fx->eq_low, low, p->low_gain_db, fx->sample_rate);
    biquad_peaking(&fx->eq_mid, mid, p->mid_gain_db, 1.0f, fx->sample_rate);
    biquad_high_shelf(&fx->eq_high, high, p->high_gain_db, fx->sample_rate);
}

/* --- delay line ---------------------------------------------------------- */

static int fx_required_frames(const ce_audio_fx *fx)
{
    float seconds = 0.0f;
    if (fx->type == CE_AUDIO_FX_DELAY) {
        seconds = fx->params.delay_seconds;
    } else if (fx->type == CE_AUDIO_FX_CHORUS) {
        seconds = (fx->params.base_delay_ms + fx->params.depth_ms + 2.0f) * 0.001f;
    }
    if (seconds <= 0.0f)
        return 0;
    int frames = (int)ceilf(seconds * (float)fx->sample_rate);
    if (frames < 2)
        frames = 2;
    return frames + 2;
}

static bool fx_reserve_line(ce_audio_fx *fx)
{
    int needed = fx_required_frames(fx);
    if (needed <= fx->line_capacity)
        return true;
    float *grown = (float *)realloc(fx->line, (size_t)needed * 2u * sizeof(float));
    if (grown == NULL) {
        CE_ERROR("audio effect: failed to allocate a %d-frame delay line", needed);
        return false;
    }
    memset(grown + (size_t)fx->line_capacity * 2u, 0,
           (size_t)(needed - fx->line_capacity) * 2u * sizeof(float));
    fx->line = grown;
    fx->line_capacity = needed;
    if (fx->line_pos >= needed)
        fx->line_pos = 0;
    return true;
}

bool ce_audio_fx_init(ce_audio_fx *fx, ce_audio_fx_type type,
                      const ce_audio_fx_params *params, int sample_rate)
{
    if (fx == NULL)
        return false;
    memset(fx, 0, sizeof(*fx));
    if ((int)type < 0 || type >= CE_AUDIO_FX_TYPE_COUNT || sample_rate < 1000)
        return false;
    fx->type = type;
    fx->enabled = true;
    fx->sample_rate = sample_rate;
    fx->gain = 1.0f;
    fx->params = fx_sanitize(type, params);
    fx_rebuild_filters(fx);
    if (type == CE_AUDIO_FX_DELAY || type == CE_AUDIO_FX_CHORUS) {
        if (!fx_reserve_line(fx)) {
            fx->params.delay_seconds = 0.001f;
            fx->params.base_delay_ms = 1.0f;
            fx->params.depth_ms = 0.0f;
            fx->line_capacity = 0;
        }
    }
    return true;
}

void ce_audio_fx_destroy(ce_audio_fx *fx)
{
    if (fx == NULL)
        return;
    free(fx->line);
    memset(fx, 0, sizeof(*fx));
}

bool ce_audio_fx_set_params(ce_audio_fx *fx, const ce_audio_fx_params *params)
{
    if (fx == NULL || (int)fx->type < 0 || fx->type >= CE_AUDIO_FX_TYPE_COUNT)
        return false;
    ce_audio_fx_params sanitized = fx_sanitize(fx->type, params);
    fx->params = sanitized;
    if (fx->type == CE_AUDIO_FX_DELAY || fx->type == CE_AUDIO_FX_CHORUS)
        (void)fx_reserve_line(fx);
    if (fx->type == CE_AUDIO_FX_EQ3)
        fx_rebuild_filters(fx);
    return true;
}

void ce_audio_fx_reset(ce_audio_fx *fx)
{
    if (fx == NULL)
        return;
    if (fx->line != NULL && fx->line_capacity > 0)
        memset(fx->line, 0,
               (size_t)fx->line_capacity * 2u * sizeof(float));
    fx->line_pos = 0;
    fx->chorus_phase = 0.0f;
    fx->gain = 1.0f;
    biquad_clear(&fx->eq_low);
    biquad_clear(&fx->eq_mid);
    biquad_clear(&fx->eq_high);
}

/* --- processing ---------------------------------------------------------- */

static void fx_process_delay(ce_audio_fx *fx, float *stereo, int frames)
{
    if (fx->line == NULL || fx->line_capacity < 2) {
        return;
    }
    int cap = fx->line_capacity;
    int delay = (int)lroundf(fx->params.delay_seconds * (float)fx->sample_rate);
    if (delay < 1)
        delay = 1;
    if (delay > cap - 1)
        delay = cap - 1;
    float mix = fx->params.mix;
    float dry = 1.0f - mix;
    float feedback = fx->params.feedback;
    bool ping_pong = fx->params.ping_pong;
    int pos = fx->line_pos;
    for (int i = 0; i < frames; ++i) {
        int read = pos - delay;
        if (read < 0)
            read += cap;
        float in_l = stereo[i * 2];
        float in_r = stereo[i * 2 + 1];
        float read_l = fx->line[read * 2];
        float read_r = fx->line[read * 2 + 1];
        float wet_l = ping_pong ? read_r : read_l;
        float wet_r = ping_pong ? read_l : read_r;
        fx->line[pos * 2] = in_l + feedback * wet_l;
        fx->line[pos * 2 + 1] = in_r + feedback * wet_r;
        stereo[i * 2] = dry * in_l + mix * wet_l;
        stereo[i * 2 + 1] = dry * in_r + mix * wet_r;
        ++pos;
        if (pos >= cap)
            pos = 0;
    }
    fx->line_pos = pos;
}

static void fx_process_chorus(ce_audio_fx *fx, float *stereo, int frames)
{
    if (fx->line == NULL || fx->line_capacity < 4)
        return;
    int cap = fx->line_capacity;
    float mix = fx->params.mix;
    float dry = 1.0f - mix;
    float ms_to_frames = 0.001f * (float)fx->sample_rate;
    float base = fx->params.base_delay_ms * ms_to_frames;
    float depth = fx->params.depth_ms * ms_to_frames;
    float max_delay = base + depth;
    if (max_delay > (float)(cap - 2)) {
        max_delay = (float)(cap - 2);
        if (base + depth > max_delay)
            depth = max_delay - base > 0.0f ? max_delay - base : 0.0f;
    }
    float step = 2.0f * CE_PI * fx->params.rate_hz / (float)fx->sample_rate;
    float phase = fx->chorus_phase;
    int pos = fx->line_pos;
    for (int i = 0; i < frames; ++i) {
        float in_l = stereo[i * 2];
        float in_r = stereo[i * 2 + 1];
        fx->line[pos * 2] = in_l;
        fx->line[pos * 2 + 1] = in_r;
        float s_l = 0.5f + 0.5f * sinf(phase);
        float s_r = 0.5f + 0.5f * sinf(phase + 1.57079633f);
        float wet[2];
        for (int c = 0; c < 2; ++c) {
            float d = base + depth * (c == 0 ? s_l : s_r);
            if (d < 1.0f)
                d = 1.0f;
            if (d > (float)(cap - 2))
                d = (float)(cap - 2);
            float read = (float)pos - d;
            while (read < 0.0f)
                read += (float)cap;
            int i0 = (int)read;
            float frac = read - (float)i0;
            int i1 = i0 + 1;
            if (i0 >= cap)
                i0 -= cap;
            if (i1 >= cap)
                i1 -= cap;
            float a = fx->line[i0 * 2 + c];
            float b = fx->line[i1 * 2 + c];
            wet[c] = a + (b - a) * frac;
        }
        stereo[i * 2] = dry * in_l + mix * wet[0];
        stereo[i * 2 + 1] = dry * in_r + mix * wet[1];
        phase += step;
        if (phase > 2.0f * CE_PI)
            phase -= 2.0f * CE_PI;
        ++pos;
        if (pos >= cap)
            pos = 0;
    }
    fx->chorus_phase = phase;
    fx->line_pos = pos;
}

static void fx_process_distortion(ce_audio_fx *fx, float *stereo, int frames)
{
    float drive = fx->params.drive;
    float norm = 1.0f / tanhf(drive);
    float mix = fx->params.mix;
    float dry = 1.0f - mix;
    for (int i = 0; i < frames * 2; ++i) {
        float in = stereo[i];
        float wet = tanhf(drive * in) * norm;
        stereo[i] = dry * in + mix * wet;
    }
}

static void fx_process_eq3(ce_audio_fx *fx, float *stereo, int frames)
{
    float mix = fx->params.mix;
    float dry = 1.0f - mix;
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < 2; ++c) {
            float in = stereo[i * 2 + c];
            float y = biquad_run(&fx->eq_low, &fx->eq_low, c, in);
            y = biquad_run(&fx->eq_mid, &fx->eq_mid, c, y);
            y = biquad_run(&fx->eq_high, &fx->eq_high, c, y);
            stereo[i * 2 + c] = dry * in + mix * y;
        }
    }
}

static void fx_process_compressor(ce_audio_fx *fx, float *stereo, int frames)
{
    const ce_audio_fx_params *p = &fx->params;
    float threshold = p->threshold_db;
    float ratio = p->ratio;
    float knee = p->knee_db;
    float makeup = p->makeup_db;
    float mix = p->mix;
    float dry = 1.0f - mix;
    float attack = expf(-1.0f / (p->attack_ms * 0.001f * (float)fx->sample_rate));
    float release = expf(-1.0f / (p->release_ms * 0.001f * (float)fx->sample_rate));
    float slope = 1.0f - 1.0f / ratio;
    float makeup_gain = fx_db_to_gain(makeup);
    float gain = fx->gain;
    for (int i = 0; i < frames; ++i) {
        float in_l = stereo[i * 2];
        float in_r = stereo[i * 2 + 1];
        float peak = fabsf(in_l) > fabsf(in_r) ? fabsf(in_l) : fabsf(in_r);
        float level_db = fx_gain_to_db(peak);
        float over = level_db - threshold;
        float reduction_db = 0.0f;
        if (knee > 0.0f && over > -knee * 0.5f && over < knee * 0.5f) {
            float t = over + knee * 0.5f;
            reduction_db = -slope * (t * t) / (2.0f * knee);
        } else if (over > 0.0f) {
            reduction_db = -slope * over;
        }
        float target = fx_db_to_gain(reduction_db);
        float coeff = target < gain ? attack : release;
        gain = coeff * gain + (1.0f - coeff) * target;
        float g = gain * makeup_gain;
        if (g > 64.0f)
            g = 64.0f;
        stereo[i * 2] = dry * in_l + mix * in_l * g;
        stereo[i * 2 + 1] = dry * in_r + mix * in_r * g;
    }
    fx->gain = gain;
}

static void fx_process_limiter(ce_audio_fx *fx, float *stereo, int frames)
{
    const ce_audio_fx_params *p = &fx->params;
    float ceiling = fx_db_to_gain(p->ceiling_db);
    float mix = p->mix;
    float dry = 1.0f - mix;
    float release_exp = -1.0f / (p->release_ms * 0.001f * (float)fx->sample_rate);
    float gain = fx->gain;
    for (int i = 0; i < frames; ++i) {
        float in_l = stereo[i * 2];
        float in_r = stereo[i * 2 + 1];
        float peak = fabsf(in_l) > fabsf(in_r) ? fabsf(in_l) : fabsf(in_r);
        float target = peak > ceiling ? ceiling / peak : 1.0f;
        if (target < gain) {
            gain = target; /* instant attack */
        } else {
            /* Release toward 1 (or the new target, which is 1) smoothly. */
            float released = 1.0f + (gain - 1.0f) * expf(release_exp);
            gain = released < target ? released : target;
        }
        stereo[i * 2] = dry * in_l + mix * in_l * gain;
        stereo[i * 2 + 1] = dry * in_r + mix * in_r * gain;
    }
    fx->gain = gain;
}

static void fx_process_width(ce_audio_fx *fx, float *stereo, int frames)
{
    float width = fx->params.width;
    float mix = fx->params.mix;
    float dry = 1.0f - mix;
    for (int i = 0; i < frames; ++i) {
        float in_l = stereo[i * 2];
        float in_r = stereo[i * 2 + 1];
        float mid = (in_l + in_r) * 0.5f;
        float side = (in_l - in_r) * 0.5f * width;
        stereo[i * 2] = dry * in_l + mix * (mid + side);
        stereo[i * 2 + 1] = dry * in_r + mix * (mid - side);
    }
}

void ce_audio_fx_process(ce_audio_fx *fx, float *stereo, int frames)
{
    if (fx == NULL || stereo == NULL || frames <= 0 || !fx->enabled)
        return;
    if (fx->params.mix <= 0.0f && fx->type != CE_AUDIO_FX_LIMITER)
        return;
    switch (fx->type) {
    case CE_AUDIO_FX_DELAY:
        fx_process_delay(fx, stereo, frames);
        break;
    case CE_AUDIO_FX_CHORUS:
        fx_process_chorus(fx, stereo, frames);
        break;
    case CE_AUDIO_FX_DISTORTION:
        fx_process_distortion(fx, stereo, frames);
        break;
    case CE_AUDIO_FX_EQ3:
        fx_process_eq3(fx, stereo, frames);
        break;
    case CE_AUDIO_FX_COMPRESSOR:
        fx_process_compressor(fx, stereo, frames);
        break;
    case CE_AUDIO_FX_LIMITER:
        fx_process_limiter(fx, stereo, frames);
        break;
    case CE_AUDIO_FX_WIDTH:
        fx_process_width(fx, stereo, frames);
        break;
    default:
        break;
    }
}
