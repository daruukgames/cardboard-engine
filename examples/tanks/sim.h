/* Cardboard Tanks - game rules and AI. No rendering, no audio.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TANKS_SIM_H
#define TANKS_SIM_H

#include "cardboard.h"

#define GRID_W 22
#define GRID_H 15
#define TICK (1.0f / 60.0f)
#define MAX_TANKS 10
#define MAX_SHELLS 48
#define MAX_MINES 12
#define MAX_EVENTS 64
#define MAX_PATH 64

typedef enum { CELL_FLOOR, CELL_WALL, CELL_CORK, CELL_HOLE } cell_kind;

typedef enum {
    TANK_PLAYER,
    TANK_BROWN,  /* sits still, slow single shots */
    TANK_ASH,    /* wanders, one ricochet */
    TANK_TEAL,   /* fast rockets, no ricochet */
    TANK_YELLOW, /* lays mines */
    TANK_RED,    /* rapid volleys */
    TANK_GREEN,  /* sits still, rockets that bank twice */
    TANK_KINDS
} tank_kind;

typedef struct {
    const char *name;
    ce_color color;
    float speed;        /* units per second, 0 = stationary */
    float shell_speed;
    float cooldown;     /* average seconds between shots */
    float aim_error;    /* radians */
    float keep_distance;
    int max_shells;
    int bounces;
    int max_mines;
    bool banks;         /* searches for ricochet shots */
} tank_spec;

extern const tank_spec TANK_SPECS[TANK_KINDS];

typedef struct {
    bool alive;
    tank_kind kind;
    ce_v2 pos, vel;     /* x = world X, y = world Z */
    float heading, aim; /* radians; 0 = +X, positive turns toward +Z */
    float recoil;
    float fire_timer, mine_timer;
    /* AI memory */
    float think_timer, bank_timer, bank_angle, error;
    ce_v2 path[MAX_PATH];
    int path_count, path_index;
    ce_v2 aim_point;    /* what it is aiming at, for the cursor */
} tank;

typedef struct {
    bool alive, rocket;
    int owner, bounces;
    ce_v2 pos, vel;
    float age;
} shell;

typedef struct {
    bool alive;
    int owner;
    ce_v2 pos;
    float fuse;
    float age;
} mine;

typedef enum {
    EV_MISSION, EV_FIRE, EV_ROCKET, EV_BOUNCE, EV_SHELL_POP, EV_TANK_BOOM,
    EV_MINE_LAID, EV_MINE_BOOM, EV_CORK_BREAK, EV_CLEARED, EV_LOST, EV_START
} event_kind;

typedef struct {
    event_kind kind;
    ce_v2 pos;
    float angle;
    int index; /* tank index or cell index */
} event;

typedef enum {
    STAGE_TITLE, STAGE_BRIEFING, STAGE_READY, STAGE_PLAY, STAGE_CLEARED,
    STAGE_LOST, STAGE_VICTORY, STAGE_GAME_OVER
} stage_kind;

/* What the human (or the autopilot) wants this tick. */
typedef struct {
    ce_v2 move;
    ce_v2 aim_at;
    bool fire, lay_mine, confirm;
} command;

typedef struct {
    stage_kind stage;
    float stage_time;
    int mission, lives;
    int kills[TANK_KINDS];
    unsigned char cells[GRID_H][GRID_W];
    tank tanks[MAX_TANKS]; /* tank 0 is the player */
    int tank_count;
    shell shells[MAX_SHELLS];
    mine mines[MAX_MINES];
    event events[MAX_EVENTS];
    int event_count;
    bool autopilot;
    ce_rng rng;
    ce_navgrid *nav;
} world;

void world_init(world *w, uint64_t seed, bool autopilot);
void world_tick(world *w, const command *cmd);
int world_enemies_left(const world *w);
int mission_count(void);
ce_v2 cell_center(int x, int y);
cell_kind cell_at(const world *w, ce_v2 p);

#endif
