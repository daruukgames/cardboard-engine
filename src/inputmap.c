/*
 * Cardboard Engine - named input actions with rebindable keyboard, mouse and
 * gamepad bindings.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <errno.h>
#include <limits.h>
#include <math.h>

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
    ce_input_binding bindings[CE_INPUT_MAP_MAX_BINDINGS];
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

static bool binding_is_valid(const ce_input_binding *binding)
{
    if (binding == NULL || !isfinite(binding->scale))
        return false;
    switch (binding->kind) {
    case CE_INPUT_BINDING_KEY:
        return binding->code >= 0 && binding->code < (int)CE_KEY_COUNT;
    case CE_INPUT_BINDING_MOUSE:
        return binding->code >= 0 && binding->code < (int)CE_MOUSE_COUNT;
    case CE_INPUT_BINDING_PAD:
        return binding->code >= 0 && binding->code < (int)CE_PAD_COUNT;
    case CE_INPUT_BINDING_TRIGGER:
        return binding->code == 0 || binding->code == 1;
    case CE_INPUT_BINDING_AXIS:
        return binding->code >= 0 && binding->code <= (int)CE_PAD_AXIS_RIGHT_Y;
    default:
        return false;
    }
}

static bool add_binding(ce_input_map *map, int action_index, ce_input_binding_kind kind,
                        int code, float scale)
{
    ce_input_action *action = action_at(map, action_index);
    if (action == NULL || action->binding_count >= CE_INPUT_MAP_MAX_BINDINGS ||
        !isfinite(scale))
        return false;
    ce_input_binding *binding = &action->bindings[action->binding_count++];
    binding->kind = kind;
    binding->code = code;
    binding->scale = scale;
    return true;
}

bool ce_input_map_bind_key(ce_input_map *map, int action, ce_key key, float scale)
{
    if ((int)key < 0 || (int)key >= (int)CE_KEY_COUNT)
        return false;
    return add_binding(map, action, CE_INPUT_BINDING_KEY, (int)key, scale);
}

bool ce_input_map_bind_mouse(ce_input_map *map, int action, ce_mouse_button button,
                             float scale)
{
    if ((int)button < 0 || (int)button >= (int)CE_MOUSE_COUNT)
        return false;
    return add_binding(map, action, CE_INPUT_BINDING_MOUSE, (int)button, scale);
}

bool ce_input_map_bind_pad(ce_input_map *map, int action, ce_pad_button button,
                           float scale)
{
    if ((int)button < 0 || (int)button >= (int)CE_PAD_COUNT)
        return false;
    return add_binding(map, action, CE_INPUT_BINDING_PAD, (int)button, scale);
}

bool ce_input_map_bind_pad_trigger(ce_input_map *map, int action, bool right_trigger,
                                   float scale)
{
    return add_binding(map, action, CE_INPUT_BINDING_TRIGGER, right_trigger ? 1 : 0, scale);
}

bool ce_input_map_bind_pad_axis(ce_input_map *map, int action, ce_pad_axis axis,
                                float scale)
{
    if ((int)axis < 0 || (int)axis > (int)CE_PAD_AXIS_RIGHT_Y)
        return false;
    return add_binding(map, action, CE_INPUT_BINDING_AXIS, (int)axis, scale);
}

void ce_input_map_clear_bindings(ce_input_map *map, int action)
{
    ce_input_action *found = action_at(map, action);
    if (found != NULL)
        found->binding_count = 0;
}

int ce_input_map_binding_count(const ce_input_map *map, int action)
{
    const ce_input_action *found = const_action_at(map, action);
    return found != NULL ? found->binding_count : 0;
}

bool ce_input_map_binding_at(const ce_input_map *map, int action, int binding_index,
                             ce_input_binding *binding_out)
{
    const ce_input_action *found = const_action_at(map, action);
    if (found == NULL || binding_index < 0 || binding_index >= found->binding_count)
        return false;
    if (binding_out != NULL)
        *binding_out = found->bindings[binding_index];
    return true;
}

static void remove_binding_at(ce_input_action *action, int index)
{
    for (int i = index + 1; i < action->binding_count; ++i)
        action->bindings[i - 1] = action->bindings[i];
    --action->binding_count;
    memset(&action->bindings[action->binding_count], 0, sizeof(ce_input_binding));
}

bool ce_input_map_remove_binding(ce_input_map *map, int action, int binding_index)
{
    ce_input_action *found = action_at(map, action);
    if (found == NULL || binding_index < 0 || binding_index >= found->binding_count)
        return false;
    remove_binding_at(found, binding_index);
    return true;
}

bool ce_input_map_set_binding(ce_input_map *map, int action, int binding_index,
                              const ce_input_binding *binding)
{
    ce_input_action *found = action_at(map, action);
    if (found == NULL || binding_index < 0 || binding_index >= found->binding_count ||
        !binding_is_valid(binding))
        return false;
    found->bindings[binding_index] = *binding;
    return true;
}

bool ce_input_map_find_conflict(const ce_input_map *map, const ce_input_binding *binding,
                                int exclude_action, int exclude_binding,
                                int *conflict_action_out, int *conflict_binding_out)
{
    if (map == NULL || !binding_is_valid(binding))
        return false;
    bool have_exclude = false;
    if (exclude_action >= 0 && exclude_action < CE_INPUT_MAP_MAX_ACTIONS &&
        exclude_binding >= 0) {
        const ce_input_action *excluded = const_action_at(map, exclude_action);
        if (excluded != NULL && exclude_binding < excluded->binding_count)
            have_exclude = true;
    }
    for (int a = 0; a < CE_INPUT_MAP_MAX_ACTIONS; ++a) {
        const ce_input_action *action = &map->actions[a];
        if (!action->used)
            continue;
        for (int b = 0; b < action->binding_count; ++b) {
            if (have_exclude && a == exclude_action && b == exclude_binding)
                continue;
            const ce_input_binding *candidate = &action->bindings[b];
            if (candidate->kind == binding->kind && candidate->code == binding->code) {
                if (conflict_action_out != NULL)
                    *conflict_action_out = a;
                if (conflict_binding_out != NULL)
                    *conflict_binding_out = b;
                return true;
            }
        }
    }
    return false;
}

bool ce_input_map_rebind(ce_input_map *map, int action, int binding_index,
                         const ce_input_binding *binding, bool replace_conflicts)
{
    ce_input_action *target = action_at(map, action);
    if (target == NULL || binding_index < 0 || binding_index >= target->binding_count ||
        !binding_is_valid(binding))
        return false;
    if (!ce_input_map_find_conflict(map, binding, action, binding_index, NULL, NULL)) {
        target->bindings[binding_index] = *binding;
        return true;
    }
    if (!replace_conflicts)
        return false;

    int adjusted_index = binding_index;
    for (int b = target->binding_count - 1; b >= 0; --b) {
        if (b == adjusted_index)
            continue;
        const ce_input_binding *candidate = &target->bindings[b];
        if (candidate->kind == binding->kind && candidate->code == binding->code) {
            remove_binding_at(target, b);
            if (b < adjusted_index)
                --adjusted_index;
        }
    }
    for (int a = 0; a < CE_INPUT_MAP_MAX_ACTIONS; ++a) {
        if (a == action)
            continue;
        ce_input_action *other = action_at(map, a);
        if (other == NULL)
            continue;
        for (int b = other->binding_count - 1; b >= 0; --b) {
            const ce_input_binding *candidate = &other->bindings[b];
            if (candidate->kind == binding->kind && candidate->code == binding->code)
                remove_binding_at(other, b);
        }
    }
    target->bindings[adjusted_index] = *binding;
    return true;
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
                const ce_input_binding *binding = &action->bindings[b];
                switch (binding->kind) {
                case CE_INPUT_BINDING_KEY: {
                    bool active = input->key_down[binding->code];
                    if (active)
                        sum += binding->scale;
                    if (active && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                case CE_INPUT_BINDING_MOUSE: {
                    bool active = input->mouse_down[binding->code];
                    if (active)
                        sum += binding->scale;
                    if (active && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                case CE_INPUT_BINDING_PAD: {
                    bool active = input->pad_down[binding->code];
                    if (active)
                        sum += binding->scale;
                    if (active && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                case CE_INPUT_BINDING_TRIGGER: {
                    float value = binding->code != 0 ? input->pad_r2 : input->pad_l2;
                    sum += value * binding->scale;
                    if (value >= 0.5f && binding->scale != 0.0f)
                        digital = true;
                    break;
                }
                case CE_INPUT_BINDING_AXIS: {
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

/* --- persistence --------------------------------------------------------- */

