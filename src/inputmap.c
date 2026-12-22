/*
 * Cardboard Engine - named input actions with rebindable keyboard, mouse and
 * gamepad bindings.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef enum ce_bind_kind {
    CE_BIND_KEY = 0,
    CE_BIND_MOUSE,
    CE_BIND_PAD,
    CE_BIND_TRIGGER,
    CE_BIND_AXIS,
} ce_bind_kind;

typedef struct ce_binding {
    ce_bind_kind kind;
    int code;
    float scale;
} ce_binding;

typedef struct ce_feedback_binding {
    bool used;
    float strength;
    float a;
    float b;
} ce_feedback_binding;

typedef struct ce_input_action {
    bool used;
    char name[CE_INPUT_MAP_ACTION_NAME];
    float deadzone;
    ce_binding bindings[CE_INPUT_MAP_MAX_BINDINGS];
    int binding_count;
    bool down;
    bool was_down;
    bool pressed;
    bool released;
    float value;
    ce_feedback_binding haptics[2];
    ce_feedback_binding triggers[2];
} ce_input_action;

struct ce_input_map {
    ce_input_action actions[CE_INPUT_MAP_MAX_ACTIONS];
    int count;
};

ce_input_map *ce_input_map_create(void)
{
    return (ce_input_map *)calloc(1, sizeof(ce_input_map));
}

void ce_input_map_destroy(ce_input_map *map)
{
    free(map);
}

static ce_input_action *action_at(ce_input_map *map, int index)
{
    if (map == NULL || index < 0 || index >= CE_INPUT_MAP_MAX_ACTIONS)
        return NULL;
    ce_input_action *action = &map->actions[index];
    return action->used ? action : NULL;
}

static const ce_input_action *const_action_at(const ce_input_map *map, int index)
{
    if (map == NULL || index < 0 || index >= CE_INPUT_MAP_MAX_ACTIONS)
        return NULL;
    const ce_input_action *action = &map->actions[index];
    return action->used ? action : NULL;
}

int ce_input_map_add_action(ce_input_map *map, const char *name, float deadzone)
{
    if (map == NULL || name == NULL || name[0] == '\0')
        return -1;
    if (strlen(name) >= CE_INPUT_MAP_ACTION_NAME) {
        CE_WARN("input map: action name '%s' is too long", name);
        return -1;
    }
    if (ce_input_map_find_action(map, name) >= 0) {
        CE_WARN("input map: duplicate action '%s'", name);
        return -1;
    }
    for (int i = 0; i < CE_INPUT_MAP_MAX_ACTIONS; ++i) {
        ce_input_action *action = &map->actions[i];
        if (action->used)
            continue;
        memset(action, 0, sizeof(*action));
        action->used = true;
        snprintf(action->name, sizeof(action->name), "%s", name);
        action->deadzone = isfinite(deadzone) ? ce_clampf(deadzone, 0.0f, 1.0f) : 0.0f;
        ++map->count;
        return i;
    }
    CE_WARN("input map: action limit (%d) reached", CE_INPUT_MAP_MAX_ACTIONS);
    return -1;
}

int ce_input_map_find_action(const ce_input_map *map, const char *name)
{
    if (map == NULL || name == NULL)
        return -1;
    for (int i = 0; i < CE_INPUT_MAP_MAX_ACTIONS; ++i) {
        if (map->actions[i].used && strcmp(map->actions[i].name, name) == 0)
            return i;
    }
    return -1;
}

int ce_input_map_action_count(const ce_input_map *map)
{
    return map != NULL ? map->count : 0;
}

const char *ce_input_map_action_name(const ce_input_map *map, int action)
{
    const ce_input_action *found = const_action_at(map, action);
    return found != NULL ? found->name : "";
}

static bool add_binding(ce_input_map *map, int action_index, ce_bind_kind kind, int code,
                        float scale)
{
    ce_input_action *action = action_at(map, action_index);
    if (action == NULL || action->binding_count >= CE_INPUT_MAP_MAX_BINDINGS ||
        !isfinite(scale))
        return false;
    ce_binding *binding = &action->bindings[action->binding_count++];
    binding->kind = kind;
    binding->code = code;
    binding->scale = scale;
    return true;
}

bool ce_input_map_bind_key(ce_input_map *map, int action, ce_key key, float scale)
{
    if ((int)key < 0 || (int)key >= (int)CE_KEY_COUNT)
        return false;
    return add_binding(map, action, CE_BIND_KEY, (int)key, scale);
}

bool ce_input_map_bind_mouse(ce_input_map *map, int action, ce_mouse_button button,
                             float scale)
{
    if ((int)button < 0 || (int)button >= (int)CE_MOUSE_COUNT)
        return false;
    return add_binding(map, action, CE_BIND_MOUSE, (int)button, scale);
}

bool ce_input_map_bind_pad(ce_input_map *map, int action, ce_pad_button button,
                           float scale)
{
    if ((int)button < 0 || (int)button >= (int)CE_PAD_COUNT)
        return false;
    return add_binding(map, action, CE_BIND_PAD, (int)button, scale);
}

bool ce_input_map_bind_pad_trigger(ce_input_map *map, int action, bool right_trigger,
                                   float scale)
{
    return add_binding(map, action, CE_BIND_TRIGGER, right_trigger ? 1 : 0, scale);
}

bool ce_input_map_bind_pad_axis(ce_input_map *map, int action, ce_pad_axis axis,
                                float scale)
{
    if ((int)axis < 0 || (int)axis > (int)CE_PAD_AXIS_RIGHT_Y)
        return false;
    return add_binding(map, action, CE_BIND_AXIS, (int)axis, scale);
}

void ce_input_map_clear_bindings(ce_input_map *map, int action)
{
    ce_input_action *found = action_at(map, action);
    if (found != NULL)
        found->binding_count = 0;
}

static float pad_axis_value(const ce_input *input, int axis)
{
    switch (axis) {
    case CE_PAD_AXIS_LEFT_X: return input->pad_left_stick.x;
    case CE_PAD_AXIS_LEFT_Y: return input->pad_left_stick.y;
    case CE_PAD_AXIS_RIGHT_X: return input->pad_right_stick.x;
    case CE_PAD_AXIS_RIGHT_Y: return input->pad_right_stick.y;
    default: return 0.0f;
    }
}

void ce_input_map_update(ce_input_map *map, const ce_input *input)
{
    if (map == NULL)
        return;
    for (int i = 0; i < CE_INPUT_MAP_MAX_ACTIONS; ++i) {
        ce_input_action *action = &map->actions[i];
        if (!action->used)
            continue;
        float sum = 0.0f;
        bool digital = false;
        if (input != NULL) {
            for (int b = 0; b < action->binding_count; ++b) {
                const ce_binding *binding = &action->bindings[b];
                switch (binding->kind) {
                case CE_BIND_KEY: {
                    bool active = input->key_down[binding->code];
                    if (active)
                        sum += binding->scale;
                    if (active && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                case CE_BIND_MOUSE: {
                    bool active = input->mouse_down[binding->code];
                    if (active)
                        sum += binding->scale;
                    if (active && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                case CE_BIND_PAD: {
                    bool active = input->pad_down[binding->code];
                    if (active)
                        sum += binding->scale;
                    if (active && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                case CE_BIND_TRIGGER: {
                    float value = binding->code != 0 ? input->pad_r2 : input->pad_l2;
                    sum += value * binding->scale;
                    if (value >= 0.5f && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                case CE_BIND_AXIS: {
                    float value = pad_axis_value(input, binding->code);
                    sum += value * binding->scale;
                    if (fabsf(value) >= 0.5f && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                }
            }
        }
        float value = ce_clampf(sum, -1.0f, 1.0f);
        if (fabsf(value) < action->deadzone)
            value = 0.0f;
        action->value = value;
        action->was_down = action->down;
        action->down = digital;
        action->pressed = action->down && !action->was_down;
        action->released = !action->down && action->was_down;
    }
}

bool ce_input_map_down(const ce_input_map *map, int action)
{
    const ce_input_action *found = const_action_at(map, action);
    return found != NULL && found->down;
}

bool ce_input_map_pressed(const ce_input_map *map, int action)
{
    const ce_input_action *found = const_action_at(map, action);
    return found != NULL && found->pressed;
}

bool ce_input_map_released(const ce_input_map *map, int action)
{
    const ce_input_action *found = const_action_at(map, action);
    return found != NULL && found->released;
}

float ce_input_map_value(const ce_input_map *map, int action)
{
    const ce_input_action *found = const_action_at(map, action);
    return found != NULL ? found->value : 0.0f;
}


/* --- controller feedback hooks ------------------------------------------- */

