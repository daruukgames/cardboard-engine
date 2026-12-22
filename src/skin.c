/*
 * Cardboard Engine - skeletal poses, CPU skinning, two-bone IK and clip state
 * machines layered on the keyframe animation system.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

struct ce_skeleton {
    int joint_count;
    int parent[CE_SKELETON_MAX_JOINTS];
    ce_skeleton_pose rest;
    ce_skeleton_pose pose;
};

static float quat_length_sq(ce_quat q)
{
    return q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
}

static ce_quat quat_conjugate(ce_quat q)
{
    ce_quat out = {-q.x, -q.y, -q.z, q.w};
    return out;
}

static ce_quat quat_slerp(ce_quat a, ce_quat b, float t)
{
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) {
        b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w;
        dot = -dot;
    }
    if (dot > 0.9995f) {
        ce_quat raw = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                       a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
        return ce_quat_normalize(raw);
    }
    float theta = acosf(ce_clampf(dot, -1.0f, 1.0f));
    float sin_theta = sinf(theta);
    float wa = sinf((1.0f - t) * theta) / sin_theta;
    float wb = sinf(t * theta) / sin_theta;
    ce_quat out = {a.x * wa + b.x * wb, a.y * wa + b.y * wb,
                   a.z * wa + b.z * wb, a.w * wa + b.w * wb};
    return ce_quat_normalize(out);
}

static ce_mat4 joint_local_matrix(ce_v3 position, ce_quat rotation, ce_v3 scale)
{
    return ce_mat4_multiply(ce_mat4_translate(position),
                            ce_mat4_multiply(ce_quat_to_mat4(ce_quat_normalize(rotation)),
                                             ce_mat4_scale(scale)));
}

ce_skeleton *ce_skeleton_create(int joint_count)
{
    if (joint_count < 1 || joint_count > CE_SKELETON_MAX_JOINTS)
        return NULL;
    ce_skeleton *skeleton = (ce_skeleton *)calloc(1, sizeof(*skeleton));
    if (skeleton == NULL)
        return NULL;
    skeleton->joint_count = joint_count;
    skeleton->rest.joint_count = joint_count;
    skeleton->pose.joint_count = joint_count;
    for (int i = 0; i < joint_count; ++i) {
        skeleton->parent[i] = -1;
        ce_quat identity = ce_quat_identity();
        skeleton->rest.local_position[i] = ce_v3_make(0, 0, 0);
        skeleton->rest.local_rotation[i] = identity;
        skeleton->rest.local_scale[i] = ce_v3_make(1, 1, 1);
        skeleton->pose.local_position[i] = ce_v3_make(0, 0, 0);
        skeleton->pose.local_rotation[i] = identity;
        skeleton->pose.local_scale[i] = ce_v3_make(1, 1, 1);
    }
    return skeleton;
}

void ce_skeleton_destroy(ce_skeleton *skeleton)
{
    free(skeleton);
}

int ce_skeleton_joint_count(const ce_skeleton *skeleton)
{
    return skeleton != NULL ? skeleton->joint_count : 0;
}

int ce_skeleton_joint_parent(const ce_skeleton *skeleton, int joint)
{
    if (skeleton == NULL || joint < 0 || joint >= skeleton->joint_count)
        return -1;
    return skeleton->parent[joint];
}

bool ce_skeleton_set_joint(ce_skeleton *skeleton, int joint, int parent,
                           ce_v3 local_position, ce_quat local_rotation,
                           ce_v3 local_scale)
{
    if (skeleton == NULL || joint < 0 || joint >= skeleton->joint_count)
        return false;
    if (parent < -1 || parent >= skeleton->joint_count || parent == joint ||
        parent >= joint) /* parents must precede children */
        return false;
    if (!isfinite(local_position.x) || !isfinite(local_position.y) ||
        !isfinite(local_position.z) || !isfinite(local_rotation.x) ||
        !isfinite(local_rotation.y) || !isfinite(local_rotation.z) ||
        !isfinite(local_rotation.w) || !isfinite(local_scale.x) ||
        !isfinite(local_scale.y) || !isfinite(local_scale.z))
        return false;
    if (quat_length_sq(local_rotation) <= 1e-12f)
        return false;
    ce_quat rotation = ce_quat_normalize(local_rotation);
    skeleton->parent[joint] = parent;
    skeleton->rest.local_position[joint] = local_position;
    skeleton->rest.local_rotation[joint] = rotation;
    skeleton->rest.local_scale[joint] = local_scale;
    skeleton->pose.local_position[joint] = local_position;
    skeleton->pose.local_rotation[joint] = rotation;
    skeleton->pose.local_scale[joint] = local_scale;
    return true;
}

