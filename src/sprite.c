/*
 * Cardboard Engine - sprite-sheet animation clips and playback.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

struct ce_sprite_sheet {
    int columns;
    int rows;
};

struct ce_sprite_anim {
    const ce_sprite_sheet *sheet;
    char name[CE_SPRITE_NAME_LENGTH];
    int frames[CE_SPRITE_MAX_FRAMES];
    float durations[CE_SPRITE_MAX_FRAMES];
    int frame_count;
    bool loop;
    ce_sprite_event events[CE_SPRITE_MAX_EVENTS];
    int event_count;
};

struct ce_sprite_player {
    const ce_sprite_anim *anim;
    int clip_frame;
    float time;
    float speed;
    bool playing;
    bool finished;
};

static void sprite_copy_text(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0)
        return;
    if (src == NULL)
        src = "";
    snprintf(dst, cap, "%s", src);
}

ce_sprite_sheet *ce_sprite_sheet_create(int columns, int rows)
{
    if (columns < 1 || rows < 1 || columns > 256 || rows > 256)
        return NULL;
    ce_sprite_sheet *sheet = (ce_sprite_sheet *)calloc(1, sizeof(ce_sprite_sheet));
    if (sheet == NULL)
        return NULL;
    sheet->columns = columns;
    sheet->rows = rows;
    return sheet;
}

void ce_sprite_sheet_destroy(ce_sprite_sheet *sheet)
{
    free(sheet);
}

int ce_sprite_sheet_columns(const ce_sprite_sheet *sheet)
{
    return sheet != NULL ? sheet->columns : 0;
}

int ce_sprite_sheet_rows(const ce_sprite_sheet *sheet)
{
    return sheet != NULL ? sheet->rows : 0;
}

int ce_sprite_sheet_frame_count(const ce_sprite_sheet *sheet)
{
    if (sheet == NULL)
        return 0;
    return sheet->columns * sheet->rows;
}

bool ce_sprite_sheet_frame_uv(const ce_sprite_sheet *sheet, int frame, float *u0,
                              float *v0, float *u1, float *v1)
{
    if (sheet == NULL || u0 == NULL || v0 == NULL || u1 == NULL || v1 == NULL)
        return false;
    int count = sheet->columns * sheet->rows;
    if (frame < 0 || frame >= count)
        return false;
    int column = frame % sheet->columns;
    int row = frame / sheet->columns;
    float cw = 1.0f / (float)sheet->columns;
    float ch = 1.0f / (float)sheet->rows;
    *u0 = (float)column * cw;
    *v0 = (float)row * ch;
    *u1 = (float)(column + 1) * cw;
    *v1 = (float)(row + 1) * ch;
    return true;
}

ce_sprite_clip_desc ce_sprite_clip_desc_default(void)
{
    ce_sprite_clip_desc desc;
    memset(&desc, 0, sizeof(desc));
    sprite_copy_text(desc.name, sizeof(desc.name), "clip");
    desc.loop = true;
    return desc;
}

ce_sprite_anim *ce_sprite_anim_create(const ce_sprite_sheet *sheet,
                                      const ce_sprite_clip_desc *desc)
{
    if (sheet == NULL || desc == NULL)
        return NULL;
    if (desc->frame_count < 1 || desc->frame_count > CE_SPRITE_MAX_FRAMES)
        return NULL;
    int sheet_frames = sheet->columns * sheet->rows;
    for (int i = 0; i < desc->frame_count; ++i) {
        if (desc->frames[i] < 0 || desc->frames[i] >= sheet_frames)
            return NULL;
    }
    ce_sprite_anim *anim = (ce_sprite_anim *)calloc(1, sizeof(ce_sprite_anim));
    if (anim == NULL)
        return NULL;
    anim->sheet = sheet;
    sprite_copy_text(anim->name, sizeof(anim->name), desc->name);
    anim->frame_count = desc->frame_count;
    anim->loop = desc->loop;
    for (int i = 0; i < desc->frame_count; ++i) {
        anim->frames[i] = desc->frames[i];
        float duration = desc->durations[i];
        if (!isfinite(duration) || duration <= 0.0f)
            duration = 0.1f;
        anim->durations[i] = duration;
    }
    int event_count = desc->event_count;
    if (event_count < 0)
        event_count = 0;
    if (event_count > CE_SPRITE_MAX_EVENTS)
        event_count = CE_SPRITE_MAX_EVENTS;
    for (int i = 0; i < event_count; ++i) {
        int clip_frame = desc->events[i].clip_frame;
        if (clip_frame < 0 || clip_frame >= desc->frame_count)
            continue;
        ce_sprite_event *event = &anim->events[anim->event_count++];
        sprite_copy_text(event->name, sizeof(event->name), desc->events[i].name);
        event->clip_frame = clip_frame;
    }
    return anim;
}

void ce_sprite_anim_destroy(ce_sprite_anim *anim)
{
    free(anim);
}

const char *ce_sprite_anim_name(const ce_sprite_anim *anim)
{
    return anim != NULL ? anim->name : NULL;
}

int ce_sprite_anim_frame_count(const ce_sprite_anim *anim)
{
    return anim != NULL ? anim->frame_count : 0;
}

float ce_sprite_anim_duration(const ce_sprite_anim *anim)
{
    if (anim == NULL)
        return 0.0f;
    float total = 0.0f;
    for (int i = 0; i < anim->frame_count; ++i)
        total += anim->durations[i];
    return total;
}

bool ce_sprite_anim_loops(const ce_sprite_anim *anim)
{
    return anim != NULL && anim->loop;
}

int ce_sprite_anim_event_count(const ce_sprite_anim *anim)
{
    return anim != NULL ? anim->event_count : 0;
}

bool ce_sprite_anim_event_at(const ce_sprite_anim *anim, int index,
                             ce_sprite_event *out_event)
{
    if (anim == NULL || index < 0 || index >= anim->event_count)
        return false;
    if (out_event != NULL)
        *out_event = anim->events[index];
    return true;
}

ce_sprite_player *ce_sprite_player_create(const ce_sprite_anim *anim)
{
    ce_sprite_player *player = (ce_sprite_player *)calloc(1, sizeof(ce_sprite_player));
    if (player == NULL)
        return NULL;
    player->anim = anim;
    player->speed = 1.0f;
    return player;
}

void ce_sprite_player_destroy(ce_sprite_player *player)
{
    free(player);
}

bool ce_sprite_player_set_anim(ce_sprite_player *player, const ce_sprite_anim *anim)
{
    if (player == NULL || anim == NULL)
        return false;
    player->anim = anim;
    player->clip_frame = 0;
    player->time = 0.0f;
    player->playing = false;
    player->finished = false;
    return true;
}

void ce_sprite_player_play(ce_sprite_player *player)
{
    if (player == NULL || player->anim == NULL)
        return;
    player->clip_frame = 0;
    player->time = 0.0f;
    player->playing = true;
    player->finished = false;
}

void ce_sprite_player_pause(ce_sprite_player *player)
{
    if (player == NULL)
        return;
    player->playing = false;
}

void ce_sprite_player_resume(ce_sprite_player *player)
{
    if (player == NULL || player->anim == NULL || player->finished)
        return;
    player->playing = true;
}

void ce_sprite_player_stop(ce_sprite_player *player)
{
    if (player == NULL)
        return;
    player->clip_frame = 0;
    player->time = 0.0f;
    player->playing = false;
    player->finished = false;
}

bool ce_sprite_player_seek(ce_sprite_player *player, float seconds)
{
    if (player == NULL || player->anim == NULL || !isfinite(seconds) || seconds < 0.0f)
        return false;
    const ce_sprite_anim *anim = player->anim;
    float duration = ce_sprite_anim_duration(anim);
    if (seconds > duration)
        seconds = duration;
    player->time = seconds;
    if (seconds >= duration) {
        player->clip_frame = anim->frame_count - 1;
        if (!anim->loop) {
            player->finished = true;
            player->playing = false;
        } else {
            player->finished = false;
        }
        return true;
    }
    float start = 0.0f;
    int clip_frame = anim->frame_count - 1;
    for (int i = 0; i < anim->frame_count; ++i) {
        float end = start + anim->durations[i];
        if (seconds < end) {
            clip_frame = i;
            break;
        }
        start = end;
    }
    player->clip_frame = clip_frame;
    player->finished = false;
    return true;
}

void ce_sprite_player_set_speed(ce_sprite_player *player, float speed)
{
    if (player == NULL)
        return;
    if (!isfinite(speed) || speed < 0.0f)
        speed = 0.0f;
    player->speed = speed;
}

float ce_sprite_player_speed(const ce_sprite_player *player)
{
    return player != NULL ? player->speed : 0.0f;
}

static float anim_frame_start(const ce_sprite_anim *anim, int clip_frame)
{
    float start = 0.0f;
    for (int i = 0; i < clip_frame && i < anim->frame_count; ++i)
        start += anim->durations[i];
    return start;
}

static void anim_fire_events(const ce_sprite_anim *anim, ce_sprite_player *player,
                             int clip_frame, ce_sprite_event_fn callback, void *user,
                             int *fired)
{
    for (int i = 0; i < anim->event_count; ++i) {
        if (anim->events[i].clip_frame != clip_frame)
            continue;
        if (callback != NULL)
            callback(player, anim->events[i].name, clip_frame, user);
        ++*fired;
    }
}

int ce_sprite_player_update(ce_sprite_player *player, float dt, ce_sprite_event_fn callback,
                            void *user)
{
    if (player == NULL || player->anim == NULL || player->playing == false)
        return 0;
    if (!isfinite(dt) || dt <= 0.0f || !isfinite(player->speed) ||
        player->speed <= 0.0f)
        return 0;
    const ce_sprite_anim *anim = player->anim;
    float duration = ce_sprite_anim_duration(anim);
    if (duration <= 0.0f) {
        player->playing = false;
        player->finished = true;
        return 0;
    }
    double remaining = (double)dt * (double)player->speed;
    float t = player->time;
    int clip_frame = player->clip_frame;
    int fired = 0;
    int guard = 0;
    while (remaining > 0.0 && guard < 1000000) {
        ++guard;
        float start = anim_frame_start(anim, clip_frame);
        float end = start + anim->durations[clip_frame];
        if (t < start)
            t = start;
        double need = (double)end - (double)t;
        if (need < 0.0)
            need = 0.0;
        if (remaining < need) {
            t += (float)remaining;
            remaining = 0.0;
            break;
        }
        remaining -= need;
        int next = clip_frame + 1;
        if (next >= anim->frame_count) {
            if (!anim->loop) {
                t = duration;
                clip_frame = anim->frame_count - 1;
                player->playing = false;
                player->finished = true;
                remaining = 0.0;
                break;
            }
            next = 0;
            t = 0.0f;
        } else {
            t = end;
        }
        clip_frame = next;
        anim_fire_events(anim, player, clip_frame, callback, user, &fired);
    }
    player->time = t;
    player->clip_frame = clip_frame;
    return fired;
}

int ce_sprite_player_frame(const ce_sprite_player *player)
{
    if (player == NULL || player->anim == NULL)
        return -1;
    return player->anim->frames[player->clip_frame];
}

int ce_sprite_player_clip_frame(const ce_sprite_player *player)
{
    if (player == NULL || player->anim == NULL)
        return -1;
    return player->clip_frame;
}

float ce_sprite_player_time(const ce_sprite_player *player)
{
    return player != NULL ? player->time : 0.0f;
}

float ce_sprite_player_duration(const ce_sprite_player *player)
{
    if (player == NULL || player->anim == NULL)
        return 0.0f;
    return ce_sprite_anim_duration(player->anim);
}

bool ce_sprite_player_playing(const ce_sprite_player *player)
{
    return player != NULL && player->playing;
}

bool ce_sprite_player_finished(const ce_sprite_player *player)
{
    return player != NULL && player->finished;
}

bool ce_sprite_player_uv(const ce_sprite_player *player, float *u0, float *v0,
                         float *u1, float *v1)
{
    if (player == NULL || player->anim == NULL || player->anim->sheet == NULL)
        return false;
    int frame = ce_sprite_player_frame(player);
    if (frame < 0)
        return false;
    return ce_sprite_sheet_frame_uv(player->anim->sheet, frame, u0, v0, u1, v1);
}
