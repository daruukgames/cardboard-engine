/*
 * Cardboard Engine - software audio mixer, WAV loader and desktop output.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"
#include "audiofx.h"

#include <math.h>

#ifdef CE_AUDIO_BACKEND_OPENAL
#include <AL/al.h>
#include <AL/alc.h>
#include <pthread.h>
#include <time.h>
#define CE_AUDIO_STREAM_BUFFERS 4
#define CE_AUDIO_STREAM_FRAMES 1024
#endif

#define CE_AUDIO_DEFAULT_SAMPLE_RATE 48000
#define CE_AUDIO_DEFAULT_VOICES 32
#define CE_AUDIO_MAX_VOICES 1024
#define CE_AUDIO_HANDLE_SLOT_BITS 11
#define CE_AUDIO_HANDLE_SLOT_MASK ((1u << CE_AUDIO_HANDLE_SLOT_BITS) - 1u)
#define CE_AUDIO_HANDLE_GEN_MASK 0x1fffffu

struct ce_audio_sound {
    float *samples;
    int sample_rate;
    int channels;
    int frame_count;
};

struct ce_audio_stream {
    FILE *file;
    uint16_t format;
    int channels;
    int output_channels;
    int sample_rate;
    int bits;
    int bytes_per_sample;
    int block_align;
    int frame_count;
    int chunk_frames;
    int position;
    int64_t data_offset;
    uint8_t *scratch;
    size_t scratch_capacity;
};

typedef struct ce_audio_biquad {
    bool active;
    float cutoff;
    float resonance;
    float b0, b1, b2, a1, a2;
} ce_audio_biquad;

typedef struct ce_audio_biquad_state {
    float z1, z2;
} ce_audio_biquad_state;

typedef struct ce_audio_voice_slot {
    bool active;
    bool paused;
    bool loop;
    bool spatial;
    uint32_t generation;
    const ce_audio_sound *sound;
    ce_audio_bus bus;
    float volume;
    float pan;
    float pitch;
    float fade_in;
    float fade_out;
    float time;        /* seconds of output timeline while playing */
    float source_pos;  /* fractional source frame */
    ce_v3 position;
    float min_distance;
    float max_distance;
    float rolloff;
    ce_audio_biquad lowpass;
    ce_audio_biquad highpass;
    ce_audio_biquad_state lowpass_state[2];
    ce_audio_biquad_state highpass_state[2];
    float reverb_send;
    ce_audio_stream *stream;      /* non-NULL for streaming voices */
    ce_audio_sound *stream_chunk; /* owned stereo chunk backing sound */
} ce_audio_voice_slot;

#define CE_REVERB_COMBS 8
#define CE_REVERB_ALLPASSES 4
#define CE_REVERB_INPUT_GAIN 0.015f

typedef struct ce_reverb_comb {
    float *buffer;
    int length;
    int index;
    float store;
} ce_reverb_comb;

typedef struct ce_reverb_allpass {
    float *buffer;
    int length;
    int index;
} ce_reverb_allpass;

typedef struct ce_reverb_channel {
    ce_reverb_comb comb[CE_REVERB_COMBS];
    ce_reverb_allpass allpass[CE_REVERB_ALLPASSES];
} ce_reverb_channel;

struct ce_audio_mixer {
    int sample_rate;
    int max_voices;
    ce_audio_voice_slot *voices;
    int live_voices;

    float master_volume;
    float bus_volume[CE_AUDIO_MAX_BUSES];
    bool bus_used[CE_AUDIO_MAX_BUSES];
    char bus_name[CE_AUDIO_MAX_BUSES][32];
    int bus_parent[CE_AUDIO_MAX_BUSES];
    bool bus_mute[CE_AUDIO_MAX_BUSES];
    bool bus_solo[CE_AUDIO_MAX_BUSES];
    bool master_muted;
    ce_audio_fx bus_fx[CE_AUDIO_MAX_BUSES][CE_AUDIO_MAX_EFFECTS_PER_BUS];
    int bus_fx_count[CE_AUDIO_MAX_BUSES];
    ce_audio_fx master_fx[CE_AUDIO_MAX_EFFECTS_PER_BUS];
    int master_fx_count;
    float *mix_scratch; /* CE_AUDIO_MAX_BUSES stereo bus accumulators */
    int mix_scratch_frames;
    ce_audio_reverb_settings reverb;
    bool reverb_ready;
    ce_reverb_channel reverb_channel[2];
    float *reverb_scratch; /* stereo send bus, grown on demand under the lock */
    int reverb_scratch_frames;

    ce_v3 listener_position;
    ce_v3 listener_forward;
    ce_v3 listener_up;
    ce_v3 listener_right;

    ce_audio_reverb_zone reverb_zones[CE_AUDIO_MAX_REVERB_ZONES];
    int reverb_zone_count;

#ifdef CE_AUDIO_BACKEND_OPENAL
    pthread_mutex_t mutex;
    pthread_t thread;
    bool thread_started;
    bool thread_stop;
    bool device_running;
    ALCdevice *al_device;
    ALCcontext *al_context;
    ALuint al_source;
    ALuint al_buffers[CE_AUDIO_STREAM_BUFFERS];
#endif
};

/* --- locking ------------------------------------------------------------- */

static void mixer_lock(ce_audio_mixer *mixer)
{
#ifdef CE_AUDIO_BACKEND_OPENAL
    pthread_mutex_lock(&mixer->mutex);
#else
    (void)mixer;
#endif
}

static void mixer_unlock(ce_audio_mixer *mixer)
{
#ifdef CE_AUDIO_BACKEND_OPENAL
    pthread_mutex_unlock(&mixer->mutex);
#else
    (void)mixer;
#endif
}

/* --- helpers ------------------------------------------------------------- */

static bool finite_float(float value)
{
    return isfinite(value) != 0;
}