static bool feedback_field(float *out, float value, float low, float high)
{
    if (!isfinite(value))
        return false;
    *out = ce_clampf(value, low, high);
    return true;
}

bool ce_input_map_bind_haptics(ce_input_map *map, int action, float low_frequency,
                               float high_frequency, float strength)
{
    ce_input_action *target = action_at(map, action);
    float low = 0.0f, high = 0.0f, power = 0.0f;
    if (target == NULL || !feedback_field(&low, low_frequency, 0.0f, 1.0f) ||
        !feedback_field(&high, high_frequency, 0.0f, 1.0f) ||
        !feedback_field(&power, strength, 0.0f, 1.0f))
        return false;
    for (int i = 0; i < 2; ++i) {
        if (!target->haptics[i].used) {
            target->haptics[i].used = true;
            target->haptics[i].a = low;
            target->haptics[i].b = high;
            target->haptics[i].strength = power;
            return true;
        }
    }
    return false;
}

bool ce_input_map_bind_trigger_effect(ce_input_map *map, int action, bool right_trigger,
                                      float start_position, float end_position,
                                      float strength)
{
    ce_input_action *target = action_at(map, action);
    float start = 0.0f, end = 0.0f, power = 0.0f;
    if (target == NULL || !feedback_field(&start, start_position, 0.0f, 1.0f) ||
        !feedback_field(&end, end_position, 0.0f, 1.0f) ||
        !feedback_field(&power, strength, 0.0f, 1.0f))
        return false;
    if (end < start)
        end = start;
    ce_feedback_binding *slots = target->triggers;
    for (int i = 0; i < 2; ++i) {
        if (!slots[i].used) {
            slots[i].used = true;
            slots[i].a = start;
            slots[i].b = end;
            slots[i].strength = power;
            return true;
        }
    }
    return false;
}

