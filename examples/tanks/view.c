/* Cardboard Tanks - 3D diorama, effects and HUD.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TRACKS 1400
#define MAX_PUFFS 260  /* per style */
#define MAX_PROPS 900
#define MAX_FLASHES 3

typedef enum { PUFF_SMOKE, PUFF_FIRE, PUFF_SOOT, PUFF_SCRAP, PUFF_STYLES } puff_style;

typedef struct {
    ce_v3 pos, vel, spin, angle;
    float age, life, size;
} puff;

typedef struct {
    ce_entity body, turret, barrel;
    ce_v2 last_track;
} tank_model;

struct view {
    ce_scene *scene;
    ce_renderer *renderer;
    ce_batcher *batcher;
    ce_mesh *box, *plane, *floor, *cylinder, *sphere, *cone, *ring, *track_mesh;
    ce_texture *kraft[3], *corrugated, *paper;
    ce_material wall, cork, tape, dark, table, arena, hole;

    ce_entity props[MAX_PROPS]; /* everything rebuilt per mission */
    int prop_count;
    ce_entity crates[GRID_H * GRID_W];
    tank_model tanks[MAX_TANKS];
    ce_entity shells[MAX_SHELLS], shell_tips[MAX_SHELLS];
    ce_entity mines[MAX_MINES];

    ce_mat4 tracks[MAX_TRACKS];
    int track_cursor;
    ce_instances *track_batch;
    puff puffs[PUFF_STYLES][MAX_PUFFS];
    int puff_cursor[PUFF_STYLES];
    ce_instances *puff_batch[PUFF_STYLES];

    ce_entity flashes[MAX_FLASHES];
    float flash_power[MAX_FLASHES];
    int flash_cursor;

    ce_camera camera;
    ce_camera_shake shake;
    ce_rng rng;
    float time;
};

static const ce_v3 HIDDEN = {0.0f, -0.6f, 0.0f}; /* parked just under the table */

static const ce_v3 TANK_SCALE = {1.16f, 1.16f, 1.16f};

static float rnd(view *v, float a, float b) { return ce_rng_range(&v->rng, a, b); }
static float yaw(float angle) { return -angle * CE_RAD_TO_DEG; }

/* ---- building blocks ---------------------------------------------------- */

static ce_material paint(ce_texture *texture, float r, float g, float b)
{
    ce_material m = ce_material_default();
    m.albedo = texture;
    m.tint = ce_v4_make(r, g, b, 1.0f);
    m.roughness = 0.85f;
    return m;
}

static ce_entity place(view *v, ce_entity parent, ce_mesh *mesh, const ce_material *material,
                       ce_v3 pos, ce_v3 rot, ce_v3 scale)
{
    ce_entity e = ce_scene_spawn(v->scene);
    if (ce_scene_alive(v->scene, parent))
        ce_scene_set_parent(v->scene, e, parent);
    ce_scene_set_transform(v->scene, e, pos, rot, scale);
    ce_scene_set_mesh(v->scene, e, mesh, material);
    return e;
}

static ce_entity prop(view *v, ce_mesh *mesh, const ce_material *material, ce_v3 pos,
                      ce_v3 rot, ce_v3 scale)
{
    ce_entity e = place(v, CE_ENTITY_INVALID, mesh, material, pos, rot, scale);
    if (v->prop_count < MAX_PROPS)
        v->props[v->prop_count++] = e;
    return e;
}

/* Off-white construction paper, so tints read as flat craft paint. */
static ce_texture *make_paper(void)
{
    enum { N = 128 };
    unsigned char *px = malloc(N * N * 4);
    ce_rng rng = ce_rng_create(5);
    for (int i = 0; i < N * N; ++i) {
        unsigned char shade = (unsigned char)ce_rng_int(&rng, 214, 255);
        px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = shade;
        px[i * 4 + 3] = 255;
    }
    ce_texture *t = ce_texture_create(px, N, N, true, true);
    free(px);
    return t;
}

static void build_tank(view *v, int index, const tank *t)
{
    tank_model *m = &v->tanks[index];
    ce_color c = TANK_SPECS[t->kind].color;
    ce_material hull = paint(v->paper, c.r, c.g, c.b);
    ce_material light = paint(v->paper, ce_minf(c.r * 1.25f + 0.05f, 1), ce_minf(c.g * 1.25f + 0.05f, 1),
                              ce_minf(c.b * 1.25f + 0.05f, 1));
    ce_v3 none = {0, 0, 0};
    ce_v3 at = ce_v3_make(t->pos.x, 0, t->pos.y);

    /* The body and turret roots are small tiles hidden under the hull. */
    m->body = prop(v, v->track_mesh, &v->dark, at, none, ce_v3_make(1, 1, 1));
    place(v, m->body, v->box, &hull, ce_v3_make(0, 0.27f, 0), none, ce_v3_make(0.74f, 0.24f, 0.46f));
    place(v, m->body, v->box, &light, ce_v3_make(0.38f, 0.23f, 0), ce_v3_make(0, 0, -28), ce_v3_make(0.12f, 0.22f, 0.44f));
    for (int side = -1; side <= 1; side += 2) {
        float z = 0.32f * (float)side;
        place(v, m->body, v->box, &v->dark, ce_v3_make(0, 0.16f, z), none, ce_v3_make(0.70f, 0.26f, 0.17f));
        for (int end = -1; end <= 1; end += 2)
            place(v, m->body, v->cylinder, &v->dark, ce_v3_make(0.35f * (float)end, 0.16f, z),
                  ce_v3_make(90, 0, 0), ce_v3_make(0.13f, 0.17f, 0.13f));
    }

    m->turret = prop(v, v->track_mesh, &v->dark, at, none, ce_v3_make(1, 1, 1));
    place(v, m->turret, v->cylinder, &light, ce_v3_make(0, 0.48f, 0), none, ce_v3_make(0.22f, 0.20f, 0.22f));
    place(v, m->turret, v->cylinder, &hull, ce_v3_make(-0.03f, 0.60f, 0), none, ce_v3_make(0.10f, 0.06f, 0.10f));
    m->barrel = place(v, m->turret, v->cylinder, &hull, ce_v3_make(0.40f, 0.48f, 0),
                      ce_v3_make(0, 0, 90), ce_v3_make(0.062f, 0.48f, 0.062f));
    place(v, m->barrel, v->cylinder, &light, ce_v3_make(0, -0.46f, 0), none, ce_v3_make(1.45f, 0.18f, 1.45f));
    m->last_track = t->pos;
}