typedef struct strbuf {
    char *data;
    size_t len;
    size_t cap;
    bool failed;
} strbuf;

static bool strbuf_reserve(strbuf *buffer, size_t extra)
{
    if (buffer->failed)
        return false;
    size_t limit = (size_t)-1;
    if (extra > limit - buffer->len - 1) {
        buffer->failed = true;
        return false;
    }
    size_t needed = buffer->len + extra + 1;
    if (needed <= buffer->cap)
        return true;
    size_t cap = buffer->cap != 0 ? buffer->cap : 256;
    while (cap < needed) {
        if (cap > limit / 2) {
            cap = needed;
            break;
        }
        cap *= 2;
    }
    char *data = (char *)realloc(buffer->data, cap);
    if (data == NULL) {
        buffer->failed = true;
        return false;
    }
    buffer->data = data;
    buffer->cap = cap;
    return true;
}

static void strbuf_appendf(strbuf *buffer, const char *format, ...)
{
    if (buffer->failed)
        return;
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (needed < 0 || !strbuf_reserve(buffer, (size_t)needed)) {
        buffer->failed = true;
        va_end(args);
        return;
    }
    vsnprintf(buffer->data + buffer->len, buffer->cap - buffer->len, format, args);
    buffer->len += (size_t)needed;
    va_end(args);
}

