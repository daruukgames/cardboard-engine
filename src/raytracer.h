/*
 * Cardboard Engine - internal ray-tracer bridge used by the renderer.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef CE_RAYTRACER_H
#define CE_RAYTRACER_H

#include "internal.h"

/* Traces into the ray tracer's private output target without uploading it to
 * a caller framebuffer. The renderer uses this to keep post-processing in
 * charge of the final composite. */
bool ce__raytracer_render(ce_raytracer *raytracer, const ce_scene *scene,
                          const ce_camera *camera, int width, int height,
                          const ce_raytrace_settings *settings);
/* Blits the last private output target to target_fbo, scaling to width/height. */
void ce__raytracer_blit_to_fbo(const ce_raytracer *raytracer, GLuint target_fbo,
                               int width, int height);
/* Texture holding the last traced frame, for post-processing to sample. */
GLuint ce__raytracer_output_texture(const ce_raytracer *raytracer);

#endif /* CE_RAYTRACER_H */
