/* Cardboard Tanks - game rules and AI.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim.h"

#include <math.h>
#include <string.h>

#define TANK_RADIUS 0.42f
#define SHELL_HIT 0.46f
#define MUZZLE 0.72f
#define BLAST 1.75f
#define MINE_FUSE 6.0f
#define MINE_ARM 0.8f

const tank_spec TANK_SPECS[TANK_KINDS] = {
    /*               name      colour                          spd  shell  cd   err   dist sh b m bank */
    [TANK_PLAYER] = {"BLUE",   {0.16f, 0.42f, 0.86f, 1}, 2.7f, 5.0f, 0.55f, 0.01f, 6.5f, 5, 1, 2, true},
    [TANK_BROWN]  = {"BROWN",  {0.50f, 0.32f, 0.17f, 1}, 0.0f, 4.4f, 2.40f, 0.09f, 0.0f, 1, 1, 0, false},
    [TANK_ASH]    = {"ASH",    {0.42f, 0.43f, 0.46f, 1}, 1.5f, 4.4f, 1.90f, 0.08f, 6.0f, 1, 1, 0, false},
    [TANK_TEAL]   = {"TEAL",   {0.06f, 0.56f, 0.52f, 1}, 1.5f, 8.5f, 2.40f, 0.05f, 9.0f, 1, 0, 0, false},
    [TANK_YELLOW] = {"YELLOW", {0.93f, 0.70f, 0.10f, 1}, 2.4f, 4.4f, 2.20f, 0.10f, 5.0f, 1, 1, 3, false},
    [TANK_RED]    = {"RED",    {0.80f, 0.17f, 0.14f, 1}, 1.8f, 4.6f, 0.95f, 0.10f, 7.0f, 3, 1, 0, false},
    [TANK_GREEN]  = {"GREEN",  {0.24f, 0.56f, 0.18f, 1}, 0.0f, 8.0f, 2.60f, 0.02f, 0.0f, 2, 2, 0, true},
};

/* '#' box, 'c' corrugated crate (mines break it), 'o' hole, letters = tanks. */
static const char *MISSIONS[][GRID_H] = {
    {
        "......................",
        "......................",
        "......................",
        "......####............",
        "..............#.......",
        "..............#...B...",
        "..............#.......",
        "..P.....#.....#.......",
        "........#.............",
        "........#.........A...",
        "........#.............",
        "............####......",
        "......................",
        "......................",
        "......................",
    },
    {
        "......................",
        "...................A..",
        "......................",
        ".....#c##.....##c#....",
        ".....#...........#....",
        ".....#...........#....",
        "......................",
        "..P.......#cc#.....T..",
        "......................",
        ".....#...........#....",
        ".....#...........#....",
        ".....##c#.....#c##....",
        "......................",
        "...................A..",
        "......................",
    },
    {
        "......................",
        "..................G...",
        "......................",
        "....oo......####......",
        "....oo................",
        "...........o..........",
        "......##...o.....#.Y..",
        ".P....##...o.....#....",
        "......##...o.....#....",
        "...........o..........",
        "....oo................",
        "....oo......#cc#......",
        "......................",
        "..................R...",
        "......................",
    },
    {
        "......................",
        "..R................T..",
        "......................",
        "......#c#......#c#....",
        "......#..........#....",
        "......................",
        "..........oo..........",
        "...###..........###...",
        "..........oo..........",
        "......................",
        "......#..........#....",
        "......#c#......#c#....",
        "......................",
        "..P................R..",
        "...........Y..........",
    },
};

int mission_count(void) { return CE_ARRAY_COUNT(MISSIONS); }

/* ---- small helpers ------------------------------------------------------ */

static ce_v2 add(ce_v2 a, ce_v2 b) { return ce_v2_make(a.x + b.x, a.y + b.y); }
static ce_v2 sub(ce_v2 a, ce_v2 b) { return ce_v2_make(a.x - b.x, a.y - b.y); }
static ce_v2 mul(ce_v2 a, float s) { return ce_v2_make(a.x * s, a.y * s); }
static float len(ce_v2 a) { return sqrtf(a.x * a.x + a.y * a.y); }
static float dist(ce_v2 a, ce_v2 b) { return len(sub(a, b)); }
static ce_v2 dir(float angle) { return ce_v2_make(cosf(angle), sinf(angle)); }
static float angle_to(ce_v2 from, ce_v2 to) { return atan2f(to.y - from.y, to.x - from.x); }

