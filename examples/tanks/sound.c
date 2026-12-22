/* Cardboard Tanks - every sound is synthesised at start-up.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "view.h"

#include <math.h>
#include <stdlib.h>

#define RATE 48000
#define STEP_TICKS 7 /* one sixteenth note, about 128 bpm */

typedef enum {
    SND_FIRE, SND_ROCKET, SND_TINK, SND_POP, SND_BOOM, SND_BIG_BOOM, SND_CRUNCH,
    SND_CLICK, SND_KICK, SND_SNARE, SND_TUBA, SND_BELL, SND_COUNT
} sound_id;

struct sound {
    ce_audio_mixer *mixer;
    ce_audio_sound *bank[SND_COUNT];
    int music_tick;
    int fanfare_tick; /* counts up while a jingle plays, -1 when idle */
    const signed char *fanfare;
};

/* t = seconds, n = white noise in -1..1, low = the same noise low-passed. */
static float synth(sound_id id, float t, float n, float low)
{
    const float tau = 2.0f * CE_PI;
    switch (id) {
    case SND_FIRE:     return (low * 2.2f * expf(-t * 22) + sinf(tau * (150 * t - 210 * t * t)) * expf(-t * 16)) * 0.8f;
    case SND_ROCKET:   return (n * 0.35f + low) * expf(-t * 5) * ce_minf(t * 60, 1) * 0.7f;
    case SND_TINK:     return (sinf(tau * 1900 * t) + 0.6f * sinf(tau * 3170 * t)) * expf(-t * 38) * 0.35f;
    case SND_POP:      return (n * 0.5f + sinf(tau * 420 * t)) * expf(-t * 45) * 0.45f;
    case SND_BOOM:     return tanhf((low * 4.0f * expf(-t * 5.5f) + sinf(tau * (75 * t - 32 * t * t)) * expf(-t * 6)) * 1.3f) * 0.85f;
    case SND_BIG_BOOM: return tanhf((low * 5.0f * expf(-t * 3.6f) + sinf(tau * (58 * t - 18 * t * t)) * expf(-t * 4)) * 1.6f) * 0.95f;
    case SND_CRUNCH:   return n * expf(-t * 13) * (0.5f + 0.5f * sinf(tau * 38 * t)) * 0.5f;
    case SND_CLICK:    return sinf(tau * 880 * t) * expf(-t * 40) * 0.4f;
    case SND_KICK:     return sinf(tau * (95 * t - 130 * t * t)) * expf(-t * 17) * 0.9f;
    case SND_SNARE:    return (n * 0.55f * expf(-t * 24) + sinf(tau * 190 * t) * 0.35f * expf(-t * 30));
    case SND_TUBA:     return tanhf(1.6f * (sinf(tau * 110 * t) + 0.45f * sinf(tau * 220 * t) + 0.2f * sinf(tau * 330 * t))) * ce_minf(t * 70, 1) * expf(-t * 7) * 0.6f;
    case SND_BELL:     return (sinf(tau * 440 * t) + 0.35f * sinf(tau * 1760 * t) * expf(-t * 20)) * expf(-t * 8) * ce_minf(t * 300, 1) * 0.5f;
    default:           return 0;
    }
}

sound *sound_create(void)
{
    static const float SECONDS[SND_COUNT] = {0.35f, 0.7f, 0.15f, 0.15f, 1.0f, 1.5f, 0.4f, 0.15f, 0.3f, 0.25f, 0.6f, 0.6f};
    sound *s = calloc(1, sizeof(*s));
    s->mixer = ce_audio_mixer_create_ex(RATE, 64);
    s->fanfare_tick = -1;
    ce_audio_mixer_set_master_volume(s->mixer, 0.72f); /* headroom for explosions */
    ce_audio_reverb_settings room = ce_audio_reverb_settings_default();
    room.enabled = true;
    room.room_size = 0.5f;
    ce_audio_mixer_set_reverb(s->mixer, &room);
    ce_rng rng = ce_rng_create(9);
    for (int id = 0; id < SND_COUNT; ++id) {
        int frames = (int)(SECONDS[id] * RATE);
        float *pcm = malloc((size_t)frames * sizeof(float));
        float low = 0.0f;
        for (int i = 0; i < frames; ++i) {
            float n = ce_rng_range(&rng, -1, 1);
            low += (n - low) * 0.09f;
            float tail = ce_minf(1.0f, (float)(frames - i) / 400.0f);
            pcm[i] = ce_clampf(synth((sound_id)id, (float)i / RATE, n, low), -1, 1) * tail;
        }
        s->bank[id] = ce_audio_sound_create_pcm(RATE, 1, pcm, frames);
        free(pcm);
    }
    return s;
}

void sound_destroy(sound *s)
{
    ce_audio_mixer_destroy(s->mixer);
    for (int i = 0; i < SND_COUNT; ++i)
        ce_audio_sound_destroy(s->bank[i]);
    free(s);
}

ce_audio_mixer *sound_mixer(sound *s) { return s->mixer; }