static float clampf(float value, float low, float high)
{
    if (!finite_float(value))
        return low;
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

static ce_v3 v3_normalize_or(ce_v3 value, ce_v3 fallback)
{
    float length = sqrtf(value.x * value.x + value.y * value.y + value.z * value.z);
    if (!(length > 1e-8f) || !finite_float(length))
        return fallback;
    return ce_v3_make(value.x / length, value.y / length, value.z / length);
}

static ce_v3 v3_cross(ce_v3 a, ce_v3 b)
{
    return ce_v3_make(a.y * b.z - a.z * b.y,
                      a.z * b.x - a.x * b.z,
                      a.x * b.y - a.y * b.x);
}

static bool valid_bus(ce_audio_bus bus)
{
    return (int)bus >= 0 && (int)bus < CE_AUDIO_MAX_BUSES;
}

static bool bus_exists(const ce_audio_mixer *mixer, int bus)
{
    return mixer != NULL && bus >= 0 && bus < CE_AUDIO_MAX_BUSES &&
           mixer->bus_used[bus];
}

#define CE_AUDIO_FILTER_DEFAULT_Q 0.7071067811865476f

static float filter_cutoff(float cutoff, int sample_rate, bool *bypass)
{
    if (!finite_float(cutoff) || cutoff <= 0.0f) {
        *bypass = true;
        return 0.0f;
    }
    float high = (float)sample_rate * 0.45f;
    if (high < 20.0f)
        high = 20.0f;
    *bypass = false;
    if (cutoff < 20.0f)
        return 20.0f;
    if (cutoff > high)
        return high;
    return cutoff;
}

static float filter_resonance(float resonance)
{
    if (!finite_float(resonance) || resonance <= 0.0f)
        return CE_AUDIO_FILTER_DEFAULT_Q;
    if (resonance < 0.1f)
        return 0.1f;
    if (resonance > 10.0f)
        return 10.0f;
    return resonance;
}

static void biquad_configure(ce_audio_biquad *filter, bool highpass, float cutoff,
                             float resonance, int sample_rate)
{
    bool bypass = false;
    float clamped_cutoff = filter_cutoff(cutoff, sample_rate, &bypass);
    float q = filter_resonance(resonance);
    memset(filter, 0, sizeof(*filter));
    filter->cutoff = cutoff;
    filter->resonance = resonance;
    if (bypass) {
        filter->active = false;
        filter->b0 = 1.0f;
        return;
    }
    const float pi = 3.14159265358979323846f;
    float w0 = 2.0f * pi * clamped_cutoff / (float)sample_rate;
    float cos_w0 = cosf(w0);
    float sin_w0 = sinf(w0);
    float alpha = sin_w0 / (2.0f * q);
    float a0 = 1.0f + alpha;
    float b0, b1, b2;
    if (highpass) {
        b0 = (1.0f + cos_w0) * 0.5f;
        b1 = -(1.0f + cos_w0);
        b2 = (1.0f + cos_w0) * 0.5f;
    } else {
        b0 = (1.0f - cos_w0) * 0.5f;
        b1 = 1.0f - cos_w0;
        b2 = (1.0f - cos_w0) * 0.5f;
    }
    filter->active = true;
    filter->b0 = b0 / a0;
    filter->b1 = b1 / a0;
    filter->b2 = b2 / a0;
    filter->a1 = (-2.0f * cos_w0) / a0;
    filter->a2 = (1.0f - alpha) / a0;
}

static float biquad_process(const ce_audio_biquad *filter, ce_audio_biquad_state *state,
                            float input)
{
    if (!filter->active)
        return input;
    float output = filter->b0 * input + state->z1;
    state->z1 = filter->b1 * input - filter->a1 * output + state->z2;
    state->z2 = filter->b2 * input - filter->a2 * output;
    if (!finite_float(output) || !finite_float(state->z1) || !finite_float(state->z2)) {
        state->z1 = 0.0f;
        state->z2 = 0.0f;
        return 0.0f;
    }
    return output;
}

static void voice_reset_filter_state(ce_audio_voice_slot *slot)
{
    memset(slot->lowpass_state, 0, sizeof(slot->lowpass_state));
    memset(slot->highpass_state, 0, sizeof(slot->highpass_state));
}

static void voice_configure_filters(ce_audio_voice_slot *slot, float lowpass_cutoff,
                                    float lowpass_resonance, float highpass_cutoff,
                                    float highpass_resonance, int sample_rate)
{
    biquad_configure(&slot->lowpass, false, lowpass_cutoff, lowpass_resonance,
                     sample_rate);
    biquad_configure(&slot->highpass, true, highpass_cutoff, highpass_resonance,
                     sample_rate);
    voice_reset_filter_state(slot);
}

/* --- master reverb ------------------------------------------------------- */

static void reverb_channel_free(ce_reverb_channel *channel)
{
    for (int i = 0; i < CE_REVERB_COMBS; ++i) {
        free(channel->comb[i].buffer);
        channel->comb[i].buffer = NULL;
        channel->comb[i].length = 0;
        channel->comb[i].index = 0;
        channel->comb[i].store = 0.0f;
    }
    for (int i = 0; i < CE_REVERB_ALLPASSES; ++i) {
        free(channel->allpass[i].buffer);
        channel->allpass[i].buffer = NULL;
        channel->allpass[i].length = 0;
        channel->allpass[i].index = 0;
    }
}

static void reverb_free(ce_audio_mixer *mixer)
{
    reverb_channel_free(&mixer->reverb_channel[0]);
    reverb_channel_free(&mixer->reverb_channel[1]);
    mixer->reverb_ready = false;
}

static bool reverb_channel_init(ce_reverb_channel *channel, int sample_rate,
                                int stereo_spread)
{
    static const int comb_tuning[CE_REVERB_COMBS] = {1116, 1188, 1277, 1356,
                                                     1422, 1491, 1557, 1617};
    static const int allpass_tuning[CE_REVERB_ALLPASSES] = {556, 441, 341, 225};
    float scale = (float)sample_rate / 44100.0f;
    memset(channel, 0, sizeof(*channel));
    for (int i = 0; i < CE_REVERB_COMBS; ++i) {
        int length = (int)((float)comb_tuning[i] * scale + 0.5f) + stereo_spread;
        if (length < 1)
            length = 1;
        channel->comb[i].buffer = (float *)calloc((size_t)length, sizeof(float));
        if (channel->comb[i].buffer == NULL) {
            reverb_channel_free(channel);
            return false;
        }
        channel->comb[i].length = length;
    }
    for (int i = 0; i < CE_REVERB_ALLPASSES; ++i) {
        int length = (int)((float)allpass_tuning[i] * scale + 0.5f) + stereo_spread;
        if (length < 1)
            length = 1;
        channel->allpass[i].buffer = (float *)calloc((size_t)length, sizeof(float));
        if (channel->allpass[i].buffer == NULL) {
            reverb_channel_free(channel);
            return false;
        }
        channel->allpass[i].length = length;
    }
    return true;
}

static bool reverb_init(ce_audio_mixer *mixer)
{
    memset(mixer->reverb_channel, 0, sizeof(mixer->reverb_channel));
    if (!reverb_channel_init(&mixer->reverb_channel[0], mixer->sample_rate, 0) ||
        !reverb_channel_init(&mixer->reverb_channel[1], mixer->sample_rate, 23)) {
        reverb_free(mixer);
        return false;
    }
    mixer->reverb_ready = true;
    return true;
}

static void reverb_channel_reset(ce_reverb_channel *channel)
{
    for (int i = 0; i < CE_REVERB_COMBS; ++i) {
        if (channel->comb[i].buffer != NULL)
            memset(channel->comb[i].buffer, 0,
                   (size_t)channel->comb[i].length * sizeof(float));
        channel->comb[i].index = 0;
        channel->comb[i].store = 0.0f;
    }
    for (int i = 0; i < CE_REVERB_ALLPASSES; ++i) {
        if (channel->allpass[i].buffer != NULL)
            memset(channel->allpass[i].buffer, 0,
                   (size_t)channel->allpass[i].length * sizeof(float));
        channel->allpass[i].index = 0;
    }
}

static void reverb_reset_locked(ce_audio_mixer *mixer)
{
    reverb_channel_reset(&mixer->reverb_channel[0]);
    reverb_channel_reset(&mixer->reverb_channel[1]);
}

static float reverb_comb_process(ce_reverb_comb *comb, float input, float feedback,
                                 float damp, float damp_inverse)
{
    float output = comb->buffer[comb->index];
    comb->store = output * damp_inverse + comb->store * damp;
    if (!finite_float(comb->store))
        comb->store = 0.0f;
    comb->buffer[comb->index] = input + comb->store * feedback;
    if (!finite_float(comb->buffer[comb->index]))
        comb->buffer[comb->index] = 0.0f;
    if (++comb->index >= comb->length)
        comb->index = 0;
    return output;
}

static float reverb_allpass_process(ce_reverb_allpass *allpass, float input)
{
    float buffered = allpass->buffer[allpass->index];
    float output = buffered - input;
    allpass->buffer[allpass->index] = input + buffered * 0.5f;
    if (++allpass->index >= allpass->length)
        allpass->index = 0;
    return output;
}

/* Mixes the wet tail into stereo (dry voices) and applies the dry gain.
 * send holds the summed post-fader voice sends; it is left untouched. */
static void reverb_process_locked(ce_audio_mixer *mixer, float *stereo, float *send,
                                  int frame_count)
{
    const ce_audio_reverb_settings *s = &mixer->reverb;
    ce_reverb_channel *left_channel = &mixer->reverb_channel[0];
    ce_reverb_channel *right_channel = &mixer->reverb_channel[1];
    float feedback = s->room_size;
    float damp = s->damping;
    float damp_inverse = 1.0f - damp;
    float wet1 = s->wet * (s->width * 0.5f + 0.5f);
    float wet2 = s->wet * ((1.0f - s->width) * 0.5f);
    float dry = s->dry;

    for (int frame = 0; frame < frame_count; ++frame) {
        float input_l = send[frame * 2] * CE_REVERB_INPUT_GAIN;
        float input_r = send[frame * 2 + 1] * CE_REVERB_INPUT_GAIN;
        float wet_l = 0.0f;
        float wet_r = 0.0f;
        for (int i = 0; i < CE_REVERB_COMBS; ++i) {
            wet_l += reverb_comb_process(&left_channel->comb[i], input_l, feedback,
                                         damp, damp_inverse);
            wet_r += reverb_comb_process(&right_channel->comb[i], input_r, feedback,
                                         damp, damp_inverse);
        }
        for (int i = 0; i < CE_REVERB_ALLPASSES; ++i) {
            wet_l = reverb_allpass_process(&left_channel->allpass[i], wet_l);
            wet_r = reverb_allpass_process(&right_channel->allpass[i], wet_r);
        }
        float dry_l = stereo[frame * 2] * dry;
        float dry_r = stereo[frame * 2 + 1] * dry;
        stereo[frame * 2] = dry_l + wet_l * wet1 + wet_r * wet2;
        stereo[frame * 2 + 1] = dry_r + wet_r * wet1 + wet_l * wet2;
    }
}

static float reverb_field(float value, float fallback, float low, float high)
{
    if (!finite_float(value))
        return fallback;
    return clampf(value, low, high);
}

ce_audio_reverb_settings ce_audio_reverb_settings_default(void)
{
    ce_audio_reverb_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.enabled = false;
    settings.room_size = 0.72f;
    settings.damping = 0.35f;
    settings.wet = 0.25f;
    settings.dry = 1.0f;
    settings.width = 1.0f;
    return settings;
}

static ce_audio_reverb_settings reverb_sanitize(const ce_audio_reverb_settings *source)
{
    ce_audio_reverb_settings defaults = ce_audio_reverb_settings_default();
    ce_audio_reverb_settings result = defaults;
    result.enabled = source->enabled;
    result.room_size = reverb_field(source->room_size, defaults.room_size, 0.0f, 0.98f);
    result.damping = reverb_field(source->damping, defaults.damping, 0.0f, 1.0f);
    result.wet = reverb_field(source->wet, defaults.wet, 0.0f, 4.0f);
    result.dry = reverb_field(source->dry, defaults.dry, 0.0f, 4.0f);
    result.width = reverb_field(source->width, defaults.width, 0.0f, 1.0f);
    return result;
}

static ce_audio_reverb_settings reverb_lerp(ce_audio_reverb_settings a,
                                            ce_audio_reverb_settings b, float t)
{
    ce_audio_reverb_settings out;
    out.enabled = b.enabled || a.enabled;
    out.room_size = a.room_size + (b.room_size - a.room_size) * t;
    out.damping = a.damping + (b.damping - a.damping) * t;
    out.wet = a.wet + (b.wet - a.wet) * t;
    out.dry = a.dry + (b.dry - a.dry) * t;
    out.width = a.width + (b.width - a.width) * t;
    return out;
}

/* Resolves zone blending for the current listener position. */
static ce_audio_reverb_settings mixer_effective_reverb(const ce_audio_mixer *mixer)
{
    ce_audio_reverb_settings base = mixer->reverb;
    const ce_audio_reverb_zone *best = NULL;
    float best_weight = 0.0f;
    for (int i = 0; i < mixer->reverb_zone_count; ++i) {
        const ce_audio_reverb_zone *zone = &mixer->reverb_zones[i];
        if (!zone->reverb.enabled)
            continue;
        float dx = fabsf(mixer->listener_position.x - zone->center.x) -
                   zone->half_extents.x;
        float dy = fabsf(mixer->listener_position.y - zone->center.y) -
                   zone->half_extents.y;
        float dz = fabsf(mixer->listener_position.z - zone->center.z) -
                   zone->half_extents.z;
        if (dx < 0.0f)
            dx = 0.0f;
        if (dy < 0.0f)
            dy = 0.0f;
        if (dz < 0.0f)
            dz = 0.0f;
        float distance = sqrtf(dx * dx + dy * dy + dz * dz);
        float weight = 0.0f;
        if (distance <= 0.0f)
            weight = 1.0f;
        else if (zone->blend_distance > 0.0f && distance < zone->blend_distance)
            weight = 1.0f - distance / zone->blend_distance;
        if (weight > best_weight) {
            best_weight = weight;
            best = zone;
        }
    }
    if (best == NULL || best_weight <= 0.0f)
        return base;
    ce_audio_reverb_settings effective = reverb_lerp(base, best->reverb, best_weight);
    effective.enabled = base.enabled || best_weight > 0.0f;
    return effective;
}

bool ce_audio_mixer_add_reverb_zone(ce_audio_mixer *mixer,
                                    const ce_audio_reverb_zone *zone)
{
    if (mixer == NULL || zone == NULL)
        return false;
    if (!finite_float(zone->center.x) || !finite_float(zone->center.y) ||
        !finite_float(zone->center.z) || !finite_float(zone->half_extents.x) ||
        !finite_float(zone->half_extents.y) || !finite_float(zone->half_extents.z) ||
        !finite_float(zone->blend_distance))
        return false;
    ce_audio_reverb_settings settings = reverb_sanitize(&zone->reverb);
    ce_audio_reverb_zone sanitized = *zone;
    sanitized.half_extents.x = fabsf(zone->half_extents.x);
    sanitized.half_extents.y = fabsf(zone->half_extents.y);
    sanitized.half_extents.z = fabsf(zone->half_extents.z);
    sanitized.blend_distance = fmaxf(zone->blend_distance, 0.0f);
    sanitized.reverb = settings;
    mixer_lock(mixer);
    if (mixer->reverb_zone_count >= CE_AUDIO_MAX_REVERB_ZONES) {
        mixer_unlock(mixer);
        return false;
    }
    mixer->reverb_zones[mixer->reverb_zone_count++] = sanitized;
    mixer_unlock(mixer);
    return true;
}

void ce_audio_mixer_clear_reverb_zones(ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return;
    mixer_lock(mixer);
    mixer->reverb_zone_count = 0;
    mixer_unlock(mixer);
}

int ce_audio_mixer_reverb_zone_count(const ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return 0;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    int count = mixer->reverb_zone_count;
    mixer_unlock(mutable_mixer);
    return count;
}

bool ce_audio_mixer_reverb_at(const ce_audio_mixer *mixer, ce_v3 position,
                              ce_audio_reverb_settings *out_settings)
{
    if (out_settings == NULL)
        return false;
    if (mixer == NULL) {
        *out_settings = ce_audio_reverb_settings_default();
        return false;
    }
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    ce_v3 saved = mutable_mixer->listener_position;
    mutable_mixer->listener_position = position;
    *out_settings = mixer_effective_reverb(mutable_mixer);
    mutable_mixer->listener_position = saved;
    mixer_unlock(mutable_mixer);
    return true;
}

/* --- sounds -------------------------------------------------------------- */

static ce_audio_sound *sound_alloc(int sample_rate, int channels, int frame_count)
{
    if (sample_rate <= 0 || (channels != 1 && channels != 2) || frame_count <= 0) {
        CE_ERROR("audio: invalid sound description");
        return NULL;
    }
    ce_audio_sound *sound = (ce_audio_sound *)calloc(1, sizeof(*sound));
    if (sound == NULL)
        return NULL;
    size_t count = (size_t)frame_count * (size_t)channels;
    sound->samples = (float *)malloc(count * sizeof(float));
    if (sound->samples == NULL) {
        free(sound);
        return NULL;
    }
    sound->sample_rate = sample_rate;
    sound->channels = channels;
    sound->frame_count = frame_count;
    return sound;
}

ce_audio_sound *ce_audio_sound_create_pcm(int sample_rate, int channels,
                                          const float *interleaved, int frame_count)
{
    if (sample_rate < 8000 || sample_rate > 192000) {
        CE_ERROR("audio: sample rate %d is outside 8000..192000", sample_rate);
        return NULL;
    }
    if (interleaved == NULL || frame_count <= 0) {
        CE_ERROR("audio: PCM data is empty");
        return NULL;
    }
    ce_audio_sound *sound = sound_alloc(sample_rate, channels, frame_count);
    if (sound == NULL)
        return NULL;
    size_t count = (size_t)frame_count * (size_t)channels;
    for (size_t i = 0; i < count; ++i)
        sound->samples[i] = finite_float(interleaved[i])
                                ? clampf(interleaved[i], -1.0f, 1.0f)
                                : 0.0f;
    return sound;
}

ce_audio_sound *ce_audio_sound_create_tone(float frequency_hz,
                                           float duration_seconds, float volume,
                                           ce_audio_wave wave)
{
    if (!finite_float(duration_seconds) || duration_seconds <= 0.0f) {
        CE_ERROR("audio: tone duration must be positive");
        return NULL;
    }
    if (duration_seconds > 120.0f)
        duration_seconds = 120.0f;
    if (!finite_float(frequency_hz))
        frequency_hz = 0.0f;
    frequency_hz = clampf(frequency_hz, 0.0f, 20000.0f);
    volume = clampf(volume, 0.0f, 1.0f);

    const int rate = 44100;
    int frames = (int)(duration_seconds * (float)rate + 0.5f);
    if (frames < 1)
        frames = 1;
    ce_audio_sound *sound = sound_alloc(rate, 1, frames);
    if (sound == NULL)
        return NULL;

    ce_rng rng = ce_rng_create((uint64_t)(fabsf(frequency_hz) * 1000.0f) + 0x9e3779b9u);
    const float two_pi = 6.28318530717958647692f;
    for (int i = 0; i < frames; ++i) {
        float phase = (float)i * frequency_hz / (float)rate;
        float t = phase - floorf(phase); /* 0..1 */
        float value = 0.0f;
        switch (wave) {
        case CE_AUDIO_WAVE_SQUARE:
            value = t < 0.5f ? 1.0f : -1.0f;
            break;
        case CE_AUDIO_WAVE_TRIANGLE:
            value = 1.0f - 4.0f * fabsf(t - 0.5f);
            break;
        case CE_AUDIO_WAVE_SAWTOOTH:
            value = 2.0f * t - 1.0f;
            break;
        case CE_AUDIO_WAVE_NOISE:
            value = ce_rng_float(&rng) * 2.0f - 1.0f;
            break;
        case CE_AUDIO_WAVE_SINE:
        default:
            value = sinf(two_pi * phase);
            break;
        }
        /* Short 4 ms edges on periodic waves avoid start/end clicks. */
        int edge = rate / 250;
        if (edge > 0 && wave != CE_AUDIO_WAVE_NOISE) {
            float edge_gain = 1.0f;
            if (i < edge)
                edge_gain = (float)i / (float)edge;
            if (frames - 1 - i < edge) {
                float tail = (float)(frames - 1 - i) / (float)edge;
                if (tail < edge_gain)
                    edge_gain = tail;
            }
            value *= edge_gain;
        }
        sound->samples[i] = value * volume;
    }
    return sound;
}

void ce_audio_sound_destroy(ce_audio_sound *sound)
{
    if (sound == NULL)
        return;
    free(sound->samples);
    free(sound);
}

float ce_audio_sound_duration(const ce_audio_sound *sound)
{
    if (sound == NULL || sound->sample_rate <= 0)
        return 0.0f;
    return (float)sound->frame_count / (float)sound->sample_rate;
}

int ce_audio_sound_sample_rate(const ce_audio_sound *sound)
{
    return sound != NULL ? sound->sample_rate : 0;
}

int ce_audio_sound_channels(const ce_audio_sound *sound)
{
    return sound != NULL ? sound->channels : 0;
}

int ce_audio_sound_frame_count(const ce_audio_sound *sound)
{
    return sound != NULL ? sound->frame_count : 0;
}

const float *ce_audio_sound_samples(const ce_audio_sound *sound)
{
    return sound != NULL ? sound->samples : NULL;
}

/* --- WAV loading --------------------------------------------------------- */

static uint16_t wav_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t wav_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static float wav_sample(const uint8_t *p, int bits, uint16_t format)
{
    if (format == 3) {
        uint32_t bits32 = wav_u32(p);
        float value;
        memcpy(&value, &bits32, sizeof(value));
        return finite_float(value) ? value : 0.0f;
    }
    switch (bits) {
    case 8:
        return ((float)p[0] - 128.0f) / 128.0f;
    case 16: {
        int16_t value = (int16_t)wav_u16(p);
        return (float)value / 32768.0f;
    }
    case 24: {
        int32_t value = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 |
                                  (uint32_t)p[2] << 24);
        return (float)(value >> 8) / 8388608.0f;
    }
    case 32: {
        int32_t value = (int32_t)wav_u32(p);
        return (float)((double)value / 2147483648.0);
    }
    default:
        return 0.0f;
    }
}