bool ce_skeleton_get_joint(const ce_skeleton *skeleton, int joint,
                           ce_v3 *position_out, ce_quat *rotation_out,
                           ce_v3 *scale_out)
{
    if (skeleton == NULL || joint < 0 || joint >= skeleton->joint_count)
        return false;
    if (position_out != NULL)
        *position_out = skeleton->pose.local_position[joint];
    if (rotation_out != NULL)
        *rotation_out = skeleton->pose.local_rotation[joint];
    if (scale_out != NULL)
        *scale_out = skeleton->pose.local_scale[joint];
    return true;
}

bool ce_skeleton_set_joint_local(ce_skeleton *skeleton, int joint,
                                 ce_v3 local_position, ce_quat local_rotation,
                                 ce_v3 local_scale)
{
    if (skeleton == NULL || joint < 0 || joint >= skeleton->joint_count)
        return false;
    if (quat_length_sq(local_rotation) <= 1e-12f)
        return false;
    skeleton->pose.local_position[joint] = local_position;
    skeleton->pose.local_rotation[joint] = ce_quat_normalize(local_rotation);
    skeleton->pose.local_scale[joint] = local_scale;
    return true;
}

void ce_skeleton_reset_pose(ce_skeleton *skeleton)
{
    if (skeleton != NULL)
        skeleton->pose = skeleton->rest;
}

bool ce_skeleton_set_pose(ce_skeleton *skeleton, const ce_skeleton_pose *pose)
{
    if (skeleton == NULL || pose == NULL || pose->joint_count != skeleton->joint_count)
        return false;
    for (int i = 0; i < skeleton->joint_count; ++i) {
        if (!isfinite(pose->local_position[i].x) ||
            !isfinite(pose->local_position[i].y) ||
            !isfinite(pose->local_position[i].z) ||
            !isfinite(pose->local_scale[i].x) ||
            !isfinite(pose->local_scale[i].y) ||
            !isfinite(pose->local_scale[i].z) ||
            quat_length_sq(pose->local_rotation[i]) <= 1e-12f)
            return false;
    }
    skeleton->pose = *pose;
    for (int i = 0; i < skeleton->joint_count; ++i)
        skeleton->pose.local_rotation[i] =
            ce_quat_normalize(skeleton->pose.local_rotation[i]);
    return true;
}

void ce_skeleton_get_pose(const ce_skeleton *skeleton, ce_skeleton_pose *pose_out)
{
    if (skeleton == NULL || pose_out == NULL)
        return;
    *pose_out = skeleton->pose;
    pose_out->joint_count = skeleton->joint_count;
}

void ce_skeleton_pose_blend(ce_skeleton_pose *out, const ce_skeleton_pose *a,
                            const ce_skeleton_pose *b, float t)
{
    if (out == NULL || a == NULL || b == NULL || a->joint_count != b->joint_count)
        return;
    t = ce_clampf(t, 0.0f, 1.0f);
    out->joint_count = a->joint_count;
    for (int i = 0; i < a->joint_count && i < CE_SKELETON_MAX_JOINTS; ++i) {
        out->local_position[i] = ce_v3_lerp(a->local_position[i], b->local_position[i], t);
        out->local_rotation[i] = quat_slerp(a->local_rotation[i], b->local_rotation[i], t);
        out->local_scale[i] = ce_v3_lerp(a->local_scale[i], b->local_scale[i], t);
    }
}

