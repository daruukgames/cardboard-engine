/* Included by tests/ce_tests.c. Kept in its own file so the mesh collider
 * tests can be developed without conflicting with other test fragments. */

static int mesh_add_quad(ce_physics *world, ce_v3 v0, ce_v3 v1, ce_v3 v2, ce_v3 v3,
                         ce_v3 position, uint32_t layer, uint32_t mask)
{
    ce_v3 vertices[4] = {v0, v1, v2, v3};
    int indices[6] = {0, 1, 2, 0, 2, 3};
    ce_physics_body_desc desc = ce_physics_body_desc_default();
    desc.shape = CE_BODY_MESH;
    desc.position = position;
    desc.mass = 0.0f;
    desc.use_gravity = false;
    desc.layer = layer;
    desc.mask = mask;
    desc.mesh_vertices = vertices;
    desc.mesh_vertex_count = 4;
    desc.mesh_indices = indices;
    desc.mesh_index_count = 6;
    return ce_physics_add_body(world, &desc);
}

static int mesh_add_floor(ce_physics *world, float y, uint32_t layer, uint32_t mask)
{
    return mesh_add_quad(world, ce_v3_make(-4, y, -4), ce_v3_make(4, y, -4),
                         ce_v3_make(4, y, 4), ce_v3_make(-4, y, 4),
                         ce_v3_make(0, 0, 0), layer, mask);
}

static int mesh_add_wall(ce_physics *world, float x, uint32_t layer, uint32_t mask)
{
    return mesh_add_quad(world, ce_v3_make(x, 0, -2), ce_v3_make(x, 2, -2),
                         ce_v3_make(x, 2, 2), ce_v3_make(x, 0, 2),
                         ce_v3_make(0, 0, 0), layer, mask);
}

static int mesh_add_ramp(ce_physics *world, float height, uint32_t layer, uint32_t mask)
{
    return mesh_add_quad(world, ce_v3_make(-4, 0, -4), ce_v3_make(4, 0, -4),
                         ce_v3_make(4, height, 4), ce_v3_make(-4, height, 4),
                         ce_v3_make(0, 0, 0), layer, mask);
}

static void mesh_simulate(ce_physics *world, int steps)
{
    for (int i = 0; i < steps; ++i)
        ce_physics_update(world, NULL, 1.0f / 60.0f);
}

typedef struct mesh_contact_probe {
    int contacts;
    int mesh_pairs;
    int mesh_handle;
} mesh_contact_probe;

static void mesh_contact_cb(ce_physics *world, int a, int b, ce_v3 point, ce_v3 normal,
                            float depth, void *user)
{
    (void)world;
    (void)point;
    (void)normal;
    (void)depth;
    mesh_contact_probe *probe = (mesh_contact_probe *)user;
    ++probe->contacts;
    if (a == probe->mesh_handle || b == probe->mesh_handle)
        ++probe->mesh_pairs;
}

