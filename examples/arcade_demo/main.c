/*
 * Cardboard Engine - "Cardboard Arcade" showcase.
 *
 * A small playable reaction game that exercises the 1.0 alpha feature set:
 * an immediate-mode control panel laid out with ce_ui_layout (text input,
 * wrapped scrolling event log, buttons, sliders, selector, toggles and
 * progress bar), a software-mixed audio bank with filtered spatial cues and
 * per-voice reverb sends into a master reverb, and deterministic version 2
 * JSON save/load of the scene plus particles, physics and animation players.
 *
 * Nine cardboard crates bob and spin on a lit stage. One crate glows hot at
 * a time; hit its matching pad button (mouse, keyboard/gamepad UI navigation
 * or the 1-9 keys) before the round timer runs out.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARCADE_CRATES 9
#define ARCADE_LOG_LINES 8
#define TAG_HOT 1u

typedef struct arcade {
    ce_scene *scene;
    ce_renderer *renderer;
    ce_batcher *batcher;
    ce_ui *ui;
    ce_resource_registry *registry;
    ce_particles *particles;
    ce_physics *physics;
    ce_anim_clip *lamp_clip;
    ce_anim_player lamp_player;
    ce_anim_player *lamp_players[1];

    ce_audio_mixer *mixer;
    ce_audio_sound *tone_hit;
    ce_audio_sound *tone_miss;
    ce_audio_sound *tone_start;
    ce_audio_sound *tone_end;
    ce_audio_sound *tone_hum;
    ce_audio_voice hum_voice;
    bool audio_device;

    ce_mesh *crate_mesh;
    ce_mesh *floor_mesh;
    ce_mesh *lamp_mesh;
    ce_texture *cardboard_tex;
    ce_texture *checker_tex;
    ce_material mat_idle;
    ce_material mat_hot;
    ce_material mat_floor;
    ce_material mat_arch;
    ce_material mat_lamp;

    ce_camera camera;
    ce_v3 camera_position;
    ce_entity crates[ARCADE_CRATES];
    ce_entity meta_score;
    ce_entity meta_best;
    ce_entity meta_mode;

    const char *save_path;
    unsigned int rng_state;

    int mode_index;
    int score;
    int best;
    int combo;
    int hot_index;
    bool running;
    float time_left;
    float round_duration;
    float master_volume;
    float sfx_volume;
    bool ambience;
    bool reverb_enabled;

    char status[64];
    char player_name[24];
    char log_lines[ARCADE_LOG_LINES][64];
    int log_count;
    float log_scroll;
} arcade;

static const char *const PAD_IDS[ARCADE_CRATES] = {
    "pad_0", "pad_1", "pad_2", "pad_3", "pad_4", "pad_5", "pad_6", "pad_7", "pad_8",
};

static const char *const MODE_NAMES[3] = {"RELAX", "ARCADE", "BLITZ"};
static const float MODE_SECONDS[3] = {45.0f, 30.0f, 15.0f};

static void print_usage(const char *program)
{
    printf("Cardboard Engine arcade showcase\n");
    printf("  %s [--capture PATH] [--size WxH] [--frames N] [--hidden] [--save PATH]\n",
           program);
    printf("  Controls: click a pad or press 1-9 to hit the glowing crate;\n");
    printf("            arrows/WASD focus widgets (WASD types in the name box),\n");
    printf("            wheel or focused up/down scrolls the event log, Escape exit.\n");
}

static bool ensure(bool condition, const char *what)
{
    if (!condition)
        CE_ERROR("arcade: %s", what);
    return condition;
}

static void set_status(arcade *d, const char *text)
{
    snprintf(d->status, sizeof(d->status), "%s", text != NULL ? text : "");
    if (d->status[0] == '\0')
        return;
    if (d->log_count < ARCADE_LOG_LINES) {
        snprintf(d->log_lines[d->log_count], sizeof(d->log_lines[0]), "%s", d->status);
        ++d->log_count;
    } else {
        for (int i = 1; i < ARCADE_LOG_LINES; ++i)
            memcpy(d->log_lines[i - 1], d->log_lines[i], sizeof(d->log_lines[0]));
        snprintf(d->log_lines[ARCADE_LOG_LINES - 1], sizeof(d->log_lines[0]), "%s",
                 d->status);
    }
}

static unsigned int random_u32(arcade *d)
{
    d->rng_state = d->rng_state * 1664525u + 1013904223u;
    return d->rng_state;
}

static ce_entity find_named(arcade *d, const char *name)
{
    return ce_scene_find(d->scene, name);
}

static void refresh_crate_handles(arcade *d)
{
    for (int i = 0; i < ARCADE_CRATES; ++i) {
        char name[32];
        snprintf(name, sizeof(name), "crate_%d", i);
        d->crates[i] = find_named(d, name);
    }
}

static void sync_meta(arcade *d)
{
    if (d->scene == NULL)
        return;
    if (ce_scene_alive(d->scene, d->meta_score))
        ce_scene_set_tags(d->scene, d->meta_score, (uint32_t)d->score);
    if (ce_scene_alive(d->scene, d->meta_best))
        ce_scene_set_tags(d->scene, d->meta_best, (uint32_t)d->best);
    if (ce_scene_alive(d->scene, d->meta_mode))
        ce_scene_set_tags(d->scene, d->meta_mode, (uint32_t)d->mode_index);
}

/* Applies the hot/idle material and tag to every crate. index < 0 clears the
 * hot crate (idle/title state). */
static void set_hot(arcade *d, int index)
{
    d->hot_index = (index >= 0 && index < ARCADE_CRATES) ? index : -1;
    for (int i = 0; i < ARCADE_CRATES; ++i) {
        ce_entity entity = d->crates[i];
        if (!ce_scene_alive(d->scene, entity))
            continue;
        bool hot = i == d->hot_index;
        ce_scene_set_tags(d->scene, entity, hot ? TAG_HOT : 0u);
        ce_scene_set_mesh(d->scene, entity, d->crate_mesh,
                          hot ? &d->mat_hot : &d->mat_idle);
    }
}