static void compute_world_matrices(const ce_skeleton *skeleton, ce_mat4 *out_world)
{
    for (int i = 0; i < skeleton->joint_count; ++i) {
        const ce_skeleton_pose *pose = &skeleton->pose;
        ce_mat4 local = joint_local_matrix(pose->local_position[i],
                                           pose->local_rotation[i],
                                           pose->local_scale[i]);
        if (skeleton->parent[i] >= 0)
            out_world[i] = ce_mat4_multiply(out_world[skeleton->parent[i]], local);
        else
            out_world[i] = local;
    }
}

void ce_skeleton_compute_world(const ce_skeleton *skeleton, ce_mat4 *out_world)
{
    if (skeleton == NULL || out_world == NULL)
        return;
    compute_world_matrices(skeleton, out_world);
}

void ce_skeleton_compute_skinning(const ce_skeleton *skeleton,
                                  const ce_mat4 *inverse_bind,
                                  ce_mat4 *out_matrices)
{
    if (skeleton == NULL || out_matrices == NULL)
        return;
    ce_mat4 world[CE_SKELETON_MAX_JOINTS];
    compute_world_matrices(skeleton, world);
    for (int i = 0; i < skeleton->joint_count; ++i) {
        out_matrices[i] = inverse_bind != NULL
                              ? ce_mat4_multiply(world[i], inverse_bind[i])
                              : world[i];
    }
}

bool ce_skin_vertices(const ce_skeleton *skeleton, const ce_mat4 *inverse_bind,
                      const ce_vertex *in_vertices, const int *joint_indices,
                      const float *weights, int max_influences, int vertex_count,
                      ce_vertex *out_vertices)
{
    if (skeleton == NULL || in_vertices == NULL || joint_indices == NULL ||
        weights == NULL || out_vertices == NULL || vertex_count < 0 ||
        max_influences < 1 || max_influences > 4)
        return false;
    ce_mat4 skin_matrices[CE_SKELETON_MAX_JOINTS];
    ce_skeleton_compute_skinning(skeleton, inverse_bind, skin_matrices);
    for (int v = 0; v < vertex_count; ++v) {
        ce_vertex vertex = in_vertices[v];
        ce_v3 position = ce_v3_make(0, 0, 0);
        ce_v3 normal = ce_v3_make(0, 0, 0);
        float total = 0.0f;
        for (int k = 0; k < max_influences; ++k) {
            int index = v * max_influences + k;
            int joint = joint_indices[index];
            float weight = weights[index];
            if (joint < 0 || joint >= skeleton->joint_count || weight == 0.0f)
                continue;
            ce_v3 p = ce_mat4_point(skin_matrices[joint], vertex.position);
            ce_v3 n = ce_mat4_direction(skin_matrices[joint], vertex.normal);
            position = ce_v3_add(position, ce_v3_scale(p, weight));
            normal = ce_v3_add(normal, ce_v3_scale(n, weight));
            total += weight;
        }
        if (total > 1e-6f) {
            position = ce_v3_scale(position, 1.0f / total);
            normal = ce_v3_normalize(normal);
        } else {
            position = vertex.position;
        }
        out_vertices[v] = vertex;
        out_vertices[v].position = position;
        out_vertices[v].normal = normal;
    }
    return true;
}