static float wrap(float a)
{
    while (a > CE_PI) a -= 2.0f * CE_PI;
    while (a < -CE_PI) a += 2.0f * CE_PI;
    return a;
}

static float turn_toward(float from, float to, float step)
{
    return wrap(from + ce_clampf(wrap(to - from), -step, step));
}

ce_v2 cell_center(int x, int y)
{
    return ce_v2_make((float)x + 0.5f - GRID_W * 0.5f, (float)y + 0.5f - GRID_H * 0.5f);
}

static bool to_cell(ce_v2 p, int *x, int *y)
{
    *x = (int)floorf(p.x + GRID_W * 0.5f);
    *y = (int)floorf(p.y + GRID_H * 0.5f);
    return *x >= 0 && *y >= 0 && *x < GRID_W && *y < GRID_H;
}

cell_kind cell_at(const world *w, ce_v2 p)
{
    int x, y;
    return to_cell(p, &x, &y) ? (cell_kind)w->cells[y][x] : CELL_WALL;
}

static bool stops_shell(const world *w, ce_v2 p)
{
    cell_kind c = cell_at(w, p);
    return c == CELL_WALL || c == CELL_CORK;
}

static void emit(world *w, event_kind kind, ce_v2 pos, float angle, int index)
{
    if (w->event_count < MAX_EVENTS)
        w->events[w->event_count++] = (event){kind, pos, angle, index};
}

static void enter(world *w, stage_kind stage)
{
    w->stage = stage;
    w->stage_time = 0.0f;
}

int world_enemies_left(const world *w)
{
    int n = 0;
    for (int i = 1; i < w->tank_count; ++i)
        n += w->tanks[i].alive;
    return n;
}

/* ---- missions ----------------------------------------------------------- */

static void refresh_nav(world *w)
{
    for (int y = 0; y < GRID_H; ++y)
        for (int x = 0; x < GRID_W; ++x)
            ce_navgrid_set_walkable(w->nav, x, y, w->cells[y][x] == CELL_FLOOR);
}

static tank_kind kind_from_letter(char c)
{
    static const char LETTERS[] = "PBATYRG";
    const char *hit = strchr(LETTERS, c);
    return hit != NULL ? (tank_kind)(hit - LETTERS) : TANK_KINDS;
}

static void add_tank(world *w, int slot, tank_kind kind, ce_v2 pos)
{
    tank *t = &w->tanks[slot];
    memset(t, 0, sizeof(*t));
    t->alive = true;
    t->kind = kind;
    t->pos = t->aim_point = pos;
    t->heading = t->aim = pos.x < 0.0f ? 0.0f : CE_PI;
    t->fire_timer = slot == 0 ? 0.0f : ce_rng_range(&w->rng, 1.0f, 2.2f);
    t->mine_timer = ce_rng_range(&w->rng, 2.0f, 4.0f);
    if (slot == 0 && !w->autopilot)
        t->mine_timer = 0.0f;
}

static void load_mission(world *w, bool retry)
{
    bool was_dead[MAX_TANKS];
    for (int i = 0; i < MAX_TANKS; ++i)
        was_dead[i] = retry && i > 0 && !w->tanks[i].alive;
    memset(w->shells, 0, sizeof(w->shells));
    memset(w->mines, 0, sizeof(w->mines));
    w->tank_count = 1;
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            char c = MISSIONS[w->mission][y][x];
            w->cells[y][x] = c == '#' ? CELL_WALL : c == 'c' ? CELL_CORK
                           : c == 'o' ? CELL_HOLE : CELL_FLOOR;
            tank_kind kind = c == '.' ? TANK_KINDS : kind_from_letter(c);
            if (kind == TANK_KINDS)
                continue;
            int slot = kind == TANK_PLAYER ? 0 : w->tank_count++;
            add_tank(w, slot, kind, cell_center(x, y));
            /* A retry keeps the tanks that were already beaten out of play. */
            w->tanks[slot].alive = !was_dead[slot];
        }
    }
    refresh_nav(w);
    enter(w, STAGE_BRIEFING);
    emit(w, EV_MISSION, ce_v2_make(0, 0), 0, w->mission);
}

