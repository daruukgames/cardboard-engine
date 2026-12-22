/*
 * Cardboard Engine - keyframe animation clips and players.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef struct ce_anim_key {
    float time;
    ce_v3 value;
} ce_anim_key;

typedef struct ce_anim_track {
    ce_anim_channel channel;
    ce_anim_interp interp;
    ce_anim_key *keys;
    int key_count;
    int key_capacity;
} ce_anim_track;

typedef struct ce_anim_event {
    float time;
    char *name;
} ce_anim_event;

struct ce_anim_clip {
    char *name;
    ce_anim_track *tracks;
    int track_count;
    int track_capacity;
    ce_anim_event *events;
    int event_count;
    int event_capacity;
    float duration;
};

static bool valid_channel(ce_anim_channel channel)
{
    return (int)channel >= (int)CE_ANIM_POSITION && (int)channel <= (int)CE_ANIM_CUSTOM7;
}

ce_anim_clip *ce_anim_clip_create(const char *name)
{
    ce_anim_clip *clip = (ce_anim_clip *)calloc(1, sizeof(*clip));
    if (clip == NULL) {
        CE_ERROR("anim: out of memory");
        return NULL;
    }
    const char *text = name != NULL ? name : "";
    size_t length = strlen(text);
    clip->name = (char *)malloc(length + 1);
    if (clip->name == NULL) {
        free(clip);
        return NULL;
    }
    memcpy(clip->name, text, length + 1);
    return clip;
}

void ce_anim_clip_destroy(ce_anim_clip *clip)
{
    if (clip == NULL)
        return;
    for (int t = 0; t < clip->track_count; ++t)
        free(clip->tracks[t].keys);
    free(clip->tracks);
    for (int e = 0; e < clip->event_count; ++e)
        free(clip->events[e].name);
    free(clip->events);
    free(clip->name);
    free(clip);
}

const char *ce_anim_clip_name(const ce_anim_clip *clip)
{
    return clip != NULL ? clip->name : "";
}

int ce_anim_clip_track_count(const ce_anim_clip *clip)
{
    return clip != NULL ? clip->track_count : 0;
}

int ce_anim_clip_add_track(ce_anim_clip *clip, ce_anim_channel channel,
                           ce_anim_interp interp)
{
    if (clip == NULL || !valid_channel(channel))
        return -1;
    if (clip->track_count >= clip->track_capacity) {
        int capacity = clip->track_capacity > 0 ? clip->track_capacity * 2 : 4;
        ce_anim_track *tracks =
            (ce_anim_track *)realloc(clip->tracks, (size_t)capacity * sizeof(*tracks));
        if (tracks == NULL)
            return -1;
        clip->tracks = tracks;
        clip->track_capacity = capacity;
    }
    if (interp != CE_ANIM_STEP && interp != CE_ANIM_LINEAR && interp != CE_ANIM_SMOOTH)
        interp = CE_ANIM_LINEAR;
    ce_anim_track *track = &clip->tracks[clip->track_count];
    memset(track, 0, sizeof(*track));
    track->channel = channel;
    track->interp = interp;
    return clip->track_count++;
}

bool ce_anim_clip_add_key(ce_anim_clip *clip, int track_index, float time, ce_v3 value)
{
    if (clip == NULL || track_index < 0 || track_index >= clip->track_count ||
        !isfinite(time) || time < 0.0f)
        return false;
    ce_anim_track *track = &clip->tracks[track_index];
    int insert = 0;
    while (insert < track->key_count && track->keys[insert].time < time - 1e-6f)
        ++insert;
    if (insert < track->key_count && fabsf(track->keys[insert].time - time) <= 1e-6f) {
        track->keys[insert].value = value;
        return true;
    }
    if (track->key_count >= track->key_capacity) {
        int capacity = track->key_capacity > 0 ? track->key_capacity * 2 : 4;
        ce_anim_key *keys =
            (ce_anim_key *)realloc(track->keys, (size_t)capacity * sizeof(*keys));
        if (keys == NULL)
            return false;
        track->keys = keys;
        track->key_capacity = capacity;
    }
    for (int i = track->key_count; i > insert; --i)
        track->keys[i] = track->keys[i - 1];
    track->keys[insert].time = time;
    track->keys[insert].value = value;
    ++track->key_count;
    if (time > clip->duration)
        clip->duration = time;
    return true;
}

bool ce_anim_clip_add_event(ce_anim_clip *clip, float time, const char *name)
{
    if (clip == NULL || name == NULL || name[0] == '\0' || !isfinite(time) || time < 0.0f)
        return false;
    if (clip->event_count >= clip->event_capacity) {
        int capacity = clip->event_capacity > 0 ? clip->event_capacity * 2 : 4;
        ce_anim_event *events =
            (ce_anim_event *)realloc(clip->events, (size_t)capacity * sizeof(*events));
        if (events == NULL)
            return false;
        clip->events = events;
        clip->event_capacity = capacity;
    }
    size_t length = strlen(name);
    char *copy = (char *)malloc(length + 1);
    if (copy == NULL)
        return false;
    memcpy(copy, name, length + 1);

    int insert = clip->event_count;
    while (insert > 0 && clip->events[insert - 1].time > time) {
        clip->events[insert] = clip->events[insert - 1];
        --insert;
    }
    clip->events[insert].time = time;
    clip->events[insert].name = copy;
    ++clip->event_count;
    if (time > clip->duration)
        clip->duration = time;
    return true;
}

float ce_anim_clip_duration(const ce_anim_clip *clip)
{
    return clip != NULL ? clip->duration : 0.0f;
}

static ce_v3 sample_track(const ce_anim_track *track, float time)
{
    if (track->key_count <= 0)
        return ce_v3_make(0, 0, 0);
    if (track->key_count == 1 || time <= track->keys[0].time)
        return track->keys[0].value;
    int last = track->key_count - 1;
    if (time >= track->keys[last].time)
        return track->keys[last].value;

    int lo = 0, hi = last;
    while (hi - lo > 1) {
        int mid = (lo + hi) / 2;
        if (track->keys[mid].time <= time)
            lo = mid;
        else
            hi = mid;
    }
    const ce_anim_key *k0 = &track->keys[lo];
    const ce_anim_key *k1 = &track->keys[lo + 1];
    float span = k1->time - k0->time;
    float u = span > 1e-8f ? (time - k0->time) / span : 1.0f;
    u = ce_clampf(u, 0.0f, 1.0f);

    switch (track->interp) {
    case CE_ANIM_STEP:
        return k0->value;
    case CE_ANIM_SMOOTH: {
        ce_v3 p0 = lo > 0 ? track->keys[lo - 1].value : k0->value;
        ce_v3 p3 = lo + 2 < track->key_count ? track->keys[lo + 2].value : k1->value;
        return ce_catmull_rom_v3(p0, k0->value, k1->value, p3, u);
    }
    case CE_ANIM_LINEAR:
    default:
        return ce_v3_lerp(k0->value, k1->value, u);
    }
}

bool ce_anim_clip_sample(const ce_anim_clip *clip, float time, ce_anim_channel channel,
                         ce_v3 *value_out)
{
    if (clip == NULL || !valid_channel(channel))
        return false;
    for (int t = 0; t < clip->track_count; ++t) {
        if (clip->tracks[t].channel == channel) {
            if (value_out != NULL)
                *value_out = sample_track(&clip->tracks[t], time);
            return true;
        }
    }
    return false;
}

/* --- player --------------------------------------------------------------- */