static void clear_mission(view *v)
{
    for (int i = 0; i < v->prop_count; ++i)
        ce_scene_despawn_recursive(v->scene, v->props[i]);
    v->prop_count = 0;
    memset(v->puffs, 0, sizeof(v->puffs));
    for (int i = 0; i < MAX_TRACKS; ++i)
        v->tracks[i] = ce_mat4_multiply(ce_mat4_translate(HIDDEN), ce_mat4_scale(ce_v3_make(0.01f, 0.01f, 0.01f)));
}

static void build_mission(view *v, const world *w)
{
    clear_mission(v);
    ce_v3 none = {0, 0, 0};
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            ce_v2 c = cell_center(x, y);
            int cell = y * GRID_W + x;
            v->crates[cell] = CE_ENTITY_INVALID;
            if (w->cells[y][x] == CELL_WALL) {
                ce_material m = v->wall;
                float shade = rnd(v, 0.86f, 1.04f);
                m.albedo = v->kraft[ce_rng_int(&v->rng, 0, 2)];
                m.tint = ce_v4_make(shade, shade * 0.97f, shade * 0.92f, 1);
                float h = rnd(v, 0.92f, 1.02f), turn = rnd(v, -2.0f, 2.0f);
                bool across = ce_rng_chance(&v->rng, 0.5f);
                prop(v, v->box, &m, ce_v3_make(c.x, h * 0.5f, c.y), ce_v3_make(0, turn, 0),
                     ce_v3_make(0.97f, h, 0.97f));
                prop(v, v->box, &v->tape, ce_v3_make(c.x, h * 0.5f + 0.09f, c.y),
                     ce_v3_make(0, turn + (across ? 90.0f : 0.0f), 0), ce_v3_make(0.98f, h - 0.16f, 0.2f));
            } else if (w->cells[y][x] == CELL_CORK) {
                v->crates[cell] = prop(v, v->box, &v->cork, ce_v3_make(c.x, 0.38f, c.y),
                                       ce_v3_make(0, rnd(v, -4, 4), 0), ce_v3_make(0.92f, 0.76f, 0.92f));
            } else if (w->cells[y][x] == CELL_HOLE) {
                ce_entity h = prop(v, v->cylinder, &v->hole, ce_v3_make(c.x, 0.012f, c.y), none,
                                   ce_v3_make(0.41f, 0.012f, 0.41f));
                ce_scene_set_shadow_caster(v->scene, h, false);
                prop(v, v->ring, &v->arena, ce_v3_make(c.x, 0.015f, c.y), none, ce_v3_make(1, 0.6f, 1));
            }
        }
    }
    for (int i = 0; i < w->tank_count; ++i)
        if (w->tanks[i].alive)
            build_tank(v, i, &w->tanks[i]);
}