static void choose_hot(arcade *d, int avoid)
{
    int next = (int)(random_u32(d) % ARCADE_CRATES);
    if (next == avoid)
        next = (next + 1) % ARCADE_CRATES;
    set_hot(d, next);
}

static void play_sound(arcade *d, const ce_audio_sound *sound, ce_v3 position,
                       bool spatial, float pitch)
{
    if (d->mixer == NULL || sound == NULL)
        return;
    ce_audio_voice_desc desc = ce_audio_voice_desc_default();
    desc.bus = CE_AUDIO_BUS_SFX;
    desc.pitch = pitch;
    if (spatial) {
        desc.spatial = true;
        desc.position = position;
        desc.min_distance = 4.0f;
        desc.max_distance = 40.0f;
        desc.rolloff = 1.0f;
        /* Alpha 2 per-voice filters: roll off the top end and trim rumble so
         * spatial cues read as cardboard hits rather than clean tones. */
        desc.lowpass_cutoff = 9000.0f / fmaxf(pitch, 0.25f);
        desc.lowpass_resonance = 0.9f;
        desc.highpass_cutoff = 120.0f;
        /* Alpha 3: spatial hits feed the master reverb so hits read in the
         * same room as the stage ambience. */
        desc.reverb_send = 0.45f;
    } else {
        desc.lowpass_cutoff = 12000.0f;
        desc.lowpass_resonance = 0.7f;
        desc.reverb_send = 0.18f;
    }
    (void)ce_audio_mixer_play(d->mixer, sound, &desc);
}

static void emit_burst(arcade *d, ce_v3 position)
{
    if (d->particles == NULL)
        return;
    ce_particle_desc spark = ce_particle_desc_default();
    spark.position = position;
    spark.velocity_min = ce_v3_make(-2.4f, 1.0f, -2.4f);
    spark.velocity_max = ce_v3_make(2.4f, 3.8f, 2.4f);
    spark.life_min = 0.45f;
    spark.life_max = 0.85f;
    spark.size_start = 0.28f;
    spark.size_end = 0.02f;
    spark.color_start = ce_color_make(1.0f, 0.82f, 0.35f, 1.0f);
    spark.color_end = ce_color_make(1.0f, 0.30f, 0.08f, 0.0f);
    spark.gravity = ce_v3_make(0.0f, -3.5f, 0.0f);
    spark.drag = 1.2f;
    ce_particles_emit(d->particles, &spark, 28);
}

static void end_round(arcade *d)
{
    d->running = false;
    d->combo = 0;
    d->time_left = 0.0f;
    set_hot(d, -1);
    if (d->score > d->best)
        d->best = d->score;
    sync_meta(d);
    char message[64];
    snprintf(message, sizeof(message), "TIME UP! SCORE %d", d->score);
    set_status(d, message);
    play_sound(d, d->tone_end, ce_v3_make(0, 1, 0), false, 1.0f);
}

static void start_round(arcade *d)
{
    d->running = true;
    d->round_duration = MODE_SECONDS[d->mode_index];
    d->time_left = d->round_duration;
    d->score = 0;
    d->combo = 0;
    set_hot(d, -1);
    choose_hot(d, -1);
    sync_meta(d);
    set_status(d, "ROUND STARTED");
    play_sound(d, d->tone_start, ce_v3_make(0, 1, 0), false, 1.0f);
}

static void handle_target(arcade *d, int index)
{
    if (index < 0 || index >= ARCADE_CRATES)
        return;
    if (!d->running) {
        set_status(d, "PRESS START ROUND");
        return;
    }
    if (index == d->hot_index) {
        int bonus = d->combo > 5 ? 5 : d->combo;
        int gain = 10 + bonus * 2;
        d->score += gain;
        ++d->combo;
        if (d->score > d->best)
            d->best = d->score;
        ce_v3 position = ce_scene_world_position(d->scene, d->crates[index]);
        emit_burst(d, position);
        float pitch = 1.0f + 0.06f * (float)(d->combo > 8 ? 8 : d->combo);
        play_sound(d, d->tone_hit, position, true, pitch);
        char message[64];
        snprintf(message, sizeof(message), "HIT! +%d", gain);
        set_status(d, message);
        choose_hot(d, index);
        sync_meta(d);
    } else {
        d->combo = 0;
        d->time_left -= 2.0f;
        if (d->time_left < 0.0f)
            d->time_left = 0.0f;
        ce_v3 position = ce_scene_world_position(d->scene, d->crates[index]);
        play_sound(d, d->tone_miss, position, true, 1.0f);
        set_status(d, "MISS! -2 SEC");
        sync_meta(d);
        if (d->time_left <= 0.0f)
            end_round(d);
    }
}

static ce_scene_runtime arcade_runtime(arcade *d)
{
    ce_scene_runtime runtime;
    runtime.physics = d->physics;
    runtime.anim_players = d->lamp_players;
    runtime.anim_player_count = d->lamp_players[0] != NULL ? 1 : 0;
    return runtime;
}

static void save_state(arcade *d)
{
    sync_meta(d);
    if (d->save_path == NULL || d->save_path[0] == '\0') {
        set_status(d, "SAVE FAILED");
        return;
    }
    ce_scene_runtime runtime = arcade_runtime(d);
    if (ce_scene_save_json_ex(d->scene, d->registry, &runtime, d->save_path))
        set_status(d, "SCENE + RUNTIME SAVED");
    else
        set_status(d, "SAVE FAILED");
}