static void play(sound *s, sound_id id, float volume, float pitch, float pan)
{
    ce_audio_voice_desc d = ce_audio_voice_desc_default();
    d.volume = volume;
    d.pitch = pitch;
    d.pan = ce_clampf(pan, -1, 1) * 0.6f;
    d.reverb_send = id >= SND_KICK ? 0.12f : 0.3f;
    ce_audio_mixer_play(s->mixer, s->bank[id], &d);
}

static float semitones(int n) { return powf(2.0f, (float)n / 12.0f); }

/* A toy marching band in A minor. More instruments join on later missions. */
static void music(sound *s, const world *w)
{
    static const char SNARE[] = "x..xx.x.x..xx.xxx..xx.x.xxx.xxxx";
    static const signed char BASS[] = {0, 7, 0, 7, 5, 0, 7, 7, 0, 7, 3, 7, 5, 7, 0, -5};
    static const signed char TUNE[64] = { /* semitones above A, -1 = rest */
        12, -1, -1, 12, 15, -1, 12, -1, 10, -1, 7, -1, -1, -1, 7, 10,
        12, -1, -1, 12, 17, -1, 15, -1, 14, -1, -1, -1, 10, -1, 7, -1,
        12, -1, -1, 12, 15, -1, 19, -1, 17, -1, 15, -1, 12, -1, 10, -1,
        8, -1, 10, -1, 12, -1, 7, -1, 12, -1, -1, -1, -1, -1, -1, -1,
    };
    if (s->music_tick++ % STEP_TICKS != 0)
        return;
    int step = (s->music_tick / STEP_TICKS) % 64;
    if (step % 8 == 0)
        play(s, SND_KICK, 0.42f, 1, 0);
    if (SNARE[step % 32] == 'x')
        play(s, SND_SNARE, step % 4 == 0 ? 0.20f : 0.11f, 1.1f, 0.2f);
    if (step % 4 == 0)
        play(s, SND_TUBA, 0.36f, semitones(BASS[step / 4]), -0.2f);
    if (w->mission > 0 && TUNE[step] >= 0)
        play(s, SND_BELL, 0.20f, semitones(TUNE[step]), 0.3f);
    if (w->mission > 2 && TUNE[step] >= 0)
        play(s, SND_TUBA, 0.15f, semitones(TUNE[step]), -0.4f);
}

static void fanfare(sound *s, const signed char *notes)
{
    s->fanfare = notes;
    s->fanfare_tick = 0;
}

void sound_tick(sound *s, const world *w)
{
    static const signed char BRIEFING[] = {0, -1, 0, 0, 7, -1, 7, -1, 12, -2};
    static const signed char CLEARED[] = {0, 0, 0, 4, -1, 7, -1, 4, 7, 12, -1, 16, -2};
    static const signed char LOST[] = {7, -1, 6, -1, 5, -1, 4, -1, 3, -2};
    for (int i = 0; i < w->event_count; ++i) {
        const event *e = &w->events[i];
        float pan = e->pos.x / (GRID_W * 0.5f), wobble = 0.94f + 0.12f * fabsf(sinf(e->pos.x * 7 + e->pos.y * 3));
        switch (e->kind) {
        case EV_MISSION:    fanfare(s, BRIEFING); break;
        case EV_START:      s->music_tick = 0; break;
        case EV_FIRE:       play(s, SND_FIRE, 0.55f, wobble, pan); break;
        case EV_ROCKET:     play(s, SND_FIRE, 0.4f, 1.3f, pan); play(s, SND_ROCKET, 0.55f, wobble, pan); break;
        case EV_BOUNCE:     play(s, SND_TINK, 0.40f, wobble, pan); break;
        case EV_SHELL_POP:  play(s, SND_POP, 0.45f, wobble, pan); break;
        case EV_TANK_BOOM:  play(s, SND_BOOM, 0.85f, wobble, pan); play(s, SND_CRUNCH, 0.5f, 1, pan); break;
        case EV_MINE_LAID:  play(s, SND_CLICK, 0.4f, 0.6f, pan); break;
        case EV_MINE_BOOM:  play(s, SND_BIG_BOOM, 0.9f, 1, pan); break;
        case EV_CORK_BREAK: play(s, SND_CRUNCH, 0.5f, wobble, pan); break;
        case EV_CLEARED:    fanfare(s, CLEARED); break;
        case EV_LOST:       fanfare(s, LOST); break;
        }
    }
    for (int i = 0; i < MAX_MINES; ++i) {
        const mine *m = &w->mines[i];
        if (m->alive && m->fuse < 1.6f && fmodf(m->fuse, 0.2f) < TICK)
            play(s, SND_CLICK, 0.22f, 1.2f, m->pos.x / (GRID_W * 0.5f));
    }
    if (w->stage == STAGE_PLAY)
        music(s, w);
    if (s->fanfare_tick >= 0 && s->fanfare_tick++ % 8 == 0) {
        int note = s->fanfare[s->fanfare_tick / 8];
        if (note == -2) {
            s->fanfare_tick = -1;
        } else if (note >= 0) {
            play(s, SND_BELL, 0.45f, semitones(note + 3), 0);
            play(s, SND_TUBA, 0.32f, semitones(note + 3), 0);
        }
    }
}