static void build_table(view *v)
{
    ce_v3 none = {0, 0, 0};
    ce_v3 one = {1, 1, 1};
    ce_entity table = place(v, CE_ENTITY_INVALID, v->plane, &v->table, ce_v3_make(0, -0.02f, 0), none,
                            ce_v3_make(90, 1, 90));
    ce_scene_set_shadow_caster(v->scene, table, false);
    ce_entity arena = place(v, CE_ENTITY_INVALID, v->floor, &v->arena, ce_v3_make(0, 0, 0), none, one);
    ce_scene_set_shadow_caster(v->scene, arena, false);

    /* Border: long folded strips. */
    ce_material strip = paint(v->corrugated, 0.86f, 0.70f, 0.50f);
    const float hw = GRID_W * 0.5f + 0.3f, hh = GRID_H * 0.5f + 0.3f;
    for (int s = -1; s <= 1; s += 2) {
        place(v, CE_ENTITY_INVALID, v->box, &strip, ce_v3_make(0, 0.3f, hh * (float)s), none,
              ce_v3_make(GRID_W + 1.2f, 0.6f, 0.58f));
        place(v, CE_ENTITY_INVALID, v->box, &strip, ce_v3_make(hw * (float)s, 0.3f, 0), none,
              ce_v3_make(0.58f, 0.6f, GRID_H));
    }

    /* Clutter around the arena: the rest of the craft table. */
    static const float BOXES[][6] = { /* x, z, size x, y, z, yaw */
        {-14.4f, -6.0f, 2.4f, 1.9f, 2.2f, 12}, {-14.1f, -5.8f, 1.3f, 3.0f, 1.2f, -16},
        {-15.6f, -1.8f, 1.8f, 1.2f, 2.6f, -8}, {14.6f, -5.2f, 2.2f, 2.4f, 2.0f, -14},
        {16.0f, -2.0f, 1.6f, 1.0f, 1.6f, 25},  {14.2f, 5.6f, 1.4f, 0.8f, 1.9f, -20},
        {-6.0f, -10.8f, 3.2f, 1.6f, 1.8f, 5},  {4.5f, -11.0f, 2.4f, 2.2f, 1.9f, -9},
        {7.4f, -10.6f, 1.5f, 1.2f, 1.5f, 18},  {-10.4f, -11.0f, 1.8f, 2.4f, 1.8f, -22},
    };
    for (int i = 0; i < CE_ARRAY_COUNT(BOXES); ++i) {
        const float *b = BOXES[i];
        ce_material m = v->wall;
        m.albedo = v->kraft[i % 3];
        place(v, CE_ENTITY_INVALID, v->box, &m, ce_v3_make(b[0], b[3] * 0.5f, b[1]),
              ce_v3_make(0, b[5], 0), ce_v3_make(b[2], b[3], b[4]));
        place(v, CE_ENTITY_INVALID, v->box, &v->tape, ce_v3_make(b[0], b[3] * 0.5f + 0.01f, b[1]),
              ce_v3_make(0, b[5], 0), ce_v3_make(b[2] + 0.02f, b[3], 0.3f));
    }
    ce_material roll = paint(v->paper, 0.82f, 0.62f, 0.32f);
    place(v, CE_ENTITY_INVALID, v->ring, &roll, ce_v3_make(-14.3f, 0.35f, 4.6f), none, ce_v3_make(2.6f, 6.0f, 2.6f));
    ce_material pencil = paint(v->paper, 0.85f, 0.30f, 0.20f);
    place(v, CE_ENTITY_INVALID, v->cylinder, &pencil, ce_v3_make(14.6f, 0.16f, 1.6f), ce_v3_make(0, 68, 90),
          ce_v3_make(0.16f, 4.6f, 0.16f));

    ce_entity lamp = ce_scene_spawn(v->scene);
    ce_scene_set_transform(v->scene, lamp, ce_v3_make(-9, 9, -5), none, one);
    ce_scene_set_light(v->scene, lamp, ce_v3_make(1.0f, 0.82f, 0.6f), 0.5f, 26.0f);
}