static void load_state(arcade *d)
{
    ce_scene_runtime runtime = arcade_runtime(d);
    if (d->save_path == NULL || d->save_path[0] == '\0' ||
        !ce_scene_load_json_ex(d->scene, d->registry, &runtime, d->save_path)) {
        set_status(d, "LOAD FAILED");
        return;
    }
    refresh_crate_handles(d);
    d->meta_score = find_named(d, "meta_score");
    d->meta_best = find_named(d, "meta_best");
    d->meta_mode = find_named(d, "meta_mode");
    bool complete = ce_scene_alive(d->scene, d->meta_score) &&
                    ce_scene_alive(d->scene, d->meta_best) &&
                    ce_scene_alive(d->scene, d->meta_mode);
    for (int i = 0; i < ARCADE_CRATES && complete; ++i) {
        if (!ce_scene_alive(d->scene, d->crates[i]))
            complete = false;
    }
    if (!complete) {
        d->running = false;
        d->hot_index = -1;
        d->combo = 0;
        set_status(d, "LOAD: MISSING DATA");
        return;
    }

    d->score = (int)ce_scene_get_tags(d->scene, d->meta_score);
    d->best = (int)ce_scene_get_tags(d->scene, d->meta_best);
    int mode = (int)ce_scene_get_tags(d->scene, d->meta_mode);
    d->mode_index = mode < 0 ? 0 : (mode > 2 ? 2 : mode);
    d->combo = 0;

    int loaded_hot = -1;
    for (int i = 0; i < ARCADE_CRATES; ++i) {
        if (ce_scene_get_tags(d->scene, d->crates[i]) & TAG_HOT) {
            loaded_hot = i;
            break;
        }
    }
    set_hot(d, loaded_hot);
    if (loaded_hot >= 0) {
        d->running = true;
        d->round_duration = MODE_SECONDS[d->mode_index];
        d->time_left = d->round_duration;
        set_status(d, "ROUND LOADED");
    } else {
        d->running = false;
        d->round_duration = MODE_SECONDS[d->mode_index];
        d->time_left = 0.0f;
        set_status(d, "SCENE LOADED");
    }
}

/* --- scene, audio and UI setup ------------------------------------------- */

static bool build_resources(arcade *d)
{
    d->crate_mesh = ce_mesh_box(ce_v3_make(1.0f, 1.0f, 1.0f), 1.5f);
    d->floor_mesh = ce_mesh_plane(20.0f, 18.0f, 8.0f);
    d->lamp_mesh = ce_mesh_sphere(0.45f, 14, 22);
    d->cardboard_tex = ce_texture_cardboard(256, 23u);
    d->checker_tex = ce_texture_checker(256, 4, ce_color_make(0.62f, 0.55f, 0.42f, 1.0f),
                                        ce_color_make(0.43f, 0.37f, 0.28f, 1.0f));
    if (!ensure(d->crate_mesh != NULL && d->floor_mesh != NULL && d->lamp_mesh != NULL &&
                    d->cardboard_tex != NULL && d->checker_tex != NULL,
                "could not create meshes and textures"))
        return false;

    d->mat_idle = ce_material_default();
    d->mat_idle.albedo = d->cardboard_tex;
    d->mat_idle.tint = ce_v4_make(1.0f, 0.95f, 0.86f, 1.0f);
    d->mat_idle.roughness = 0.80f;

    d->mat_hot = ce_material_default();
    d->mat_hot.albedo = d->cardboard_tex;
    d->mat_hot.tint = ce_v4_make(1.0f, 0.74f, 0.42f, 1.0f);
    d->mat_hot.roughness = 0.35f;
    d->mat_hot.emissive = ce_v3_make(0.90f, 0.30f, 0.04f);

    d->mat_floor = ce_material_default();
    d->mat_floor.albedo = d->checker_tex;
    d->mat_floor.tint = ce_v4_make(0.88f, 0.82f, 0.72f, 1.0f);
    d->mat_floor.roughness = 0.92f;

    d->mat_arch = ce_material_default();
    d->mat_arch.albedo = d->cardboard_tex;
    d->mat_arch.tint = ce_v4_make(0.70f, 0.59f, 0.45f, 1.0f);
    d->mat_arch.roughness = 0.86f;

    d->mat_lamp = ce_material_default();
    d->mat_lamp.tint = ce_v4_make(1.0f, 0.86f, 0.60f, 1.0f);
    d->mat_lamp.roughness = 0.4f;
    d->mat_lamp.emissive = ce_v3_make(1.0f, 0.62f, 0.22f);

    if (!ensure(ce_resource_registry_bind_mesh(d->registry, "mesh_crate", d->crate_mesh) &&
                    ce_resource_registry_bind_mesh(d->registry, "mesh_floor", d->floor_mesh) &&
                    ce_resource_registry_bind_mesh(d->registry, "mesh_lamp", d->lamp_mesh) &&
                    ce_resource_registry_bind_texture(d->registry, "cardboard",
                                                      d->cardboard_tex) &&
                    ce_resource_registry_bind_texture(d->registry, "checker",
                                                      d->checker_tex) &&
                    ce_resource_registry_bind_material(d->registry, "crate_idle",
                                                       &d->mat_idle) &&
                    ce_resource_registry_bind_material(d->registry, "crate_hot",
                                                       &d->mat_hot) &&
                    ce_resource_registry_bind_material(d->registry, "mat_floor",
                                                       &d->mat_floor) &&
                    ce_resource_registry_bind_material(d->registry, "mat_arch", &d->mat_arch) &&
                    ce_resource_registry_bind_material(d->registry, "mat_lamp", &d->mat_lamp),
                "could not bind resources"))
        return false;

    d->particles = ce_particles_create(320);
    if (!ensure(d->particles != NULL, "could not create particle system"))
        return false;
    ce_particles_set_seed(d->particles, 0xA2CADEu);
    ce_scene_set_particles(d->scene, d->particles);

    /* Runtime physics state travels with the save even though the showcase
     * crates are animated rather than simulated. */
    d->physics = ce_physics_create();
    if (!ensure(d->physics != NULL, "could not create physics world"))
        return false;
    ce_physics_set_gravity(d->physics, ce_v3_make(0.0f, -9.81f, 0.0f));
    ce_physics_set_ground(d->physics, true, 0.0f);
    return true;
}

static void add_static_box(arcade *d, ce_v3 position, ce_v3 scale,
                           const ce_material *material, const char *name,
                           bool casts_shadow)
{
    ce_entity entity = ce_scene_spawn(d->scene);
    ce_scene_set_name(d->scene, entity, name);
    ce_scene_set_transform(d->scene, entity, position, ce_v3_make(0, 0, 0), scale);
    ce_scene_set_mesh(d->scene, entity, d->crate_mesh, material);
    ce_scene_set_shadow_caster(d->scene, entity, casts_shadow);
}