ce_audio_sound *ce_audio_sound_load_wav_memory(const void *data, size_t size,
                                               const char *debug_name)
{
    const char *name = debug_name != NULL ? debug_name : "<memory>";
    const uint8_t *bytes = (const uint8_t *)data;
    if (bytes == NULL || size < 12u) {
        CE_ERROR("audio: '%s' is not a WAV file", name);
        return NULL;
    }
    bool riff = memcmp(bytes, "RIFF", 4) == 0 && memcmp(bytes + 8, "WAVE", 4) == 0;
    bool rf64 = memcmp(bytes, "RF64", 4) == 0 && memcmp(bytes + 8, "WAVE", 4) == 0;
    if (!riff && !rf64) {
        CE_ERROR("audio: '%s' is not a RIFF/WAVE file", name);
        return NULL;
    }

    const uint8_t *fmt = NULL;
    size_t fmt_size = 0;
    const uint8_t *payload = NULL;
    size_t payload_size = 0;
    size_t pos = 12;
    while (pos + 8u <= size) {
        const uint8_t *chunk = bytes + pos;
        uint32_t chunk_size = wav_u32(chunk + 4);
        size_t body = pos + 8u;
        if ((size_t)chunk_size > size - body) {
            CE_ERROR("audio: '%s' has a truncated chunk", name);
            return NULL;
        }
        if (memcmp(chunk, "fmt ", 4) == 0 && fmt == NULL) {
            fmt = bytes + body;
            fmt_size = chunk_size;
        } else if (memcmp(chunk, "data", 4) == 0 && payload == NULL) {
            payload = bytes + body;
            payload_size = chunk_size;
        }
        size_t advance = body + (size_t)chunk_size + ((size_t)chunk_size & 1u);
        if (advance <= pos)
            break;
        pos = advance;
    }
    if (fmt == NULL || fmt_size < 16u || payload == NULL) {
        CE_ERROR("audio: '%s' is missing fmt or data", name);
        return NULL;
    }

    uint16_t format = wav_u16(fmt);
    uint16_t channels = wav_u16(fmt + 2);
    uint32_t sample_rate = wav_u32(fmt + 4);
    uint16_t block_align = wav_u16(fmt + 12);
    uint16_t bits = wav_u16(fmt + 14);
    if (format == 0xfffe) {
        /* WAVE_FORMAT_EXTENSIBLE: the subformat GUID's first two bytes hold
         * the classic format tag. */
        if (fmt_size < 40u) {
            CE_ERROR("audio: '%s' has a short extensible fmt chunk", name);
            return NULL;
        }
        format = wav_u16(fmt + 24);
    }
    if (format != 1 && format != 3) {
        CE_ERROR("audio: '%s' uses unsupported WAV format %u", name, (unsigned)format);
        return NULL;
    }
    if (format == 3 && bits != 32) {
        CE_ERROR("audio: '%s' uses unsupported float width %u", name, (unsigned)bits);
        return NULL;
    }
    if (format == 1 && bits != 8 && bits != 16 && bits != 24 && bits != 32) {
        CE_ERROR("audio: '%s' uses unsupported PCM width %u", name, (unsigned)bits);
        return NULL;
    }
    if (channels == 0 || sample_rate < 8000 || sample_rate > 192000) {
        CE_ERROR("audio: '%s' has an invalid channel count or rate", name);
        return NULL;
    }
    size_t bytes_per_sample = bits / 8u;
    size_t expected_align = bytes_per_sample * (size_t)channels;
    if (block_align != expected_align || payload_size < block_align) {
        CE_ERROR("audio: '%s' has an invalid block alignment", name);
        return NULL;
    }
    size_t frame_count = payload_size / block_align;
    if (frame_count == 0 || frame_count > (size_t)INT32_MAX) {
        CE_ERROR("audio: '%s' contains no usable frames", name);
        return NULL;
    }

    int out_channels = channels == 1 ? 1 : 2;
    ce_audio_sound *sound = sound_alloc((int)sample_rate, out_channels, (int)frame_count);
    if (sound == NULL)
        return NULL;
    for (size_t frame = 0; frame < frame_count; ++frame) {
        const uint8_t *src = payload + frame * block_align;
        if (channels == 1) {
            sound->samples[frame] = wav_sample(src, bits, format);
        } else if (channels == 2) {
            sound->samples[frame * 2u] = wav_sample(src, bits, format);
            sound->samples[frame * 2u + 1u] = wav_sample(src + bytes_per_sample, bits, format);
        } else {
            /* Fold every source channel into L/R by alternating channels; a
             * centre channel or odd tail is added to both sides. */
            float left = 0.0f;
            float right = 0.0f;
            for (uint16_t c = 0; c < channels; ++c) {
                float value = wav_sample(src + (size_t)c * bytes_per_sample, bits, format);
                if (c == 0 || c == 2 || (c >= 4 && (c & 1u) == 0))
                    left += value;
                if (c == 1 || c == 2 || (c >= 4 && (c & 1u) == 1))
                    right += value;
            }
            float norm = 1.0f / (float)((channels + 1u) / 2u);
            sound->samples[frame * 2u] = clampf(left * norm, -1.0f, 1.0f);
            sound->samples[frame * 2u + 1u] = clampf(right * norm, -1.0f, 1.0f);
        }
    }
    return sound;
}

ce_audio_sound *ce_audio_sound_load_wav(const char *path)
{
    if (path == NULL) {
        CE_ERROR("audio: no WAV path given");
        return NULL;
    }
    size_t size = 0;
    char *data = ce__asset_read_file(path, &size);
    if (data == NULL) {
        CE_ERROR("audio: could not read '%s'", path);
        return NULL;
    }
    ce_audio_sound *sound = ce_audio_sound_load_wav_memory(data, size, path);
    free(data);
    return sound;
}

static void voice_release_chunk(ce_audio_voice_slot *slot);

/* --- streamed WAV -------------------------------------------------------- */

static void stream_close_file(ce_audio_stream *stream)
{
    if (stream != NULL && stream->file != NULL) {
        fclose(stream->file);
        stream->file = NULL;
    }
}