void world_init(world *w, uint64_t seed, bool autopilot)
{
    memset(w, 0, sizeof(*w));
    w->rng = ce_rng_create(seed);
    w->autopilot = autopilot;
    w->lives = 3;
    ce_nav_settings nav = ce_nav_settings_default();
    nav.width = GRID_W;
    nav.height = GRID_H;
    nav.cell_size = 1.0f;
    nav.origin = ce_v2_make(-GRID_W * 0.5f, -GRID_H * 0.5f);
    w->nav = ce_navgrid_create_ex(&nav);
    load_mission(w, false);
    enter(w, STAGE_TITLE);
}

/* ---- shells and mines --------------------------------------------------- */

/* Moves a point one step and reflects it off boxes. Returns true on a bounce. */
static bool step_shell(const world *w, ce_v2 *pos, ce_v2 *vel, float dt)
{
    bool bounced = false;
    ce_v2 next = ce_v2_make(pos->x + vel->x * dt, pos->y);
    if (stops_shell(w, next)) {
        vel->x = -vel->x;
        bounced = true;
    } else {
        pos->x = next.x;
    }
    next = ce_v2_make(pos->x, pos->y + vel->y * dt);
    if (stops_shell(w, next)) {
        vel->y = -vel->y;
        bounced = true;
    } else {
        pos->y = next.y;
    }
    return bounced;
}

static int shells_out(const world *w, int owner)
{
    int n = 0;
    for (int i = 0; i < MAX_SHELLS; ++i)
        n += w->shells[i].alive && w->shells[i].owner == owner;
    return n;
}

static int mines_out(const world *w, int owner)
{
    int n = 0;
    for (int i = 0; i < MAX_MINES; ++i)
        n += w->mines[i].alive && w->mines[i].owner == owner;
    return n;
}

static bool can_fire(const world *w, int index)
{
    const tank *t = &w->tanks[index];
    ce_v2 d = dir(t->aim);
    return t->fire_timer <= 0.0f &&
           shells_out(w, index) < TANK_SPECS[t->kind].max_shells &&
           !stops_shell(w, add(t->pos, mul(d, MUZZLE))) &&
           !stops_shell(w, add(t->pos, mul(d, MUZZLE * 0.5f)));
}

static void fire(world *w, int index)
{
    tank *t = &w->tanks[index];
    const tank_spec *spec = &TANK_SPECS[t->kind];
    if (!can_fire(w, index))
        return;
    for (int i = 0; i < MAX_SHELLS; ++i) {
        shell *s = &w->shells[i];
        if (s->alive)
            continue;
        ce_v2 d = dir(t->aim);
        *s = (shell){.alive = true, .rocket = spec->shell_speed > 6.0f, .owner = index,
                     .bounces = spec->bounces, .pos = add(t->pos, mul(d, MUZZLE)),
                     .vel = mul(d, spec->shell_speed)};
        t->recoil = 1.0f;
        t->fire_timer = index == 0 ? (w->autopilot ? 0.38f : 0.15f)
                                   : spec->cooldown * ce_rng_range(&w->rng, 0.7f, 1.3f);
        t->error = ce_rng_range(&w->rng, -spec->aim_error, spec->aim_error);
        emit(w, s->rocket ? EV_ROCKET : EV_FIRE, s->pos, t->aim, index);
        return;
    }
}

static void lay_mine(world *w, int index)
{
    tank *t = &w->tanks[index];
    if (t->mine_timer > 0.0f || mines_out(w, index) >= TANK_SPECS[t->kind].max_mines)
        return;
    for (int i = 0; i < MAX_MINES; ++i) {
        if (w->mines[i].alive)
            continue;
        w->mines[i] = (mine){.alive = true, .owner = index, .pos = t->pos, .fuse = MINE_FUSE};
        t->mine_timer = index == 0 ? 0.6f : ce_rng_range(&w->rng, 3.5f, 6.0f);
        emit(w, EV_MINE_LAID, t->pos, 0, index);
        return;
    }
}

static void kill_tank(world *w, int index)
{
    tank *t = &w->tanks[index];
    if (!t->alive || w->stage != STAGE_PLAY)
        return;
    t->alive = false;
    t->vel = ce_v2_make(0, 0);
    ++w->kills[t->kind];
    emit(w, EV_TANK_BOOM, t->pos, t->heading, index);
}

static void pop_shell(world *w, shell *s)
{
    s->alive = false;
    emit(w, EV_SHELL_POP, s->pos, atan2f(s->vel.y, s->vel.x), s->owner);
}