static void strbuf_append_char(strbuf *buffer, char ch)
{
    if (!strbuf_reserve(buffer, 1))
        return;
    buffer->data[buffer->len++] = ch;
    buffer->data[buffer->len] = '\0';
}

static void strbuf_append_name(strbuf *buffer, const char *name)
{
    strbuf_append_char(buffer, '"');
    for (const unsigned char *ch = (const unsigned char *)name; *ch != '\0'; ++ch) {
        switch (*ch) {
        case '\\': strbuf_appendf(buffer, "\\\\"); break;
        case '"': strbuf_appendf(buffer, "\\\""); break;
        case '\n': strbuf_appendf(buffer, "\\n"); break;
        case '\r': strbuf_appendf(buffer, "\\r"); break;
        case '\t': strbuf_appendf(buffer, "\\t"); break;
        default:
            if (*ch < 0x20 || *ch == 0x7f)
                strbuf_appendf(buffer, "\\x%02x", (unsigned int)*ch);
            else
                strbuf_append_char(buffer, (char)*ch);
            break;
        }
    }
    strbuf_append_char(buffer, '"');
}

static const char *binding_kind_name(ce_input_binding_kind kind)
{
    switch (kind) {
    case CE_INPUT_BINDING_KEY: return "key";
    case CE_INPUT_BINDING_MOUSE: return "mouse";
    case CE_INPUT_BINDING_PAD: return "pad";
    case CE_INPUT_BINDING_TRIGGER: return "trigger";
    case CE_INPUT_BINDING_AXIS: return "axis";
    }
    return NULL;
}

static int parse_binding_kind(const char *name)
{
    if (strcmp(name, "key") == 0) return CE_INPUT_BINDING_KEY;
    if (strcmp(name, "mouse") == 0) return CE_INPUT_BINDING_MOUSE;
    if (strcmp(name, "pad") == 0) return CE_INPUT_BINDING_PAD;
    if (strcmp(name, "trigger") == 0) return CE_INPUT_BINDING_TRIGGER;
    if (strcmp(name, "axis") == 0) return CE_INPUT_BINDING_AXIS;
    return -1;
}