static void cycle_ik_joint(ce_skeleton *skeleton, int joint, int end_joint,
                           ce_v3 target, float *out_error)
{
    ce_mat4 world[CE_SKELETON_MAX_JOINTS];
    compute_world_matrices(skeleton, world);
    ce_v3 pivot = ce_mat4_point(world[joint], ce_v3_make(0, 0, 0));
    ce_v3 end = ce_mat4_point(world[end_joint], ce_v3_make(0, 0, 0));
    ce_v3 to_end = ce_v3_sub(end, pivot);
    ce_v3 to_target = ce_v3_sub(target, pivot);
    float end_len = ce_v3_length(to_end);
    float target_len = ce_v3_length(to_target);
    if (end_len <= 1e-5f || target_len <= 1e-5f)
        return;
    ce_v3 from_dir = ce_v3_scale(to_end, 1.0f / end_len);
    ce_v3 target_dir = ce_v3_scale(to_target, 1.0f / target_len);
    float dot = ce_clampf(ce_v3_dot(from_dir, target_dir), -1.0f, 1.0f);
    ce_v3 axis = ce_v3_cross(from_dir, target_dir);
    float axis_len = ce_v3_length(axis);
    if (axis_len <= 1e-5f) {
        if (dot > 0.0f)
            return;
        /* 180 degrees: choose a stable perpendicular axis. */
        axis = fabsf(from_dir.y) < 0.9f ? ce_v3_cross(from_dir, ce_v3_make(0, 1, 0))
                                        : ce_v3_cross(from_dir, ce_v3_make(1, 0, 0));
        axis_len = ce_v3_length(axis);
    }
    axis = ce_v3_scale(axis, 1.0f / axis_len);
    ce_quat delta_world = ce_quat_from_axis_angle(axis, atan2f(axis_len, dot));
    ce_quat parent_world = ce_quat_identity();
    int parent = skeleton->parent[joint];
    if (parent >= 0) {
        parent_world = skeleton->pose.local_rotation[parent];
        /* Parent's accumulated world rotation. */
        for (int p = skeleton->parent[parent]; p >= 0; p = skeleton->parent[p])
            parent_world = ce_quat_multiply(skeleton->pose.local_rotation[p], parent_world);
    }
    ce_quat local = skeleton->pose.local_rotation[joint];
    /* local_new = inv(parent_world) * delta_world * parent_world * local */
    ce_quat rotated = ce_quat_multiply(quat_conjugate(parent_world),
                       ce_quat_multiply(delta_world,
                       ce_quat_multiply(parent_world, local)));
    skeleton->pose.local_rotation[joint] = ce_quat_normalize(rotated);
    if (out_error != NULL) {
        compute_world_matrices(skeleton, world);
        ce_v3 updated_end = ce_mat4_point(world[end_joint], ce_v3_make(0, 0, 0));
        *out_error = ce_v3_distance(updated_end, target);
    }
}

bool ce_skeleton_solve_two_bone_ik(ce_skeleton *skeleton, int upper, int lower,
                                   int end, ce_v3 target_world, float weight)
{
    if (skeleton == NULL)
        return false;
    if (upper < 0 || lower < 0 || end < 0 || upper >= skeleton->joint_count ||
        lower >= skeleton->joint_count || end >= skeleton->joint_count)
        return false;
    if (skeleton->parent[lower] != upper || skeleton->parent[end] != lower ||
        !isfinite(target_world.x) || !isfinite(target_world.y) ||
        !isfinite(target_world.z) || !isfinite(weight) || weight <= 0.0f)
        return false;
    weight = weight > 1.0f ? 1.0f : weight;

    ce_skeleton_pose original = skeleton->pose;
    ce_mat4 world[CE_SKELETON_MAX_JOINTS];
    compute_world_matrices(skeleton, world);
    float upper_len = ce_v3_distance(ce_mat4_point(world[upper], ce_v3_make(0, 0, 0)),
                                     ce_mat4_point(world[lower], ce_v3_make(0, 0, 0)));
    float lower_len = ce_v3_distance(ce_mat4_point(world[lower], ce_v3_make(0, 0, 0)),
                                     ce_mat4_point(world[end], ce_v3_make(0, 0, 0)));
    if (upper_len <= 1e-5f || lower_len <= 1e-5f)
        return false;
    float error = 1e9f;
    for (int iteration = 0; iteration < 8 && error > 1e-4f; ++iteration) {
        cycle_ik_joint(skeleton, lower, end, target_world, &error);
        cycle_ik_joint(skeleton, upper, end, target_world, &error);
    }
    if (weight < 1.0f) {
        skeleton->pose.local_rotation[upper] =
            quat_slerp(original.local_rotation[upper],
                       skeleton->pose.local_rotation[upper], weight);
        skeleton->pose.local_rotation[lower] =
            quat_slerp(original.local_rotation[lower],
                       skeleton->pose.local_rotation[lower], weight);
    }
    return true;
}

/* --- clip state machine --------------------------------------------------- */