static void detonate(world *w, mine *m)
{
    m->alive = false; /* cleared first so chain reactions terminate */
    emit(w, EV_MINE_BOOM, m->pos, 0, m->owner);
    for (int i = 0; i < w->tank_count; ++i)
        if (dist(w->tanks[i].pos, m->pos) < BLAST)
            kill_tank(w, i);
    for (int i = 0; i < MAX_SHELLS; ++i)
        if (w->shells[i].alive && dist(w->shells[i].pos, m->pos) < BLAST)
            pop_shell(w, &w->shells[i]);
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (w->cells[y][x] != CELL_CORK || dist(cell_center(x, y), m->pos) > BLAST + 0.3f)
                continue;
            w->cells[y][x] = CELL_FLOOR;
            emit(w, EV_CORK_BREAK, cell_center(x, y), 0, y * GRID_W + x);
        }
    }
    refresh_nav(w);
    for (int i = 0; i < MAX_MINES; ++i)
        if (w->mines[i].alive && dist(w->mines[i].pos, m->pos) < BLAST)
            detonate(w, &w->mines[i]);
}

static void update_shells(world *w)
{
    for (int i = 0; i < MAX_SHELLS; ++i) {
        shell *s = &w->shells[i];
        if (!s->alive)
            continue;
        s->age += TICK;
        if (step_shell(w, &s->pos, &s->vel, TICK)) {
            if (s->bounces-- <= 0) {
                pop_shell(w, s);
                continue;
            }
            emit(w, EV_BOUNCE, s->pos, atan2f(s->vel.y, s->vel.x), s->owner);
        }
        for (int k = 0; k < w->tank_count && s->alive; ++k) {
            if (w->tanks[k].alive && dist(w->tanks[k].pos, s->pos) < SHELL_HIT) {
                pop_shell(w, s);
                kill_tank(w, k);
            }
        }
        for (int k = i + 1; k < MAX_SHELLS && s->alive; ++k) {
            if (w->shells[k].alive && dist(w->shells[k].pos, s->pos) < 0.26f) {
                pop_shell(w, s);
                pop_shell(w, &w->shells[k]);
            }
        }
        for (int k = 0; k < MAX_MINES && s->alive; ++k) {
            if (w->mines[k].alive && dist(w->mines[k].pos, s->pos) < 0.32f) {
                pop_shell(w, s);
                detonate(w, &w->mines[k]);
            }
        }
    }
}

static void update_mines(world *w)
{
    for (int i = 0; i < MAX_MINES; ++i) {
        mine *m = &w->mines[i];
        if (!m->alive)
            continue;
        m->age += TICK;
        m->fuse -= TICK;
        /* A rival rolling close trips a short, visible countdown. */
        for (int k = 0; k < w->tank_count; ++k) {
            bool rival = (k == 0) != (m->owner == 0);
            if (rival && w->tanks[k].alive && m->age > MINE_ARM &&
                dist(w->tanks[k].pos, m->pos) < 1.2f)
                m->fuse = ce_minf(m->fuse, 0.35f);
        }
        if (m->fuse <= 0.0f)
            detonate(w, m);
    }
}

/* ---- driving ------------------------------------------------------------ */

static bool blocks_tank(const world *w, ce_v2 p) { return cell_at(w, p) != CELL_FLOOR; }

static void drive(world *w, tank *t, ce_v2 wish)
{
    const tank_spec *spec = &TANK_SPECS[t->kind];
    float amount = ce_minf(len(wish), 1.0f);
    t->vel = ce_v2_make(0, 0);
    if (amount > 0.05f && spec->speed > 0.0f) {
        float want = atan2f(wish.y, wish.x);
        float gear = 1.0f;
        if (fabsf(wrap(want - t->heading)) > CE_PI * 0.55f) { /* closer in reverse */
            want = wrap(want + CE_PI);
            gear = -1.0f;
        }
        t->heading = turn_toward(t->heading, want, 6.5f * TICK);
        float grip = ce_maxf(0.0f, cosf(wrap(want - t->heading)));
        t->vel = mul(dir(t->heading), gear * amount * spec->speed * grip * grip);
    }
    ce_v2 before = t->pos;
    t->pos = add(t->pos, mul(t->vel, TICK));

    /* Push the tank's circle out of any blocked cell it overlaps. */
    int cx, cy;
    to_cell(t->pos, &cx, &cy);
    for (int y = cy - 1; y <= cy + 1; ++y) {
        for (int x = cx - 1; x <= cx + 1; ++x) {
            ce_v2 c = cell_center(x, y);
            if (!blocks_tank(w, c))
                continue;
            ce_v2 near = ce_v2_make(ce_clampf(t->pos.x, c.x - 0.5f, c.x + 0.5f),
                                    ce_clampf(t->pos.y, c.y - 0.5f, c.y + 0.5f));
            ce_v2 away = sub(t->pos, near);
            float d = len(away);
            if (d < TANK_RADIUS && d > 1e-4f)
                t->pos = add(t->pos, mul(away, (TANK_RADIUS - d) / d));
        }
    }
    for (int i = 0; i < w->tank_count; ++i) {
        tank *o = &w->tanks[i];
        ce_v2 away = sub(t->pos, o->pos);
        float d = len(away);
        if (o != t && o->alive && d < TANK_RADIUS * 2.1f && d > 1e-4f)
            t->pos = add(t->pos, mul(away, (TANK_RADIUS * 2.1f - d) / d));
    }
    if (blocks_tank(w, t->pos))
        t->pos = before;
    t->vel = mul(sub(t->pos, before), 1.0f / TICK);
}