static void feedback_merge_haptics(ce_input_feedback *feedback, const ce_feedback_binding *b,
                                   float activity)
{
    float power = b->strength * activity;
    if (power <= feedback->low_frequency && power <= feedback->high_frequency)
        return;
    float low = b->a * power;
    float high = b->b * power;
    if (low > feedback->low_frequency)
        feedback->low_frequency = low;
    if (high > feedback->high_frequency)
        feedback->high_frequency = high;
    feedback->haptics_enabled = feedback->low_frequency > 0.0f ||
                                feedback->high_frequency > 0.0f;
}

static void feedback_merge_trigger(ce_trigger_effect *effect, const ce_feedback_binding *b,
                                   float activity)
{
    float power = b->strength * activity;
    if (power <= effect->strength)
        return;
    effect->enabled = power > 0.0f;
    effect->start_position = b->a;
    effect->end_position = b->b;
    effect->strength = power;
}

ce_input_feedback ce_input_map_feedback(const ce_input_map *map)
{
    ce_input_feedback feedback;
    memset(&feedback, 0, sizeof(feedback));
    if (map == NULL)
        return feedback;
    for (int i = 0; i < CE_INPUT_MAP_MAX_ACTIONS; ++i) {
        const ce_input_action *action = &map->actions[i];
        if (!action->used)
            continue;
        float activity = fabsf(action->value);
        if (activity > 1.0f)
            activity = 1.0f;
        if (activity <= 0.0f)
            continue;
        for (int j = 0; j < 2; ++j) {
            if (action->haptics[j].used)
                feedback_merge_haptics(&feedback, &action->haptics[j], activity);
            if (action->triggers[j].used) {
                /* Trigger effects are directional: positive value drives the
                 * right trigger, negative value the left trigger. */
                float signed_activity = ce_clampf(action->value, -1.0f, 1.0f);
                if (signed_activity > 0.0f)
                    feedback_merge_trigger(&feedback.right_trigger, &action->triggers[j],
                                           signed_activity);
                else if (signed_activity < 0.0f)
                    feedback_merge_trigger(&feedback.left_trigger, &action->triggers[j],
                                           -signed_activity);
            }
        }
    }
    return feedback;
}