#define CE_ANIM_SM_MAX_STATES 32
#define CE_ANIM_SM_MAX_TRANSITIONS 128
#define CE_ANIM_SM_MAX_PARAMS 32

typedef struct ce_sm_state {
    bool used;
    char name[48];
    const ce_anim_clip *clip;
    bool loop;
} ce_sm_state;

typedef struct ce_sm_transition {
    bool used;
    int from;
    int to;
    char param[48];
    float threshold;
    bool exit_time;
} ce_sm_transition;

typedef struct ce_sm_param {
    bool used;
    char name[48];
    double value;
} ce_sm_param;

struct ce_anim_state_machine {
    ce_sm_state states[CE_ANIM_SM_MAX_STATES];
    int state_count;
    ce_sm_transition transitions[CE_ANIM_SM_MAX_TRANSITIONS];
    int transition_count;
    ce_sm_param params[CE_ANIM_SM_MAX_PARAMS];
    int param_count;
    int current;
    float state_time;
    bool finished;
    int transition_serial;
};

ce_anim_state_machine *ce_anim_state_machine_create(void)
{
    ce_anim_state_machine *machine = (ce_anim_state_machine *)calloc(1, sizeof(*machine));
    if (machine != NULL)
        machine->current = -1;
    return machine;
}

void ce_anim_state_machine_destroy(ce_anim_state_machine *machine)
{
    free(machine);
}

int ce_anim_state_machine_add_state(ce_anim_state_machine *machine, const char *name,
                                    const ce_anim_clip *clip, bool loop)
{
    if (machine == NULL || name == NULL || name[0] == '\0' ||
        strlen(name) >= sizeof(machine->states[0].name) ||
        machine->state_count >= CE_ANIM_SM_MAX_STATES)
        return -1;
    for (int i = 0; i < machine->state_count; ++i)
        if (strcmp(machine->states[i].name, name) == 0)
            return -1;
    ce_sm_state *state = &machine->states[machine->state_count];
    memset(state, 0, sizeof(*state));
    state->used = true;
    snprintf(state->name, sizeof(state->name), "%s", name);
    state->clip = clip;
    state->loop = loop;
    int id = machine->state_count++;
    if (machine->current < 0)
        machine->current = id;
    return id;
}

int ce_anim_state_machine_find_state(const ce_anim_state_machine *machine,
                                     const char *name)
{
    if (machine == NULL || name == NULL)
        return -1;
    for (int i = 0; i < machine->state_count; ++i)
        if (machine->states[i].used && strcmp(machine->states[i].name, name) == 0)
            return i;
    return -1;
}

bool ce_anim_state_machine_add_transition(ce_anim_state_machine *machine, int from,
                                          int to, const char *param, float threshold,
                                          bool exit_time)
{
    if (machine == NULL || from < 0 || from >= machine->state_count || to < 0 ||
        to >= machine->state_count || machine->transition_count >= CE_ANIM_SM_MAX_TRANSITIONS)
        return false;
    if (!exit_time && (param == NULL || param[0] == '\0'))
        return false;
    ce_sm_transition *transition = &machine->transitions[machine->transition_count];
    memset(transition, 0, sizeof(*transition));
    transition->used = true;
    transition->from = from;
    transition->to = to;
    transition->threshold = threshold;
    transition->exit_time = exit_time;
    if (param != NULL)
        snprintf(transition->param, sizeof(transition->param), "%s", param);
    machine->transition_count++;
    return true;
}

static ce_sm_param *find_param(ce_anim_state_machine *machine, const char *name,
                               bool create)
{
    if (machine == NULL || name == NULL || name[0] == '\0')
        return NULL;
    for (int i = 0; i < machine->param_count; ++i)
        if (machine->params[i].used && strcmp(machine->params[i].name, name) == 0)
            return &machine->params[i];
    if (!create || machine->param_count >= CE_ANIM_SM_MAX_PARAMS ||
        strlen(name) >= sizeof(machine->params[0].name))
        return NULL;
    ce_sm_param *param = &machine->params[machine->param_count++];
    memset(param, 0, sizeof(*param));
    param->used = true;
    snprintf(param->name, sizeof(param->name), "%s", name);
    return param;
}

