/*
 * Cardboard Engine - behavior trees with sequences, selectors, parallel
 * nodes, decorators and callback leaves (RC4).
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef struct bt_node {
    bool used;
    ce_bt_node_kind kind;
    char name[32];
    int parent;
    int children[CE_BT_MAX_CHILDREN];
    int child_count;
    ce_bt_status child_status[CE_BT_MAX_CHILDREN];
    ce_bt_status status;
    int running_index;
    int parallel_threshold;
    int repeat_count;
    int repeat_remaining;
    int retry_attempts;
    int retry_remaining;
    float cooldown;
    float cooldown_remaining;
    float timeout;
    float timeout_elapsed;
    ce_bt_action_fn action;
    ce_bt_condition_fn condition;
    void *user;
} bt_node;

struct ce_bt {
    bt_node nodes[CE_BT_MAX_NODES];
    int node_count;
    int root;
    int ticks;
    ce_blackboard *blackboard;
};

static const char *bt_kind_name(ce_bt_node_kind kind)
{
    switch (kind) {
    case CE_BT_SEQUENCE: return "sequence";
    case CE_BT_SELECTOR: return "selector";
    case CE_BT_PARALLEL: return "parallel";
    case CE_BT_INVERT: return "invert";
    case CE_BT_REPEAT: return "repeat";
    case CE_BT_RETRY: return "retry";
    case CE_BT_COOLDOWN: return "cooldown";
    case CE_BT_TIMEOUT: return "timeout";
    case CE_BT_FORCE_SUCCESS: return "succeed";
    case CE_BT_FORCE_FAILURE: return "fail";
    case CE_BT_CONDITION: return "condition";
    case CE_BT_ACTION: return "action";
    default: return "unknown";
    }
}

static bool bt_valid_kind(ce_bt_node_kind kind)
{
    return kind >= CE_BT_SEQUENCE && kind <= CE_BT_ACTION;
}

static bt_node *bt_node_at(ce_bt *tree, int node)
{
    if (tree == NULL || node < 0 || node >= tree->node_count || !tree->nodes[node].used)
        return NULL;
    return &tree->nodes[node];
}

static const bt_node *bt_node_at_const(const ce_bt *tree, int node)
{
    return bt_node_at((ce_bt *)tree, node);
}

/* Clears runtime state for a subtree. Cooldowns survive run resets so a
 * decorator keeps its timer when a parent composite starts another pass;
 * explicit ce_bt_reset()/ce_bt_reset_node() clear them too. */
static void bt_reset_subtree(ce_bt *tree, int node, bool clear_cooldown)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL)
        return;
    n->status = CE_BT_IDLE;
    n->running_index = 0;
    n->repeat_remaining = n->repeat_count;
    n->retry_remaining = n->retry_attempts;
    n->timeout_elapsed = 0.0f;
    if (clear_cooldown)
        n->cooldown_remaining = 0.0f;
    for (int i = 0; i < CE_BT_MAX_CHILDREN; ++i)
        n->child_status[i] = CE_BT_IDLE;
    for (int i = 0; i < n->child_count; ++i)
        bt_reset_subtree(tree, n->children[i], clear_cooldown);
}

static ce_bt_status bt_tick_node(ce_bt *tree, int node, float dt);