char *ce_input_map_serialize(const ce_input_map *map)
{
    if (map == NULL)
        return NULL;
    strbuf buffer;
    memset(&buffer, 0, sizeof(buffer));
    strbuf_appendf(&buffer, "cardboard-input-map 1\nactions %d\n", map->count);
    for (int i = 0; i < CE_INPUT_MAP_MAX_ACTIONS && !buffer.failed; ++i) {
        const ce_input_action *action = &map->actions[i];
        if (!action->used)
            continue;
        strbuf_appendf(&buffer, "action ");
        strbuf_append_name(&buffer, action->name);
        strbuf_appendf(&buffer, " %.9g\n", (double)action->deadzone);
        for (int b = 0; b < action->binding_count; ++b) {
            const ce_input_binding *binding = &action->bindings[b];
            const char *kind_name = binding_kind_name(binding->kind);
            if (kind_name == NULL || !isfinite(binding->scale)) {
                buffer.failed = true;
                break;
            }
            strbuf_appendf(&buffer, "binding %s %d %.9g\n", kind_name, binding->code,
                           (double)binding->scale);
        }
        for (int j = 0; j < 2; ++j) {
            const ce_feedback_binding *haptics = &action->haptics[j];
            if (haptics->used) {
                if (!isfinite(haptics->strength) || !isfinite(haptics->a) ||
                    !isfinite(haptics->b)) {
                    buffer.failed = true;
                    break;
                }
                strbuf_appendf(&buffer, "haptics %d %.9g %.9g %.9g\n", j,
                               (double)haptics->strength, (double)haptics->a,
                               (double)haptics->b);
            }
        }
        for (int j = 0; j < 2; ++j) {
            const ce_feedback_binding *trigger = &action->triggers[j];
            if (trigger->used) {
                if (!isfinite(trigger->strength) || !isfinite(trigger->a) ||
                    !isfinite(trigger->b)) {
                    buffer.failed = true;
                    break;
                }
                strbuf_appendf(&buffer, "trigger %d %.9g %.9g %.9g\n", j,
                               (double)trigger->strength, (double)trigger->a,
                               (double)trigger->b);
            }
        }
    }
    if (buffer.failed) {
        free(buffer.data);
        return NULL;
    }
    if (buffer.data == NULL) {
        buffer.data = (char *)malloc(1);
        if (buffer.data == NULL)
            return NULL;
        buffer.data[0] = '\0';
    }
    return buffer.data;
}

typedef struct parse_cursor {
    const char *p;
} parse_cursor;

static void cursor_skip_space(parse_cursor *cursor)
{
    while (*cursor->p == ' ' || *cursor->p == '\t')
        ++cursor->p;
}

static bool cursor_finished(parse_cursor *cursor)
{
    cursor_skip_space(cursor);
    return *cursor->p == '\0';
}

static bool cursor_token(parse_cursor *cursor, char *out, size_t cap)
{
    cursor_skip_space(cursor);
    if (*cursor->p == '\0')
        return false;
    size_t length = 0;
    while (*cursor->p != '\0' && *cursor->p != ' ' && *cursor->p != '\t') {
        if (length + 1 >= cap)
            return false;
        out[length++] = *cursor->p++;
    }
    out[length] = '\0';
    return true;
}

static bool cursor_int(parse_cursor *cursor, int *out)
{
    cursor_skip_space(cursor);
    if (*cursor->p == '\0')
        return false;
    errno = 0;
    char *end = NULL;
    long value = strtol(cursor->p, &end, 10);
    if (end == cursor->p || errno == ERANGE)
        return false;
    if (*end != '\0' && *end != ' ' && *end != '\t')
        return false;
    if (value < INT_MIN || value > INT_MAX)
        return false;
    *out = (int)value;
    cursor->p = end;
    return true;
}

static bool cursor_float(parse_cursor *cursor, float *out)
{
    cursor_skip_space(cursor);
    if (*cursor->p == '\0')
        return false;
    char *end = NULL;
    float value = strtof(cursor->p, &end);
    if (end == cursor->p || !isfinite(value))
        return false;
    if (*end != '\0' && *end != ' ' && *end != '\t')
        return false;
    *out = value;
    cursor->p = end;
    return true;
}