bool ce_anim_state_machine_set_param(ce_anim_state_machine *machine, const char *name,
                                     double value)
{
    ce_sm_param *param = find_param(machine, name, true);
    if (param == NULL)
        return false;
    param->value = value;
    return true;
}

double ce_anim_state_machine_get_param(const ce_anim_state_machine *machine,
                                       const char *name)
{
    if (machine == NULL || name == NULL)
        return 0.0;
    for (int i = 0; i < machine->param_count; ++i)
        if (machine->params[i].used && strcmp(machine->params[i].name, name) == 0)
            return machine->params[i].value;
    return 0.0;
}

bool ce_anim_state_machine_trigger(ce_anim_state_machine *machine, const char *name)
{
    return ce_anim_state_machine_set_param(machine, name, 1.0);
}

static bool state_finished_after(const ce_anim_state_machine *machine, float time)
{
    const ce_sm_state *state = &machine->states[machine->current];
    if (state->loop)
        return false;
    float duration = state->clip != NULL ? ce_anim_clip_duration(state->clip) : 0.0f;
    return time >= duration;
}

bool ce_anim_state_machine_set_state(ce_anim_state_machine *machine, int state)
{
    if (machine == NULL || state < 0 || state >= machine->state_count ||
        !machine->states[state].used)
        return false;
    machine->current = state;
    machine->state_time = 0.0f;
    machine->finished = false;
    machine->transition_serial++;
    return true;
}

void ce_anim_state_machine_update(ce_anim_state_machine *machine, float dt)
{
    if (machine == NULL || machine->current < 0 || machine->current >= machine->state_count)
        return;
    if (!isfinite(dt) || dt < 0.0f)
        dt = 0.0f;
    machine->state_time += dt;
    machine->finished = state_finished_after(machine, machine->state_time);

    for (int pass = 0; pass < 4; ++pass) {
        const ce_sm_state *state = &machine->states[machine->current];
        float duration = state->clip != NULL ? ce_anim_clip_duration(state->clip) : 0.0f;
        bool fired = false;
        for (int i = 0; i < machine->transition_count; ++i) {
            const ce_sm_transition *transition = &machine->transitions[i];
            if (!transition->used || transition->from != machine->current)
                continue;
            bool condition = false;
            if (transition->exit_time) {
                condition = !state->loop && machine->state_time >= duration;
            } else {
                double value = ce_anim_state_machine_get_param(machine, transition->param);
                condition = value >= (double)transition->threshold;
            }
            if (!condition)
                continue;
            int target = transition->to;
            if (!transition->exit_time) {
                ce_sm_param *param = find_param(machine, transition->param, false);
                if (param != NULL)
                    param->value = 0.0;
            }
            if (!ce_anim_state_machine_set_state(machine, target)) {
                /* Guard against self-transition loops. */
            }
            fired = true;
            break;
        }
        if (!fired)
            break;
    }
}

int ce_anim_state_machine_current_state(const ce_anim_state_machine *machine)
{
    return machine != NULL ? machine->current : -1;
}

const char *ce_anim_state_machine_current_state_name(
    const ce_anim_state_machine *machine)
{
    if (machine == NULL || machine->current < 0 || machine->current >= machine->state_count)
        return NULL;
    return machine->states[machine->current].name;
}

const ce_anim_clip *ce_anim_state_machine_current_clip(
    const ce_anim_state_machine *machine)
{
    if (machine == NULL || machine->current < 0 || machine->current >= machine->state_count)
        return NULL;
    return machine->states[machine->current].clip;
}

float ce_anim_state_machine_state_time(const ce_anim_state_machine *machine)
{
    return machine != NULL ? machine->state_time : 0.0f;
}

bool ce_anim_state_machine_finished(const ce_anim_state_machine *machine)
{
    return machine != NULL && machine->finished;
}

int ce_anim_state_machine_transition_count(const ce_anim_state_machine *machine)
{
    return machine != NULL ? machine->transition_serial : 0;
}