ce_audio_stream *ce_audio_stream_open(const char *path, int chunk_frames)
{
    if (path == NULL) {
        CE_ERROR("audio stream: no WAV path given");
        return NULL;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        CE_ERROR("audio stream: could not open '%s'", path);
        return NULL;
    }
    uint8_t header[12];
    if (fread(header, 1, sizeof(header), file) != sizeof(header) ||
        (memcmp(header, "RIFF", 4) != 0 && memcmp(header, "RF64", 4) != 0) ||
        memcmp(header + 8, "WAVE", 4) != 0) {
        CE_ERROR("audio stream: '%s' is not a RIFF/WAVE file", path);
        fclose(file);
        return NULL;
    }
    bool have_fmt = false;
    uint16_t format = 0, channels = 0, block_align = 0, bits = 0;
    uint32_t sample_rate = 0;
    uint32_t data_size = 0;
    int64_t data_offset = 0;
    for (;;) {
        uint8_t chunk[8];
        if (fread(chunk, 1, sizeof(chunk), file) != sizeof(chunk))
            break;
        uint32_t chunk_size = wav_u32(chunk + 4);
        long body = ftell(file);
        if (body < 0)
            break;
        if (memcmp(chunk, "fmt ", 4) == 0 && !have_fmt) {
            uint8_t fmt[64];
            size_t want = chunk_size < sizeof(fmt) ? (size_t)chunk_size : sizeof(fmt);
            if (chunk_size < 16u || want < 16u || fread(fmt, 1, want, file) != want) {
                CE_ERROR("audio stream: '%s' has a malformed fmt chunk", path);
                fclose(file);
                return NULL;
            }
            format = wav_u16(fmt);
            channels = wav_u16(fmt + 2);
            sample_rate = wav_u32(fmt + 4);
            block_align = wav_u16(fmt + 12);
            bits = wav_u16(fmt + 14);
            if (format == 0xfffe) {
                if (want < 40u) {
                    CE_ERROR("audio stream: '%s' has a short extensible fmt chunk", path);
                    fclose(file);
                    return NULL;
                }
                format = wav_u16(fmt + 24);
            }
            have_fmt = true;
        } else if (memcmp(chunk, "data", 4) == 0) {
            data_offset = body;
            data_size = chunk_size;
            break;
        }
        long next = body + (long)chunk_size + (long)(chunk_size & 1u);
        if (fseek(file, next, SEEK_SET) != 0)
            break;
    }
    if (!have_fmt || data_offset == 0) {
        CE_ERROR("audio stream: '%s' is missing fmt or data", path);
        fclose(file);
        return NULL;
    }
    if ((format != 1 && format != 3) || (format == 3 && bits != 32) ||
        (format == 1 && bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
        CE_ERROR("audio stream: '%s' uses an unsupported WAV format", path);
        fclose(file);
        return NULL;
    }
    if (channels == 0 || channels > 64 || sample_rate < 8000 || sample_rate > 192000 ||
        block_align != (uint16_t)((bits / 8) * channels)) {
        CE_ERROR("audio stream: '%s' has invalid channel/rate/alignment", path);
        fclose(file);
        return NULL;
    }
    uint64_t frames = data_size / block_align;
    if (frames == 0 || frames > (uint64_t)INT32_MAX) {
        CE_ERROR("audio stream: '%s' contains no usable frames", path);
        fclose(file);
        return NULL;
    }
    if (chunk_frames <= 0)
        chunk_frames = 4096;
    if (chunk_frames < 64)
        chunk_frames = 64;
    if (chunk_frames > 65536)
        chunk_frames = 65536;
    ce_audio_stream *stream = (ce_audio_stream *)calloc(1, sizeof(*stream));
    if (stream == NULL) {
        fclose(file);
        return NULL;
    }
    stream->scratch_capacity = (size_t)chunk_frames * (size_t)block_align;
    stream->scratch = (uint8_t *)malloc(stream->scratch_capacity);
    if (stream->scratch == NULL) {
        free(stream);
        fclose(file);
        return NULL;
    }
    stream->file = file;
    stream->format = format;
    stream->channels = channels;
    stream->output_channels = channels == 1 ? 1 : 2;
    stream->sample_rate = (int)sample_rate;
    stream->bits = bits;
    stream->bytes_per_sample = bits / 8;
    stream->block_align = block_align;
    stream->frame_count = (int)frames;
    stream->chunk_frames = chunk_frames;
    stream->position = 0;
    stream->data_offset = data_offset;
    if (fseek(file, (long)data_offset, SEEK_SET) != 0) {
        ce_audio_stream_destroy(stream);
        return NULL;
    }
    return stream;
}

void ce_audio_stream_destroy(ce_audio_stream *stream)
{
    if (stream == NULL)
        return;
    stream_close_file(stream);
    free(stream->scratch);
    free(stream);
}

int ce_audio_stream_sample_rate(const ce_audio_stream *stream)
{
    return stream != NULL ? stream->sample_rate : 0;
}

int ce_audio_stream_channels(const ce_audio_stream *stream)
{
    return stream != NULL ? stream->channels : 0;
}

int ce_audio_stream_frame_count(const ce_audio_stream *stream)
{
    return stream != NULL ? stream->frame_count : 0;
}

float ce_audio_stream_duration(const ce_audio_stream *stream)
{
    if (stream == NULL || stream->sample_rate <= 0)
        return 0.0f;
    return (float)stream->frame_count / (float)stream->sample_rate;
}

int ce_audio_stream_read(ce_audio_stream *stream, float *stereo_out, int frame_count)
{
    if (stream == NULL || stream->file == NULL || stereo_out == NULL || frame_count <= 0)
        return 0;
    int remaining = stream->frame_count - stream->position;
    if (remaining <= 0)
        return 0;
    if (frame_count > remaining)
        frame_count = remaining;
    if (frame_count > stream->chunk_frames)
        frame_count = stream->chunk_frames;
    size_t bytes = (size_t)frame_count * (size_t)stream->block_align;
    if (bytes > stream->scratch_capacity)
        return 0;
    size_t got = fread(stream->scratch, 1, bytes, stream->file);
    int frames = (int)(got / (size_t)stream->block_align);
    if (frames <= 0)
        return 0;
    for (int frame = 0; frame < frames; ++frame) {
        const uint8_t *src = stream->scratch + (size_t)frame * (size_t)stream->block_align;
        if (stream->channels == 1) {
            float value = wav_sample(src, stream->bits, stream->format);
            stereo_out[frame * 2] = value;
            stereo_out[frame * 2 + 1] = value;
        } else if (stream->channels == 2) {
            stereo_out[frame * 2] =
                wav_sample(src, stream->bits, stream->format);
            stereo_out[frame * 2 + 1] =
                wav_sample(src + stream->bytes_per_sample, stream->bits, stream->format);
        } else {
            float left = 0.0f, right = 0.0f;
            for (uint16_t c = 0; c < stream->channels; ++c) {
                float value = wav_sample(src + (size_t)c * (size_t)stream->bytes_per_sample,
                                         stream->bits, stream->format);
                if (c == 0 || c == 2 || (c >= 4 && (c & 1u) == 0))
                    left += value;
                if (c == 1 || c == 2 || (c >= 4 && (c & 1u) == 1))
                    right += value;
            }
            float norm = 1.0f / (float)((stream->channels + 1u) / 2u);
            stereo_out[frame * 2] = clampf(left * norm, -1.0f, 1.0f);
            stereo_out[frame * 2 + 1] = clampf(right * norm, -1.0f, 1.0f);
        }
    }
    stream->position += frames;
    return frames;
}

bool ce_audio_stream_seek_frame(ce_audio_stream *stream, int frame)
{
    if (stream == NULL || stream->file == NULL)
        return false;
    if (frame < 0)
        frame = 0;
    if (frame > stream->frame_count)
        frame = stream->frame_count;
    int64_t offset = stream->data_offset +
                     (int64_t)frame * (int64_t)stream->block_align;
    if (fseek(stream->file, (long)offset, SEEK_SET) != 0)
        return false;
    stream->position = frame;
    return true;
}

bool ce_audio_stream_rewind(ce_audio_stream *stream)
{
    return ce_audio_stream_seek_frame(stream, 0);
}

/* --- mixer --------------------------------------------------------------- */

static void mixer_update_right(ce_audio_mixer *mixer)
{
    ce_v3 up = v3_normalize_or(mixer->listener_up, ce_v3_make(0.0f, 1.0f, 0.0f));
    mixer->listener_forward = v3_normalize_or(mixer->listener_forward,
                                              ce_v3_make(0.0f, 0.0f, -1.0f));
    ce_v3 right = v3_normalize_or(v3_cross(mixer->listener_forward, up),
                                  ce_v3_make(1.0f, 0.0f, 0.0f));
    mixer->listener_right = right;
    mixer->listener_up = up;
}

ce_audio_mixer *ce_audio_mixer_create(int sample_rate)
{
    return ce_audio_mixer_create_ex(sample_rate, CE_AUDIO_DEFAULT_VOICES);
}

ce_audio_mixer *ce_audio_mixer_create_ex(int sample_rate, int max_voices)
{
    if (sample_rate <= 0)
        sample_rate = CE_AUDIO_DEFAULT_SAMPLE_RATE;
    if (sample_rate < 8000 || sample_rate > 192000) {
        CE_ERROR("audio: sample rate %d is outside 8000..192000", sample_rate);
        return NULL;
    }
    if (max_voices <= 0)
        max_voices = 1;
    if (max_voices > CE_AUDIO_MAX_VOICES)
        max_voices = CE_AUDIO_MAX_VOICES;

    ce_audio_mixer *mixer = (ce_audio_mixer *)calloc(1, sizeof(*mixer));
    if (mixer == NULL)
        return NULL;
    mixer->voices = (ce_audio_voice_slot *)calloc((size_t)max_voices,
                                                   sizeof(ce_audio_voice_slot));
    if (mixer->voices == NULL) {
        free(mixer);
        return NULL;
    }
    mixer->sample_rate = sample_rate;
    mixer->max_voices = max_voices;
    mixer->master_volume = 1.0f;
    for (int i = 0; i < CE_AUDIO_MAX_BUSES; ++i) {
        mixer->bus_volume[i] = 1.0f;
        mixer->bus_parent[i] = CE_AUDIO_BUS_MASTER;
    }
    for (int i = 0; i < CE_AUDIO_BUS_COUNT; ++i) {
        mixer->bus_used[i] = true;
        snprintf(mixer->bus_name[i], sizeof(mixer->bus_name[i]), "%s",
                 i == CE_AUDIO_BUS_MUSIC ? "Music" :
                 i == CE_AUDIO_BUS_SFX ? "SFX" :
                 i == CE_AUDIO_BUS_UI ? "UI" : "Voice");
    }
    mixer->reverb = ce_audio_reverb_settings_default();
    if (!reverb_init(mixer)) {
        free(mixer->voices);
        free(mixer);
        return NULL;
    }
    mixer->listener_position = ce_v3_make(0.0f, 0.0f, 0.0f);
    mixer->listener_forward = ce_v3_make(0.0f, 0.0f, -1.0f);
    mixer->listener_up = ce_v3_make(0.0f, 1.0f, 0.0f);
    mixer_update_right(mixer);
#ifdef CE_AUDIO_BACKEND_OPENAL
    if (pthread_mutex_init(&mixer->mutex, NULL) != 0) {
        reverb_free(mixer);
        free(mixer->voices);
        free(mixer);
        return NULL;
    }
#endif
    return mixer;
}

/* Caller must hold the mixer lock (or own the mixer exclusively). */
static void mixer_release_device_fields(ce_audio_mixer *mixer)
{
#ifdef CE_AUDIO_BACKEND_OPENAL
    if (mixer->al_context != NULL)
        alcMakeContextCurrent(mixer->al_context);
    if (mixer->al_source != 0) {
        alSourceStop(mixer->al_source);
        alDeleteSources(1, &mixer->al_source);
        mixer->al_source = 0;
    }
    if (mixer->al_buffers[0] != 0) {
        alDeleteBuffers(CE_AUDIO_STREAM_BUFFERS, mixer->al_buffers);
        memset(mixer->al_buffers, 0, sizeof(mixer->al_buffers));
    }
    if (mixer->al_context != NULL) {
        alcMakeContextCurrent(NULL);
        alcDestroyContext(mixer->al_context);
        mixer->al_context = NULL;
    }
    if (mixer->al_device != NULL) {
        alcCloseDevice(mixer->al_device);
        mixer->al_device = NULL;
    }
#else
    (void)mixer;
#endif
}

void ce_audio_mixer_destroy(ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return;
    ce_audio_device_stop(mixer);
#ifdef CE_AUDIO_BACKEND_OPENAL
    pthread_mutex_destroy(&mixer->mutex);
#endif
    reverb_free(mixer);
    free(mixer->reverb_scratch);
    free(mixer->mix_scratch);
    for (int i = 0; i < CE_AUDIO_MAX_BUSES; ++i)
        for (int e = 0; e < mixer->bus_fx_count[i]; ++e)
            ce_audio_fx_destroy(&mixer->bus_fx[i][e]);
    for (int e = 0; e < mixer->master_fx_count; ++e)
        ce_audio_fx_destroy(&mixer->master_fx[e]);
    if (mixer->voices != NULL) {
        for (int i = 0; i < mixer->max_voices; ++i)
            voice_release_chunk(&mixer->voices[i]);
    }
    free(mixer->voices);
    free(mixer);
}

int ce_audio_mixer_sample_rate(const ce_audio_mixer *mixer)
{
    return mixer != NULL ? mixer->sample_rate : 0;
}

int ce_audio_mixer_max_voices(const ce_audio_mixer *mixer)
{
    return mixer != NULL ? mixer->max_voices : 0;
}

void ce_audio_mixer_set_master_volume(ce_audio_mixer *mixer, float volume)
{
    if (mixer == NULL)
        return;
    mixer_lock(mixer);
    mixer->master_volume = clampf(volume, 0.0f, 4.0f);
    mixer_unlock(mixer);
}

float ce_audio_mixer_master_volume(const ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return 0.0f;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    float value = mixer->master_volume;
    mixer_unlock(mutable_mixer);
    return value;
}

void ce_audio_mixer_set_bus_volume(ce_audio_mixer *mixer, ce_audio_bus bus,
                                   float volume)
{
    if (mixer == NULL || !valid_bus(bus))
        return;
    mixer_lock(mixer);
    if (mixer->bus_used[bus])
        mixer->bus_volume[bus] = clampf(volume, 0.0f, 4.0f);
    mixer_unlock(mixer);
}

float ce_audio_mixer_bus_volume(const ce_audio_mixer *mixer, ce_audio_bus bus)
{
    if (mixer == NULL || !valid_bus(bus))
        return 0.0f;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    float value = mixer->bus_used[bus] ? mixer->bus_volume[bus] : 0.0f;
    mixer_unlock(mutable_mixer);
    return value;
}

/* --- bus routing and effect chains --------------------------------------- */

static bool bus_name_equal(const char *a, const char *b)
{
    if (a == NULL || b == NULL)
        return false;
    while (*a != '\0' && *b != '\0') {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return false;
    }
    return *a == '\0' && *b == '\0';
}

bool ce_audio_mixer_bus_exists(const ce_audio_mixer *mixer, int bus)
{
    if (mixer == NULL)
        return false;
    if (bus == CE_AUDIO_BUS_MASTER)
        return true;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    bool exists = bus_exists(mixer, bus);
    mixer_unlock(mutable_mixer);
    return exists;
}

int ce_audio_mixer_bus_add(ce_audio_mixer *mixer, const char *name, int parent_bus)
{
    if (mixer == NULL || name == NULL || name[0] == '\0')
        return -1;
    mixer_lock(mixer);
    int slot = -1;
    for (int b = CE_AUDIO_BUS_COUNT; b < CE_AUDIO_MAX_BUSES; ++b) {
        if (!mixer->bus_used[b]) {
            slot = b;
            break;
        }
    }
    bool valid_parent = parent_bus == CE_AUDIO_BUS_MASTER ||
                        bus_exists(mixer, parent_bus);
    bool duplicate = false;
    if (slot >= 0 && valid_parent) {
        for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b) {
            if (mixer->bus_used[b] &&
                bus_name_equal(mixer->bus_name[b], name)) {
                duplicate = true;
                break;
            }
        }
    }
    if (slot < 0 || !valid_parent || duplicate) {
        mixer_unlock(mixer);
        return -1;
    }
    mixer->bus_used[slot] = true;
    mixer->bus_volume[slot] = 1.0f;
    mixer->bus_parent[slot] = parent_bus;
    mixer->bus_mute[slot] = false;
    mixer->bus_solo[slot] = false;
    mixer->bus_fx_count[slot] = 0;
    snprintf(mixer->bus_name[slot], sizeof(mixer->bus_name[slot]), "%s", name);
    mixer_unlock(mixer);
    return slot;
}

