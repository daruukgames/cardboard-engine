/* Included by tests/ce_tests.c. Kept in its own file so the LOD host tests can
 * be developed without conflicting with other test fragments. */

static void test_lod(void)
{
    ce_mesh meshes[5];
    memset(meshes, 0, sizeof(meshes));
    for (int i = 0; i < 5; ++i) {
        meshes[i].bounding_center = ce_v3_make(0, 0, 0);
        meshes[i].bounding_min = ce_v3_make(-1, -1, -1);
        meshes[i].bounding_max = ce_v3_make(1, 1, 1);
        meshes[i].bounding_radius = 1.0f + (float)i;
    }
    ce_mesh *base = &meshes[0];
    ce_mesh *alt1 = &meshes[1];
    ce_mesh *alt2 = &meshes[2];
    ce_mesh *other = &meshes[3];

    const ce_mesh *two[2] = {base, alt1};
    const ce_mesh *three[3] = {base, alt1, alt2};
    float distances2[2] = {10.0f, 20.0f};

    CHECK(!ce_scene_set_lod(NULL, CE_ENTITY_INVALID, two, 2, distances2, 0.0f));
    CHECK(ce_scene_lod_level_count(NULL, CE_ENTITY_INVALID) == 0);
    CHECK(ce_scene_lod_selected(NULL, CE_ENTITY_INVALID) == -1);
    CHECK(ce_scene_lod_mesh(NULL, CE_ENTITY_INVALID, 0) == NULL);
    CHECK(ce_scene_lod_select(NULL, CE_ENTITY_INVALID, ce_v3_make(0, 0, 0)) == -1);

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;

    ce_entity entity = ce_scene_spawn(scene);
    CHECK(entity.id != 0);

    /* An entity needs a base mesh before LOD can be attached. */
    CHECK(!ce_scene_set_lod(scene, entity, two, 2, distances2, 0.0f));
    CHECK(ce_scene_lod_level_count(scene, entity) == 0);
    CHECK(ce_scene_lod_selected(scene, entity) == -1);
    CHECK(ce_scene_lod_mesh(scene, entity, 0) == NULL);

    ce_scene_set_mesh(scene, entity, base, NULL);

    ce_entity invalid_generation = {(uint32_t)entity.id, entity.generation + 100u};
    const ce_mesh *wrong_first[2] = {alt1, alt2};
    const ce_mesh *null_entry[2] = {base, NULL};
    float negative_distance[2] = {-1.0f, 20.0f};
    float decreasing_distance[2] = {20.0f, 10.0f};
    float nan_distance[2] = {NAN, 20.0f};
    float inf_distance[2] = {INFINITY, 20.0f};

    CHECK(!ce_scene_set_lod(scene, CE_ENTITY_INVALID, two, 2, distances2, 0.0f));
    CHECK(!ce_scene_set_lod(scene, invalid_generation, two, 2, distances2, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, NULL, 2, distances2, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, two, 0, distances2, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, three, CE_SCENE_MAX_LOD_LEVELS + 1,
                            distances2, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, wrong_first, 2, distances2, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, null_entry, 2, distances2, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, two, 2, NULL, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, two, 2, negative_distance, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, three, 3, decreasing_distance, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, two, 2, nan_distance, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, two, 2, inf_distance, 0.0f));
    CHECK(!ce_scene_set_lod(scene, entity, two, 2, distances2, -0.1f));
    CHECK(!ce_scene_set_lod(scene, entity, two, 2, distances2, NAN));
    CHECK(!ce_scene_set_lod(scene, entity, two, 2, distances2, INFINITY));
    CHECK(ce_scene_lod_level_count(scene, entity) == 0);
    CHECK(ce_scene_lod_selected(scene, entity) == -1);

    /* Valid three-level LOD. */
    CHECK(ce_scene_set_lod(scene, entity, three, 3, distances2, 2.0f));
    CHECK(ce_scene_lod_level_count(scene, entity) == 3);
    CHECK(ce_scene_lod_selected(scene, entity) == 0);
    CHECK(ce_scene_lod_mesh(scene, entity, 0) == base);
    CHECK(ce_scene_lod_mesh(scene, entity, 1) == alt1);
    CHECK(ce_scene_lod_mesh(scene, entity, 2) == alt2);
    CHECK(ce_scene_lod_mesh(scene, entity, -1) == NULL);
    CHECK(ce_scene_lod_mesh(scene, entity, 3) == NULL);

    /* A failed replacement leaves the existing LOD configuration intact. */
    CHECK(!ce_scene_set_lod(scene, entity, wrong_first, 2, distances2, 0.0f));
    CHECK(ce_scene_lod_level_count(scene, entity) == 3);
    CHECK(ce_scene_lod_selected(scene, entity) == 0);
    CHECK(ce_scene_lod_mesh(scene, entity, 1) == alt1);

    /* Thresholds: distances 10 and 20 with hysteresis 2. */
    CHECK(ce_scene_lod_select(scene, entity, ce_v3_make(0, 0, 5)) == 0);
    CHECK(ce_scene_lod_select(scene, entity, ce_v3_make(0, 0, 11)) == 0);
    CHECK(ce_scene_lod_select(scene, entity, ce_v3_make(0, 0, 13)) == 1);
    CHECK(ce_scene_lod_select(scene, entity, ce_v3_make(0, 0, 9)) == 1);
    CHECK(ce_scene_lod_select(scene, entity, ce_v3_make(0, 0, 7)) == 0);

    /* Crossing multiple thresholds in one update. */
    CHECK(ce_scene_lod_select(scene, entity, ce_v3_make(0, 0, 30)) == 2);
    CHECK(ce_scene_lod_selected(scene, entity) == 2);
    CHECK(ce_scene_lod_select(scene, entity, ce_v3_make(0, 0, 0)) == 0);

    /* Transforms refresh the world position immediately. */
    ce_scene_set_transform(scene, entity, ce_v3_make(100, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    CHECK(ce_scene_lod_select(scene, entity, ce_v3_make(0, 0, 0)) == 2);
    CHECK(ce_scene_lod_selected(scene, entity) == 2);

    /* Zero hysteresis switches only when strictly crossing a threshold. */
    ce_entity exact = ce_scene_spawn(scene);
    ce_scene_set_mesh(scene, exact, base, NULL);
    float one_distance[1] = {5.0f};
    CHECK(ce_scene_set_lod(scene, exact, two, 2, one_distance, 0.0f));
    CHECK(ce_scene_lod_select(scene, exact, ce_v3_make(0, 0, 5)) == 0);
    CHECK(ce_scene_lod_select(scene, exact, ce_v3_make(0, 0, 5.001f)) == 1);
    CHECK(ce_scene_lod_select(scene, exact, ce_v3_make(0, 0, 5)) == 1);
    CHECK(ce_scene_lod_select(scene, exact, ce_v3_make(0, 0, 4.999f)) == 0);

    /* Single level accepts a NULL distance list. */
    ce_entity single = ce_scene_spawn(scene);
    ce_scene_set_mesh(scene, single, base, NULL);
    const ce_mesh *one_level[1] = {base};
    CHECK(ce_scene_set_lod(scene, single, one_level, 1, NULL, 0.0f));
    CHECK(ce_scene_lod_level_count(scene, single) == 1);
    CHECK(ce_scene_lod_selected(scene, single) == 0);
    CHECK(ce_scene_lod_mesh(scene, single, 0) == base);
    CHECK(ce_scene_lod_mesh(scene, single, 1) == NULL);
    CHECK(ce_scene_lod_select(scene, single, ce_v3_make(0, 0, 100)) == 0);

    ce_scene_clear_lod(scene, single);
    CHECK(ce_scene_lod_level_count(scene, single) == 0);
    CHECK(ce_scene_lod_selected(scene, single) == -1);
    CHECK(ce_scene_lod_mesh(scene, single, 0) == NULL);
    CHECK(ce_scene_lod_select(scene, single, ce_v3_make(0, 0, 1)) == -1);

    ce_entity plain = ce_scene_spawn(scene);
    CHECK(ce_scene_lod_level_count(scene, plain) == 0);
    CHECK(ce_scene_lod_selected(scene, plain) == -1);
    CHECK(ce_scene_lod_mesh(scene, plain, 0) == NULL);
    CHECK(ce_scene_lod_select(scene, plain, ce_v3_make(0, 0, 1)) == -1);
    CHECK(ce_scene_lod_select(scene, CE_ENTITY_INVALID, ce_v3_make(0, 0, 1)) == -1);

    /* Setting the same base mesh keeps LOD; a different mesh or NULL clears it. */
    ce_scene_set_mesh(scene, entity, base, NULL);
    CHECK(ce_scene_lod_level_count(scene, entity) == 3);
    ce_scene_set_mesh(scene, entity, other, NULL);
    CHECK(ce_scene_lod_level_count(scene, entity) == 0);
    CHECK(ce_scene_lod_selected(scene, entity) == -1);
    CHECK(ce_scene_lod_mesh(scene, entity, 0) == NULL);
    const ce_mesh *other_levels[2] = {other, alt1};
    CHECK(ce_scene_set_lod(scene, entity, other_levels, 2, one_distance, 0.5f));
    CHECK(ce_scene_lod_level_count(scene, entity) == 2);
    ce_scene_set_mesh(scene, entity, NULL, NULL);
    CHECK(ce_scene_lod_level_count(scene, entity) == 0);
    CHECK(ce_scene_lod_selected(scene, entity) == -1);

    /* Cloning copies the LOD configuration and starts the copy at level 0. */
    ce_entity source = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, source, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(scene, source, base, NULL);
    CHECK(ce_scene_set_lod(scene, source, three, 3, distances2, 2.0f));
    CHECK(ce_scene_lod_select(scene, source, ce_v3_make(0, 0, 30)) == 2);
    CHECK(ce_scene_lod_selected(scene, source) == 2);
    ce_entity clone = ce_scene_clone(scene, source);
    CHECK(clone.id != 0);
    CHECK(ce_scene_lod_level_count(scene, clone) == 3);
    CHECK(ce_scene_lod_selected(scene, clone) == 0);
    CHECK(ce_scene_lod_mesh(scene, clone, 0) == base);
    CHECK(ce_scene_lod_mesh(scene, clone, 1) == alt1);
    CHECK(ce_scene_lod_mesh(scene, clone, 2) == alt2);
    CHECK(ce_scene_lod_select(scene, clone, ce_v3_make(0, 0, 30)) == 2);

    ce_scene_destroy(scene);
}