void ce_anim_player_init(ce_anim_player *player, const ce_anim_clip *clip)
{
    if (player == NULL)
        return;
    memset(player, 0, sizeof(*player));
    player->clip = clip;
    player->entity = CE_ENTITY_INVALID;
    player->speed = 1.0f;
    for (int i = 0; i < 8; ++i)
        player->custom[i] = ce_v3_make(0, 0, 0);
}

void ce_anim_player_set_clip(ce_anim_player *player, const ce_anim_clip *clip)
{
    if (player == NULL)
        return;
    player->clip = clip;
    player->time = 0.0f;
    player->reverse = false;
    player->finished = false;
    player->playing = clip != NULL;
    if (player->speed == 0.0f)
        player->speed = 1.0f;
}

void ce_anim_player_play(ce_anim_player *player, bool loop, bool ping_pong)
{
    if (player == NULL)
        return;
    player->time = 0.0f;
    player->reverse = false;
    player->finished = false;
    player->loop = loop;
    player->ping_pong = ping_pong;
    player->playing = true;
    if (player->speed == 0.0f)
        player->speed = 1.0f;
}

void ce_anim_player_pause(ce_anim_player *player)
{
    if (player != NULL)
        player->playing = false;
}

void ce_anim_player_resume(ce_anim_player *player)
{
    if (player != NULL && player->clip != NULL && !player->finished)
        player->playing = true;
}

void ce_anim_player_stop(ce_anim_player *player)
{
    if (player == NULL)
        return;
    player->playing = false;
    player->time = 0.0f;
    player->reverse = false;
    player->finished = false;
}

void ce_anim_player_seek(ce_anim_player *player, float time_seconds)
{
    if (player == NULL)
        return;
    float duration = ce_anim_clip_duration(player->clip);
    player->time = ce_clampf(time_seconds, 0.0f, duration);
    player->finished = false;
}

bool ce_anim_player_finished(const ce_anim_player *player)
{
    return player != NULL && player->finished;
}

static void fire_events(ce_anim_player *player, float from_time, float to_time,
                        bool include_zero)
{
    if (player->on_event == NULL || player->clip == NULL || to_time <= from_time)
        return;
    for (int e = 0; e < player->clip->event_count; ++e) {
        const ce_anim_event *event = &player->clip->events[e];
        bool hit = event->time > from_time && event->time <= to_time;
        if (!hit && include_zero && from_time <= 0.0f && event->time == 0.0f)
            hit = true;
        if (hit)
            player->on_event(event->name, event->time, player->event_user);
    }
}