bool ce_audio_mixer_bus_remove(ce_audio_mixer *mixer, int bus)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    if (!bus_exists(mixer, bus) || bus < CE_AUDIO_BUS_COUNT) {
        mixer_unlock(mixer);
        return false;
    }
    int parent = mixer->bus_parent[bus];
    if (parent != CE_AUDIO_BUS_MASTER && !bus_exists(mixer, parent))
        parent = CE_AUDIO_BUS_MASTER;
    for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b) {
        if (mixer->bus_used[b] && mixer->bus_parent[b] == bus)
            mixer->bus_parent[b] = parent;
    }
    int voice_bus = parent != CE_AUDIO_BUS_MASTER ? parent : CE_AUDIO_BUS_SFX;
    for (int v = 0; v < mixer->max_voices; ++v) {
        ce_audio_voice_slot *slot = &mixer->voices[v];
        if (slot->active && (int)slot->bus == bus)
            slot->bus = (ce_audio_bus)voice_bus;
    }
    for (int e = 0; e < mixer->bus_fx_count[bus]; ++e)
        ce_audio_fx_destroy(&mixer->bus_fx[bus][e]);
    mixer->bus_fx_count[bus] = 0;
    mixer->bus_used[bus] = false;
    mixer->bus_volume[bus] = 1.0f;
    mixer->bus_parent[bus] = CE_AUDIO_BUS_MASTER;
    mixer->bus_mute[bus] = false;
    mixer->bus_solo[bus] = false;
    mixer->bus_name[bus][0] = '\0';
    mixer_unlock(mixer);
    return true;
}

int ce_audio_mixer_bus_count(const ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return 0;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    int count = 0;
    for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b)
        if (mixer->bus_used[b])
            ++count;
    mixer_unlock(mutable_mixer);
    return count;
}

int ce_audio_mixer_bus_find(const ce_audio_mixer *mixer, const char *name)
{
    if (mixer == NULL || name == NULL || name[0] == '\0')
        return -1;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    int found = -1;
    if (bus_name_equal("Master", name)) {
        found = CE_AUDIO_BUS_MASTER;
    } else {
        for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b) {
            if (mixer->bus_used[b] && bus_name_equal(mixer->bus_name[b], name)) {
                found = b;
                break;
            }
        }
    }
    mixer_unlock(mutable_mixer);
    return found;
}

const char *ce_audio_mixer_bus_name(const ce_audio_mixer *mixer, int bus)
{
    if (mixer == NULL)
        return NULL;
    if (bus == CE_AUDIO_BUS_MASTER)
        return "Master";
    if (bus < 0 || bus >= CE_AUDIO_MAX_BUSES || !mixer->bus_used[bus])
        return NULL;
    return mixer->bus_name[bus];
}

bool ce_audio_mixer_bus_set_parent(ce_audio_mixer *mixer, int bus, int parent_bus)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    bool ok = bus_exists(mixer, bus) &&
              (parent_bus == CE_AUDIO_BUS_MASTER ||
               bus_exists(mixer, parent_bus));
    if (ok && parent_bus != CE_AUDIO_BUS_MASTER) {
        if (parent_bus == bus) {
            ok = false;
        } else {
            int p = parent_bus;
            for (int guard = 0; p != CE_AUDIO_BUS_MASTER && guard < CE_AUDIO_MAX_BUSES;
                 ++guard) {
                if (p == bus) {
                    ok = false;
                    break;
                }
                p = mixer->bus_parent[p];
            }
        }
    }
    if (ok)
        mixer->bus_parent[bus] = parent_bus;
    mixer_unlock(mixer);
    return ok;
}

int ce_audio_mixer_bus_parent(const ce_audio_mixer *mixer, int bus)
{
    if (mixer == NULL)
        return CE_AUDIO_BUS_NONE;
    if (bus == CE_AUDIO_BUS_MASTER)
        return CE_AUDIO_BUS_MASTER;
    if (bus < 0 || bus >= CE_AUDIO_MAX_BUSES || !mixer->bus_used[bus])
        return CE_AUDIO_BUS_NONE;
    return mixer->bus_parent[bus];
}

bool ce_audio_mixer_bus_set_gain(ce_audio_mixer *mixer, int bus, float gain)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    bool ok = bus == CE_AUDIO_BUS_MASTER || bus_exists(mixer, bus);
    if (ok) {
        float value = clampf(gain, 0.0f, 4.0f);
        if (bus == CE_AUDIO_BUS_MASTER)
            mixer->master_volume = value;
        else
            mixer->bus_volume[bus] = value;
    }
    mixer_unlock(mixer);
    return ok;
}

float ce_audio_mixer_bus_gain(const ce_audio_mixer *mixer, int bus)
{
    if (mixer == NULL)
        return 0.0f;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    float value = 0.0f;
    if (bus == CE_AUDIO_BUS_MASTER)
        value = mixer->master_volume;
    else if (bus_exists(mixer, bus))
        value = mixer->bus_volume[bus];
    mixer_unlock(mutable_mixer);
    return value;
}

bool ce_audio_mixer_bus_set_mute(ce_audio_mixer *mixer, int bus, bool muted)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    bool ok = bus == CE_AUDIO_BUS_MASTER || bus_exists(mixer, bus);
    if (ok) {
        if (bus == CE_AUDIO_BUS_MASTER)
            mixer->master_muted = muted;
        else
            mixer->bus_mute[bus] = muted;
    }
    mixer_unlock(mixer);
    return ok;
}

bool ce_audio_mixer_bus_muted(const ce_audio_mixer *mixer, int bus)
{
    if (mixer == NULL)
        return false;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    bool value = false;
    if (bus == CE_AUDIO_BUS_MASTER)
        value = mixer->master_muted;
    else if (bus_exists(mixer, bus))
        value = mixer->bus_mute[bus];
    mixer_unlock(mutable_mixer);
    return value;
}

bool ce_audio_mixer_bus_set_solo(ce_audio_mixer *mixer, int bus, bool solo)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    bool ok = bus_exists(mixer, bus);
    if (ok)
        mixer->bus_solo[bus] = solo;
    mixer_unlock(mixer);
    return ok;
}

bool ce_audio_mixer_bus_soloed(const ce_audio_mixer *mixer, int bus)
{
    if (mixer == NULL)
        return false;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    bool value = bus_exists(mixer, bus) && mixer->bus_solo[bus];
    mixer_unlock(mutable_mixer);
    return value;
}

static ce_audio_fx *mixer_fx_chain(ce_audio_mixer *mixer, int bus, int *out_count)
{
    if (mixer == NULL)
        return NULL;
    if (bus == CE_AUDIO_BUS_MASTER) {
        if (out_count != NULL)
            *out_count = mixer->master_fx_count;
        return mixer->master_fx;
    }
    if (bus >= 0 && bus < CE_AUDIO_MAX_BUSES && mixer->bus_used[bus]) {
        if (out_count != NULL)
            *out_count = mixer->bus_fx_count[bus];
        return mixer->bus_fx[bus];
    }
    if (out_count != NULL)
        *out_count = 0;
    return NULL;
}

int ce_audio_mixer_effect_add(ce_audio_mixer *mixer, int bus, ce_audio_fx_type type,
                              const ce_audio_fx_params *params)
{
    if (mixer == NULL)
        return -1;
    if ((int)type < 0 || type >= CE_AUDIO_FX_TYPE_COUNT)
        return -1;
    mixer_lock(mixer);
    int count = -1;
    ce_audio_fx *chain = mixer_fx_chain(mixer, bus, &count);
    if (chain == NULL || count < 0 || count >= CE_AUDIO_MAX_EFFECTS_PER_BUS) {
        mixer_unlock(mixer);
        return -1;
    }
    if (!ce_audio_fx_init(&chain[count], type, params, mixer->sample_rate)) {
        mixer_unlock(mixer);
        return -1;
    }
    if (bus == CE_AUDIO_BUS_MASTER)
        mixer->master_fx_count = count + 1;
    else
        mixer->bus_fx_count[bus] = count + 1;
    mixer_unlock(mixer);
    return count;
}

bool ce_audio_mixer_effect_remove(ce_audio_mixer *mixer, int bus, int index)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    int count = 0;
    ce_audio_fx *chain = mixer_fx_chain(mixer, bus, &count);
    if (chain == NULL || index < 0 || index >= count) {
        mixer_unlock(mixer);
        return false;
    }
    ce_audio_fx_destroy(&chain[index]);
    for (int i = index; i + 1 < count; ++i)
        chain[i] = chain[i + 1];
    memset(&chain[count - 1], 0, sizeof(chain[count - 1]));
    if (bus == CE_AUDIO_BUS_MASTER)
        mixer->master_fx_count = count - 1;
    else
        mixer->bus_fx_count[bus] = count - 1;
    mixer_unlock(mixer);
    return true;
}

int ce_audio_mixer_effect_count(const ce_audio_mixer *mixer, int bus)
{
    if (mixer == NULL)
        return 0;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    int count = 0;
    (void)mixer_fx_chain(mutable_mixer, bus, &count);
    mixer_unlock(mutable_mixer);
    return count;
}

int ce_audio_mixer_effect_type(const ce_audio_mixer *mixer, int bus, int index)
{
    if (mixer == NULL)
        return -1;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    int count = 0;
    ce_audio_fx *chain = mixer_fx_chain(mutable_mixer, bus, &count);
    int type = (chain != NULL && index >= 0 && index < count)
                   ? (int)chain[index].type
                   : -1;
    mixer_unlock(mutable_mixer);
    return type;
}

bool ce_audio_mixer_effect_set_params(ce_audio_mixer *mixer, int bus, int index,
                                      const ce_audio_fx_params *params)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    int count = 0;
    ce_audio_fx *chain = mixer_fx_chain(mixer, bus, &count);
    bool ok = chain != NULL && index >= 0 && index < count &&
              ce_audio_fx_set_params(&chain[index], params);
    mixer_unlock(mixer);
    return ok;
}