static bool build_scene(arcade *d)
{
    ce_entity floor = ce_scene_spawn(d->scene);
    ce_scene_set_name(d->scene, floor, "floor");
    ce_scene_set_transform(d->scene, floor, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(d->scene, floor, d->floor_mesh, &d->mat_floor);
    ce_scene_set_shadow_caster(d->scene, floor, false);

    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            int index = row * 3 + col;
            ce_entity entity = ce_scene_spawn(d->scene);
            char name[32];
            snprintf(name, sizeof(name), "crate_%d", index);
            ce_scene_set_name(d->scene, entity, name);
            ce_v3 position = ce_v3_make((float)(col - 1) * 2.15f,
                                        0.70f + 0.03f * (float)(index % 3),
                                        (float)(row - 1) * 2.15f);
            ce_scene_set_transform(d->scene, entity, position, ce_v3_make(0, 0, 0),
                                   ce_v3_make(1.15f, 1.15f, 1.15f));
            ce_scene_set_mesh(d->scene, entity, d->crate_mesh, &d->mat_idle);
            float spin = (index % 2 == 0 ? 1.0f : -1.0f) * (18.0f + 4.0f * (float)(index % 4));
            ce_scene_set_motion(d->scene, entity, ce_v3_make(0, 0, 0),
                                ce_v3_make(0, spin, 0), 0.055f + 0.02f * (float)(index % 3),
                                1.2f + 0.23f * (float)index);
            ce_scene_set_shadow(d->scene, entity, 0.03f, 0.66f, 0.66f, 0.36f);
            d->crates[index] = entity;
        }
    }

    /* A paper arch frames the stage behind the crates. */
    add_static_box(d, ce_v3_make(-4.6f, 2.7f, -3.7f), ce_v3_make(0.7f, 5.4f, 0.7f),
                   &d->mat_arch, "pillar_l", true);
    add_static_box(d, ce_v3_make(4.6f, 2.7f, -3.7f), ce_v3_make(0.7f, 5.4f, 0.7f),
                   &d->mat_arch, "pillar_r", true);
    add_static_box(d, ce_v3_make(0.0f, 5.55f, -3.7f), ce_v3_make(9.9f, 0.7f, 0.7f),
                   &d->mat_arch, "beam", true);

    ce_entity lamp = ce_scene_spawn(d->scene);
    ce_scene_set_name(d->scene, lamp, "lamp");
    ce_scene_set_transform(d->scene, lamp, ce_v3_make(0.0f, 5.7f, -0.9f),
                           ce_v3_make(0, 0, 0), ce_v3_make(1.3f, 1.3f, 1.3f));
    ce_scene_set_mesh(d->scene, lamp, d->lamp_mesh, &d->mat_lamp);
    ce_scene_set_light(d->scene, lamp, ce_v3_make(1.0f, 0.72f, 0.42f), 2.2f, 18.0f);
    ce_scene_set_shadow_caster(d->scene, lamp, false);

    /* A looping rotation clip on the lamp demonstrates animation player
     * serialization; the spherical lamp mesh makes the spin subtle. */
    d->lamp_clip = ce_anim_clip_create("lamp_spin");
    if (!ensure(d->lamp_clip != NULL, "could not create lamp animation clip"))
        return false;
    int lamp_track = ce_anim_clip_add_track(d->lamp_clip, CE_ANIM_ROTATION,
                                            CE_ANIM_LINEAR);
    if (!ensure(lamp_track >= 0 &&
                    ce_anim_clip_add_key(d->lamp_clip, lamp_track, 0.0f,
                                         ce_v3_make(0, 0, 0)) &&
                    ce_anim_clip_add_key(d->lamp_clip, lamp_track, 4.0f,
                                         ce_v3_make(0, 360, 0)) &&
                    ce_resource_registry_bind_anim_clip(d->registry, "lamp_spin",
                                                        d->lamp_clip),
                "could not build lamp animation clip"))
        return false;
    ce_anim_player_init(&d->lamp_player, d->lamp_clip);
    ce_anim_player_play(&d->lamp_player, true, false);
    d->lamp_player.entity = lamp;
    d->lamp_players[0] = &d->lamp_player;

    /* Invisible meta entities carry game state in their tags so save/load
     * restores score, best and mode along with the scene itself. */
    d->meta_score = ce_scene_spawn(d->scene);
    ce_scene_set_name(d->scene, d->meta_score, "meta_score");
    d->meta_best = ce_scene_spawn(d->scene);
    ce_scene_set_name(d->scene, d->meta_best, "meta_best");
    d->meta_mode = ce_scene_spawn(d->scene);
    ce_scene_set_name(d->scene, d->meta_mode, "meta_mode");
    sync_meta(d);
    return true;
}