view *view_create(void)
{
    view *v = calloc(1, sizeof(*v));
    v->rng = ce_rng_create(77);
    v->scene = ce_scene_create();
    v->renderer = ce_renderer_create();
    v->batcher = ce_batcher_create();
    v->box = ce_mesh_box(ce_v3_make(1, 1, 1), 1.0f);
    v->plane = ce_mesh_plane(1, 1, 16.0f);
    v->floor = ce_mesh_plane(GRID_W + 1.2f, GRID_H + 1.2f, 3.0f);
    v->cylinder = ce_mesh_cylinder(1, 1, 24);
    v->sphere = ce_mesh_sphere(0.5f, 8, 12);
    v->cone = ce_mesh_cone(0.5f, 1, 14);
    v->ring = ce_mesh_torus(0.43f, 0.05f, 28, 8);
    v->track_mesh = ce_mesh_plane(0.09f, 0.17f, 1);
    for (int i = 0; i < 3; ++i)
        v->kraft[i] = ce_texture_cardboard(512, (uint32_t)(7 + 17 * i));
    v->corrugated = ce_texture_forge_corrugated(256, 256, 14, 3);
    v->paper = make_paper();

    v->wall = paint(v->kraft[0], 1, 0.97f, 0.92f);
    v->cork = paint(v->corrugated, 1.0f, 0.74f, 0.44f);
    v->tape = paint(v->paper, 0.80f, 0.60f, 0.33f);
    v->tape.roughness = 0.35f;
    v->dark = paint(v->paper, 0.17f, 0.14f, 0.12f);
    v->table = paint(v->kraft[1], 0.50f, 0.40f, 0.32f);
    v->arena = paint(v->kraft[2], 1.0f, 0.99f, 0.96f);
    v->hole = paint(v->paper, 0.05f, 0.035f, 0.03f);

    build_table(v);

    for (int i = 0; i < MAX_SHELLS; ++i) {
        ce_material m = paint(v->paper, 0.93f, 0.90f, 0.82f);
        v->shells[i] = place(v, CE_ENTITY_INVALID, v->cylinder, &m, HIDDEN, ce_v3_make(0, 0, 90), ce_v3_make(0.085f, 0.2f, 0.085f));
        v->shell_tips[i] = place(v, v->shells[i], v->cone, &m, ce_v3_make(0, -0.92f, 0), ce_v3_make(180, 0, 0), ce_v3_make(2.0f, 0.85f, 2.0f));
        ce_scene_set_visible(v->scene, v->shells[i], false);
        ce_scene_set_visible(v->scene, v->shell_tips[i], false);
    }
    for (int i = 0; i < MAX_MINES; ++i) {
        ce_material m = paint(v->paper, 0.95f, 0.72f, 0.08f);
        v->mines[i] = place(v, CE_ENTITY_INVALID, v->cylinder, &m, HIDDEN, ce_v3_make(0, 0, 0), ce_v3_make(0.23f, 0.13f, 0.23f));
        ce_scene_set_visible(v->scene, v->mines[i], false);
    }
    for (int i = 0; i < MAX_FLASHES; ++i) {
        v->flashes[i] = ce_scene_spawn(v->scene);
        ce_scene_set_light(v->scene, v->flashes[i], ce_v3_make(1, 0.6f, 0.25f), 0.0f, 0.01f);
    }

    clear_mission(v);
    v->track_batch = ce_instances_create(v->track_mesh, v->tracks, MAX_TRACKS);
    ce_material track = paint(v->paper, 0.36f, 0.25f, 0.16f);
    track.tint.w = 0.5f;
    track.state.blend = CE_BLEND_ALPHA;
    track.state.depth_write = false;
    ce_entity tracks = place(v, CE_ENTITY_INVALID, v->track_mesh, &track, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_instances(v->scene, tracks, v->track_batch);
    ce_scene_set_shadow_caster(v->scene, tracks, false);

    ce_material styles[PUFF_STYLES] = {
        [PUFF_SMOKE] = paint(v->paper, 0.74f, 0.70f, 0.64f),
        [PUFF_FIRE] = paint(v->paper, 1.0f, 0.55f, 0.12f),
        [PUFF_SOOT] = paint(v->paper, 0.33f, 0.29f, 0.27f),
        [PUFF_SCRAP] = paint(v->kraft[0], 1.0f, 0.9f, 0.75f),
    };
    styles[PUFF_FIRE].emissive = ce_v3_make(0.8f, 0.24f, 0.03f);
    for (int s = 0; s < PUFF_STYLES; ++s) {
        ce_mesh *mesh = s == PUFF_SCRAP ? v->box : v->sphere;
        v->puff_batch[s] = ce_instances_create(mesh, v->tracks, MAX_PUFFS);
        ce_entity e = place(v, CE_ENTITY_INVALID, mesh, &styles[s], ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
        ce_scene_set_instances(v->scene, e, v->puff_batch[s]);
        ce_scene_set_shadow_caster(v->scene, e, s == PUFF_SCRAP);
    }

    ce_renderer *r = v->renderer;
    ce_renderer_set_sun(r, ce_v3_make(-0.62f, 0.80f, 0.30f), ce_color_rgb(1.0f, 0.95f, 0.87f), 1.45f);
    ce_renderer_set_ambient(r, ce_color_rgb(0.42f, 0.45f, 0.52f), ce_color_rgb(0.26f, 0.22f, 0.19f));
    ce_renderer_set_fog(r, ce_color_rgb(0.30f, 0.23f, 0.17f), 0.004f);
    ce_renderer_set_backdrop(r, ce_color_rgb(0.25f, 0.19f, 0.15f), ce_color_rgb(0.34f, 0.26f, 0.19f));
    ce_bloom_settings bloom = ce_bloom_settings_default();
    bloom.intensity = 0.25f;
    bloom.threshold = 1.1f;
    ce_renderer_set_bloom(r, &bloom);
    ce_renderer_set_bloom_enabled(r, true);
    ce_ssao_settings ssao = ce_ssao_settings_default();
    ssao.radius = 0.55f;
    ssao.intensity = 0.9f;
    ce_renderer_set_ssao(r, &ssao);
    ce_renderer_set_ssao_enabled(r, true);
    ce_renderer_set_shadow_softness(r, 0.45f);
    ce_renderer_set_vignette(r, 0.16f);
    ce_renderer_set_exposure(r, 1.0f);
    ce_renderer_set_color_grade(r, 1.05f, 1.05f);

    v->camera = ce_camera_create(ce_v3_make(0, 20, 12), ce_v3_make(0, 0, 0), 16.0f / 9.0f);
    v->camera.near_z = 1.0f;
    v->camera.far_z = 90.0f;
    v->camera.fov_y_degrees = 31.5f;
    v->shake = ce_camera_shake_default();
    v->shake.amplitude = 0.22f;
    v->shake.rotation_amplitude = 0.0f;
    v->shake.decay = 2.2f;
    return v;
}

void view_destroy(view *v)
{
    ce_instances_destroy(v->track_batch);
    for (int i = 0; i < PUFF_STYLES; ++i)
        ce_instances_destroy(v->puff_batch[i]);
    ce_mesh *meshes[] = {v->box, v->plane, v->floor, v->cylinder, v->sphere, v->cone, v->ring, v->track_mesh};
    for (int i = 0; i < CE_ARRAY_COUNT(meshes); ++i)
        ce_mesh_destroy(meshes[i]);
    for (int i = 0; i < 3; ++i)
        ce_texture_destroy(v->kraft[i]);
    ce_texture_destroy(v->corrugated);
    ce_texture_destroy(v->paper);
    ce_batcher_destroy(v->batcher);
    ce_renderer_destroy(v->renderer);
    ce_scene_destroy(v->scene);
    free(v);
}

/* ---- effects ------------------------------------------------------------ */

static void add_puff(view *v, puff_style style, ce_v3 pos, ce_v3 vel, float size, float life)
{
    puff *p = &v->puffs[style][v->puff_cursor[style]];
    v->puff_cursor[style] = (v->puff_cursor[style] + 1) % MAX_PUFFS;
    *p = (puff){.pos = pos, .vel = vel, .size = size, .life = life,
                .spin = ce_v3_make(rnd(v, -9, 9), rnd(v, -9, 9), rnd(v, -9, 9))};
}

static void burst(view *v, puff_style style, ce_v2 at, float height, int count, float speed,
                  float size, float life)
{
    for (int i = 0; i < count; ++i) {
        float a = rnd(v, -CE_PI, CE_PI), s = speed * rnd(v, 0.25f, 1.0f);
        float up = style == PUFF_SCRAP ? rnd(v, 2.5f, 6.5f) : rnd(v, 0.3f, 1.0f) * speed * 0.8f;
        add_puff(v, style, ce_v3_make(at.x + rnd(v, -0.15f, 0.15f), height, at.y + rnd(v, -0.15f, 0.15f)),
                 ce_v3_make(cosf(a) * s, up, sinf(a) * s), size * rnd(v, 0.6f, 1.2f), life * rnd(v, 0.6f, 1.2f));
    }
}

static void flash(view *v, ce_v2 at, float power)
{
    int i = v->flash_cursor;
    v->flash_cursor = (i + 1) % MAX_FLASHES;
    ce_scene_set_local_position(v->scene, v->flashes[i], ce_v3_make(at.x, 1.3f, at.y));
    v->flash_power[i] = power;
}

static void explode(view *v, ce_v2 at, float scale)
{
    burst(v, PUFF_FIRE, at, 0.4f, (int)(20 * scale), 5.2f * scale, 0.42f * scale, 0.36f);
    burst(v, PUFF_SOOT, at, 0.5f, (int)(12 * scale), 2.2f * scale, 0.55f * scale, 0.75f);
    burst(v, PUFF_SMOKE, at, 0.4f, (int)(26 * scale), 3.4f * scale, 0.46f * scale, 1.0f);
    flash(v, at, 3.0f);
}

static void hide_tank(view *v, int index)
{
    ce_v3 below = ce_v3_make(0, -3.0f, 0);
    ce_scene_set_active(v->scene, v->tanks[index].body, false);
    ce_scene_set_active(v->scene, v->tanks[index].turret, false);
    ce_scene_set_local_position(v->scene, v->tanks[index].body, below);
}

static void mark_grave(view *v, ce_v2 at, ce_color c)
{
    ce_material ink = paint(v->paper, c.r * 0.85f, c.g * 0.85f, c.b * 0.85f);
    for (int s = -1; s <= 1; s += 2) {
        ce_entity e = prop(v, v->box, &ink, ce_v3_make(at.x, 0.012f + 0.003f * (float)s, at.y),
                           ce_v3_make(0, 45.0f * (float)s + rnd(v, -5, 5), 0), ce_v3_make(0.95f, 0.012f, 0.17f));
        ce_scene_set_shadow_caster(v->scene, e, false);
    }
}

static void react(view *v, const world *w, const event *e)
{
    switch (e->kind) {
    case EV_MISSION:
        build_mission(v, w);
        break;
    case EV_FIRE:
    case EV_ROCKET:
        burst(v, PUFF_SMOKE, e->pos, 0.48f, 6, 1.0f, 0.24f, 0.4f);
        burst(v, PUFF_FIRE, e->pos, 0.48f, 3, 0.7f, 0.20f, 0.12f);
        flash(v, e->pos, 1.4f);
        break;
    case EV_BOUNCE:
        burst(v, PUFF_FIRE, e->pos, 0.48f, 4, 1.8f, 0.10f, 0.2f);
        burst(v, PUFF_SMOKE, e->pos, 0.48f, 3, 0.8f, 0.17f, 0.35f);
        break;
    case EV_SHELL_POP:
        burst(v, PUFF_SMOKE, e->pos, 0.48f, 8, 1.4f, 0.26f, 0.45f);
        burst(v, PUFF_FIRE, e->pos, 0.48f, 3, 1.0f, 0.18f, 0.15f);
        break;
    case EV_TANK_BOOM:
        explode(v, e->pos, 1.0f);
        burst(v, PUFF_SCRAP, e->pos, 0.4f, 16, 3.0f, 0.24f, 1.7f);
        hide_tank(v, e->index);
        mark_grave(v, e->pos, TANK_SPECS[w->tanks[e->index].kind].color);
        ce_camera_shake_add(&v->shake, e->index == 0 ? 0.9f : 0.6f);
        break;
    case EV_MINE_BOOM:
        explode(v, e->pos, 1.6f);
        ce_camera_shake_add(&v->shake, 0.75f);
        break;
    case EV_CORK_BREAK:
        if (ce_scene_alive(v->scene, v->crates[e->index]))
            ce_scene_set_visible(v->scene, v->crates[e->index], false);
        burst(v, PUFF_SCRAP, e->pos, 0.4f, 12, 3.2f, 0.30f, 1.7f);
        break;
    default:
        break;
    }
}

static void update_puffs(view *v)
{
    for (int s = 0; s < PUFF_STYLES; ++s) {
        for (int i = 0; i < MAX_PUFFS; ++i) {
            puff *p = &v->puffs[s][i];
            if (p->age >= p->life)
                continue;
            p->age += TICK;
            p->pos = ce_v3_add(p->pos, ce_v3_scale(p->vel, TICK));
            if (s == PUFF_SCRAP) {
                p->vel.y -= 15.0f * TICK;
                p->angle = ce_v3_add(p->angle, ce_v3_scale(p->spin, TICK));
                if (p->pos.y < 0.05f) { /* land and settle */
                    p->pos.y = 0.05f;
                    p->vel = ce_v3_make(p->vel.x * 0.4f, -p->vel.y * 0.3f, p->vel.z * 0.4f);
                    p->spin = ce_v3_scale(p->spin, 0.3f);
                }
            } else {
                p->vel = ce_v3_scale(p->vel, 1.0f - 3.6f * TICK);
                p->vel.y += 0.7f * TICK;
            }
        }
    }
}

static void update_tank(view *v, const world *w, int index)
{
    const tank *t = &w->tanks[index];
    tank_model *m = &v->tanks[index];
    ce_v3 at = ce_v3_make(t->pos.x, 0.005f, t->pos.y);
    ce_scene_set_transform(v->scene, m->body, at, ce_v3_make(0, yaw(t->heading), 0), TANK_SCALE);
    ce_scene_set_transform(v->scene, m->turret, at, ce_v3_make(0, yaw(t->aim), 0), TANK_SCALE);
    ce_scene_set_local_position(v->scene, m->barrel, ce_v3_make(0.40f - 0.13f * t->recoil, 0.48f, 0));

    float dx = t->pos.x - m->last_track.x, dz = t->pos.y - m->last_track.y;
    if (dx * dx + dz * dz < 0.17f * 0.17f)
        return;
    m->last_track = t->pos;
    ce_mat4 turn = ce_mat4_rotate_y(-t->heading);
    for (int side = -1; side <= 1; side += 2) {
        float off = 0.32f * (float)side;
        ce_v3 p = ce_v3_make(t->pos.x - sinf(t->heading) * off, 0.008f, t->pos.y + cosf(t->heading) * off);
        v->tracks[v->track_cursor] = ce_mat4_multiply(ce_mat4_translate(p), turn);
        v->track_cursor = (v->track_cursor + 1) % MAX_TRACKS;
    }
}

void view_tick(view *v, const world *w)
{
    v->time += TICK;
    for (int i = 0; i < w->event_count; ++i)
        react(v, w, &w->events[i]);
    if (v->prop_count == 0)
        build_mission(v, w); /* title screen shows the first arena */

    for (int i = 0; i < w->tank_count; ++i)
        if (w->tanks[i].alive)
            update_tank(v, w, i);

    for (int i = 0; i < MAX_SHELLS; ++i) {
        const shell *s = &w->shells[i];
        ce_scene_set_visible(v->scene, v->shells[i], s->alive);
        ce_scene_set_visible(v->scene, v->shell_tips[i], s->alive);
        if (!s->alive)
            continue;
        ce_scene_set_transform(v->scene, v->shells[i], ce_v3_make(s->pos.x, 0.48f, s->pos.y),
                               ce_v3_make(0, yaw(atan2f(s->vel.y, s->vel.x)), 90), ce_v3_make(0.085f, 0.2f, 0.085f));
        bool rocket = s->rocket;
        if (((int)(s->age * 60.0f) % (rocket ? 1 : 4)) == 0) {
            ce_v3 tail = ce_v3_make(s->pos.x - s->vel.x * 0.03f, 0.48f, s->pos.y - s->vel.y * 0.03f);
            ce_v3 drift = ce_v3_make(rnd(v, -0.15f, 0.15f), 0.25f, rnd(v, -0.15f, 0.15f));
            add_puff(v, PUFF_SMOKE, tail, drift, rocket ? 0.17f : 0.12f, rocket ? 0.45f : 0.55f);
            if (rocket)
                add_puff(v, PUFF_FIRE, tail, drift, 0.16f, 0.1f);
        }
    }

    for (int i = 0; i < MAX_MINES; ++i) {
        const mine *m = &w->mines[i];
        ce_scene_set_visible(v->scene, v->mines[i], m->alive);
        if (!m->alive)
            continue;
        ce_scene_set_local_position(v->scene, v->mines[i], ce_v3_make(m->pos.x, 0.065f, m->pos.y));
        bool blink = m->fuse < 1.6f && fmodf(m->fuse, 0.2f) < 0.1f;
        ce_material skin = blink ? paint(v->paper, 0.95f, 0.12f, 0.06f) : paint(v->paper, 0.95f, 0.72f, 0.08f);
        if (blink)
            skin.emissive = ce_v3_make(1.2f, 0.08f, 0.02f);
        ce_scene_set_material(v->scene, v->mines[i], &skin);
    }

    for (int i = 0; i < MAX_FLASHES; ++i) {
        v->flash_power[i] *= 0.86f;
        ce_scene_set_light(v->scene, v->flashes[i], ce_v3_make(1, 0.6f, 0.25f), v->flash_power[i], 7.0f);
    }
    update_puffs(v);
    ce_camera_shake_update(&v->shake, TICK);

    /* The title drifts low over the table, then eases up to the game view. */
    float up = w->stage == STAGE_TITLE ? 0.0f
             : w->stage == STAGE_BRIEFING && w->mission == 0 && w->lives == 3 ? ce_smoothstepf(0.0f, 2.0f, w->stage_time) : 1.0f;
    float sway = sinf(v->time * 0.35f);
    ce_v3 low = ce_v3_make(-12.2f + sway * 0.8f, 3.0f, 5.6f);
    v->camera.position = ce_v3_lerp(low, ce_v3_make(0, 26.0f, 12.6f), up);
    v->camera.target = ce_v3_lerp(ce_v3_make(-4.6f, 0.7f, -0.8f), ce_v3_make(0, 0, 0.35f), up);
}

static void upload_puffs(view *v)
{
    static ce_mat4 matrices[MAX_PUFFS];
    for (int s = 0; s < PUFF_STYLES; ++s) {
        for (int i = 0; i < MAX_PUFFS; ++i) {
            const puff *p = &v->puffs[s][i];
            ce_v3 pos = HIDDEN;
            ce_v3 scale = ce_v3_make(0.01f, 0.01f, 0.01f);
            if (p->age < p->life) {
                float t = p->age / p->life;
                /* Paper puffs swell, then shrink away. Scraps stay flat. */
                float size = s == PUFF_SCRAP ? p->size * ce_minf(1.0f, (1.0f - t) * 5.0f)
                                             : p->size * (0.55f + 0.75f * sqrtf(t)) * (1.0f - t * t * t);
                size = ce_maxf(size, 0.01f);
                pos = p->pos;
                scale = s == PUFF_SCRAP ? ce_v3_make(size, 0.035f, size * 0.7f) : ce_v3_make(size, size, size);
            }
            ce_mat4 m = ce_mat4_multiply(ce_mat4_rotate_y(p->angle.y), ce_mat4_multiply(ce_mat4_rotate_x(p->angle.x), ce_mat4_scale(scale)));
            matrices[i] = ce_mat4_multiply(ce_mat4_translate(pos), m);
        }
        ce_instances_update(v->puff_batch[s], matrices, MAX_PUFFS);
    }
}

/* ---- HUD ---------------------------------------------------------------- */

static const ce_color INK = {0.13f, 0.09f, 0.06f, 0.92f};
static const ce_color CREAM = {0.98f, 0.93f, 0.82f, 1.0f};
static const ce_color KRAFT = {0.76f, 0.56f, 0.34f, 1.0f};
static const ce_color SKY = {0.35f, 0.68f, 1.0f, 1.0f};

static void title_text(ce_batcher *b, float x, float y, const char *text, float px, ce_color color)
{
    ce_batcher_text_centered(b, x + px * 0.6f, y + px * 0.7f, text, px, ce_color_make(0, 0, 0, 0.45f));
    ce_batcher_text_centered(b, x, y, text, px, color);
}

static void tank_icon(ce_batcher *b, float x, float y, float s, ce_color c)
{
    ce_color dark = ce_color_make(c.r * 0.45f, c.g * 0.45f, c.b * 0.45f, 1);
    ce_batcher_rounded_rect(b, x - 17 * s, y - 15 * s, 34 * s, 7 * s, 2 * s, dark);
    ce_batcher_rounded_rect(b, x - 17 * s, y + 8 * s, 34 * s, 7 * s, 2 * s, dark);
    ce_batcher_rect(b, x - 15 * s, y - 9 * s, 30 * s, 18 * s, c);
    ce_batcher_rect(b, x, y - 2.5f * s, 25 * s, 5 * s, dark);
    ce_batcher_circle(b, x, y, 7.5f * s, dark);
    ce_batcher_circle(b, x, y, 5.5f * s, c);
}

/* A strip of card taped across the screen. */
static void banner(ce_batcher *b, float w, float y, float height, float s)
{
    ce_batcher_rect(b, 0, y + 6 * s, w, height, ce_color_make(0, 0, 0, 0.3f));
    ce_batcher_rect(b, 0, y, w, height, KRAFT);
    ce_batcher_rect(b, 0, y + 8 * s, w, 2 * s, ce_color_make(0.45f, 0.30f, 0.16f, 0.7f));
    ce_batcher_rect(b, 0, y + height - 10 * s, w, 2 * s, ce_color_make(0.45f, 0.30f, 0.16f, 0.7f));
}

static bool project(const view *v, ce_v2 at, float w, float h, float *x, float *y)
{
    float nx, ny, depth;
    if (!ce_camera_project(&v->camera, ce_v3_make(at.x, 0.48f, at.y), &nx, &ny, &depth))
        return false;
    *x = (nx * 0.5f + 0.5f) * w;
    *y = (0.5f - ny * 0.5f) * h;
    return true;
}

static void draw_aim(const view *v, const world *game, float w, float h, float s)
{
    const tank *t = &game->tanks[0];
    float x0, y0, x1, y1;
    if (!t->alive || !project(v, t->pos, w, h, &x0, &y0) || !project(v, t->aim_point, w, h, &x1, &y1))
        return;
    ce_color line = ce_color_make(SKY.r, SKY.g, SKY.b, 0.55f);
    float dx = x1 - x0, dy = y1 - y0, d = sqrtf(dx * dx + dy * dy);
    if (d > 60 * s)
        ce_batcher_dashed_line(v->batcher, x0 + dx / d * 40 * s, y0 + dy / d * 40 * s,
                               x1 - dx / d * 14 * s, y1 - dy / d * 14 * s, 3 * s, 7 * s, 8 * s, line);
    ce_batcher_circle_outline(v->batcher, x1, y1, 13 * s, 3 * s, SKY);
    ce_batcher_rect(v->batcher, x1 - 2 * s, y1 - 2 * s, 4 * s, 4 * s, CREAM);
}

static void draw_status(ce_batcher *b, const world *game, float w, float h, float s)
{
    char text[64];
    float y = h - 44 * s;
    ce_batcher_rounded_rect(b, 20 * s, y, 236 * s, 32 * s, 8 * s, INK);
    snprintf(text, sizeof(text), "MISSION %d", game->mission + 1);
    ce_batcher_text(b, 34 * s, y + 9 * s, text, 2 * s, CREAM);
    for (int i = 0; i < game->lives; ++i)
        tank_icon(b, (172 + 32 * (float)i) * s, y + 16 * s, 0.62f * s, TANK_SPECS[TANK_PLAYER].color);

    int left = world_enemies_left(game);
    float width = (112 + 34 * (float)left) * s, x = w - 20 * s - width;
    ce_batcher_rounded_rect(b, x, y, width, 32 * s, 8 * s, INK);
    ce_batcher_text(b, x + 14 * s, y + 9 * s, "ENEMIES", 2 * s, CREAM);
    float at = x + 118 * s;
    for (int i = 1; i < game->tank_count; ++i) {
        if (!game->tanks[i].alive)
            continue;
        tank_icon(b, at, y + 16 * s, 0.62f * s, TANK_SPECS[game->tanks[i].kind].color);
        at += 34 * s;
    }
}

static void draw_results(ce_batcher *b, const world *game, float w, float h, float s, const char *heading)
{
    float cx = w * 0.5f, top = h * 0.5f - 170 * s;
    ce_batcher_rounded_rect(b, cx - 260 * s, top + 8 * s, 520 * s, 340 * s, 14 * s, ce_color_make(0, 0, 0, 0.35f));
    ce_batcher_rounded_rect(b, cx - 260 * s, top, 520 * s, 340 * s, 14 * s, KRAFT);
    ce_batcher_rounded_rect(b, cx - 246 * s, top + 14 * s, 492 * s, 312 * s, 10 * s, INK);
    title_text(b, cx, top + 36 * s, heading, 5 * s, CREAM);
    char text[64];
    int total = 0, row = 0;
    for (int k = 1; k < TANK_KINDS; ++k) {
        total += game->kills[k];
        float x = cx + (row % 2 ? 40 : -190) * s, y = top + (118 + 50 * (float)(row / 2)) * s;
        tank_icon(b, x, y, s, TANK_SPECS[k].color);
        snprintf(text, sizeof(text), "%s  %d", TANK_SPECS[k].name, game->kills[k]);
        ce_batcher_text(b, x + 38 * s, y - 7 * s, text, 2.4f * s, CREAM);
        ++row;
    }
    snprintf(text, sizeof(text), "TANKS DESTROYED  %d", total);
    ce_batcher_text_centered(b, cx, top + 278 * s, text, 3 * s, SKY);
}

static void draw_hud(view *v, const world *game, float w, float h)
{
    ce_batcher *b = v->batcher;
    float s = h / 720.0f, cx = w * 0.5f, t = game->stage_time;
    char text[64];
    ce_batcher_begin(b, w, h);
    switch (game->stage) {
    case STAGE_TITLE:
        title_text(b, cx, h * 0.17f, "CARDBOARD TANKS", 9 * s, CREAM);
        title_text(b, cx, h * 0.17f + 88 * s, "BUILT WITH CARDBOARD ENGINE", 2.5f * s, CREAM);
        if (fmodf(t, 1.0f) < 0.65f)
            title_text(b, cx, h * 0.86f, "CLICK OR PRESS ENTER", 3 * s, CREAM);
        break;
    case STAGE_BRIEFING: {
        float in = ce_smoothstepf(0.0f, 0.35f, t) - ce_smoothstepf(1.9f, 2.2f, t);
        float x = cx + (1.0f - in) * (t < 1.0f ? -w : w), y = h * 0.5f - 95 * s;
        banner(b, w, y, 190 * s * ce_maxf(in, 0.001f), s);
        if (in < 0.5f)
            break;
        snprintf(text, sizeof(text), "MISSION %d", game->mission + 1);
        title_text(b, x, y + 30 * s, text, 8 * s, CREAM);
        int left = world_enemies_left(game);
        snprintf(text, sizeof(text), "ENEMY TANKS  %d", left);
        ce_batcher_text(b, x - 190 * s, y + 126 * s, text, 3 * s, INK);
        float at = x + 100 * s;
        for (int i = 1; i < game->tank_count; ++i) {
            if (!game->tanks[i].alive)
                continue;
            tank_icon(b, at, y + 137 * s, s, TANK_SPECS[game->tanks[i].kind].color);
            at += 54 * s;
        }
        break;
    }
    case STAGE_READY:
        draw_status(b, game, w, h, s);
        title_text(b, cx, h * 0.42f, "READY", 8 * s, CREAM);
        break;
    case STAGE_PLAY:
        draw_aim(v, game, w, h, s);
        draw_status(b, game, w, h, s);
        if (t < 0.7f)
            title_text(b, cx, h * 0.42f, "START!", (9 + 3 * t) * s, SKY);
        break;
    case STAGE_CLEARED:
        draw_status(b, game, w, h, s);
        if (t > 0.5f) {
            banner(b, w, h * 0.5f - 55 * s, 110 * s, s);
            title_text(b, cx, h * 0.5f - 24 * s, "MISSION CLEARED!", 7 * s, CREAM);
        }
        break;
    case STAGE_LOST:
        draw_status(b, game, w, h, s);
        if (t > 0.5f)
            title_text(b, cx, h * 0.43f, game->lives > 0 ? "TANK DOWN" : "OUT OF TANKS", 7 * s, CREAM);
        break;
    case STAGE_VICTORY:
        draw_results(b, game, w, h, s, "ALL CLEAR!");
        break;
    case STAGE_GAME_OVER:
        draw_results(b, game, w, h, s, "GAME OVER");
        break;
    }
    if (game->autopilot && game->stage != STAGE_TITLE)
        ce_batcher_text_right(b, w - 22 * s, 20 * s, "DEMO PLAY", 2 * s, ce_color_make(1, 1, 1, 0.55f));
    ce_batcher_end(b);
}

void view_draw(view *v, const world *w, int width, int height)
{
    v->camera.aspect = (float)width / (float)height;
    ce_camera eye = v->camera;
    ce_camera_shake_apply(&v->shake, &eye, NULL);
    upload_puffs(v);
    ce_instances_update(v->track_batch, v->tracks, MAX_TRACKS);
    ce_scene_update(v->scene, 0.0f);
    ce_renderer_begin(v->renderer, &eye, width, height, v->time);
    ce_renderer_draw_scene(v->renderer, v->scene);
    ce_renderer_end(v->renderer);
    draw_hud(v, w, (float)width, (float)height);
}

ce_v2 view_pick(const view *v, float px, float py, int width, int height)
{
    ce_v3 origin, ray;
    if (!ce_camera_screen_ray(&v->camera, px, py, (float)width, (float)height, &origin, &ray) || ray.y > -1e-3f)
        return ce_v2_make(0, 0);
    float t = (0.48f - origin.y) / ray.y;
    return ce_v2_make(origin.x + ray.x * t, origin.z + ray.z * t);
}