bool ce_audio_mixer_effect_params(const ce_audio_mixer *mixer, int bus, int index,
                                  ce_audio_fx_params *out_params)
{
    if (mixer == NULL || out_params == NULL)
        return false;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    int count = 0;
    ce_audio_fx *chain = mixer_fx_chain(mutable_mixer, bus, &count);
    bool ok = false;
    if (chain != NULL && index >= 0 && index < count) {
        *out_params = chain[index].params;
        ok = true;
    }
    mixer_unlock(mutable_mixer);
    return ok;
}

bool ce_audio_mixer_effect_set_enabled(ce_audio_mixer *mixer, int bus, int index,
                                       bool enabled)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    int count = 0;
    ce_audio_fx *chain = mixer_fx_chain(mixer, bus, &count);
    bool ok = chain != NULL && index >= 0 && index < count;
    if (ok)
        chain[index].enabled = enabled;
    mixer_unlock(mixer);
    return ok;
}

bool ce_audio_mixer_effect_enabled(const ce_audio_mixer *mixer, int bus, int index)
{
    if (mixer == NULL)
        return false;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    int count = 0;
    ce_audio_fx *chain = mixer_fx_chain(mutable_mixer, bus, &count);
    bool enabled = chain != NULL && index >= 0 && index < count &&
                   chain[index].enabled;
    mixer_unlock(mutable_mixer);
    return enabled;
}

void ce_audio_mixer_reset_effects(ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return;
    mixer_lock(mixer);
    for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b) {
        if (!mixer->bus_used[b])
            continue;
        for (int e = 0; e < mixer->bus_fx_count[b]; ++e)
            ce_audio_fx_reset(&mixer->bus_fx[b][e]);
    }
    for (int e = 0; e < mixer->master_fx_count; ++e)
        ce_audio_fx_reset(&mixer->master_fx[e]);
    mixer_unlock(mixer);
}

void ce_audio_mixer_set_reverb(ce_audio_mixer *mixer,
                               const ce_audio_reverb_settings *settings)
{
    if (mixer == NULL)
        return;
    ce_audio_reverb_settings sanitized = settings != NULL
                                             ? reverb_sanitize(settings)
                                             : ce_audio_reverb_settings_default();
    mixer_lock(mixer);
    bool was_enabled = mixer->reverb.enabled;
    mixer->reverb = sanitized;
    if (mixer->reverb.enabled && !was_enabled)
        reverb_reset_locked(mixer);
    mixer_unlock(mixer);
}

bool ce_audio_mixer_get_reverb(const ce_audio_mixer *mixer,
                               ce_audio_reverb_settings *out_settings)
{
    if (out_settings == NULL)
        return false;
    if (mixer == NULL) {
        *out_settings = ce_audio_reverb_settings_default();
        return false;
    }
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    *out_settings = mixer->reverb;
    mixer_unlock(mutable_mixer);
    return true;
}

void ce_audio_mixer_set_reverb_enabled(ce_audio_mixer *mixer, bool enabled)
{
    if (mixer == NULL)
        return;
    mixer_lock(mixer);
    if (enabled && !mixer->reverb.enabled)
        reverb_reset_locked(mixer);
    mixer->reverb.enabled = enabled;
    mixer_unlock(mixer);
}

bool ce_audio_mixer_reverb_enabled(const ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return false;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    bool enabled = mixer->reverb.enabled;
    mixer_unlock(mutable_mixer);
    return enabled;
}

void ce_audio_mixer_reset_reverb(ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return;
    mixer_lock(mixer);
    reverb_reset_locked(mixer);
    mixer_unlock(mixer);
}

void ce_audio_mixer_set_listener(ce_audio_mixer *mixer, ce_v3 position,
                                 ce_v3 forward, ce_v3 up)
{
    if (mixer == NULL)
        return;
    mixer_lock(mixer);
    mixer->listener_position = position;
    mixer->listener_forward = forward;
    mixer->listener_up = up;
    mixer_update_right(mixer);
    mixer_unlock(mixer);
}

ce_v3 ce_audio_mixer_listener_position(const ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return ce_v3_make(0.0f, 0.0f, 0.0f);
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    ce_v3 value = mixer->listener_position;
    mixer_unlock(mutable_mixer);
    return value;
}

ce_audio_voice_desc ce_audio_voice_desc_default(void)
{
    ce_audio_voice_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.volume = 1.0f;
    desc.pitch = 1.0f;
    desc.pan = 0.0f;
    desc.bus = CE_AUDIO_BUS_SFX;
    desc.loop = false;
    desc.fade_in = 0.0f;
    desc.fade_out = 0.0f;
    desc.start_time = 0.0f;
    desc.spatial = false;
    desc.position = ce_v3_make(0.0f, 0.0f, 0.0f);
    desc.min_distance = 1.0f;
    desc.max_distance = 50.0f;
    desc.rolloff = 1.0f;
    desc.lowpass_cutoff = 0.0f;
    desc.lowpass_resonance = 0.0f;
    desc.highpass_cutoff = 0.0f;
    desc.highpass_resonance = 0.0f;
    desc.reverb_send = 0.0f;
    return desc;
}

/* --- voices (caller holds the lock) -------------------------------------- */

static ce_audio_voice make_handle(uint32_t generation, int index)
{
    return (generation << CE_AUDIO_HANDLE_SLOT_BITS) | (uint32_t)(index + 1);
}

static ce_audio_voice_slot *voice_lookup(ce_audio_mixer *mixer, ce_audio_voice voice,
                                         int *index_out)
{
    if (mixer == NULL || voice == CE_AUDIO_VOICE_INVALID)
        return NULL;
    uint32_t slot_bits = voice & CE_AUDIO_HANDLE_SLOT_MASK;
    uint32_t generation = (voice >> CE_AUDIO_HANDLE_SLOT_BITS) & CE_AUDIO_HANDLE_GEN_MASK;
    if (slot_bits == 0u || generation == 0u)
        return NULL;
    int index = (int)slot_bits - 1;
    if (index < 0 || index >= mixer->max_voices)
        return NULL;
    ce_audio_voice_slot *slot = &mixer->voices[index];
    if (!slot->active || slot->generation != generation)
        return NULL;
    if (index_out != NULL)
        *index_out = index;
    return slot;
}

static void voice_release_chunk(ce_audio_voice_slot *slot)
{
    if (slot == NULL)
        return;
    if (slot->stream_chunk != NULL) {
        ce_audio_sound_destroy(slot->stream_chunk);
        slot->stream_chunk = NULL;
    }
    slot->stream = NULL;
}

static ce_audio_voice mixer_play_locked(ce_audio_mixer *mixer,
                                        const ce_audio_sound *sound,
                                        const ce_audio_voice_desc *desc)
{
    if (mixer == NULL || sound == NULL || sound->frame_count <= 0)
        return CE_AUDIO_VOICE_INVALID;
    ce_audio_voice_desc defaults = ce_audio_voice_desc_default();
    const ce_audio_voice_desc *d = desc != NULL ? desc : &defaults;
    if (!valid_bus(d->bus))
        return CE_AUDIO_VOICE_INVALID;

    int index = -1;
    for (int i = 0; i < mixer->max_voices; ++i) {
        if (!mixer->voices[i].active) {
            index = i;
            break;
        }
    }
    if (index < 0)
        return CE_AUDIO_VOICE_INVALID;

    ce_audio_voice_slot *slot = &mixer->voices[index];
    uint32_t generation = (slot->generation + 1u) & CE_AUDIO_HANDLE_GEN_MASK;
    if (generation == 0u)
        generation = 1u;
    memset(slot, 0, sizeof(*slot));
    slot->active = true;
    slot->generation = generation;
    slot->sound = sound;
    slot->bus = d->bus;
    slot->volume = clampf(d->volume, 0.0f, 4.0f);
    slot->pan = clampf(d->pan, -1.0f, 1.0f);
    slot->pitch = clampf(d->pitch, 0.25f, 4.0f);
    slot->loop = d->loop;
    slot->fade_in = finite_float(d->fade_in) ? fmaxf(d->fade_in, 0.0f) : 0.0f;
    slot->fade_out = finite_float(d->fade_out) ? fmaxf(d->fade_out, 0.0f) : 0.0f;
    slot->spatial = d->spatial;
    slot->position = d->position;
    slot->min_distance = finite_float(d->min_distance)
                             ? fmaxf(d->min_distance, 0.0001f)
                             : 1.0f;
    slot->max_distance = finite_float(d->max_distance)
                             ? fmaxf(d->max_distance, 0.0f)
                             : 0.0f;
    slot->rolloff = finite_float(d->rolloff) ? clampf(d->rolloff, 0.0f, 8.0f) : 1.0f;
    voice_configure_filters(slot, d->lowpass_cutoff, d->lowpass_resonance,
                            d->highpass_cutoff, d->highpass_resonance,
                            mixer->sample_rate);
    slot->reverb_send = finite_float(d->reverb_send)
                            ? clampf(d->reverb_send, 0.0f, 1.0f)
                            : 0.0f;

    double start_frame = (double)(finite_float(d->start_time) ? fmaxf(d->start_time, 0.0f)
                                                              : 0.0f) *
                         (double)sound->sample_rate;
    if (slot->loop) {
        start_frame = fmod(start_frame, (double)sound->frame_count);
    } else if (start_frame >= (double)sound->frame_count) {
        start_frame = (double)sound->frame_count - 1.0;
    }
    slot->source_pos = (float)start_frame;
    slot->time = 0.0f;
    ++mixer->live_voices;
    return make_handle(generation, index);
}

/* --- mixing (caller holds the lock) -------------------------------------- */