static bool build_audio(arcade *d, bool capture_mode)
{
    d->mixer = ce_audio_mixer_create(48000);
    if (d->mixer == NULL)
        return false;
    d->tone_hit = ce_audio_sound_create_tone(880.0f, 0.09f, 0.55f,
                                             CE_AUDIO_WAVE_TRIANGLE);
    d->tone_miss = ce_audio_sound_create_tone(150.0f, 0.20f, 0.45f,
                                              CE_AUDIO_WAVE_SAWTOOTH);
    d->tone_start = ce_audio_sound_create_tone(523.25f, 0.16f, 0.45f,
                                               CE_AUDIO_WAVE_SINE);
    d->tone_end = ce_audio_sound_create_tone(196.0f, 0.45f, 0.45f,
                                             CE_AUDIO_WAVE_SQUARE);
    d->tone_hum = ce_audio_sound_create_tone(110.0f, 2.0f, 0.30f,
                                             CE_AUDIO_WAVE_SINE);
    if (!ensure(d->tone_hit != NULL && d->tone_miss != NULL && d->tone_start != NULL &&
                    d->tone_end != NULL && d->tone_hum != NULL,
                "could not create audio tones"))
        return false;

    d->master_volume = 0.8f;
    d->sfx_volume = 0.8f;
    d->ambience = true;
    d->reverb_enabled = true;
    ce_audio_mixer_set_master_volume(d->mixer, d->master_volume);
    ce_audio_mixer_set_bus_volume(d->mixer, CE_AUDIO_BUS_SFX, d->sfx_volume);
    ce_audio_mixer_set_bus_volume(d->mixer, CE_AUDIO_BUS_MUSIC, d->ambience ? 0.6f : 0.0f);

    ce_audio_reverb_settings reverb = ce_audio_reverb_settings_default();
    reverb.enabled = d->reverb_enabled;
    reverb.room_size = 0.68f;
    reverb.damping = 0.40f;
    reverb.wet = 0.30f;
    reverb.dry = 1.0f;
    reverb.width = 0.9f;
    ce_audio_mixer_set_reverb(d->mixer, &reverb);

    if (!capture_mode) {
        d->audio_device = ce_audio_device_start(d->mixer);
        if (!d->audio_device)
            CE_INFO("arcade: audio device unavailable (%s); playing silently",
                    ce_audio_backend_name());
    }

    ce_audio_voice_desc hum = ce_audio_voice_desc_default();
    hum.bus = CE_AUDIO_BUS_MUSIC;
    hum.loop = true;
    hum.fade_in = 0.5f;
    hum.lowpass_cutoff = 650.0f;
    hum.lowpass_resonance = 1.2f;
    hum.highpass_cutoff = 45.0f;
    hum.reverb_send = 0.25f;
    d->hum_voice = ce_audio_mixer_play(d->mixer, d->tone_hum, &hum);
    return true;
}

/* --- UI ------------------------------------------------------------------- */

/* Draws the right-hand control panel and applies the actions it triggers. */
static void draw_panel(arcade *d, const ce_input *input, float width, float height,
                       float dt)
{
    float panel_width = fminf(420.0f, fmaxf(300.0f, width - 40.0f));
    ce_ui_rect panel = {width - panel_width - 24.0f, 24.0f, panel_width,
                        height - 48.0f};
    ce_ui_theme theme = ce_ui_get_theme(d->ui);
    ce_color text_color = theme.text;
    ce_color muted_color = theme.text_muted;

    ce_ui_begin(d->ui, d->batcher, width, height, input, dt);
    ce_ui_panel(d->ui, panel, "ARCADE PANEL");

    /* Alpha 3: content comes from ce_ui_panel_content() and rows follow a
     * stack-only ce_ui_layout cursor instead of manual y arithmetic. */
    const char *panel_title = "ARCADE PANEL";
    ce_ui_rect content = ce_ui_panel_content(d->ui, panel, panel_title);
    ce_ui_layout layout = ce_ui_layout_make(content, 6.0f);

    char line[128];
    ce_ui_rect score_row = ce_ui_layout_row(&layout, 24.0f);
    snprintf(line, sizeof(line), "SCORE %d   BEST %d", d->score, d->best);
    ce_ui_label(d->ui, score_row.x, score_row.y, line, text_color);

    float progress_value = 0.0f;
    if (d->running && d->round_duration > 0.0f)
        progress_value = d->time_left / d->round_duration;
    ce_ui_rect time_rect = ce_ui_layout_row(&layout, 42.0f);
    ce_ui_progress(d->ui, "TIME", time_rect, progress_value);

    /* Alpha 2 text input: click or navigate here and type a player name. */
    ce_ui_rect name_rect = ce_ui_layout_row(&layout, 46.0f);
    bool name_submitted = false;
    (void)ce_ui_text_input(d->ui, "player_name", "PLAYER", name_rect,
                           d->player_name, sizeof(d->player_name), &name_submitted);
    if (name_submitted) {
        char message[64];
        snprintf(message, sizeof(message), "PLAYER: %s", d->player_name);
        set_status(d, message);
    }

    /* 3x3 pad grid laid out by a nested ce_ui_layout. */
    float cell_h = 48.0f;
    float cell_gap = 8.0f;
    ce_ui_rect grid_area = ce_ui_layout_row(&layout, cell_h * 3.0f + cell_gap * 2.0f);
    ce_ui_layout grid = ce_ui_layout_make(grid_area, cell_gap);
    int pad_hit = -1;
    for (int row = 0; row < 3; ++row) {
        ce_ui_rect cells[3];
        int cell_count = ce_ui_layout_columns(&grid, cell_h, 3, cell_gap, cells, 3);
        for (int col = 0; col < cell_count; ++col) {
            int index = row * 3 + col;
            char label[8];
            snprintf(label, sizeof(label), "%d", index + 1);
            if (ce_ui_button(d->ui, PAD_IDS[index], label, cells[col]))
                pad_hit = index;
        }
    }

    int mode_before = d->mode_index;
    ce_ui_rect mode_rect = ce_ui_layout_row(&layout, 58.0f);
    (void)ce_ui_selector(d->ui, "mode", "MODE", mode_rect, MODE_NAMES, 3,
                         &d->mode_index);

    ce_ui_rect master_rect = ce_ui_layout_row(&layout, 48.0f);
    float master = d->master_volume;
    (void)ce_ui_slider(d->ui, "master", "MASTER", master_rect, &master, 0.0f, 1.0f);
    d->master_volume = master;
    if (d->mixer != NULL)
        ce_audio_mixer_set_master_volume(d->mixer, master);

    ce_ui_rect sfx_rect = ce_ui_layout_row(&layout, 48.0f);
    float sfx = d->sfx_volume;
    (void)ce_ui_slider(d->ui, "sfx", "SFX", sfx_rect, &sfx, 0.0f, 1.0f);
    d->sfx_volume = sfx;
    if (d->mixer != NULL)
        ce_audio_mixer_set_bus_volume(d->mixer, CE_AUDIO_BUS_SFX, sfx);

    ce_ui_rect ambience_rect = ce_ui_layout_row(&layout, 42.0f);
    bool ambience = d->ambience;
    (void)ce_ui_toggle(d->ui, "ambience", "AMBIENCE", ambience_rect, &ambience);
    if (ambience != d->ambience) {
        d->ambience = ambience;
        if (d->mixer != NULL)
            ce_audio_mixer_set_bus_volume(d->mixer, CE_AUDIO_BUS_MUSIC,
                                          ambience ? 0.6f : 0.0f);
    }

    /* Alpha 3: live master reverb toggle; enabling clears the old tail. */
    ce_ui_rect reverb_rect = ce_ui_layout_row(&layout, 42.0f);
    bool reverb = d->reverb_enabled;
    (void)ce_ui_toggle(d->ui, "reverb", "REVERB", reverb_rect, &reverb);
    if (reverb != d->reverb_enabled) {
        d->reverb_enabled = reverb;
        if (d->mixer != NULL)
            ce_audio_mixer_set_reverb_enabled(d->mixer, reverb);
    }

    ce_ui_rect start_rect = ce_ui_layout_row(&layout, 52.0f);
    bool start_requested = ce_ui_button(d->ui, "start", "START ROUND", start_rect);

    ce_ui_rect action_cells[2];
    int action_count = ce_ui_layout_columns(&layout, 46.0f, 2, 8.0f, action_cells, 2);
    bool save_requested = false;
    bool load_requested = false;
    if (action_count > 0)
        save_requested = ce_ui_button(d->ui, "save", "SAVE SCENE", action_cells[0]);
    if (action_count > 1)
        load_requested = ce_ui_button(d->ui, "load", "LOAD SCENE", action_cells[1]);

    float status_height = ce_ui_text_wrap_height(d->ui, d->status, content.width);
    if (status_height <= 0.0f)
        status_height = ce_batcher_text_height(theme.font_size);
    ce_ui_rect status_row = ce_ui_layout_row(&layout, status_height);
    (void)ce_ui_text_wrapped(d->ui, status_row.x, status_row.y, status_row.width,
                             d->status, text_color);

    /* Alpha 2 clipped scroll region, now sized from the remaining layout space
     * and wrapped with the Alpha 3 text helper. */
    ce_ui_rect log_rect = ce_ui_layout_row(&layout, ce_ui_layout_remaining(&layout));
    if (d->batcher != NULL && log_rect.height > 0.0f) {
        ce_batcher_rounded_rect(d->batcher, log_rect.x, log_rect.y, log_rect.width,
                                log_rect.height, 6.0f,
                                ce_color_make(0.05f, 0.04f, 0.035f, 0.7f));
    }
    float log_x = log_rect.x + 8.0f;
    float log_width = fmaxf(log_rect.width - 16.0f, 0.0f);
    float log_gap = 4.0f;
    float log_content = 8.0f;
    for (int i = 0; i < d->log_count; ++i) {
        log_content += ce_ui_text_wrap_height(d->ui, d->log_lines[i], log_width) +
                       log_gap;
    }
    float log_offset = ce_ui_scroll_begin(d->ui, "event_log", log_rect, log_content,
                                         &d->log_scroll);
    float log_y = log_rect.y + 4.0f - log_offset;
    for (int i = 0; i < d->log_count; ++i) {
        float line_height = ce_ui_text_wrapped(d->ui, log_x, log_y, log_width,
                                               d->log_lines[i], muted_color);
        log_y += line_height + log_gap;
    }
    ce_ui_scroll_end(d->ui);

    ce_ui_end(d->ui);

    if (pad_hit < 0 && input != NULL) {
        for (int i = 0; i < ARCADE_CRATES; ++i) {
            if (input->key_pressed[CE_KEY_1 + i]) {
                pad_hit = i;
                break;
            }
        }
    }
    if (d->mode_index != mode_before) {
        sync_meta(d);
        char message[64];
        snprintf(message, sizeof(message), "MODE: %s", MODE_NAMES[d->mode_index]);
        set_status(d, message);
    }
    if (start_requested)
        start_round(d);
    if (pad_hit >= 0)
        handle_target(d, pad_hit);
    if (start_requested || pad_hit >= 0)
        return;
    if (load_requested)
        load_state(d);
    if (save_requested)
        save_state(d);
}

