/* Included by tests/render_tests.c. Kept in its own file so the LOD renderer
 * tests can be developed without conflicting with other test fragments. */

static void test_lod_renderer(const test_rig *rig, ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target == NULL)
        return;

    ce_mesh *near_mesh = ce_mesh_box(ce_v3_make(0.8f, 0.8f, 0.8f), 2.0f);
    ce_mesh *far_mesh = ce_mesh_cone(0.6f, 1.0f, 16);
    CHECK(near_mesh != NULL && far_mesh != NULL);

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene != NULL && near_mesh != NULL && far_mesh != NULL) {
        ce_entity entity =
            spawn_box(scene, rig, ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1), &rig->opaque,
                      false, NULL, "lod target");
        const ce_mesh *levels[3] = {rig->box, near_mesh, far_mesh};
        float distances[2] = {5.0f, 15.0f};
        CHECK(ce_scene_set_lod(scene, entity, levels, 3, distances, 0.0f));

        ce_camera near_camera =
            ce_camera_create(ce_v3_make(0, 0, 3), ce_v3_make(0, 0, 0), 320.0f / 180.0f);
        ce_camera mid_camera =
            ce_camera_create(ce_v3_make(0, 0, 10), ce_v3_make(0, 0, 0), 320.0f / 180.0f);
        ce_camera far_camera =
            ce_camera_create(ce_v3_make(0, 0, 25), ce_v3_make(0, 0, 0), 320.0f / 180.0f);
        ce_render_stats stats;

        /* Level 0 is counted as a LOD entity but not as a LOD draw. */
        CHECK(render_capture(renderer, scene, &near_camera, target, 320, 180, false, false,
                             NULL, &stats));
        CHECK(stats.lod_entities == 1);
        CHECK(stats.lod_draws == 0);
        CHECK(ce_scene_lod_selected(scene, entity) == 0);

        /* Level 1 uses the alternate mesh and counts one main-pass draw. */
        CHECK(render_capture(renderer, scene, &mid_camera, target, 320, 180, false, false,
                             NULL, &stats));
        CHECK(stats.lod_entities == 1);
        CHECK(stats.lod_draws == 1);
        CHECK(ce_scene_lod_selected(scene, entity) == 1);

        /* Level 2 is still a single main-pass draw. */
        CHECK(render_capture(renderer, scene, &far_camera, target, 320, 180, false, false,
                             NULL, &stats));
        CHECK(stats.lod_entities == 1);
        CHECK(stats.lod_draws == 1);
        CHECK(ce_scene_lod_selected(scene, entity) == 2);

        /* Moving close again returns to level 0 with no LOD draws. */
        CHECK(render_capture(renderer, scene, &near_camera, target, 320, 180, false, false,
                             NULL, &stats));
        CHECK(stats.lod_entities == 1);
        CHECK(stats.lod_draws == 0);
        CHECK(ce_scene_lod_selected(scene, entity) == 0);

        /* Clearing LOD removes both entity and draw counts. */
        ce_scene_clear_lod(scene, entity);
        CHECK(render_capture(renderer, scene, &mid_camera, target, 320, 180, false, false,
                             NULL, &stats));
        CHECK(stats.lod_entities == 0);
        CHECK(stats.lod_draws == 0);

        /* Non-LOD entities do not add to either count. */
        CHECK(ce_scene_set_lod(scene, entity, levels, 3, distances, 0.0f));
        (void)spawn_box(scene, rig, ce_v3_make(2, 0, 0), ce_v3_make(0.5f, 0.5f, 0.5f),
                        &rig->opaque, false, NULL, "non-lod");
        CHECK(render_capture(renderer, scene, &mid_camera, target, 320, 180, false, false,
                             NULL, &stats));
        CHECK(stats.lod_entities == 1);
        CHECK(stats.lod_draws == 1);
    }

    ce_scene_destroy(scene);
    if (near_mesh != NULL)
        ce_mesh_destroy(near_mesh);
    if (far_mesh != NULL)
        ce_mesh_destroy(far_mesh);
    ce_framebuffer_destroy(target);
}
