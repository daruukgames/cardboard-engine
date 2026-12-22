/* Cardboard Tanks - presentation: 3D diorama, effects, HUD and sound.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TANKS_VIEW_H
#define TANKS_VIEW_H

#include "sim.h"

typedef struct view view;

view *view_create(void);
void view_destroy(view *v);
/* Advances effects by one sim tick, reacting to the world's events. */
void view_tick(view *v, const world *w);
void view_draw(view *v, const world *w, int width, int height);
/* Where the mouse points on the arena floor. */
ce_v2 view_pick(const view *v, float px, float py, int width, int height);

typedef struct sound sound;

sound *sound_create(void);
void sound_destroy(sound *s);
void sound_tick(sound *s, const world *w);
ce_audio_mixer *sound_mixer(sound *s);

#endif