static void draw_stage_overlay(arcade *d, float width, float height)
{
    if (width < 1000.0f)
        return;
    float x = 26.0f;
    float y = 22.0f;
    ce_batcher_rounded_rect(d->batcher, x, y, 500.0f, 100.0f, 12.0f,
                            ce_color_make(0.08f, 0.06f, 0.05f, 0.72f));
    ce_batcher_rounded_rect(d->batcher, x, y, 500.0f, 4.0f, 2.0f,
                            ce_color_make(0.95f, 0.66f, 0.28f, 0.9f));
    ce_batcher_text(d->batcher, x + 18.0f, y + 14.0f, "CARDBOARD ARCADE", 3.6f,
                    ce_color_make(0.98f, 0.93f, 0.82f, 1.0f));
    ce_batcher_text(d->batcher, x + 19.0f, y + 52.0f,
                    "CRATE WHACK - HIT THE GLOWING CRATE", 1.55f,
                    ce_color_make(0.86f, 0.70f, 0.48f, 1.0f));
    char line[128];
    if (d->running) {
        snprintf(line, sizeof(line), "TIME %.1f   SCORE %d   COMBO x%d   MODE %s",
                 (double)d->time_left, d->score, d->combo,
                 MODE_NAMES[d->mode_index]);
    } else {
        snprintf(line, sizeof(line), "BEST %d   MODE %s   PRESS START ROUND", d->best,
                 MODE_NAMES[d->mode_index]);
    }
    ce_batcher_text(d->batcher, x + 19.0f, y + 72.0f, line, 2.0f,
                    ce_color_make(0.95f, 0.84f, 0.64f, 1.0f));
    (void)height;
}

/* --- capture and main loop ------------------------------------------------ */