/* Returns the spatial gain and writes the spatial pan to pan_out. */
static float voice_spatial(const ce_audio_mixer *mixer, const ce_audio_voice_slot *slot,
                           float *pan_out)
{
    ce_v3 delta = ce_v3_make(slot->position.x - mixer->listener_position.x,
                             slot->position.y - mixer->listener_position.y,
                             slot->position.z - mixer->listener_position.z);
    float distance = sqrtf(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    float gain = 1.0f;
    if (distance > slot->min_distance) {
        if (slot->max_distance > 0.0f && distance >= slot->max_distance)
            gain = 0.0f;
        else
            gain = powf(slot->min_distance / distance, slot->rolloff);
    }
    float pan = 0.0f;
    if (distance > 1e-6f) {
        float projection = (delta.x * mixer->listener_right.x +
                            delta.y * mixer->listener_right.y +
                            delta.z * mixer->listener_right.z) / distance;
        pan = clampf(projection, -1.0f, 1.0f) * 0.85f;
    }
    *pan_out = pan;
    return gain;
}

static void voice_channel_gains(const ce_audio_voice_slot *slot, float pan,
                                float *left_out, float *right_out)
{
    pan = clampf(pan, -1.0f, 1.0f);
    if (slot->sound->channels == 1) {
        float angle = (pan + 1.0f) * (CE_PI * 0.25f);
        *left_out = cosf(angle);
        *right_out = sinf(angle);
    } else {
        *left_out = pan > 0.0f ? 1.0f - pan : 1.0f;
        *right_out = pan < 0.0f ? 1.0f + pan : 1.0f;
    }
}

static float fade_gain(const ce_audio_voice_slot *slot, float source_step,
                       int mixer_rate)
{
    float gain = 1.0f;
    if (slot->fade_in > 0.0f) {
        float fade = slot->time / slot->fade_in;
        if (fade < 0.0f)
            fade = 0.0f;
        if (fade < 1.0f)
            gain *= fade;
    }
    if (!slot->loop && slot->fade_out > 0.0f) {
        int frames = slot->sound->frame_count;
        float remaining_frames = (float)frames - slot->source_pos;
        if (remaining_frames < 0.0f)
            remaining_frames = 0.0f;
        float remaining_seconds = remaining_frames * source_step > 0.0f
                                      ? remaining_frames / (source_step * (float)mixer_rate)
                                      : 0.0f;
        float fade = remaining_seconds / slot->fade_out;
        if (fade < 0.0f)
            fade = 0.0f;
        if (fade < 1.0f)
            gain *= fade;
    }
    return gain;
}

/* Reads the next stereo chunk for a streaming voice. Returns false at EOF
 * when the voice is not looping, or if the stream cannot be read. */
static bool voice_refill_stream(ce_audio_voice_slot *slot)
{
    if (slot == NULL || slot->stream == NULL || slot->stream_chunk == NULL)
        return false;
    ce_audio_stream *stream = slot->stream;
    ce_audio_sound *chunk = slot->stream_chunk;
    int got = ce_audio_stream_read(stream, chunk->samples, stream->chunk_frames);
    if (got <= 0 && slot->loop) {
        if (!ce_audio_stream_rewind(stream))
            return false;
        got = ce_audio_stream_read(stream, chunk->samples, stream->chunk_frames);
    }
    if (got <= 0)
        return false;
    chunk->frame_count = got;
    slot->sound = chunk;
    return true;
}

static void mixer_mix_locked(ce_audio_mixer *mixer, float *stereo_out, int frame_count)
{
    if (stereo_out == NULL || frame_count <= 0)
        return;
    memset(stereo_out, 0, (size_t)frame_count * 2u * sizeof(float));
    if (mixer == NULL)
        return;

    const size_t stride = (size_t)frame_count * 2u;

    /* Per-bus accumulation buffers. When allocation fails the mix falls back
     * to direct summation with route gains and no bus/master effects. */
    if (frame_count > mixer->mix_scratch_frames) {
        float *grown = (float *)realloc(mixer->mix_scratch,
                                        (size_t)CE_AUDIO_MAX_BUSES * stride *
                                            sizeof(float));
        if (grown != NULL) {
            mixer->mix_scratch = grown;
            mixer->mix_scratch_frames = frame_count;
        }
    }
    bool routed = mixer->mix_scratch_frames >= frame_count &&
                  mixer->mix_scratch != NULL;
    if (routed) {
        for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b) {
            if (mixer->bus_used[b])
                memset(mixer->mix_scratch + (size_t)b * stride, 0,
                       stride * sizeof(float));
        }
    }

    /* Routing gains: any solo silences buses that are neither soloed nor on
     * the route from a soloed bus to the master. */
    bool any_solo = false;
    for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b)
        if (mixer->bus_used[b] && mixer->bus_solo[b])
            any_solo = true;
    bool audible[CE_AUDIO_MAX_BUSES];
    for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b) {
        audible[b] = true;
        if (!mixer->bus_used[b])
            continue;
        if (any_solo) {
            audible[b] = mixer->bus_solo[b];
            if (!audible[b]) {
                for (int s = 0; s < CE_AUDIO_MAX_BUSES && !audible[b]; ++s) {
                    if (!mixer->bus_used[s] || !mixer->bus_solo[s])
                        continue;
                    int p = mixer->bus_parent[s];
                    for (int guard = 0; p != CE_AUDIO_BUS_MASTER && guard < CE_AUDIO_MAX_BUSES;
                         ++guard) {
                        if (p == b) {
                            audible[b] = true;
                            break;
                        }
                        p = mixer->bus_parent[p];
                    }
                }
            }
        }
    }
    float local[CE_AUDIO_MAX_BUSES];
    float route[CE_AUDIO_MAX_BUSES];
    for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b) {
        local[b] = 0.0f;
        route[b] = 0.0f;
        if (!mixer->bus_used[b])
            continue;
        local[b] = mixer->bus_volume[b] * (mixer->bus_mute[b] ? 0.0f : 1.0f) *
                   (audible[b] ? 1.0f : 0.0f);
        float gain = local[b];
        int p = mixer->bus_parent[b];
        for (int guard = 0; p != CE_AUDIO_BUS_MASTER && guard < CE_AUDIO_MAX_BUSES;
             ++guard)
            p = mixer->bus_parent[p];
        /* Product of every bus gain on the route, including this bus. */
        int chain[CE_AUDIO_MAX_BUSES];
        int depth = 0;
        p = mixer->bus_parent[b];
        while (p != CE_AUDIO_BUS_MASTER && depth < CE_AUDIO_MAX_BUSES) {
            chain[depth++] = p;
            p = mixer->bus_parent[p];
        }
        for (int i = 0; i < depth; ++i)
            gain *= local[chain[depth - 1 - i]];
        route[b] = gain;
    }
    float master_gain = mixer->master_volume * (mixer->master_muted ? 0.0f : 1.0f);
    for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b)
        route[b] *= master_gain;

    ce_audio_reverb_settings base_reverb = mixer->reverb;
    mixer->reverb = mixer_effective_reverb(mixer);

    if (mixer->reverb.enabled && mixer->reverb_ready &&
        frame_count > mixer->reverb_scratch_frames) {
        float *grown = (float *)realloc(mixer->reverb_scratch,
                                        stride * sizeof(float));
        if (grown != NULL) {
            mixer->reverb_scratch = grown;
            mixer->reverb_scratch_frames = frame_count;
        }
    }
    bool use_reverb = mixer->reverb.enabled && mixer->reverb_ready &&
                      mixer->reverb_scratch_frames >= frame_count;
    float *send_bus = use_reverb ? mixer->reverb_scratch : NULL;
    if (send_bus != NULL)
        memset(send_bus, 0, stride * sizeof(float));

    const float inv_rate = 1.0f / (float)mixer->sample_rate;
    for (int v = 0; v < mixer->max_voices; ++v) {
        ce_audio_voice_slot *slot = &mixer->voices[v];
        if (!slot->active || slot->paused || slot->sound == NULL || slot->volume <= 0.0f)
            continue;
        const ce_audio_sound *sound = slot->sound;
        int channels = sound->channels;
        int frames = sound->frame_count;
        const float step = slot->pitch * (float)sound->sample_rate * inv_rate;

        float spatial_gain = 1.0f;
        float pan = slot->pan;
        if (slot->spatial)
            spatial_gain = voice_spatial(mixer, slot, &pan);
        float left_gain = 0.0f, right_gain = 0.0f;
        voice_channel_gains(slot, pan, &left_gain, &right_gain);
        float *target = routed ? mixer->mix_scratch + (size_t)slot->bus * stride
                               : stereo_out;
        /* Unrouted fallback applies the bus/master route gain per voice. */
        float direct_gain = routed ? 1.0f : route[slot->bus];
        float send = (send_bus != NULL && mixer->reverb.wet > 0.0f)
                         ? slot->reverb_send * route[slot->bus]
                         : 0.0f;
        bool finished = false;

        for (int i = 0; i < frame_count; ++i) {
            if (slot->stream != NULL && slot->source_pos >= (float)frames) {
                float overflow = slot->source_pos - (float)frames;
                if (!voice_refill_stream(slot)) {
                    finished = true;
                    break;
                }
                sound = slot->sound;
                channels = sound->channels;
                frames = sound->frame_count;
                slot->source_pos = overflow;
            }
            int index = (int)slot->source_pos;
            float frac = slot->source_pos - (float)index;
            if (index < 0)
                index = 0;
            if (index >= frames) {
                finished = true;
                break;
            }
            int next = index + 1;
            if (next >= frames)
                next = slot->loop ? 0 : index; /* hold the last frame when not looping */
            float sample_l, sample_r;
            if (channels == 1) {
                float a = sound->samples[index];
                float b = sound->samples[next];
                sample_l = a + (b - a) * frac;
                sample_r = sample_l;
            } else {
                float al = sound->samples[(size_t)index * 2u];
                float ar = sound->samples[(size_t)index * 2u + 1u];
                float bl = sound->samples[(size_t)next * 2u];
                float br = sound->samples[(size_t)next * 2u + 1u];
                sample_l = al + (bl - al) * frac;
                sample_r = ar + (br - ar) * frac;
            }

            sample_l = biquad_process(&slot->lowpass, &slot->lowpass_state[0],
                                      sample_l);
            sample_r = biquad_process(&slot->lowpass, &slot->lowpass_state[1],
                                      sample_r);
            sample_l = biquad_process(&slot->highpass, &slot->highpass_state[0],
                                      sample_l);
            sample_r = biquad_process(&slot->highpass, &slot->highpass_state[1],
                                      sample_r);

            float gain = slot->volume * spatial_gain * fade_gain(slot, step,
                                                                 mixer->sample_rate) *
                         direct_gain;
            float out_l = sample_l * gain * left_gain;
            float out_r = sample_r * gain * right_gain;
            target[i * 2] += out_l;
            target[i * 2 + 1] += out_r;
            if (send > 0.0f) {
                send_bus[i * 2] += out_l * send;
                send_bus[i * 2 + 1] += out_r * send;
            }

            slot->source_pos += step;
            slot->time += inv_rate;
            if (slot->source_pos >= (float)frames && slot->stream == NULL) {
                /* Streaming voices refill at the top of the loop so chunk
                 * boundaries do not end playback. */
                if (slot->loop) {
                    slot->source_pos = fmodf(slot->source_pos, (float)frames);
                } else {
                    finished = true;
                    break;
                }
            }
        }

        if (finished) {
            voice_release_chunk(slot);
            slot->active = false;
            if (mixer->live_voices > 0)
                --mixer->live_voices;
        }
    }

    if (routed) {
        /* Process buses children-first so each parent receives every child
         * before running its own effects. */
        int depth[CE_AUDIO_MAX_BUSES];
        int order[CE_AUDIO_MAX_BUSES];
        int count = 0;
        for (int b = 0; b < CE_AUDIO_MAX_BUSES; ++b) {
            depth[b] = 0;
            if (!mixer->bus_used[b])
                continue;
            int p = mixer->bus_parent[b];
            for (int guard = 0; p != CE_AUDIO_BUS_MASTER && guard < CE_AUDIO_MAX_BUSES;
                 ++guard) {
                ++depth[b];
                p = mixer->bus_parent[p];
            }
            order[count++] = b;
        }
        for (int i = 1; i < count; ++i) {
            int key = order[i];
            int j = i - 1;
            while (j >= 0 && depth[order[j]] < depth[key]) {
                order[j + 1] = order[j];
                --j;
            }
            order[j + 1] = key;
        }
        for (int oi = 0; oi < count; ++oi) {
            int b = order[oi];
            float *buf = mixer->mix_scratch + (size_t)b * stride;
            for (int e = 0; e < mixer->bus_fx_count[b]; ++e)
                ce_audio_fx_process(&mixer->bus_fx[b][e], buf, frame_count);
            float gain = local[b];
            if (gain == 0.0f)
                continue;
            int parent = mixer->bus_parent[b];
            float *dst = parent == CE_AUDIO_BUS_MASTER
                             ? stereo_out
                             : mixer->mix_scratch + (size_t)parent * stride;
            for (size_t i = 0; i < stride; ++i)
                dst[i] += buf[i] * gain;
        }
        if (master_gain != 1.0f) {
            for (size_t i = 0; i < stride; ++i)
                stereo_out[i] *= master_gain;
        }
        for (int e = 0; e < mixer->master_fx_count; ++e)
            ce_audio_fx_process(&mixer->master_fx[e], stereo_out, frame_count);
    }

    if (use_reverb) {
        reverb_process_locked(mixer, stereo_out, send_bus, frame_count);
    } else if (mixer->reverb.enabled) {
        /* Allocation failed or the reverb bank is unavailable: keep the mix
         * usable with dry gain only (and no send build-up). */
        float dry = mixer->reverb.dry;
        for (size_t i = 0; i < stride; ++i)
            stereo_out[i] *= dry;
    }

    mixer->reverb = base_reverb;

    for (size_t i = 0; i < stride; ++i) {
        float value = stereo_out[i];
        if (!finite_float(value))
            value = 0.0f;
        if (value > 1.0f)
            value = 1.0f;
        else if (value < -1.0f)
            value = -1.0f;
        stereo_out[i] = value;
    }
}

void ce_audio_mixer_mix(ce_audio_mixer *mixer, float *stereo_out, int frame_count)
{
    if (mixer == NULL) {
        if (stereo_out != NULL && frame_count > 0)
            memset(stereo_out, 0, (size_t)frame_count * 2u * sizeof(float));
        return;
    }
    mixer_lock(mixer);
    mixer_mix_locked(mixer, stereo_out, frame_count);
    mixer_unlock(mixer);
}

/* --- public voice controls ----------------------------------------------- */

ce_audio_voice ce_audio_mixer_play(ce_audio_mixer *mixer, const ce_audio_sound *sound,
                                   const ce_audio_voice_desc *desc)
{
    if (mixer == NULL)
        return CE_AUDIO_VOICE_INVALID;
    mixer_lock(mixer);
    ce_audio_voice voice = mixer_play_locked(mixer, sound, desc);
    mixer_unlock(mixer);
    return voice;
}