static ce_bt_status bt_tick_sequence(ce_bt *tree, bt_node *n, float dt)
{
    if (n->status != CE_BT_RUNNING) {
        n->running_index = 0;
        for (int i = 0; i < n->child_count; ++i)
            bt_reset_subtree(tree, n->children[i], false);
    }
    while (n->running_index < n->child_count) {
        int index = n->running_index;
        ce_bt_status result = bt_tick_node(tree, n->children[index], dt);
        if (result == CE_BT_RUNNING) {
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        if (result != CE_BT_SUCCESS) {
            n->running_index = 0;
            n->status = CE_BT_FAILURE;
            return CE_BT_FAILURE;
        }
        ++n->running_index;
    }
    n->running_index = 0;
    n->status = CE_BT_SUCCESS;
    return CE_BT_SUCCESS;
}

static ce_bt_status bt_tick_selector(ce_bt *tree, bt_node *n, float dt)
{
    if (n->status != CE_BT_RUNNING) {
        n->running_index = 0;
        for (int i = 0; i < n->child_count; ++i)
            bt_reset_subtree(tree, n->children[i], false);
    }
    while (n->running_index < n->child_count) {
        int index = n->running_index;
        ce_bt_status result = bt_tick_node(tree, n->children[index], dt);
        if (result == CE_BT_RUNNING) {
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        if (result != CE_BT_FAILURE) {
            n->running_index = 0;
            n->status = CE_BT_SUCCESS;
            return CE_BT_SUCCESS;
        }
        ++n->running_index;
    }
    n->running_index = 0;
    n->status = CE_BT_FAILURE;
    return CE_BT_FAILURE;
}

/* PARALLEL keeps finished child results until the next run; children still
 * running when the node resolves are cancelled back to IDLE. */
static void bt_cancel_running_children(ce_bt *tree, bt_node *n)
{
    for (int i = 0; i < n->child_count; ++i) {
        if (n->child_status[i] == CE_BT_RUNNING || n->child_status[i] == CE_BT_IDLE) {
            if (n->child_status[i] == CE_BT_RUNNING)
                bt_reset_subtree(tree, n->children[i], false);
            n->child_status[i] = CE_BT_IDLE;
        }
    }
}

static ce_bt_status bt_tick_parallel(ce_bt *tree, bt_node *n, float dt)
{
    if (n->status != CE_BT_RUNNING) {
        for (int i = 0; i < n->child_count; ++i) {
            n->child_status[i] = CE_BT_IDLE;
            bt_reset_subtree(tree, n->children[i], false);
        }
    }
    int successes = 0;
    int failures = 0;
    for (int i = 0; i < n->child_count; ++i) {
        ce_bt_status child = n->child_status[i];
        if (child == CE_BT_IDLE || child == CE_BT_RUNNING) {
            child = bt_tick_node(tree, n->children[i], dt);
            n->child_status[i] = child;
        }
        if (child == CE_BT_SUCCESS)
            ++successes;
        else if (child == CE_BT_FAILURE)
            ++failures;
    }
    int threshold = n->parallel_threshold > 0 ? n->parallel_threshold : n->child_count;
    if (threshold > n->child_count)
        threshold = n->child_count;
    if (successes >= threshold) {
        bt_cancel_running_children(tree, n);
        n->status = CE_BT_SUCCESS;
        return CE_BT_SUCCESS;
    }
    if (failures > n->child_count - threshold) {
        bt_cancel_running_children(tree, n);
        n->status = CE_BT_FAILURE;
        return CE_BT_FAILURE;
    }
    n->status = CE_BT_RUNNING;
    return CE_BT_RUNNING;
}

static ce_bt_status bt_tick_decorator(ce_bt *tree, bt_node *n, float dt)
{
    if (n->child_count != 1) {
        n->status = CE_BT_FAILURE;
        return CE_BT_FAILURE;
    }
    int child = n->children[0];
    switch (n->kind) {
    case CE_BT_INVERT: {
        ce_bt_status result = bt_tick_node(tree, child, dt);
        if (result == CE_BT_SUCCESS)
            result = CE_BT_FAILURE;
        else if (result == CE_BT_FAILURE)
            result = CE_BT_SUCCESS;
        n->status = result;
        return result;
    }
    case CE_BT_REPEAT: {
        if (n->status != CE_BT_RUNNING) {
            n->repeat_remaining = n->repeat_count;
            bt_reset_subtree(tree, child, false);
        }
        ce_bt_status result = bt_tick_node(tree, child, dt);
        if (result == CE_BT_RUNNING) {
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        if (result == CE_BT_FAILURE) {
            n->status = CE_BT_FAILURE;
            return CE_BT_FAILURE;
        }
        if (n->repeat_count < 0) {
            bt_reset_subtree(tree, child, false);
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        --n->repeat_remaining;
        if (n->repeat_remaining > 0) {
            bt_reset_subtree(tree, child, false);
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        n->status = CE_BT_SUCCESS;
        return CE_BT_SUCCESS;
    }
    case CE_BT_RETRY: {
        if (n->status != CE_BT_RUNNING) {
            n->retry_remaining = n->retry_attempts;
            bt_reset_subtree(tree, child, false);
        }
        ce_bt_status result = bt_tick_node(tree, child, dt);
        if (result == CE_BT_RUNNING) {
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        if (result == CE_BT_SUCCESS) {
            n->status = CE_BT_SUCCESS;
            return CE_BT_SUCCESS;
        }
        if (n->retry_attempts < 0) {
            bt_reset_subtree(tree, child, false);
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        --n->retry_remaining;
        if (n->retry_remaining > 0) {
            bt_reset_subtree(tree, child, false);
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        n->status = CE_BT_FAILURE;
        return CE_BT_FAILURE;
    }
    case CE_BT_COOLDOWN: {
        if (n->cooldown_remaining > 0.0f) {
            n->cooldown_remaining -= dt;
            if (n->cooldown_remaining > 0.0f) {
                n->status = CE_BT_FAILURE;
                return CE_BT_FAILURE;
            }
            n->cooldown_remaining = 0.0f;
            bt_reset_subtree(tree, child, false);
        } else if (n->status != CE_BT_RUNNING) {
            bt_reset_subtree(tree, child, false);
        }
        ce_bt_status result = bt_tick_node(tree, child, dt);
        if (result != CE_BT_RUNNING)
            n->cooldown_remaining = n->cooldown;
        n->status = result;
        return result;
    }
    case CE_BT_TIMEOUT: {
        if (n->status != CE_BT_RUNNING) {
            n->timeout_elapsed = 0.0f;
            bt_reset_subtree(tree, child, false);
        }
        ce_bt_status result = bt_tick_node(tree, child, dt);
        if (result != CE_BT_RUNNING) {
            n->status = result;
            return result;
        }
        n->timeout_elapsed += dt;
        if (n->timeout_elapsed >= n->timeout) {
            bt_reset_subtree(tree, child, false);
            n->timeout_elapsed = 0.0f;
            n->status = CE_BT_FAILURE;
            return CE_BT_FAILURE;
        }
        n->status = CE_BT_RUNNING;
        return CE_BT_RUNNING;
    }
    case CE_BT_FORCE_SUCCESS:
    case CE_BT_FORCE_FAILURE: {
        ce_bt_status result = bt_tick_node(tree, child, dt);
        if (result == CE_BT_RUNNING) {
            n->status = CE_BT_RUNNING;
            return CE_BT_RUNNING;
        }
        result = n->kind == CE_BT_FORCE_SUCCESS ? CE_BT_SUCCESS : CE_BT_FAILURE;
        n->status = result;
        return result;
    }
    default:
        break;
    }
    n->status = CE_BT_FAILURE;
    return CE_BT_FAILURE;
}

static ce_bt_status bt_tick_node(ce_bt *tree, int node, float dt)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL)
        return CE_BT_FAILURE;
    switch (n->kind) {
    case CE_BT_SEQUENCE:
        return bt_tick_sequence(tree, n, dt);
    case CE_BT_SELECTOR:
        return bt_tick_selector(tree, n, dt);
    case CE_BT_PARALLEL:
        return bt_tick_parallel(tree, n, dt);
    case CE_BT_INVERT:
    case CE_BT_REPEAT:
    case CE_BT_RETRY:
    case CE_BT_COOLDOWN:
    case CE_BT_TIMEOUT:
    case CE_BT_FORCE_SUCCESS:
    case CE_BT_FORCE_FAILURE:
        return bt_tick_decorator(tree, n, dt);
    case CE_BT_CONDITION: {
        bool passed = n->condition != NULL && n->condition(tree, node, n->user);
        n->status = passed ? CE_BT_SUCCESS : CE_BT_FAILURE;
        return n->status;
    }
    case CE_BT_ACTION: {
        ce_bt_status result = n->action != NULL ? n->action(tree, node, n->user)
                                                : CE_BT_FAILURE;
        if (result != CE_BT_RUNNING && result != CE_BT_SUCCESS && result != CE_BT_FAILURE)
            result = CE_BT_FAILURE;
        n->status = result;
        return result;
    }
    default:
        n->status = CE_BT_FAILURE;
        return CE_BT_FAILURE;
    }
}

ce_bt *ce_bt_create(ce_blackboard *blackboard)
{
    ce_bt *tree = (ce_bt *)calloc(1, sizeof(*tree));
    if (tree == NULL)
        return NULL;
    tree->root = -1;
    tree->blackboard = blackboard;
    return tree;
}

void ce_bt_destroy(ce_bt *tree)
{
    free(tree);
}

ce_blackboard *ce_bt_blackboard(const ce_bt *tree)
{
    return tree != NULL ? tree->blackboard : NULL;
}

int ce_bt_add_node(ce_bt *tree, ce_bt_node_kind kind, const char *name)
{
    if (tree == NULL || !bt_valid_kind(kind) || tree->node_count >= CE_BT_MAX_NODES)
        return -1;
    int handle = tree->node_count++;
    bt_node *n = &tree->nodes[handle];
    memset(n, 0, sizeof(*n));
    n->used = true;
    n->kind = kind;
    n->parent = -1;
    n->status = CE_BT_IDLE;
    n->repeat_count = 2;
    n->repeat_remaining = 2;
    n->retry_attempts = 3;
    n->retry_remaining = 3;
    n->cooldown = 1.0f;
    n->timeout = 5.0f;
    const char *label = (name != NULL && name[0] != '\0') ? name : bt_kind_name(kind);
    size_t length = strlen(label);
    if (length >= sizeof(n->name))
        length = sizeof(n->name) - 1;
    memcpy(n->name, label, length);
    n->name[length] = '\0';
    if (tree->root < 0)
        tree->root = handle;
    return handle;
}

bool ce_bt_add_child(ce_bt *tree, int parent, int child)
{
    bt_node *p = bt_node_at(tree, parent);
    bt_node *c = bt_node_at(tree, child);
    if (p == NULL || c == NULL || parent == child || c->parent >= 0 || child == tree->root)
        return false;
    if (p->child_count >= CE_BT_MAX_CHILDREN)
        return false;
    p->children[p->child_count] = child;
    p->child_status[p->child_count] = CE_BT_IDLE;
    ++p->child_count;
    c->parent = parent;
    return true;
}

bool ce_bt_set_root(ce_bt *tree, int node)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL || n->parent >= 0)
        return false;
    tree->root = node;
    return true;
}

int ce_bt_root(const ce_bt *tree)
{
    return tree != NULL ? tree->root : -1;
}

int ce_bt_node_count(const ce_bt *tree)
{
    return tree != NULL ? tree->node_count : 0;
}

ce_bt_node_kind ce_bt_kind_of(const ce_bt *tree, int node)
{
    const bt_node *n = bt_node_at_const(tree, node);
    return n != NULL ? n->kind : CE_BT_SEQUENCE;
}

const char *ce_bt_node_name(const ce_bt *tree, int node)
{
    const bt_node *n = bt_node_at_const(tree, node);
    return n != NULL ? n->name : NULL;
}

int ce_bt_parent_of(const ce_bt *tree, int node)
{
    const bt_node *n = bt_node_at_const(tree, node);
    return n != NULL ? n->parent : -1;
}

int ce_bt_child_count(const ce_bt *tree, int node)
{
    const bt_node *n = bt_node_at_const(tree, node);
    return n != NULL ? n->child_count : 0;
}

int ce_bt_child_at(const ce_bt *tree, int node, int index)
{
    const bt_node *n = bt_node_at_const(tree, node);
    if (n == NULL || index < 0 || index >= n->child_count)
        return -1;
    return n->children[index];
}

ce_bt_status ce_bt_node_status(const ce_bt *tree, int node)
{
    const bt_node *n = bt_node_at_const(tree, node);
    return n != NULL ? n->status : CE_BT_FAILURE;
}

int ce_bt_tick_count(const ce_bt *tree)
{
    return tree != NULL ? tree->ticks : 0;
}

bool ce_bt_set_action(ce_bt *tree, int node, ce_bt_action_fn fn, void *user)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL || n->kind != CE_BT_ACTION)
        return false;
    n->action = fn;
    n->user = user;
    return true;
}

bool ce_bt_set_condition(ce_bt *tree, int node, ce_bt_condition_fn fn, void *user)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL || n->kind != CE_BT_CONDITION)
        return false;
    n->condition = fn;
    n->user = user;
    return true;
}