static bool capture_frame(ce_framebuffer *framebuffer, const char *path)
{
    int width = ce_framebuffer_width(framebuffer);
    int height = ce_framebuffer_height(framebuffer);
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *pixels = (uint8_t *)malloc(bytes);
    if (pixels == NULL)
        return false;

    bool ok = ce_framebuffer_read_pixels(framebuffer, pixels);
    if (ok) {
        size_t length = strlen(path);
        bool png = length > 4 && strcmp(path + length - 4, ".png") == 0;
        ok = png ? ce_image_write_png(path, width, height, pixels, true)
                 : ce_image_write_tga(path, width, height, pixels, false);
    }
    if (ok) {
        int differing = 0;
        int sampled = 0;
        for (int y = 0; y < height; y += 4) {
            for (int x = 0; x < width; x += 4) {
                const uint8_t *pixel = pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                if (abs((int)pixel[0] - (int)pixels[0]) > 6 ||
                    abs((int)pixel[1] - (int)pixels[1]) > 6 ||
                    abs((int)pixel[2] - (int)pixels[2]) > 6)
                    ++differing;
                ++sampled;
            }
        }
        int non_uniform = sampled > 0 ? (differing * 100) / sampled : 0;
        printf("[arcade] captured %dx%d to %s (%d%% non-uniform samples)\n", width,
               height, path, non_uniform);
        if (non_uniform < 20) {
            CE_ERROR("arcade demo: captured frame looks blank");
            ok = false;
        }
    }
    free(pixels);
    return ok;
}

static void update_camera(arcade *d, float aspect, float time)
{
    float sway = sinf(time * 0.35f) * 0.75f;
    float lift = sinf(time * 0.27f + 1.1f) * 0.18f;
    ce_v3 target = ce_v3_make(0.0f, 1.35f, -0.25f);
    d->camera_position = ce_v3_make(sway, 6.5f + lift, 11.4f);
    d->camera = ce_camera_create(d->camera_position, target, aspect);
    if (d->mixer != NULL) {
        ce_v3 forward = ce_v3_sub(target, d->camera_position);
        ce_audio_mixer_set_listener(d->mixer, d->camera_position, forward,
                                    ce_v3_make(0.0f, 1.0f, 0.0f));
    }
}