static void test_mesh_collider(void)
{
    ce_physics_body_desc defaults = ce_physics_body_desc_default();
    CHECK(defaults.mesh_vertices == NULL);
    CHECK(defaults.mesh_vertex_count == 0);
    CHECK(defaults.mesh_indices == NULL);
    CHECK(defaults.mesh_index_count == 0);

    /* --- descriptor validation and lifetime --- */
    ce_v3 floor_vertices[4] = {ce_v3_make(-4, 0, -4), ce_v3_make(4, 0, -4),
                               ce_v3_make(4, 0, 4), ce_v3_make(-4, 0, 4)};
    int floor_indices[6] = {0, 1, 2, 0, 2, 3};
    ce_physics_body_desc mesh_desc = ce_physics_body_desc_default();
    mesh_desc.shape = CE_BODY_MESH;
    mesh_desc.position = ce_v3_make(0, 0, 0);
    mesh_desc.mass = 0.0f;
    mesh_desc.use_gravity = false;
    mesh_desc.mesh_vertices = floor_vertices;
    mesh_desc.mesh_vertex_count = 4;
    mesh_desc.mesh_indices = floor_indices;
    mesh_desc.mesh_index_count = 6;

    ce_physics *world = ce_physics_create();
    CHECK(world != NULL);
    CHECK(ce_physics_add_body(NULL, &mesh_desc) == -1);
    CHECK(ce_physics_add_body(world, NULL) == -1);

    ce_physics_body_desc bad = mesh_desc;
    bad.mesh_vertices = NULL;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    bad = mesh_desc;
    bad.mesh_indices = NULL;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    bad = mesh_desc;
    bad.mesh_vertex_count = 2;
    bad.mesh_index_count = 3;
    bad.mesh_indices = (const int *)floor_indices;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    bad = mesh_desc;
    bad.mesh_vertex_count = CE_PHYSICS_MAX_MESH_VERTICES + 1;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    bad = mesh_desc;
    bad.mesh_index_count = 2;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    bad = mesh_desc;
    bad.mesh_index_count = 4; /* not a multiple of three */
    CHECK(ce_physics_add_body(world, &bad) == -1);
    bad = mesh_desc;
    bad.mesh_index_count = CE_PHYSICS_MAX_MESH_INDICES + 3;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    int bad_indices[6] = {0, 1, 2, 0, 2, 4};
    bad = mesh_desc;
    bad.mesh_indices = bad_indices;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    int negative_indices[6] = {0, 1, 2, 0, -1, 3};
    bad = mesh_desc;
    bad.mesh_indices = negative_indices;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    ce_v3 nan_vertices[4] = {floor_vertices[0], floor_vertices[1], floor_vertices[2],
                             floor_vertices[3]};
    nan_vertices[1].y = NAN;
    bad = mesh_desc;
    bad.mesh_vertices = nan_vertices;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    bad = mesh_desc;
    bad.mass = 1.0f;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    bad = mesh_desc;
    bad.is_trigger = true;
    CHECK(ce_physics_add_body(world, &bad) == -1);
    CHECK(ce_physics_body_count(world) == 0);

    int mesh_handle = ce_physics_add_body(world, &mesh_desc);
    CHECK(mesh_handle > 0);
    CHECK(ce_physics_body_count(world) == 1);
    CHECK(nearly(ce_physics_body_velocity(world, mesh_handle).y, 0.0f, 0.0f));
    CHECK(ce_physics_add_impulse(world, mesh_handle, ce_v3_make(0, 50, 0)));
    CHECK(nearly(ce_physics_body_velocity(world, mesh_handle).y, 0.0f, 0.0f));

    /* Vertices are copied by add_body: mutating the source does not move it. */
    floor_vertices[0].y = -50.0f;
    floor_vertices[1].y = -50.0f;
    floor_vertices[2].y = -50.0f;
    floor_vertices[3].y = -50.0f;
    ce_physics_ray_hit hit;
    CHECK(ce_physics_raycast(world, ce_v3_make(0, 5, 0), ce_v3_make(0, -1, 0), 10.0f,
                             0xFFFFFFFFu, &hit));
    CHECK(hit.body == mesh_handle && nearly(hit.distance, 5.0f, 1e-4f));

    CHECK(ce_physics_remove_body(world, mesh_handle));
    CHECK(!ce_physics_remove_body(world, mesh_handle));
    CHECK(ce_physics_body_count(world) == 0);
    CHECK(!ce_physics_raycast(world, ce_v3_make(0, 5, 0), ce_v3_make(0, -1, 0), 10.0f,
                              0xFFFFFFFFu, &hit));
    floor_vertices[0].y = 0.0f;
    floor_vertices[1].y = 0.0f;
    floor_vertices[2].y = 0.0f;
    floor_vertices[3].y = 0.0f;
    int second_handle = ce_physics_add_body(world, &mesh_desc);
    CHECK(second_handle > mesh_handle);
    CHECK(ce_physics_body_count(world) == 1);
    ce_physics_destroy(world);

    /* --- sphere, box, capsule and convex bodies settle on a mesh floor --- */
    world = ce_physics_create();
    ce_physics_set_fixed_timestep(world, 1.0f / 60.0f);
    ce_physics_set_ground(world, false, 0.0f);
    int floor = mesh_add_floor(world, 0.0f, 1u, 0xFFFFFFFFu);
    CHECK(floor > 0);

    mesh_contact_probe probe;
    memset(&probe, 0, sizeof(probe));
    probe.mesh_handle = floor;
    ce_physics_set_contact_callback(world, mesh_contact_cb, &probe);

    ce_physics_body_desc sphere_desc = ce_physics_body_desc_default();
    sphere_desc.position = ce_v3_make(-1.5f, 3.0f, 0.0f);
    sphere_desc.radius = 0.5f;
    sphere_desc.restitution = 0.0f;
    int sphere = ce_physics_add_body(world, &sphere_desc);

    ce_physics_body_desc box_desc = ce_physics_body_desc_default();
    box_desc.shape = CE_BODY_BOX;
    box_desc.position = ce_v3_make(0.0f, 3.0f, 0.0f);
    box_desc.half_extents = ce_v3_make(0.5f, 0.5f, 0.5f);
    box_desc.restitution = 0.0f;
    int box = ce_physics_add_body(world, &box_desc);

    ce_physics_body_desc capsule_desc = ce_physics_body_desc_default();
    capsule_desc.shape = CE_BODY_CAPSULE;
    capsule_desc.position = ce_v3_make(1.5f, 3.0f, 0.0f);
    capsule_desc.radius = 0.4f;
    capsule_desc.half_extents = ce_v3_make(0.4f, 0.6f, 0.4f);
    capsule_desc.restitution = 0.0f;
    int capsule = ce_physics_add_body(world, &capsule_desc);

    ce_physics_body_desc convex_desc = ce_physics_body_desc_default();
    convex_desc.shape = CE_BODY_CONVEX;
    convex_desc.position = ce_v3_make(3.0f, 3.0f, 0.0f);
    convex_desc.half_extents = ce_v3_make(0.5f, 0.5f, 0.5f);
    convex_desc.restitution = 0.0f;
    int convex = ce_physics_add_body(world, &convex_desc);
    CHECK(sphere > 0 && box > 0 && capsule > 0 && convex > 0);

    mesh_simulate(world, 180);
    CHECK(nearly(ce_physics_body_position(world, sphere).y, 0.5f, 0.05f));
    CHECK(nearly(ce_physics_body_position(world, box).y, 0.5f, 0.06f));
    CHECK(nearly(ce_physics_body_position(world, capsule).y, 1.0f, 0.06f));
    CHECK(nearly(ce_physics_body_position(world, convex).y, 0.5f, 0.08f));
    CHECK(fabsf(ce_physics_body_velocity(world, sphere).y) < 0.2f);
    CHECK(fabsf(ce_physics_body_velocity(world, box).y) < 0.2f);
    CHECK(probe.contacts > 0 && probe.mesh_pairs > 0);
    CHECK(ce_physics_body_position(world, floor).y == 0.0f);
    ce_physics_destroy(world);

    /* --- sloped mesh collision response --- */
    world = ce_physics_create();
    ce_physics_set_fixed_timestep(world, 1.0f / 60.0f);
    ce_physics_set_ground(world, false, 0.0f);
    CHECK(mesh_add_ramp(world, 1.2f, 1u, 0xFFFFFFFFu) > 0);
    sphere_desc = ce_physics_body_desc_default();
    sphere_desc.position = ce_v3_make(0.0f, 2.0f, 1.0f);
    sphere_desc.radius = 0.5f;
    sphere_desc.restitution = 0.0f;
    sphere_desc.friction = 0.0f;
    sphere_desc.linear_damping = 0.0f;
    sphere = ce_physics_add_body(world, &sphere_desc);
    box_desc = ce_physics_body_desc_default();
    box_desc.shape = CE_BODY_BOX;
    box_desc.position = ce_v3_make(-2.0f, 2.5f, 0.0f);
    box_desc.half_extents = ce_v3_make(0.5f, 0.5f, 0.5f);
    box_desc.restitution = 0.0f;
    box_desc.friction = 0.9f;
    box = ce_physics_add_body(world, &box_desc);
    CHECK(sphere > 0 && box > 0);
    mesh_simulate(world, 120);
    ce_v3 sphere_pos = ce_physics_body_position(world, sphere);
    ce_v3 box_pos = ce_physics_body_position(world, box);
    /* Ramp height is y = 0.15 * (z + 4). Both bodies stay on the upper side. */
    CHECK(sphere_pos.y - 0.15f * (sphere_pos.z + 4.0f) > 0.35f);
    CHECK(box_pos.y - 0.15f * (box_pos.z + 4.0f) > 0.35f);
    CHECK(sphere_pos.y - 0.15f * (sphere_pos.z + 4.0f) < 0.8f);
    CHECK(box_pos.y - 0.15f * (box_pos.z + 4.0f) < 0.8f);
    CHECK(sphere_pos.z < 1.0f); /* low-friction sphere slides down the ramp */
    CHECK(ce_physics_raycast(world, ce_v3_make(0, 3, 0), ce_v3_make(0, -1, 0), 10.0f,
                             0xFFFFFFFFu, &hit));
    CHECK(nearly(hit.normal.y, 0.989f, 0.01f));
    CHECK(nearly(hit.normal.z, -0.148f, 0.01f));
    ce_physics_destroy(world);

    /* --- mesh raycasts: direction, normals, distances, filters and entities --- */
    world = ce_physics_create();
    ce_physics_set_ground(world, false, 0.0f);
    floor = mesh_add_floor(world, 0.0f, 1u, 0xFFFFFFFFu);
    ce_scene *scene = ce_scene_create();
    ce_entity entity = ce_scene_spawn(scene);
    CHECK(ce_physics_set_body_entity(world, floor, entity));

    CHECK(ce_physics_raycast(world, ce_v3_make(1, 5, 1), ce_v3_make(0, -1, 0), 20.0f,
                             0xFFFFFFFFu, &hit));
    CHECK(hit.body == floor);
    CHECK(nearly(hit.distance, 5.0f, 1e-4f));
    CHECK(nearly(hit.point.x, 1.0f, 1e-4f) && nearly(hit.point.y, 0.0f, 1e-4f) &&
          nearly(hit.point.z, 1.0f, 1e-4f));
    CHECK(nearly(hit.normal.x, 0.0f, 1e-4f) && nearly(hit.normal.y, 1.0f, 1e-4f) &&
          nearly(hit.normal.z, 0.0f, 1e-4f));
    CHECK(hit.entity.id == entity.id && hit.entity.generation == entity.generation);

    /* Double-sided triangle and normal facing the origin. */
    CHECK(ce_physics_raycast(world, ce_v3_make(1, -5, 1), ce_v3_make(0, 1, 0), 20.0f,
                             0xFFFFFFFFu, &hit));
    CHECK(hit.body == floor && nearly(hit.distance, 5.0f, 1e-4f));
    CHECK(nearly(hit.normal.y, -1.0f, 1e-4f));

    /* Distance limits, non-unit direction and hits behind the origin. */
    CHECK(!ce_physics_raycast(world, ce_v3_make(1, 5, 1), ce_v3_make(0, -1, 0), 4.0f,
                              0xFFFFFFFFu, &hit));
    CHECK(ce_physics_raycast(world, ce_v3_make(1, 5, 1), ce_v3_make(0, -1, 0), 6.0f,
                             0xFFFFFFFFu, &hit));
    CHECK(ce_physics_raycast(world, ce_v3_make(1, 5, 1), ce_v3_make(0, -2, 0), 20.0f,
                             0xFFFFFFFFu, &hit));
    CHECK(nearly(hit.distance, 5.0f, 1e-4f));
    CHECK(!ce_physics_raycast(world, ce_v3_make(1, 5, 1), ce_v3_make(0, 1, 0), 20.0f,
                              0xFFFFFFFFu, &hit));

    /* Layer mask filtering. */
    CHECK(ce_physics_set_body_filter(world, floor, 2u, 0xFFFFFFFFu));
    CHECK(!ce_physics_raycast(world, ce_v3_make(1, 5, 1), ce_v3_make(0, -1, 0), 20.0f, 1u,
                              &hit));
    CHECK(ce_physics_raycast(world, ce_v3_make(1, 5, 1), ce_v3_make(0, -1, 0), 20.0f, 2u,
                             &hit));
    CHECK(hit.body == floor);
    CHECK(ce_physics_set_body_filter(world, floor, 1u, 0xFFFFFFFFu));

    /* Side ray hits a vertical mesh wall with a normal toward the origin. */
    int wall = mesh_add_wall(world, 3.0f, 1u, 0xFFFFFFFFu);
    CHECK(wall > 0);
    CHECK(ce_physics_raycast(world, ce_v3_make(0, 1, 0), ce_v3_make(1, 0, 0), 10.0f,
                             0xFFFFFFFFu, &hit));
    CHECK(hit.body == wall);
    CHECK(nearly(hit.distance, 3.0f, 1e-4f));
    CHECK(nearly(hit.point.x, 3.0f, 1e-4f) && nearly(hit.point.y, 1.0f, 1e-4f) &&
          nearly(hit.point.z, 0.0f, 1e-4f));
    CHECK(nearly(hit.normal.x, -1.0f, 1e-4f) && nearly(hit.normal.y, 0.0f, 1e-4f) &&
          nearly(hit.normal.z, 0.0f, 1e-4f));
    CHECK(hit.entity.id == 0u && hit.entity.generation == 0u);

    /* --- overlap queries include mesh bodies --- */
    int handles[4] = {0, 0, 0, 0};
    CHECK(ce_physics_overlap_sphere(world, ce_v3_make(0, 0.2f, 0), 0.5f, 0xFFFFFFFFu,
                                    handles, 4) == 1);
    CHECK(handles[0] == floor);
    CHECK(ce_physics_overlap_sphere(world, ce_v3_make(0, 2.0f, 0), 0.5f, 0xFFFFFFFFu,
                                    handles, 4) == 0);
    CHECK(ce_physics_overlap_box(world, ce_v3_make(0, 0.25f, 0),
                                 ce_v3_make(0.5f, 0.5f, 0.5f), 0xFFFFFFFFu, handles,
                                 4) == 1);
    CHECK(handles[0] == floor);
    CHECK(ce_physics_overlap_box(world, ce_v3_make(0, 2.0f, 0),
                                 ce_v3_make(0.5f, 0.5f, 0.5f), 0xFFFFFFFFu, handles,
                                 4) == 0);
    CHECK(ce_physics_overlap_sphere(world, ce_v3_make(0, 0.2f, 0), 0.5f, 0xFFFFFFFFu, NULL,
                                    0) == 1);
    CHECK(ce_physics_set_body_filter(world, floor, 4u, 0xFFFFFFFFu));
    CHECK(ce_physics_overlap_sphere(world, ce_v3_make(0, 0.2f, 0), 0.5f, 1u, handles, 4) ==
          0);
    CHECK(ce_physics_overlap_sphere(world, ce_v3_make(0, 0.2f, 0), 0.5f, 4u, handles, 4) ==
          1);
    CHECK(handles[0] == floor);

    ce_scene_destroy(scene);
    ce_physics_destroy(world);

    /* --- collision filtering between mesh and dynamic bodies --- */
    world = ce_physics_create();
    ce_physics_set_fixed_timestep(world, 1.0f / 60.0f);
    ce_physics_set_ground(world, false, 0.0f);
    floor = mesh_add_floor(world, 0.0f, 4u, 0xFFFFFFFFu);
    sphere_desc = ce_physics_body_desc_default();
    sphere_desc.position = ce_v3_make(0, 2, 0);
    sphere_desc.radius = 0.5f;
    sphere_desc.restitution = 0.0f;
    sphere = ce_physics_add_body(world, &sphere_desc);
    mesh_simulate(world, 120);
    CHECK(nearly(ce_physics_body_position(world, sphere).y, 0.5f, 0.05f));
    CHECK(ce_physics_set_body_filter(world, sphere, 1u, 1u));
    CHECK(ce_physics_set_body_position(world, sphere, ce_v3_make(0, 2, 0)));
    CHECK(ce_physics_set_body_velocity(world, sphere, ce_v3_make(0, 0, 0)));
    mesh_simulate(world, 120);
    CHECK(ce_physics_body_position(world, sphere).y < -1.0f);
    ce_physics_destroy(world);

    /* --- character controller on mesh floors, ramps, steps and walls --- */
    world = ce_physics_create();
    ce_physics_set_fixed_timestep(world, 1.0f / 60.0f);
    ce_physics_set_ground(world, false, 0.0f);
    CHECK(mesh_add_floor(world, 0.0f, 1u, 0xFFFFFFFFu) > 0);
    ce_character_controller_desc cdesc = ce_character_controller_desc_default();
    cdesc.position = ce_v3_make(0, 2, 0);
    ce_character_controller *character = ce_character_controller_create(world, &cdesc);
    CHECK(character != NULL);
    if (character != NULL) {
        for (int i = 0; i < 120; ++i)
            ce_character_controller_update(character, ce_v3_make(0, 0, 0), false,
                                           1.0f / 60.0f);
        CHECK(ce_character_controller_grounded(character));
        ce_v3 char_pos = ce_character_controller_position(character);
        CHECK(nearly(char_pos.y, 0.9f, 0.03f));
        for (int i = 0; i < 60; ++i)
            ce_character_controller_update(character, ce_v3_make(2, 0, 0), false,
                                           1.0f / 60.0f);
        char_pos = ce_character_controller_position(character);
        CHECK(char_pos.x > 1.6f);
        CHECK(nearly(char_pos.y, 0.9f, 0.05f));
        CHECK(ce_character_controller_grounded(character));
        ce_character_controller_destroy(character);
    }
    ce_physics_destroy(world);

    world = ce_physics_create();
    ce_physics_set_fixed_timestep(world, 1.0f / 60.0f);
    ce_physics_set_ground(world, false, 0.0f);
    CHECK(mesh_add_floor(world, 0.0f, 1u, 0xFFFFFFFFu) > 0);
    CHECK(mesh_add_wall(world, 2.0f, 1u, 0xFFFFFFFFu) > 0);
    cdesc = ce_character_controller_desc_default();
    cdesc.position = ce_v3_make(0, 2, 0);
    character = ce_character_controller_create(world, &cdesc);
    CHECK(character != NULL);
    if (character != NULL) {
        for (int i = 0; i < 120; ++i)
            ce_character_controller_update(character, ce_v3_make(0, 0, 0), false,
                                           1.0f / 60.0f);
        for (int i = 0; i < 90; ++i)
            ce_character_controller_update(character, ce_v3_make(3, 0, 0), false,
                                           1.0f / 60.0f);
        ce_v3 char_pos = ce_character_controller_position(character);
        CHECK(char_pos.x > 1.0f && char_pos.x < 1.8f);
        CHECK(nearly(char_pos.y, 0.9f, 0.05f));
        CHECK(ce_character_controller_grounded(character));
        ce_character_controller_destroy(character);
    }
    ce_physics_destroy(world);

    world = ce_physics_create();
    ce_physics_set_fixed_timestep(world, 1.0f / 60.0f);
    ce_physics_set_ground(world, false, 0.0f);
    CHECK(mesh_add_ramp(world, 1.2f, 1u, 0xFFFFFFFFu) > 0);
    cdesc = ce_character_controller_desc_default();
    cdesc.position = ce_v3_make(0, 2, -3);
    character = ce_character_controller_create(world, &cdesc);
    CHECK(character != NULL);
    if (character != NULL) {
        for (int i = 0; i < 120; ++i)
            ce_character_controller_update(character, ce_v3_make(0, 0, 0), false,
                                           1.0f / 60.0f);
        CHECK(ce_character_controller_grounded(character));
        ce_v3 ramp_start = ce_character_controller_position(character);
        for (int i = 0; i < 120; ++i)
            ce_character_controller_update(character, ce_v3_make(0, 0, 2), false,
                                           1.0f / 60.0f);
        ce_v3 ramp_end = ce_character_controller_position(character);
        CHECK(ce_character_controller_grounded(character));
        CHECK(ramp_end.z > ramp_start.z + 1.0f);
        CHECK(ramp_end.y > ramp_start.y + 0.3f);
        ce_character_controller_destroy(character);
    }
    ce_physics_destroy(world);

    world = ce_physics_create();
    ce_physics_set_fixed_timestep(world, 1.0f / 60.0f);
    ce_physics_set_ground(world, false, 0.0f);
    CHECK(mesh_add_floor(world, 0.0f, 1u, 0xFFFFFFFFu) > 0);
    CHECK(mesh_add_quad(world, ce_v3_make(0.5f, 0.2f, -2), ce_v3_make(3, 0.2f, -2),
                        ce_v3_make(3, 0.2f, 2), ce_v3_make(0.5f, 0.2f, 2),
                        ce_v3_make(0, 0, 0), 1u, 0xFFFFFFFFu) > 0);
    CHECK(mesh_add_quad(world, ce_v3_make(0.5f, 0, -2), ce_v3_make(0.5f, 0.2f, -2),
                        ce_v3_make(0.5f, 0.2f, 2), ce_v3_make(0.5f, 0, 2),
                        ce_v3_make(0, 0, 0), 1u, 0xFFFFFFFFu) > 0);
    cdesc = ce_character_controller_desc_default();
    cdesc.position = ce_v3_make(-1.5f, 1.0f, 0);
    character = ce_character_controller_create(world, &cdesc);
    CHECK(character != NULL);
    if (character != NULL) {
        for (int i = 0; i < 90; ++i)
            ce_character_controller_update(character, ce_v3_make(0, 0, 0), false,
                                           1.0f / 60.0f);
        float base_y = ce_character_controller_position(character).y;
        for (int i = 0; i < 60; ++i)
            ce_character_controller_update(character, ce_v3_make(2.5f, 0, 0), false,
                                           1.0f / 60.0f);
        ce_v3 step_pos = ce_character_controller_position(character);
        CHECK(step_pos.x > 0.8f && step_pos.x < 1.4f);
        CHECK(step_pos.y > base_y + 0.12f);
        CHECK(nearly(step_pos.y, base_y + 0.2f, 0.08f));
        CHECK(ce_character_controller_grounded(character));
        ce_character_controller_destroy(character);
    }
    ce_physics_destroy(world);

    /* --- replay snapshots skip mesh bodies and restore frees them safely --- */
    ce_physics *source = ce_physics_create();
    ce_physics_set_ground(source, false, 0.0f);
    CHECK(mesh_add_floor(source, 0.0f, 1u, 0xFFFFFFFFu) > 0);
    sphere_desc = ce_physics_body_desc_default();
    sphere_desc.position = ce_v3_make(0, 4, 0);
    sphere_desc.radius = 0.5f;
    int source_sphere = ce_physics_add_body(source, &sphere_desc);
    CHECK(source_sphere > 0);
    ce__physics_snapshot snapshot;
    CHECK(ce__physics_capture(source, &snapshot));
    CHECK(snapshot.body_count == 1);
    CHECK(snapshot.bodies[0].shape == CE_BODY_SPHERE);
    CHECK(snapshot.bodies[0].handle == source_sphere);
    CHECK(ce__physics_snapshot_validate(&snapshot));

    ce_physics *target = ce_physics_create();
    CHECK(mesh_add_floor(target, 0.0f, 1u, 0xFFFFFFFFu) > 0);
    CHECK(ce_physics_body_count(target) == 1);
    CHECK(ce__physics_restore(target, &snapshot));
    CHECK(ce_physics_body_count(target) == 1);
    CHECK(nearly(ce_physics_body_position(target, source_sphere).y, 4.0f, 0.0f));
    ce_physics_set_fixed_timestep(target, 1.0f / 60.0f);
    ce_physics_update(target, NULL, 1.0f / 60.0f);
    ce_physics_destroy(target);
    ce_physics_destroy(source);

    /* Capturing a world containing only mesh bodies succeeds with zero bodies. */
    source = ce_physics_create();
    CHECK(mesh_add_floor(source, 0.0f, 1u, 0xFFFFFFFFu) > 0);
    CHECK(ce__physics_capture(source, &snapshot));
    CHECK(snapshot.body_count == 0);
    ce_physics_destroy(source);
}
