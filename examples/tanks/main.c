/* Cardboard Tanks - entry point: live play, or a deterministic capture.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static command read_input(const ce_input *in, const world *w, const view *v)
{
    command c = {0};
    c.move.x = (float)(in->key_down[CE_KEY_D] || in->key_down[CE_KEY_RIGHT]) - (float)(in->key_down[CE_KEY_A] || in->key_down[CE_KEY_LEFT]);
    c.move.y = (float)(in->key_down[CE_KEY_S] || in->key_down[CE_KEY_DOWN]) - (float)(in->key_down[CE_KEY_W] || in->key_down[CE_KEY_UP]);
    c.aim_at = view_pick(v, in->mouse_x, in->mouse_y, ce_platform_width(), ce_platform_height());
    c.fire = in->mouse_pressed[CE_MOUSE_LEFT];
    c.lay_mine = in->key_pressed[CE_KEY_SPACE] || in->mouse_pressed[CE_MOUSE_RIGHT];
    c.confirm = c.fire || in->key_pressed[CE_KEY_ENTER];
    if (in->pad_connected) {
        ce_v2 l = in->pad_left_stick, r = in->pad_right_stick;
        if (l.x * l.x + l.y * l.y > 0.06f)
            c.move = l;
        if (r.x * r.x + r.y * r.y > 0.1f)
            c.aim_at = ce_v2_make(w->tanks[0].pos.x + r.x * 5, w->tanks[0].pos.y + r.y * 5);
        c.fire |= in->pad_pressed[CE_PAD_R2] || in->pad_pressed[CE_PAD_R1];
        c.lay_mine |= in->pad_pressed[CE_PAD_CROSS];
        c.confirm |= in->pad_pressed[CE_PAD_CROSS];
    }
    return c;
}

static void play_live(world *w, view *v, sound *s)
{
    ce_audio_device_start(sound_mixer(s));
    float pending = 0.0f;
    command held = {0};
    while (ce_platform_poll() && !ce_platform_should_close()) {
        const ce_input *in = ce_platform_input();
        if (in->key_pressed[CE_KEY_ESCAPE])
            break;
        /* Button presses are kept until a tick consumes them. */
        command now = read_input(in, w, v);
        now.fire |= held.fire;
        now.lay_mine |= held.lay_mine;
        now.confirm |= held.confirm;
        held = now;
        pending = ce_minf(pending + ce_platform_delta_time(), 0.1f);
        for (; pending >= TICK; pending -= TICK) {
            world_tick(w, &held);
            view_tick(v, w);
            sound_tick(s, w);
            held.fire = held.lay_mine = held.confirm = false;
        }
        view_draw(v, w, ce_platform_width(), ce_platform_height());
        ce_platform_present();
    }
}

/* Lets the autopilot play for a number of ticks, then writes one PNG frame. */
static bool capture(world *w, view *v, const char *path, int width, int height, int frames)
{
    const command none = {0};
    for (int i = 0; i < frames; ++i) {
        world_tick(w, &none);
        view_tick(v, w);
    }
    ce_framebuffer *target = ce_framebuffer_create(width, height, true);
    unsigned char *pixels = malloc((size_t)width * (size_t)height * 4u);
    bool ok = target != NULL && pixels != NULL;
    if (ok) {
        ce_framebuffer_bind(target);
        view_draw(v, w, width, height);
        ce_framebuffer_bind_default();
        ok = ce_framebuffer_read_pixels(target, pixels) &&
             ce_image_write_png(path, width, height, pixels, true);
    }
    free(pixels);
    ce_framebuffer_destroy(target);
    return ok;
}

static void print_usage(const char *program)
{
    printf("Cardboard Tanks\n"
           "  %s [--autoplay] [--seed N] [--size WxH] [--capture PATH.png] [--frames N]\n"
           "  WASD drive, mouse aim, left click fire, Space mine, Escape exit\n", program);
}

int main(int argc, char **argv)
{
    bool autoplay = false;
    uint64_t seed = 1;
    int width = 1600, height = 900, frames = 600;
    const char *path = NULL;
    for (int i = 1; i < argc; ++i) {
        const char *value = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(argv[i], "--autoplay") == 0) {
            autoplay = true;
        } else if (strcmp(argv[i], "--seed") == 0 && value != NULL) {
            seed = strtoull(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--capture") == 0 && value != NULL) {
            path = argv[++i];
        } else if (strcmp(argv[i], "--frames") == 0 && value != NULL) {
            frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--size") == 0 && value != NULL &&
                   sscanf(value, "%dx%d", &width, &height) == 2 && width >= 64 && height >= 64) {
            ++i;
        } else {
            print_usage(argv[0]);
            return strcmp(argv[i], "--help") == 0 ? 0 : 2;
        }
    }

    ce_app_config config = {.title = "Cardboard Tanks", .width = width, .height = height,
                            .vsync = path == NULL, .hidden = path != NULL, .resizable = true};
    if (!ce_platform_init(&config))
        return 1;
    static world w;
    world_init(&w, seed, autoplay || path != NULL);
    view *v = view_create();
    int code = 0;
    if (path != NULL) {
        code = capture(&w, v, path, width, height, frames) ? 0 : 1;
    } else {
        sound *s = sound_create();
        play_live(&w, v, s);
        sound_destroy(s);
    }
    view_destroy(v);
    ce_navgrid_destroy(w.nav);
    ce_platform_shutdown();
    return code;
}