int main(int argc, char **argv)
{
    const char *capture_path = NULL;
    const char *save_path = "cardboard_arcade_save.json";
    int capture_width = 1600;
    int capture_height = 900;
    int frames = -1;
    bool hidden = false;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture_path = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &capture_width, &capture_height) != 2 ||
                capture_width < 64 || capture_height < 64) {
                CE_ERROR("arcade demo: invalid --size (expected WxH)");
                return 2;
            }
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frames = atoi(argv[++i]);
            if (frames < 1)
                frames = 1;
        } else if (strcmp(argv[i], "--hidden") == 0) {
            hidden = true;
        } else if (strcmp(argv[i], "--save") == 0 && i + 1 < argc) {
            save_path = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            CE_ERROR("arcade demo: unknown argument '%s'", argv[i]);
            print_usage(argv[0]);
            return 2;
        }
    }

    bool capture_mode = capture_path != NULL;
    if (capture_mode && frames < 0)
        frames = 3;

    ce_app_config config;
    memset(&config, 0, sizeof(config));
    config.title = "Cardboard Engine - Cardboard Arcade";
    config.width = capture_mode ? capture_width : 1600;
    config.height = capture_mode ? capture_height : 900;
    config.vsync = !capture_mode;
    config.hidden = hidden || capture_mode;
    config.resizable = true;
    if (!ce_platform_init(&config))
        return 1;

    arcade d;
    memset(&d, 0, sizeof(d));
    d.save_path = save_path;
    snprintf(d.player_name, sizeof(d.player_name), "PLAYER");
    d.rng_state = 0x51A7C0DEu;
    d.mode_index = 1;
    d.round_duration = MODE_SECONDS[d.mode_index];
    d.hot_index = -1;
    d.ui = ce_ui_create();
    d.registry = ce_resource_registry_create();
    d.scene = ce_scene_create();
    d.renderer = ce_renderer_create();
    d.batcher = ce_batcher_create();
    bool ok = d.ui != NULL && d.registry != NULL && d.scene != NULL &&
              d.renderer != NULL && d.batcher != NULL;
    if (!ensure(ok, "could not create engine objects")) {
        ce_ui_destroy(d.ui);
        ce_resource_registry_destroy(d.registry);
        ce_scene_destroy(d.scene);
        ce_renderer_destroy(d.renderer);
        ce_batcher_destroy(d.batcher);
        ce_platform_shutdown();
        return 1;
    }

    ce_ui_theme theme = ce_ui_theme_default();
    theme.panel = ce_color_make(0.11f, 0.09f, 0.08f, 0.94f);
    theme.panel_header = ce_color_make(0.58f, 0.36f, 0.16f, 1.0f);
    theme.border = ce_color_make(0.82f, 0.63f, 0.40f, 1.0f);
    theme.accent = ce_color_make(1.0f, 0.62f, 0.22f, 1.0f);
    ce_ui_set_theme(d.ui, &theme);

    ce_renderer_set_sun(d.renderer, ce_v3_make(-0.34f, 0.82f, 0.46f),
                        ce_color_rgb(1.0f, 0.93f, 0.82f), 1.35f);
    ce_renderer_set_ambient(d.renderer, ce_color_rgb(0.50f, 0.56f, 0.66f),
                            ce_color_rgb(0.32f, 0.25f, 0.18f));
    ce_renderer_set_fog(d.renderer, ce_color_rgb(0.74f, 0.69f, 0.61f), 0.008f);
    ce_renderer_set_backdrop(d.renderer, ce_color_rgb(0.28f, 0.36f, 0.52f),
                             ce_color_rgb(0.90f, 0.74f, 0.56f));
    ce_renderer_set_post_process_enabled(d.renderer, true);

    if (!build_resources(&d) || !build_scene(&d) || !build_audio(&d, capture_mode)) {
        if (d.mixer != NULL)
            ce_audio_mixer_destroy(d.mixer);
        ce_audio_sound_destroy(d.tone_hit);
        ce_audio_sound_destroy(d.tone_miss);
        ce_audio_sound_destroy(d.tone_start);
        ce_audio_sound_destroy(d.tone_end);
        ce_audio_sound_destroy(d.tone_hum);
        ce_particles_destroy(d.particles);
        ce_physics_destroy(d.physics);
        ce_anim_clip_destroy(d.lamp_clip);
        ce_ui_destroy(d.ui);
        ce_resource_registry_destroy(d.registry);
        ce_scene_destroy(d.scene);
        ce_renderer_destroy(d.renderer);
        ce_batcher_destroy(d.batcher);
        ce_mesh_destroy(d.crate_mesh);
        ce_mesh_destroy(d.floor_mesh);
        ce_mesh_destroy(d.lamp_mesh);
        ce_texture_destroy(d.cardboard_tex);
        ce_texture_destroy(d.checker_tex);
        ce_platform_shutdown();
        return 1;
    }

    set_hot(&d, -1);
    set_status(&d, "READY - PRESS START");

    if (capture_mode) {
        start_round(&d);
        handle_target(&d, d.hot_index);
        set_hot(&d, d.hot_index);
        for (int i = 0; i < 12; ++i) {
            ce_scene_update(d.scene, 1.0f / 60.0f);
            ce_particles_update(d.particles, 1.0f / 60.0f);
        }
    }

    ce_framebuffer *capture_target = NULL;
    if (capture_mode) {
        capture_target = ce_framebuffer_create(capture_width, capture_height, true);
        if (!ensure(capture_target != NULL, "could not create capture framebuffer")) {
            ce_audio_mixer_destroy(d.mixer);
            ce_audio_sound_destroy(d.tone_hit);
            ce_audio_sound_destroy(d.tone_miss);
            ce_audio_sound_destroy(d.tone_start);
            ce_audio_sound_destroy(d.tone_end);
            ce_audio_sound_destroy(d.tone_hum);
            ce_particles_destroy(d.particles);
            ce_physics_destroy(d.physics);
            ce_anim_clip_destroy(d.lamp_clip);
            ce_ui_destroy(d.ui);
            ce_resource_registry_destroy(d.registry);
            ce_scene_destroy(d.scene);
            ce_renderer_destroy(d.renderer);
            ce_batcher_destroy(d.batcher);
            ce_mesh_destroy(d.crate_mesh);
            ce_mesh_destroy(d.floor_mesh);
            ce_mesh_destroy(d.lamp_mesh);
            ce_texture_destroy(d.cardboard_tex);
            ce_texture_destroy(d.checker_tex);
            ce_platform_shutdown();
            return 1;
        }
    }

    int viewport_width = capture_mode ? capture_width : ce_platform_width();
    int viewport_height = capture_mode ? capture_height : ce_platform_height();
    bool running = true;
    bool failed = false;
    int rendered = 0;
    float scene_time = capture_mode ? 2.0f : 0.0f;

    while (running) {
        if (!ce_platform_poll())
            break;
        const ce_input *input = ce_platform_input();
        if (!capture_mode) {
            if (input->key_pressed[CE_KEY_ESCAPE] ||
                (input->pad_connected && input->pad_pressed[CE_PAD_OPTIONS]))
                break;
        }
        if (capture_mode && rendered >= frames)
            break;

        float dt = capture_mode ? (1.0f / 60.0f) : ce_platform_delta_time();
        if (dt > 0.1f)
            dt = 0.1f;
        viewport_width = capture_mode ? capture_width : ce_platform_width();
        viewport_height = capture_mode ? capture_height : ce_platform_height();
        if (viewport_width <= 0 || viewport_height <= 0)
            continue;

        scene_time += dt;

        if (d.running) {
            d.time_left -= dt;
            if (d.time_left <= 0.0f)
                end_round(&d);
        }
        ce_scene_update(d.scene, dt);
        ce_particles_update(d.particles, dt);
        ce_anim_player_update(&d.lamp_player, d.scene, dt);
        update_camera(&d, (float)viewport_width / (float)viewport_height, scene_time);

        if (capture_mode)
            ce_framebuffer_bind(capture_target);

        ce_renderer_begin(d.renderer, &d.camera, viewport_width, viewport_height,
                          scene_time);
        ce_renderer_draw_scene(d.renderer, d.scene);
        ce_renderer_end(d.renderer);

        ce_render_stats stats;
        ce_renderer_get_stats(d.renderer, &stats);
        if (rendered == 0)
            CE_INFO("frame 0: %d draws, %d shadow casts (%d casters), %d contact, "
                    "%d entities",
                    stats.mesh_draws, stats.shadow_draws, stats.shadow_casters,
                    stats.contact_shadows, ce_scene_entity_count(d.scene));

        ce_batcher_begin(d.batcher, (float)viewport_width, (float)viewport_height);
        draw_stage_overlay(&d, (float)viewport_width, (float)viewport_height);
        draw_panel(&d, input, (float)viewport_width, (float)viewport_height, dt);
        ce_batcher_end(d.batcher);

        ++rendered;
        if (capture_mode) {
            if (rendered >= frames) {
                if (!capture_frame(capture_target, capture_path))
                    failed = true;
                ce_framebuffer_bind_default();
                running = false;
            }
        } else {
            if (frames > 0 && rendered >= frames)
                running = false;
            ce_platform_present();
        }
        if (!capture_mode && ce_platform_should_close())
            break;
    }

    ce_framebuffer_destroy(capture_target);
    ce_batcher_destroy(d.batcher);
    ce_ui_destroy(d.ui);
    ce_renderer_destroy(d.renderer);
    ce_audio_mixer_destroy(d.mixer);
    ce_audio_sound_destroy(d.tone_hit);
    ce_audio_sound_destroy(d.tone_miss);
    ce_audio_sound_destroy(d.tone_start);
    ce_audio_sound_destroy(d.tone_end);
    ce_audio_sound_destroy(d.tone_hum);
    ce_particles_destroy(d.particles);
    ce_physics_destroy(d.physics);
    ce_anim_clip_destroy(d.lamp_clip);
    ce_scene_destroy(d.scene);
    ce_resource_registry_destroy(d.registry);
    ce_mesh_destroy(d.crate_mesh);
    ce_mesh_destroy(d.floor_mesh);
    ce_mesh_destroy(d.lamp_mesh);
    ce_texture_destroy(d.cardboard_tex);
    ce_texture_destroy(d.checker_tex);
    ce_platform_shutdown();
    return failed ? 1 : 0;
}