bool ce_bt_set_repeat(ce_bt *tree, int node, int count)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL || n->kind != CE_BT_REPEAT || (count < 1 && count != -1))
        return false;
    n->repeat_count = count;
    n->repeat_remaining = count;
    return true;
}

bool ce_bt_set_retry(ce_bt *tree, int node, int attempts)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL || n->kind != CE_BT_RETRY || (attempts < 1 && attempts != -1))
        return false;
    n->retry_attempts = attempts;
    n->retry_remaining = attempts;
    return true;
}

bool ce_bt_set_cooldown(ce_bt *tree, int node, float seconds)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL || n->kind != CE_BT_COOLDOWN || !isfinite(seconds) || seconds <= 0.0f)
        return false;
    n->cooldown = seconds;
    return true;
}

bool ce_bt_set_timeout(ce_bt *tree, int node, float seconds)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL || n->kind != CE_BT_TIMEOUT || !isfinite(seconds) || seconds <= 0.0f)
        return false;
    n->timeout = seconds;
    return true;
}

bool ce_bt_set_parallel_threshold(ce_bt *tree, int node, int success_threshold)
{
    bt_node *n = bt_node_at(tree, node);
    if (n == NULL || n->kind != CE_BT_PARALLEL || success_threshold < 0 ||
        success_threshold > CE_BT_MAX_CHILDREN)
        return false;
    n->parallel_threshold = success_threshold;
    return true;
}

ce_bt_status ce_bt_tick(ce_bt *tree, float dt)
{
    if (tree == NULL || bt_node_at(tree, tree->root) == NULL)
        return CE_BT_FAILURE;
    if (!isfinite(dt) || dt < 0.0f)
        dt = 0.0f;
    ++tree->ticks;
    return bt_tick_node(tree, tree->root, dt);
}

void ce_bt_reset(ce_bt *tree)
{
    if (tree == NULL)
        return;
    for (int i = 0; i < tree->node_count; ++i)
        bt_reset_subtree(tree, i, true);
}

bool ce_bt_reset_node(ce_bt *tree, int node)
{
    if (bt_node_at(tree, node) == NULL)
        return false;
    bt_reset_subtree(tree, node, true);
    return true;
}