/* ---- AI ----------------------------------------------------------------- */

/* Follows a hypothetical shell. True when it reaches `target` before it runs
 * out of bounces or passes a tank on the shooter's side (or the shooter). */
static bool trace_shot(const world *w, int index, float angle, ce_v2 target)
{
    const tank *t = &w->tanks[index];
    const tank_spec *spec = &TANK_SPECS[t->kind];
    ce_v2 pos = add(t->pos, mul(dir(angle), MUZZLE));
    ce_v2 vel = dir(angle);
    int bounces = spec->bounces;
    if (stops_shell(w, pos))
        return false;
    for (float travelled = 0.0f; travelled < 26.0f; travelled += 0.1f) {
        if (step_shell(w, &pos, &vel, 0.1f) && bounces-- <= 0)
            return false;
        if (dist(pos, target) < 0.36f)
            return true;
        for (int i = index == 0 ? 0 : 1; i < (index == 0 ? 1 : w->tank_count); ++i)
            if (w->tanks[i].alive && dist(pos, w->tanks[i].pos) < 0.62f &&
                (i != index || travelled > 0.6f))
                return false;
    }
    return false;
}

static ce_v2 lead(const tank *t, const tank *target)
{
    ce_v2 p = target->pos;
    for (int i = 0; i < 3; ++i)
        p = add(target->pos, mul(target->vel, dist(t->pos, p) / TANK_SPECS[t->kind].shell_speed));
    return p;
}

/* Finds the most urgent shell that will pass through this tank. */
static bool find_threat(const world *w, int index, float horizon, ce_v2 *dodge,
                        ce_v2 *shell_pos, float *when)
{
    const tank *t = &w->tanks[index];
    float best = horizon;
    bool found = false;
    for (int i = 0; i < MAX_SHELLS; ++i) {
        const shell *s = &w->shells[i];
        if (!s->alive || (s->owner == index && s->age < 0.25f))
            continue;
        ce_v2 pos = s->pos, vel = s->vel;
        int bounces = s->bounces;
        const float step = 0.04f;
        for (float time = 0.0f; time < best; time += step) {
            if (step_shell(w, &pos, &vel, step) && bounces-- <= 0)
                break;
            ce_v2 off = sub(t->pos, pos);
            if (len(off) > 0.80f)
                continue;
            float side = vel.x * off.y - vel.y * off.x >= 0.0f ? 1.0f : -1.0f;
            ce_v2 out = mul(ce_v2_make(-vel.y, vel.x), side / len(vel));
            if (blocks_tank(w, add(t->pos, mul(out, 0.85f))))
                out = mul(out, -1.0f);
            *dodge = out;
            *shell_pos = s->pos;
            *when = best = time;
            found = true;
            break;
        }
    }
    return found;
}

static bool flee_mines(const world *w, const tank *t, ce_v2 *out)
{
    for (int i = 0; i < MAX_MINES; ++i) {
        const mine *m = &w->mines[i];
        float d = dist(t->pos, m->pos);
        if (!m->alive || d > BLAST + 0.7f)
            continue;
        /* Take the open neighbouring direction that gets furthest away. */
        float best = -1.0f;
        for (int k = 0; k < 16; ++k) {
            ce_v2 step = dir((float)k * CE_PI / 8.0f);
            ce_v2 probe = add(t->pos, mul(step, 0.9f));
            if (blocks_tank(w, probe) || blocks_tank(w, add(t->pos, mul(step, 0.5f))))
                continue;
            float score = dist(probe, m->pos);
            if (score > best) {
                best = score;
                *out = step;
            }
        }
        return best > 0.0f;
    }
    return false;
}

