/*
 * Cardboard Engine - audio bus effect state shared by the mixer and the
 * effect processor.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef CE_AUDIOFX_H
#define CE_AUDIOFX_H

#include "cardboard.h"

typedef struct ce_fx_biquad {
    float b0, b1, b2, a1, a2;
    float z1[2];
    float z2[2];
} ce_fx_biquad;

typedef struct ce_audio_fx {
    ce_audio_fx_type type;
    bool enabled;
    ce_audio_fx_params params;
    int sample_rate;
    float *line;      /* stereo delay/chorus line */
    int line_capacity; /* frames */
    int line_pos;
    float chorus_phase;
    ce_fx_biquad eq_low;
    ce_fx_biquad eq_mid;
    ce_fx_biquad eq_high;
    float gain;       /* current linear gain for dynamics */
} ce_audio_fx;

/* Initializes an effect (the line buffer is allocated lazily on first use).
 * Returns false for an unknown type or invalid sample rate. */
bool ce_audio_fx_init(ce_audio_fx *fx, ce_audio_fx_type type,
                      const ce_audio_fx_params *params, int sample_rate);
void ce_audio_fx_destroy(ce_audio_fx *fx);
/* Sanitizes and stores new parameters; keeps existing delay/filter state. */
bool ce_audio_fx_set_params(ce_audio_fx *fx, const ce_audio_fx_params *params);
/* Clears delay lines, filter states and envelope gain. */
void ce_audio_fx_reset(ce_audio_fx *fx);
/* Processes frames interleaved stereo frames in place. */
void ce_audio_fx_process(ce_audio_fx *fx, float *stereo, int frames);

#endif