static void advance_pingpong(ce_anim_player *player, float dt, float duration)
{
    float direction = player->reverse ? -1.0f : 1.0f;
    if (player->speed < 0.0f)
        direction = -direction;
    float remaining = fabsf(player->speed) * dt;
    int guard = 0;
    while (remaining > 1e-7f && player->playing && guard++ < 64) {
        if (direction > 0.0f) {
            float target = player->time + remaining;
            if (target >= duration) {
                float used = duration - player->time;
                fire_events(player, player->time, duration, false);
                remaining -= used;
                player->time = duration;
                /* Continue into the return leg (or stop there if it was
                 * exactly zero remaining; the flag flips either way). */
                player->reverse = true;
                direction = -1.0f;
                if (player->speed < 0.0f)
                    direction = 1.0f;
            } else {
                fire_events(player, player->time, target, player->time <= 0.0f);
                player->time = target;
                remaining = 0.0f;
            }
        } else {
            float target = player->time - remaining;
            if (target <= 0.0f) {
                remaining -= player->time;
                player->time = 0.0f;
                if (player->loop) {
                    player->reverse = false;
                    direction = 1.0f;
                    if (player->speed < 0.0f)
                        direction = -1.0f;
                } else {
                    player->finished = true;
                    player->playing = false;
                    remaining = 0.0f;
                }
            } else {
                player->time = target;
                remaining = 0.0f;
            }
        }
    }
}

static void advance_forward(ce_anim_player *player, float dt, float duration)
{
    float delta = player->speed * dt;
    float new_time = player->time + delta;

    if (player->loop) {
        if (delta > 0.0f) {
            if (new_time <= duration) {
                fire_events(player, player->time, new_time, player->time <= 0.0f);
                player->time = new_time;
            } else {
                fire_events(player, player->time, duration, player->time <= 0.0f);
                float wrapped = fmodf(new_time, duration);
                if (wrapped < 0.0f)
                    wrapped += duration;
                fire_events(player, 0.0f, wrapped, false);
                player->time = wrapped;
            }
        } else if (delta < 0.0f) {
            if (new_time >= 0.0f) {
                player->time = new_time;
            } else {
                float wrapped = fmodf(new_time, duration);
                if (wrapped < 0.0f)
                    wrapped += duration;
                player->time = wrapped;
            }
        }
        return;
    }

    if (delta > 0.0f) {
        if (new_time >= duration) {
            fire_events(player, player->time, duration, player->time <= 0.0f);
            player->time = duration;
            player->finished = true;
            player->playing = false;
        } else {
            fire_events(player, player->time, new_time, player->time <= 0.0f);
            player->time = new_time;
        }
    } else if (delta < 0.0f) {
        if (new_time <= 0.0f) {
            player->time = 0.0f;
            player->finished = true;
            player->playing = false;
        } else {
            player->time = new_time;
        }
    }
}

static void apply_to_scene(ce_anim_player *player, ce_scene *scene)
{
    if (scene == NULL || player->entity.id == 0 || !ce_scene_alive(scene, player->entity))
        return;
    ce_v3 position, rotation, scale;
    bool has_position = ce_anim_clip_sample(player->clip, player->time, CE_ANIM_POSITION,
                                            &position);
    bool has_rotation = ce_anim_clip_sample(player->clip, player->time, CE_ANIM_ROTATION,
                                            &rotation);
    bool has_scale = ce_anim_clip_sample(player->clip, player->time, CE_ANIM_SCALE,
                                         &scale);
    if (has_position && has_rotation && has_scale) {
        ce_scene_set_transform(scene, player->entity, position, rotation, scale);
        return;
    }
    if (has_position)
        ce_scene_set_local_position(scene, player->entity, position);
    if (has_rotation)
        ce_scene_set_local_rotation(scene, player->entity, rotation);
    if (has_scale)
        ce_scene_set_local_scale(scene, player->entity, scale);
}

float ce_anim_player_update(ce_anim_player *player, ce_scene *scene, float dt)
{
    if (player == NULL || player->clip == NULL)
        return 0.0f;
    float duration = ce_anim_clip_duration(player->clip);
    if (player->playing && dt > 0.0f && player->speed != 0.0f) {
        if (duration <= 0.0f) {
            if (!player->loop) {
                player->finished = true;
                player->playing = false;
            }
        } else if (player->ping_pong) {
            advance_pingpong(player, dt, duration);
        } else {
            advance_forward(player, dt, duration);
        }
    }

    for (int i = 0; i < 8; ++i) {
        ce_v3 value;
        if (ce_anim_clip_sample(player->clip, player->time,
                                (ce_anim_channel)(CE_ANIM_CUSTOM0 + i), &value))
            player->custom[i] = value;
    }
    apply_to_scene(player, scene);
    return player->time;
}