/* Picks a nearby spot with a good view of the target and plans a route. */
static void choose_route(world *w, int index, ce_v2 target)
{
    tank *t = &w->tanks[index];
    const tank_spec *spec = &TANK_SPECS[t->kind];
    float best = -1e9f;
    ce_v2 goal = t->pos;
    for (int i = 0; i < 14; ++i) {
        int x = ce_rng_int(&w->rng, 0, GRID_W - 1), y = ce_rng_int(&w->rng, 0, GRID_H - 1);
        ce_v2 p = cell_center(x, y);
        if (w->cells[y][x] != CELL_FLOOR)
            continue;
        float score = -fabsf(dist(p, target) - spec->keep_distance) - 0.35f * dist(p, t->pos);
        if (ce_navgrid_line_of_sight(w->nav, p, target))
            score += index == 0 ? 3.0f : 1.5f;
        for (int k = 0; k < MAX_MINES; ++k)
            if (w->mines[k].alive && dist(w->mines[k].pos, p) < 2.5f)
                score -= 20.0f;
        if (score > best) {
            best = score;
            goal = p;
        }
    }
    int count = ce_navgrid_find_path(w->nav, t->pos, goal, t->path, MAX_PATH);
    t->path_count = count < 0 ? 0 : count > MAX_PATH ? MAX_PATH : count;
    t->path_index = 1; /* 0 is the cell we are standing in */
}

static ce_v2 follow_route(tank *t)
{
    while (t->path_index < t->path_count && dist(t->pos, t->path[t->path_index]) < 0.3f)
        ++t->path_index;
    if (t->path_index >= t->path_count)
        return ce_v2_make(0, 0);
    ce_v2 d = sub(t->path[t->path_index], t->pos);
    return mul(d, 1.0f / ce_maxf(len(d), 1e-4f));
}

static bool near_cork(const world *w, ce_v2 p)
{
    return cell_at(w, add(p, ce_v2_make(1, 0))) == CELL_CORK ||
           cell_at(w, add(p, ce_v2_make(-1, 0))) == CELL_CORK ||
           cell_at(w, add(p, ce_v2_make(0, 1))) == CELL_CORK ||
           cell_at(w, add(p, ce_v2_make(0, -1))) == CELL_CORK;
}

static command think(world *w, int index)
{
    tank *t = &w->tanks[index];
    const tank_spec *spec = &TANK_SPECS[t->kind];
    command cmd = {.aim_at = t->aim_point};

    int target = 0;
    if (index == 0) {
        float best = 1e9f;
        for (int i = 1; i < w->tank_count; ++i) {
            float d = dist(w->tanks[i].pos, t->pos);
            if (w->tanks[i].alive && d < best) {
                best = d;
                target = i;
            }
        }
    }
    const tank *foe = &w->tanks[target];
    if (target == index || !foe->alive)
        return cmd;

    /* Aim: straight shot, else a remembered bank shot, else just track. */
    ce_v2 at = lead(t, foe);
    float angle = angle_to(t->pos, at);
    bool shot = trace_shot(w, index, angle, at);
    t->bank_timer -= TICK;
    if (!shot && spec->banks) {
        for (int i = 0; i < 6 && t->bank_timer <= 0.0f; ++i) {
            float guess = ce_rng_range(&w->rng, -CE_PI, CE_PI);
            if (trace_shot(w, index, guess, foe->pos)) {
                t->bank_angle = guess;
                t->bank_timer = 0.7f;
            }
        }
        if (t->bank_timer > 0.0f) {
            angle = t->bank_angle;
            shot = trace_shot(w, index, angle, foe->pos);
        }
    }
    float reach = ce_clampf(dist(t->pos, at), 2.0f, 7.0f);

    ce_v2 dodge, incoming;
    float when = 0.0f;
    bool threat = find_threat(w, index, index == 0 ? 1.3f : 0.6f, &dodge, &incoming, &when);
    if (index == 0 && threat && dist(incoming, t->pos) < 5.0f) {
        /* The autopilot shoots incoming shells out of the air. */
        angle = angle_to(t->pos, incoming);
        reach = dist(t->pos, incoming);
        shot = true;
    }
    cmd.aim_at = add(t->pos, mul(dir(angle + t->error), reach));
    cmd.fire = shot && fabsf(wrap(angle + t->error - t->aim)) < 0.035f;

    /* Move: survive first, then take up a firing position. */
    t->think_timer -= TICK;
    if (t->think_timer <= 0.0f || t->path_index >= t->path_count) {
        if (t->think_timer <= 0.0f)
            t->think_timer = ce_rng_range(&w->rng, 1.2f, 2.2f);
        choose_route(w, index, foe->pos);
    }
    if (threat)
        cmd.move = dodge;
    else if (!flee_mines(w, t, &cmd.move))
        cmd.move = follow_route(t);
    if (!threat && spec->max_mines > 0 && w->stage_time > 1.5f)
        cmd.lay_mine = near_cork(w, t->pos) ||
                       (t->kind == TANK_YELLOW && dist(t->pos, foe->pos) < 9.0f);
    return cmd;
}