static int hex_digit(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static bool cursor_quoted(parse_cursor *cursor, char *out, size_t cap)
{
    cursor_skip_space(cursor);
    if (*cursor->p != '"')
        return false;
    ++cursor->p;
    size_t length = 0;
    while (*cursor->p != '\0') {
        unsigned char ch = (unsigned char)*cursor->p++;
        if (ch == '"') {
            if (length == 0 || length >= cap)
                return false;
            out[length] = '\0';
            return true;
        }
        char decoded;
        if (ch == '\\') {
            char escape = *cursor->p;
            if (escape == '\0')
                return false;
            ++cursor->p;
            switch (escape) {
            case '\\': decoded = '\\'; break;
            case '"': decoded = '"'; break;
            case 'n': decoded = '\n'; break;
            case 'r': decoded = '\r'; break;
            case 't': decoded = '\t'; break;
            case 'x': {
                if (cursor->p[0] == '\0' || cursor->p[1] == '\0')
                    return false;
                int high = hex_digit(cursor->p[0]);
                int low = hex_digit(cursor->p[1]);
                if (high < 0 || low < 0)
                    return false;
                cursor->p += 2;
                decoded = (char)((high << 4) | low);
                break;
            }
            default:
                return false;
            }
        } else {
            if (ch < 0x20 || ch == 0x7f)
                return false;
            decoded = (char)ch;
        }
        if (decoded == '\0' || length + 1 >= cap)
            return false;
        out[length++] = decoded;
    }
    return false;
}

static bool parse_feedback_line(parse_cursor *cursor, ce_feedback_binding *slots,
                                bool trigger_effect)
{
    int slot = -1;
    float strength = 0.0f, a = 0.0f, b = 0.0f;
    if (!cursor_int(cursor, &slot) || !cursor_float(cursor, &strength) ||
        !cursor_float(cursor, &a) || !cursor_float(cursor, &b) ||
        !cursor_finished(cursor))
        return false;
    if (slot < 0 || slot > 1 || !isfinite(strength) || !isfinite(a) || !isfinite(b) ||
        slots[slot].used)
        return false;
    strength = ce_clampf(strength, 0.0f, 1.0f);
    a = ce_clampf(a, 0.0f, 1.0f);
    b = ce_clampf(b, 0.0f, 1.0f);
    if (trigger_effect && b < a)
        b = a;
    slots[slot].used = true;
    slots[slot].strength = strength;
    slots[slot].a = a;
    slots[slot].b = b;
    return true;
}

bool ce_input_map_deserialize(ce_input_map *map, const char *text)
{
    if (map == NULL || text == NULL)
        return false;
    ce_input_map temp;
    memset(&temp, 0, sizeof(temp));
    const char *cursor = text;
    char line[1024];
    int line_number = 0;
    int declared_actions = -1;
    int current_action = -1;
    bool ok = true;
    while (ok && *cursor != '\0') {
        const char *newline = strchr(cursor, '\n');
        size_t length = newline != NULL ? (size_t)(newline - cursor) : strlen(cursor);
        if (length >= sizeof(line)) {
            ok = false;
            break;
        }
        memcpy(line, cursor, length);
        line[length] = '\0';
        cursor = newline != NULL ? newline + 1 : cursor + length;
        if (length > 0 && line[length - 1] == '\r')
            line[--length] = '\0';
        ++line_number;
        if (length == 0) {
            ok = false;
            break;
        }
        parse_cursor parser = {line};
        if (line_number == 1) {
            char token[32];
            int version = 0;
            if (!cursor_token(&parser, token, sizeof(token)) ||
                strcmp(token, "cardboard-input-map") != 0 ||
                !cursor_int(&parser, &version) || version != 1 ||
                !cursor_finished(&parser)) {
                ok = false;
                break;
            }
            continue;
        }
        if (line_number == 2) {
            char token[32];
            int count = -1;
            if (!cursor_token(&parser, token, sizeof(token)) ||
                strcmp(token, "actions") != 0 || !cursor_int(&parser, &count) ||
                count < 0 || count > CE_INPUT_MAP_MAX_ACTIONS ||
                !cursor_finished(&parser)) {
                ok = false;
                break;
            }
            declared_actions = count;
            continue;
        }
        char keyword[32];
        if (!cursor_token(&parser, keyword, sizeof(keyword))) {
            ok = false;
            break;
        }
        if (strcmp(keyword, "action") == 0) {
            if (declared_actions < 0 || temp.count >= declared_actions) {
                ok = false;
                break;
            }
            char name[CE_INPUT_MAP_ACTION_NAME];
            float deadzone = 0.0f;
            if (!cursor_quoted(&parser, name, sizeof(name)) ||
                !cursor_float(&parser, &deadzone) || !cursor_finished(&parser)) {
                ok = false;
                break;
            }
            int index = ce_input_map_add_action(&temp, name, deadzone);
            if (index < 0) {
                ok = false;
                break;
            }
            current_action = index;
        } else if (strcmp(keyword, "binding") == 0) {
            if (current_action < 0) {
                ok = false;
                break;
            }
            char kind_name[16];
            int code = 0;
            float scale = 0.0f;
            if (!cursor_token(&parser, kind_name, sizeof(kind_name)) ||
                !cursor_int(&parser, &code) || !cursor_float(&parser, &scale) ||
                !cursor_finished(&parser)) {
                ok = false;
                break;
            }
            int kind = parse_binding_kind(kind_name);
            ce_input_binding binding;
            binding.kind = (ce_input_binding_kind)kind;
            binding.code = code;
            binding.scale = scale;
            if (kind < 0 || !binding_is_valid(&binding)) {
                ok = false;
                break;
            }
            ce_input_action *action = &temp.actions[current_action];
            if (action->binding_count >= CE_INPUT_MAP_MAX_BINDINGS) {
                ok = false;
                break;
            }
            action->bindings[action->binding_count++] = binding;
        } else if (strcmp(keyword, "haptics") == 0) {
            if (current_action < 0 ||
                !parse_feedback_line(&parser, temp.actions[current_action].haptics,
                                     false)) {
                ok = false;
                break;
            }
        } else if (strcmp(keyword, "trigger") == 0) {
            if (current_action < 0 ||
                !parse_feedback_line(&parser, temp.actions[current_action].triggers,
                                     true)) {
                ok = false;
                break;
            }
        } else {
            ok = false;
            break;
        }
    }
    if (!ok || declared_actions < 0 || temp.count != declared_actions)
        return false;
    *map = temp;
    return true;
}

static bool write_all(FILE *file, const char *data, size_t length)
{
    return length == 0 || fwrite(data, 1, length, file) == length;
}

bool ce_input_map_save(const ce_input_map *map, const char *path)
{
    if (map == NULL || path == NULL || path[0] == '\0')
        return false;
    size_t path_length = strlen(path);
    if (path_length > ((size_t)4096 - 5))
        return false;
    char *temp_path = (char *)malloc(path_length + 5);
    if (temp_path == NULL)
        return false;
    memcpy(temp_path, path, path_length);
    memcpy(temp_path + path_length, ".tmp", 5);
    char *text = ce_input_map_serialize(map);
    if (text == NULL) {
        free(temp_path);
        return false;
    }
    size_t text_length = strlen(text);
    FILE *file = fopen(temp_path, "wb");
    bool ok = file != NULL;
    if (ok) {
        ok = write_all(file, text, text_length);
        if (fclose(file) != 0)
            ok = false;
    }
    if (ok && rename(temp_path, path) != 0)
        ok = false;
    if (!ok)
        remove(temp_path);
    free(text);
    free(temp_path);
    return ok;
}

bool ce_input_map_load(ce_input_map *map, const char *path)
{
    if (map == NULL || path == NULL || path[0] == '\0')
        return false;
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return false;
    enum { CE_INPUT_MAP_LOAD_MAX = 1024 * 1024 };
    char *text = (char *)malloc((size_t)CE_INPUT_MAP_LOAD_MAX + 1);
    if (text == NULL) {
        fclose(file);
        return false;
    }
    size_t length = 0;
    bool ok = true;
    while (ok) {
        if (length == (size_t)CE_INPUT_MAP_LOAD_MAX) {
            int extra = fgetc(file);
            if (extra != EOF)
                ok = false;
            break;
        }
        size_t got = fread(text + length, 1, (size_t)CE_INPUT_MAP_LOAD_MAX - length,
                           file);
        length += got;
        if (got == 0) {
            if (ferror(file))
                ok = false;
            break;
        }
    }
    if (fclose(file) != 0)
        ok = false;
    if (!ok) {
        free(text);
        return false;
    }
    text[length] = '\0';
    bool result = ce_input_map_deserialize(map, text);
    free(text);
    return result;
}