ce_audio_voice ce_audio_mixer_play_stream(ce_audio_mixer *mixer, ce_audio_stream *stream,
                                          const ce_audio_voice_desc *desc)
{
    if (mixer == NULL || stream == NULL || stream->file == NULL)
        return CE_AUDIO_VOICE_INVALID;
    ce_audio_voice_desc defaults = ce_audio_voice_desc_default();
    ce_audio_voice_desc d = desc != NULL ? *desc : defaults;
    double start_seconds = finite_float(d.start_time) ? fmaxf(d.start_time, 0.0f) : 0.0f;
    double start_frame = start_seconds * (double)stream->sample_rate;
    if (d.loop && stream->frame_count > 0)
        start_frame = fmod(start_frame, (double)stream->frame_count);
    int start = (int)start_frame;
    if (start < 0)
        start = 0;
    if (start >= stream->frame_count)
        start = stream->frame_count - 1;
    if (!ce_audio_stream_seek_frame(stream, start))
        return CE_AUDIO_VOICE_INVALID;

    ce_audio_sound *chunk = sound_alloc(stream->sample_rate, 2, stream->chunk_frames);
    if (chunk == NULL)
        return CE_AUDIO_VOICE_INVALID;
    int got = ce_audio_stream_read(stream, chunk->samples, stream->chunk_frames);
    if (got <= 0) {
        ce_audio_sound_destroy(chunk);
        return CE_AUDIO_VOICE_INVALID;
    }
    chunk->frame_count = got;
    d.start_time = 0.0f;
    mixer_lock(mixer);
    ce_audio_voice voice = mixer_play_locked(mixer, chunk, &d);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL) {
        slot->stream = stream;
        slot->stream_chunk = chunk;
    } else {
        ce_audio_sound_destroy(chunk);
    }
    mixer_unlock(mixer);
    return voice;
}

bool ce_audio_voice_stop(ce_audio_mixer *mixer, ce_audio_voice voice)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL) {
        voice_release_chunk(slot);
        slot->active = false;
        if (mixer->live_voices > 0)
            --mixer->live_voices;
    }
    bool found = slot != NULL;
    mixer_unlock(mixer);
    return found;
}

bool ce_audio_voice_pause(ce_audio_mixer *mixer, ce_audio_voice voice)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL)
        slot->paused = true;
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_resume(ce_audio_mixer *mixer, ce_audio_voice voice)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL)
        slot->paused = false;
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_volume(ce_audio_mixer *mixer, ce_audio_voice voice,
                               float volume)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL)
        slot->volume = clampf(volume, 0.0f, 4.0f);
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_pan(ce_audio_mixer *mixer, ce_audio_voice voice, float pan)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL)
        slot->pan = clampf(pan, -1.0f, 1.0f);
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_pitch(ce_audio_mixer *mixer, ce_audio_voice voice, float pitch)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL)
        slot->pitch = clampf(pitch, 0.25f, 4.0f);
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_loop(ce_audio_mixer *mixer, ce_audio_voice voice, bool loop)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL)
        slot->loop = loop;
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_spatial(ce_audio_mixer *mixer, ce_audio_voice voice,
                                bool spatial, ce_v3 position)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL) {
        slot->spatial = spatial;
        slot->position = position;
    }
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_position(ce_audio_mixer *mixer, ce_audio_voice voice,
                                 ce_v3 position)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL)
        slot->position = position;
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_fade(ce_audio_mixer *mixer, ce_audio_voice voice,
                             float fade_in, float fade_out)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL) {
        slot->fade_in = finite_float(fade_in) ? fmaxf(fade_in, 0.0f) : 0.0f;
        slot->fade_out = finite_float(fade_out) ? fmaxf(fade_out, 0.0f) : 0.0f;
    }
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_lowpass(ce_audio_mixer *mixer, ce_audio_voice voice,
                                float cutoff_hz, float resonance)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL) {
        biquad_configure(&slot->lowpass, false, cutoff_hz, resonance,
                         mixer->sample_rate);
        memset(slot->lowpass_state, 0, sizeof(slot->lowpass_state));
    }
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_highpass(ce_audio_mixer *mixer, ce_audio_voice voice,
                                 float cutoff_hz, float resonance)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL) {
        biquad_configure(&slot->highpass, true, cutoff_hz, resonance,
                         mixer->sample_rate);
        memset(slot->highpass_state, 0, sizeof(slot->highpass_state));
    }
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_filters(ce_audio_mixer *mixer, ce_audio_voice voice,
                                float lowpass_cutoff, float lowpass_resonance,
                                float highpass_cutoff, float highpass_resonance)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL) {
        voice_configure_filters(slot, lowpass_cutoff, lowpass_resonance,
                                highpass_cutoff, highpass_resonance,
                                mixer->sample_rate);
    }
    mixer_unlock(mixer);
    return slot != NULL;
}

bool ce_audio_voice_set_reverb_send(ce_audio_mixer *mixer, ce_audio_voice voice,
                                    float send)
{
    if (mixer == NULL)
        return false;
    mixer_lock(mixer);
    ce_audio_voice_slot *slot = voice_lookup(mixer, voice, NULL);
    if (slot != NULL) {
        slot->reverb_send = finite_float(send) ? clampf(send, 0.0f, 1.0f) : 0.0f;
    }
    mixer_unlock(mixer);
    return slot != NULL;
}

int ce_audio_mixer_stop_bus(ce_audio_mixer *mixer, ce_audio_bus bus)
{
    if (mixer == NULL || !valid_bus(bus))
        return 0;
    mixer_lock(mixer);
    int stopped = 0;
    for (int i = 0; i < mixer->max_voices; ++i) {
        ce_audio_voice_slot *slot = &mixer->voices[i];
        if (slot->active && slot->bus == bus) {
            voice_release_chunk(slot);
            slot->active = false;
            ++stopped;
        }
    }
    mixer->live_voices -= stopped;
    if (mixer->live_voices < 0)
        mixer->live_voices = 0;
    mixer_unlock(mixer);
    return stopped;
}

void ce_audio_mixer_stop_all(ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return;
    mixer_lock(mixer);
    for (int i = 0; i < mixer->max_voices; ++i) {
        voice_release_chunk(&mixer->voices[i]);
        mixer->voices[i].active = false;
    }
    mixer->live_voices = 0;
    mixer_unlock(mixer);
}

int ce_audio_mixer_voice_count(const ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return 0;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    int count = mixer->live_voices;
    mixer_unlock(mutable_mixer);
    return count;
}

ce_audio_voice_state ce_audio_voice_get_state(const ce_audio_mixer *mixer,
                                              ce_audio_voice voice)
{
    if (mixer == NULL)
        return CE_AUDIO_VOICE_STOPPED;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    ce_audio_voice_slot *slot = voice_lookup(mutable_mixer, voice, NULL);
    ce_audio_voice_state state = CE_AUDIO_VOICE_STOPPED;
    if (slot != NULL)
        state = slot->paused ? CE_AUDIO_VOICE_PAUSED : CE_AUDIO_VOICE_PLAYING;
    mixer_unlock(mutable_mixer);
    return state;
}

float ce_audio_voice_time(const ce_audio_mixer *mixer, ce_audio_voice voice)
{
    if (mixer == NULL)
        return 0.0f;
    ce_audio_mixer *mutable_mixer = (ce_audio_mixer *)mixer;
    mixer_lock(mutable_mixer);
    ce_audio_voice_slot *slot = voice_lookup(mutable_mixer, voice, NULL);
    float time = slot != NULL ? slot->time : 0.0f;
    mixer_unlock(mutable_mixer);
    return time;
}

/* --- desktop streaming backend ------------------------------------------- */

#ifdef CE_AUDIO_BACKEND_OPENAL

static void audio_stream_fill(ce_audio_mixer *mixer, ALuint buffer)
{
    short pcm[CE_AUDIO_STREAM_FRAMES * 2];
    float mix[CE_AUDIO_STREAM_FRAMES * 2];
    mixer_lock(mixer);
    mixer_mix_locked(mixer, mix, CE_AUDIO_STREAM_FRAMES);
    mixer_unlock(mixer);
    for (int i = 0; i < CE_AUDIO_STREAM_FRAMES * 2; ++i) {
        float value = clampf(mix[i], -1.0f, 1.0f);
        pcm[i] = (short)(value * 32767.0f);
    }
    alBufferData(buffer, AL_FORMAT_STEREO16, pcm, (ALsizei)sizeof(pcm),
                 (ALsizei)mixer->sample_rate);
}

static void *audio_stream_thread(void *arg)
{
    ce_audio_mixer *mixer = (ce_audio_mixer *)arg;
    ALCcontext *context = mixer->al_context;
    if (alcMakeContextCurrent(context) == ALC_FALSE)
        return NULL;
    while (!mixer->thread_stop) {
        ALint processed = 0;
        alGetSourcei(mixer->al_source, AL_BUFFERS_PROCESSED, &processed);
        while (processed-- > 0) {
            ALuint buffer = 0;
            alSourceUnqueueBuffers(mixer->al_source, 1, &buffer);
            if (buffer != 0) {
                audio_stream_fill(mixer, buffer);
                alSourceQueueBuffers(mixer->al_source, 1, &buffer);
            }
        }
        ALint state = 0;
        alGetSourcei(mixer->al_source, AL_SOURCE_STATE, &state);
        if (state != AL_PLAYING)
            alSourcePlay(mixer->al_source);
        struct timespec pause = {0, 4 * 1000 * 1000};
        nanosleep(&pause, NULL);
    }
    alSourceStop(mixer->al_source);
    alcMakeContextCurrent(NULL);
    return NULL;
}

#endif

bool ce_audio_device_start(ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return false;
#ifdef CE_AUDIO_BACKEND_OPENAL
    if (mixer->device_running)
        return false;
    ALCdevice *device = alcOpenDevice(NULL);
    if (device == NULL) {
        CE_WARN("audio: no OpenAL output device available");
        return false;
    }
    ALCcontext *context = alcCreateContext(device, NULL);
    if (context == NULL || alcMakeContextCurrent(context) == ALC_FALSE) {
        if (context != NULL)
            alcDestroyContext(context);
        alcCloseDevice(device);
        CE_WARN("audio: could not create an OpenAL context");
        return false;
    }
    mixer->al_device = device;
    mixer->al_context = context;
    alGenSources(1, &mixer->al_source);
    alGenBuffers(CE_AUDIO_STREAM_BUFFERS, mixer->al_buffers);
    if (alGetError() != AL_NO_ERROR || mixer->al_source == 0 ||
        mixer->al_buffers[CE_AUDIO_STREAM_BUFFERS - 1] == 0) {
        mixer_release_device_fields(mixer);
        CE_WARN("audio: could not create OpenAL streaming objects");
        return false;
    }
    alSourcef(mixer->al_source, AL_GAIN, 1.0f);
    for (int i = 0; i < CE_AUDIO_STREAM_BUFFERS; ++i) {
        audio_stream_fill(mixer, mixer->al_buffers[i]);
        alSourceQueueBuffers(mixer->al_source, 1, &mixer->al_buffers[i]);
    }
    alcMakeContextCurrent(NULL);
    mixer->thread_stop = false;
    if (pthread_create(&mixer->thread, NULL, audio_stream_thread, mixer) != 0) {
        mixer_release_device_fields(mixer);
        CE_WARN("audio: could not start the audio thread");
        return false;
    }
    mixer->thread_started = true;
    mixer->device_running = true;
    return true;
#else
    (void)mixer;
    CE_WARN("audio: this build has no desktop audio output backend");
    return false;
#endif
}

void ce_audio_device_stop(ce_audio_mixer *mixer)
{
    if (mixer == NULL)
        return;
#ifdef CE_AUDIO_BACKEND_OPENAL
    if (!mixer->thread_started)
        return;
    mixer->thread_stop = true;
    pthread_join(mixer->thread, NULL);
    mixer->thread_started = false;
    mixer->device_running = false;
    mixer_release_device_fields(mixer);
#else
    (void)mixer;
#endif
}

bool ce_audio_device_running(const ce_audio_mixer *mixer)
{
#ifdef CE_AUDIO_BACKEND_OPENAL
    return mixer != NULL && mixer->device_running;
#else
    (void)mixer;
    return false;
#endif
}

const char *ce_audio_backend_name(void)
{
#ifdef CE_AUDIO_BACKEND_OPENAL
    return "OpenAL soft";
#else
    return "software mixer only";
#endif
}