/* ---- tick --------------------------------------------------------------- */

static void apply(world *w, int index, const command *cmd)
{
    tank *t = &w->tanks[index];
    t->fire_timer -= TICK;
    t->mine_timer -= TICK;
    drive(w, t, cmd->move);
    t->aim_point = cmd->aim_at;
    if (dist(cmd->aim_at, t->pos) > 0.05f) {
        float want = angle_to(t->pos, cmd->aim_at);
        bool human = index == 0 && !w->autopilot;
        float rate = human ? 40.0f : index == 0 ? 9.0f : 3.2f;
        t->aim = turn_toward(t->aim, want, rate * TICK);
    }
    if (cmd->fire)
        fire(w, index);
    if (cmd->lay_mine)
        lay_mine(w, index);
}

static void play(world *w, const command *human)
{
    for (int i = 0; i < w->tank_count; ++i) {
        if (!w->tanks[i].alive)
            continue;
        command cmd = i == 0 && !w->autopilot ? *human : think(w, i);
        apply(w, i, &cmd);
    }
    update_shells(w);
    update_mines(w);

    if (!w->tanks[0].alive) {
        --w->lives;
        enter(w, STAGE_LOST);
        emit(w, EV_LOST, w->tanks[0].pos, 0, 0);
    } else if (world_enemies_left(w) == 0) {
        enter(w, STAGE_CLEARED);
        emit(w, EV_CLEARED, w->tanks[0].pos, 0, 0);
    }
}

void world_tick(world *w, const command *human)
{
    w->event_count = 0;
    w->stage_time += TICK;
    for (int i = 0; i < w->tank_count; ++i)
        w->tanks[i].recoil = ce_maxf(0.0f, w->tanks[i].recoil - TICK * 5.0f);

    bool go = human->confirm || (w->autopilot && w->stage_time > 3.6f);
    switch (w->stage) {
    case STAGE_TITLE:
        if (go) {
            enter(w, STAGE_BRIEFING);
            emit(w, EV_MISSION, ce_v2_make(0, 0), 0, w->mission);
        }
        break;
    case STAGE_BRIEFING:
        if (w->stage_time > 2.2f)
            enter(w, STAGE_READY);
        break;
    case STAGE_READY:
        if (w->stage_time > 1.0f) {
            enter(w, STAGE_PLAY);
            emit(w, EV_START, ce_v2_make(0, 0), 0, 0);
        }
        break;
    case STAGE_PLAY:
        play(w, human);
        break;
    case STAGE_CLEARED:
        if (w->stage_time > 2.4f) {
            if (w->mission + 1 < mission_count()) {
                ++w->mission;
                load_mission(w, false);
            } else {
                enter(w, STAGE_VICTORY);
            }
        }
        break;
    case STAGE_LOST:
        update_shells(w);
        if (w->stage_time > 2.4f) {
            if (w->lives > 0)
                load_mission(w, true);
            else
                enter(w, STAGE_GAME_OVER);
        }
        break;
    case STAGE_VICTORY:
    case STAGE_GAME_OVER:
        if (human->confirm) {
            ce_rng rng = w->rng;
            ce_navgrid *nav = w->nav;
            bool autopilot = w->autopilot;
            memset(w, 0, sizeof(*w));
            w->rng = rng;
            w->nav = nav;
            w->autopilot = autopilot;
            w->lives = 3;
            load_mission(w, false);
        }
        break;
    }
}
