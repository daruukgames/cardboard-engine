/* Included by tests/ce_tests.c. Kept in its own file so the input-map
 * persistence/rebinding tests can be developed without conflicting with other
 * test fragments. */

static bool inputmap_same_binding(const ce_input_map *map, int action, int index,
                                  ce_input_binding_kind kind, int code, float scale)
{
    ce_input_binding binding;
    if (!ce_input_map_binding_at(map, action, index, &binding))
        return false;
    return binding.kind == kind && binding.code == code && nearly(binding.scale, scale, 0.0f);
}

static bool inputmap_map_intact(const ce_input_map *map)
{
    ce_input_binding binding;
    return ce_input_map_action_count(map) == 1 &&
           strcmp(ce_input_map_action_name(map, 0), "keep") == 0 &&
           ce_input_map_binding_count(map, 0) == 1 &&
           ce_input_map_binding_at(map, 0, 0, &binding) &&
           binding.kind == CE_INPUT_BINDING_KEY && binding.code == CE_KEY_K &&
           nearly(binding.scale, 1.0f, 0.0f);
}

static ce_input_map *inputmap_make_keep_target(void)
{
    ce_input_map *map = ce_input_map_create();
    CHECK(map != NULL);
    int keep = ce_input_map_add_action(map, "keep", 0.0f);
    CHECK(keep >= 0);
    CHECK(ce_input_map_bind_key(map, keep, CE_KEY_K, 1.0f));
    return map;
}

static bool inputmap_rejects(const char *text)
{
    ce_input_map *map = inputmap_make_keep_target();
    bool result = ce_input_map_deserialize(map, text);
    bool intact = inputmap_map_intact(map);
    ce_input_map_destroy(map);
    return !result && intact;
}

static void test_inputmap_introspection_and_editing(void)
{
    ce_input_map *map = ce_input_map_create();
    CHECK(map != NULL);
    int move = ce_input_map_add_action(map, "move", 0.1f);
    int fire = ce_input_map_add_action(map, "fire", 0.5f);
    CHECK(move >= 0 && fire >= 0);

    CHECK(ce_input_map_bind_key(map, move, CE_KEY_W, 1.0f));
    CHECK(ce_input_map_bind_mouse(map, move, CE_MOUSE_LEFT, 2.5f));
    CHECK(ce_input_map_bind_pad(map, move, CE_PAD_CROSS, 1.0f));
    CHECK(ce_input_map_bind_pad_trigger(map, move, true, -0.75f));
    CHECK(ce_input_map_bind_pad_axis(map, move, CE_PAD_AXIS_RIGHT_X, -1.25f));
    CHECK(ce_input_map_bind_key(map, fire, CE_KEY_SPACE, 1.0f));

    CHECK(ce_input_map_binding_count(map, move) == 5);
    CHECK(ce_input_map_binding_count(map, fire) == 1);
    CHECK(ce_input_map_binding_count(map, -1) == 0);
    CHECK(ce_input_map_binding_count(map, 99) == 0);
    CHECK(ce_input_map_binding_count(NULL, move) == 0);

    CHECK(inputmap_same_binding(map, move, 0, CE_INPUT_BINDING_KEY, CE_KEY_W, 1.0f));
    CHECK(inputmap_same_binding(map, move, 1, CE_INPUT_BINDING_MOUSE, CE_MOUSE_LEFT, 2.5f));
    CHECK(inputmap_same_binding(map, move, 2, CE_INPUT_BINDING_PAD, CE_PAD_CROSS, 1.0f));
    CHECK(inputmap_same_binding(map, move, 3, CE_INPUT_BINDING_TRIGGER, 1, -0.75f));
    CHECK(inputmap_same_binding(map, move, 4, CE_INPUT_BINDING_AXIS,
                                CE_PAD_AXIS_RIGHT_X, -1.25f));

    ce_input_binding sentinel;
    sentinel.kind = CE_INPUT_BINDING_PAD;
    sentinel.code = 7;
    sentinel.scale = 3.0f;
    CHECK(!ce_input_map_binding_at(map, move, -1, &sentinel));
    CHECK(sentinel.kind == CE_INPUT_BINDING_PAD && sentinel.code == 7 &&
          sentinel.scale == 3.0f);
    CHECK(!ce_input_map_binding_at(map, move, 5, &sentinel));
    CHECK(sentinel.code == 7);
    CHECK(!ce_input_map_binding_at(map, 99, 0, &sentinel));
    CHECK(!ce_input_map_binding_at(NULL, move, 0, &sentinel));
    CHECK(ce_input_map_binding_at(map, move, 0, NULL));

    /* remove_binding shifts later slots down and validates its index. */
    CHECK(ce_input_map_remove_binding(map, move, 1));
    CHECK(ce_input_map_binding_count(map, move) == 4);
    CHECK(inputmap_same_binding(map, move, 0, CE_INPUT_BINDING_KEY, CE_KEY_W, 1.0f));
    CHECK(inputmap_same_binding(map, move, 1, CE_INPUT_BINDING_PAD, CE_PAD_CROSS, 1.0f));
    CHECK(inputmap_same_binding(map, move, 2, CE_INPUT_BINDING_TRIGGER, 1, -0.75f));
    CHECK(inputmap_same_binding(map, move, 3, CE_INPUT_BINDING_AXIS,
                                CE_PAD_AXIS_RIGHT_X, -1.25f));
    CHECK(!ce_input_map_remove_binding(map, move, -1));
    CHECK(!ce_input_map_remove_binding(map, move, 4));
    CHECK(!ce_input_map_remove_binding(map, 99, 0));
    CHECK(!ce_input_map_remove_binding(NULL, move, 0));
    CHECK(ce_input_map_binding_count(map, move) == 4);

    /* set_binding replaces in place and validates every field. */
    ce_input_binding replacement = {CE_INPUT_BINDING_MOUSE, CE_MOUSE_RIGHT, 0.25f};
    CHECK(ce_input_map_set_binding(map, move, 1, &replacement));
    CHECK(ce_input_map_binding_count(map, move) == 4);
    CHECK(inputmap_same_binding(map, move, 1, CE_INPUT_BINDING_MOUSE, CE_MOUSE_RIGHT,
                                0.25f));
    CHECK(!ce_input_map_set_binding(map, move, 1, NULL));
    CHECK(!ce_input_map_set_binding(map, move, -1, &replacement));
    CHECK(!ce_input_map_set_binding(map, move, 4, &replacement));
    CHECK(!ce_input_map_set_binding(map, 99, 0, &replacement));

    ce_input_binding bad = {CE_INPUT_BINDING_KEY, CE_KEY_A, 1.0f};
    bad.kind = (ce_input_binding_kind)99;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.kind = CE_INPUT_BINDING_KEY;
    bad.code = CE_KEY_COUNT;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.code = -1;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.kind = CE_INPUT_BINDING_MOUSE;
    bad.code = CE_MOUSE_COUNT;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.kind = CE_INPUT_BINDING_PAD;
    bad.code = CE_PAD_COUNT;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.kind = CE_INPUT_BINDING_TRIGGER;
    bad.code = 2;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.code = -1;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.kind = CE_INPUT_BINDING_AXIS;
    bad.code = CE_PAD_AXIS_RIGHT_Y + 1;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.kind = CE_INPUT_BINDING_KEY;
    bad.code = CE_KEY_A;
    bad.scale = NAN;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    bad.scale = INFINITY;
    CHECK(!ce_input_map_set_binding(map, move, 0, &bad));
    /* All failed writes left the original binding untouched. */
    CHECK(inputmap_same_binding(map, move, 0, CE_INPUT_BINDING_KEY, CE_KEY_W, 1.0f));

    ce_input_map_destroy(map);
}

static void test_inputmap_conflicts_and_rebind(void)
{
    ce_input_map *map = ce_input_map_create();
    CHECK(map != NULL);
    int a = ce_input_map_add_action(map, "a", 0.0f);
    int b = ce_input_map_add_action(map, "b", 0.0f);
    int c = ce_input_map_add_action(map, "c", 0.0f);
    CHECK(a >= 0 && b >= 0 && c >= 0);
    CHECK(ce_input_map_bind_key(map, a, CE_KEY_W, 1.0f));
    CHECK(ce_input_map_bind_pad(map, a, CE_PAD_CROSS, 1.0f));
    CHECK(ce_input_map_bind_key(map, b, CE_KEY_W, -1.0f));
    CHECK(ce_input_map_bind_mouse(map, b, CE_MOUSE_LEFT, 1.0f));

    ce_input_binding probe = {CE_INPUT_BINDING_KEY, CE_KEY_W, 99.0f};
    int conflict_action = -1, conflict_binding = -1;
    CHECK(ce_input_map_find_conflict(map, &probe, a, 0, &conflict_action,
                                     &conflict_binding));
    CHECK(conflict_action == b && conflict_binding == 0);
    CHECK(ce_input_map_find_conflict(map, &probe, a, 99, &conflict_action,
                                     &conflict_binding));
    CHECK(conflict_action == a && conflict_binding == 0);
    CHECK(ce_input_map_find_conflict(map, &probe, b, 0, &conflict_action,
                                     &conflict_binding));
    CHECK(conflict_action == a && conflict_binding == 0);
    /* Switching the excluded slot away from the existing one finds the first. */
    CHECK(ce_input_map_find_conflict(map, &probe, b, 1, &conflict_action,
                                     &conflict_binding));
    CHECK(conflict_action == a && conflict_binding == 0);
    /* NULL outputs just report whether a conflict exists. */
    CHECK(ce_input_map_find_conflict(map, &probe, a, 0, NULL, NULL));
    CHECK(ce_input_map_find_conflict(map, &probe, b, 0, NULL, NULL));
    CHECK(ce_input_map_find_conflict(map, &probe, b, 1, NULL, NULL));
    CHECK(!ce_input_map_find_conflict(NULL, &probe, -1, -1, NULL, NULL));

    /* Different kind or code is not a conflict, regardless of scale. */
    ce_input_binding other = {CE_INPUT_BINDING_PAD, CE_PAD_CROSS + 1, 1.0f};
    CHECK(!ce_input_map_find_conflict(map, &other, -1, -1, NULL, NULL));
    other = (ce_input_binding){CE_INPUT_BINDING_KEY, CE_MOUSE_LEFT, 1.0f};
    CHECK(!ce_input_map_find_conflict(map, &other, -1, -1, NULL, NULL));
    other = (ce_input_binding){CE_INPUT_BINDING_MOUSE, CE_MOUSE_LEFT, 1.0f};
    CHECK(ce_input_map_find_conflict(map, &other, -1, -1, NULL, NULL));
    /* Invalid probes never report a conflict. */
    other = (ce_input_binding){(ce_input_binding_kind)99, 0, 1.0f};
    CHECK(!ce_input_map_find_conflict(map, &other, -1, -1, NULL, NULL));
    other = (ce_input_binding){CE_INPUT_BINDING_KEY, CE_KEY_W, NAN};
    CHECK(!ce_input_map_find_conflict(map, &other, -1, -1, NULL, NULL));

    /* Same-action conflict detection. */
    CHECK(ce_input_map_bind_key(map, a, CE_KEY_D, 1.0f));
    ce_input_binding d_probe = {CE_INPUT_BINDING_KEY, CE_KEY_D, 1.0f};
    CHECK(!ce_input_map_find_conflict(map, &d_probe, a, 2, NULL, NULL));
    CHECK(ce_input_map_find_conflict(map, &d_probe, a, 0, NULL, NULL));
    ce_input_binding e_probe = {CE_INPUT_BINDING_KEY, CE_KEY_E, 1.0f};
    CHECK(!ce_input_map_find_conflict(map, &e_probe, a, 2, NULL, NULL));
    CHECK(!ce_input_map_find_conflict(map, &e_probe, a, 0, NULL, NULL));

    /* rebind without replace fails on conflict and leaves map unchanged. */
    ce_input_binding rebind_to_d = {CE_INPUT_BINDING_KEY, CE_KEY_D, 0.5f};
    CHECK(!ce_input_map_rebind(map, a, 0, &rebind_to_d, false));
    CHECK(inputmap_same_binding(map, a, 0, CE_INPUT_BINDING_KEY, CE_KEY_W, 1.0f));
    CHECK(ce_input_map_binding_count(map, a) == 3);
    CHECK(ce_input_map_binding_count(map, b) == 2);
    /* With no conflict, rebind works even with replace_conflicts false. */
    ce_input_binding rebind_to_q = {CE_INPUT_BINDING_KEY, CE_KEY_Q, -0.5f};
    CHECK(ce_input_map_rebind(map, a, 0, &rebind_to_q, false));
    CHECK(inputmap_same_binding(map, a, 0, CE_INPUT_BINDING_KEY, CE_KEY_Q, -0.5f));
    /* Invalid rebind arguments fail unchanged. */
    CHECK(!ce_input_map_rebind(map, a, -1, &rebind_to_q, true));
    CHECK(!ce_input_map_rebind(map, a, 3, &rebind_to_q, true));
    CHECK(!ce_input_map_rebind(map, 99, 0, &rebind_to_q, true));
    ce_input_binding invalid = {CE_INPUT_BINDING_AXIS, 99, 1.0f};
    CHECK(!ce_input_map_rebind(map, a, 0, &invalid, true));
    CHECK(!ce_input_map_rebind(map, a, 0, NULL, true));
    CHECK(inputmap_same_binding(map, a, 0, CE_INPUT_BINDING_KEY, CE_KEY_Q, -0.5f));

    /* rebind with replace_conflicts removes conflicting bindings from other
     * actions (including emptying an action without unregistering it) and
     * duplicates in the target action before and after the target slot. */
    ce_input_map *map2 = ce_input_map_create();
    CHECK(map2 != NULL);
    int t = ce_input_map_add_action(map2, "target", 0.0f);
    int o = ce_input_map_add_action(map2, "other", 0.0f);
    CHECK(t >= 0 && o >= 0);
    CHECK(ce_input_map_bind_key(map2, t, CE_KEY_W, 1.0f));  /* 0: conflict before */
    CHECK(ce_input_map_bind_key(map2, t, CE_KEY_E, 1.0f));  /* 1: target slot */
    CHECK(ce_input_map_bind_key(map2, t, CE_KEY_W, -1.0f)); /* 2: conflict after */
    CHECK(ce_input_map_bind_key(map2, t, CE_KEY_R, 1.0f));  /* 3: untouched after */
    CHECK(ce_input_map_bind_key(map2, o, CE_KEY_W, 2.0f));  /* conflict in other */
    CHECK(ce_input_map_bind_key(map2, o, CE_KEY_T, 1.0f));  /* untouched in other */

    ce_input_binding replacement = {CE_INPUT_BINDING_KEY, CE_KEY_W, 0.25f};
    CHECK(ce_input_map_rebind(map2, t, 1, &replacement, true));
    CHECK(ce_input_map_action_count(map2) == 2);
    CHECK(ce_input_map_find_action(map2, "other") == o);
    CHECK(ce_input_map_binding_count(map2, t) == 2);
    /* Original slot 0 (W) removed shifts target from 1 to 0; original slot 2
     * removed leaves original slot 3 (R) at index 1. */
    CHECK(inputmap_same_binding(map2, t, 0, CE_INPUT_BINDING_KEY, CE_KEY_W, 0.25f));
    CHECK(inputmap_same_binding(map2, t, 1, CE_INPUT_BINDING_KEY, CE_KEY_R, 1.0f));
    CHECK(ce_input_map_binding_count(map2, o) == 1);
    CHECK(inputmap_same_binding(map2, o, 0, CE_INPUT_BINDING_KEY, CE_KEY_T, 1.0f));

    /* Replacing every binding in another action removes its contents but the
     * action stays registered. */
    ce_input_map *map3 = ce_input_map_create();
    CHECK(map3 != NULL);
    int keep = ce_input_map_add_action(map3, "keep_me", 0.0f);
    int emptied = ce_input_map_add_action(map3, "emptied", 0.0f);
    CHECK(keep >= 0 && emptied >= 0);
    CHECK(ce_input_map_bind_key(map3, keep, CE_KEY_A, 1.0f));
    CHECK(ce_input_map_bind_pad(map3, emptied, CE_PAD_CROSS, 1.0f));
    ce_input_binding cross = {CE_INPUT_BINDING_PAD, CE_PAD_CROSS, 1.0f};
    CHECK(ce_input_map_rebind(map3, keep, 0, &cross, true));
    CHECK(ce_input_map_find_action(map3, "emptied") == emptied);
    CHECK(ce_input_map_binding_count(map3, emptied) == 0);
    CHECK(inputmap_same_binding(map3, keep, 0, CE_INPUT_BINDING_PAD, CE_PAD_CROSS,
                                1.0f));
    ce_input_map_destroy(map3);
    ce_input_map_destroy(map2);
    ce_input_map_destroy(map);
}

static bool inputmap_feedback_equal(const ce_input_feedback *x, const ce_input_feedback *y)
{
    return x->haptics_enabled == y->haptics_enabled &&
           nearly(x->low_frequency, y->low_frequency, 1e-5f) &&
           nearly(x->high_frequency, y->high_frequency, 1e-5f) &&
           x->left_trigger.enabled == y->left_trigger.enabled &&
           nearly(x->left_trigger.start_position, y->left_trigger.start_position, 1e-5f) &&
           nearly(x->left_trigger.end_position, y->left_trigger.end_position, 1e-5f) &&
           nearly(x->left_trigger.strength, y->left_trigger.strength, 1e-5f) &&
           x->right_trigger.enabled == y->right_trigger.enabled &&
           nearly(x->right_trigger.start_position, y->right_trigger.start_position, 1e-5f) &&
           nearly(x->right_trigger.end_position, y->right_trigger.end_position, 1e-5f) &&
           nearly(x->right_trigger.strength, y->right_trigger.strength, 1e-5f);
}

static void test_inputmap_serialize_roundtrip(void)
{
    ce_input_map *source = ce_input_map_create();
    CHECK(source != NULL);
    int aim = ce_input_map_add_action(source, "aim \\ \"x\" [1]", 0.125f);
    int fire = ce_input_map_add_action(source, "fire", 0.3f);
    CHECK(aim == 0 && fire == 1);

    CHECK(ce_input_map_bind_key(source, aim, CE_KEY_W, 1.0f));
    CHECK(ce_input_map_bind_key(source, aim, CE_KEY_S, -1.0f));
    CHECK(ce_input_map_bind_mouse(source, aim, CE_MOUSE_RIGHT, 0.5f));
    CHECK(ce_input_map_bind_pad(source, aim, CE_PAD_R2, 1.0f));
    CHECK(ce_input_map_bind_pad_trigger(source, aim, false, 0.25f));
    CHECK(ce_input_map_bind_pad_trigger(source, aim, true, -0.75f));
    CHECK(ce_input_map_bind_pad_axis(source, aim, CE_PAD_AXIS_LEFT_Y, -1.5f));
    CHECK(ce_input_map_bind_key(source, fire, CE_KEY_A, -1.0f));
    CHECK(ce_input_map_bind_pad(source, fire, CE_PAD_CROSS, 1.0f));

    CHECK(ce_input_map_bind_haptics(source, aim, 0.2f, 0.6f, 1.0f));
    CHECK(ce_input_map_bind_haptics(source, aim, 0.9f, 0.1f, 0.5f));
    CHECK(ce_input_map_bind_trigger_effect(source, aim, true, 0.2f, 0.8f, 1.0f));
    CHECK(ce_input_map_bind_trigger_effect(source, aim, false, 0.1f, 0.5f, 0.8f));
    CHECK(ce_input_map_bind_haptics(source, fire, 0.4f, 0.3f, 0.7f));
    CHECK(ce_input_map_bind_trigger_effect(source, fire, false, 0.15f, 0.65f, 1.0f));

    /* Mark some runtime state to verify it is not serialized. */
    ce_input input;
    memset(&input, 0, sizeof(input));
    input.key_down[CE_KEY_W] = true;
    input.key_down[CE_KEY_A] = true;
    ce_input_map_update(source, &input);
    CHECK(ce_input_map_down(source, aim));

    char *text = ce_input_map_serialize(source);
    CHECK(text != NULL);
    if (text != NULL) {
        ce_input_map *clone = ce_input_map_create();
        CHECK(clone != NULL);
        int pre = ce_input_map_find_action(clone, "existing");
        CHECK(pre == -1);
        CHECK(ce_input_map_deserialize(clone, text));

        CHECK(ce_input_map_action_count(clone) == 2);
        CHECK(ce_input_map_find_action(clone, "aim \\ \"x\" [1]") == 0);
        CHECK(ce_input_map_find_action(clone, "fire") == 1);
        CHECK(ce_input_map_binding_count(clone, 0) == 7);
        CHECK(ce_input_map_binding_count(clone, 1) == 2);
        CHECK(inputmap_same_binding(clone, 0, 0, CE_INPUT_BINDING_KEY, CE_KEY_W, 1.0f));
        CHECK(inputmap_same_binding(clone, 0, 1, CE_INPUT_BINDING_KEY, CE_KEY_S, -1.0f));
        CHECK(inputmap_same_binding(clone, 0, 2, CE_INPUT_BINDING_MOUSE, CE_MOUSE_RIGHT,
                                    0.5f));
        CHECK(inputmap_same_binding(clone, 0, 3, CE_INPUT_BINDING_PAD, CE_PAD_R2, 1.0f));
        CHECK(inputmap_same_binding(clone, 0, 4, CE_INPUT_BINDING_TRIGGER, 0, 0.25f));
        CHECK(inputmap_same_binding(clone, 0, 5, CE_INPUT_BINDING_TRIGGER, 1, -0.75f));
        CHECK(inputmap_same_binding(clone, 0, 6, CE_INPUT_BINDING_AXIS,
                                    CE_PAD_AXIS_LEFT_Y, -1.5f));
        CHECK(inputmap_same_binding(clone, 1, 0, CE_INPUT_BINDING_KEY, CE_KEY_A, -1.0f));
        CHECK(inputmap_same_binding(clone, 1, 1, CE_INPUT_BINDING_PAD, CE_PAD_CROSS,
                                    1.0f));

        /* Deadzone survived: 0.6 * axis? use a key bound to aim to check value
         * vs deadzone directly through a low-axis contribution instead. */
        ce_input dead_input;
        memset(&dead_input, 0, sizeof(dead_input));
        dead_input.pad_left_stick.y = -0.2f; /* axis scale -1.5 => 0.3 */
        ce_input_map_update(clone, &dead_input);
        /* key bindings contribute zero; 0.3 >= deadzone 0.125 so stays. */
        CHECK(nearly(ce_input_map_value(clone, 0), 0.3f, 1e-5f));

        /* Runtime state was not serialized. */
        CHECK(!ce_input_map_down(clone, 0));
        CHECK(ce_input_map_binding_count(clone, 0) == 7);

        ce_input_map *source_fresh = ce_input_map_create();
        CHECK(source_fresh != NULL);
        CHECK(ce_input_map_deserialize(source_fresh, text));
        CHECK(!ce_input_map_down(source_fresh, 0));
        CHECK(ce_input_map_value(source_fresh, 0) == 0.0f);

        /* Feedback after a fresh update matches the original map. */
        ce_input positive;
        memset(&positive, 0, sizeof(positive));
        positive.key_down[CE_KEY_W] = true;
        ce_input_map_update(source, &positive);
        ce_input_map_update(source_fresh, &positive);
        ce_input_feedback a = ce_input_map_feedback(source);
        ce_input_feedback b = ce_input_map_feedback(source_fresh);
        CHECK(inputmap_feedback_equal(&a, &b));
        CHECK(b.haptics_enabled);
        CHECK(nearly(b.low_frequency, 0.45f, 1e-5f));
        CHECK(nearly(b.high_frequency, 0.6f, 1e-5f));
        CHECK(b.right_trigger.enabled);
        CHECK(nearly(b.right_trigger.start_position, 0.2f, 1e-5f));
        CHECK(nearly(b.right_trigger.end_position, 0.8f, 1e-5f));
        CHECK(!b.left_trigger.enabled);

        ce_input_map_destroy(source_fresh);
        ce_input_map_destroy(clone);
        free(text);
    }

    /* Negative action values drive the left trigger feedback. */
    char *text2 = ce_input_map_serialize(source);
    CHECK(text2 != NULL);
    if (text2 != NULL) {
        ce_input_map *clone = ce_input_map_create();
        CHECK(clone != NULL);
        CHECK(ce_input_map_deserialize(clone, text2));
        ce_input_map_update(source, &input);
        ce_input_map_update(clone, &input);
        ce_input_feedback a = ce_input_map_feedback(source);
        ce_input_feedback b = ce_input_map_feedback(clone);
        CHECK(inputmap_feedback_equal(&a, &b));
        CHECK(b.left_trigger.enabled);
        CHECK(nearly(b.left_trigger.strength, 1.0f, 1e-5f));
        CHECK(nearly(b.left_trigger.start_position, 0.15f, 1e-5f));
        CHECK(nearly(b.left_trigger.end_position, 0.65f, 1e-5f));
        ce_input_map_destroy(clone);
        free(text2);
    }

    /* Empty map round-trip overwrites an existing target. */
    ce_input_map *empty = ce_input_map_create();
    CHECK(empty != NULL);
    char *empty_text = ce_input_map_serialize(empty);
    CHECK(empty_text != NULL);
    if (empty_text != NULL) {
        ce_input_map *target = inputmap_make_keep_target();
        CHECK(ce_input_map_deserialize(target, empty_text));
        CHECK(ce_input_map_action_count(target) == 0);
        ce_input_map_destroy(target);
        free(empty_text);
    }

    /* Deserialization clamps deadzone and feedback values and enforces
     * trigger end >= start. */
    const char *clamp_ok =
        "cardboard-input-map 1\n"
        "actions 1\n"
        "action \"clamp\" 2.5\n"
        "binding axis 0 1\n"
        "trigger 0 2 0.8 0.2\n"
        "haptics 1 0.5 2 0.25\n";
    ce_input_map *clamped = ce_input_map_create();
    CHECK(clamped != NULL);
    CHECK(ce_input_map_deserialize(clamped, clamp_ok));
    ce_input cl_input;
    memset(&cl_input, 0, sizeof(cl_input));
    cl_input.pad_left_stick.x = 0.9f; /* deadzone clamped to 1.0 => value snaps to 0 */
    ce_input_map_update(clamped, &cl_input);
    CHECK(ce_input_map_value(clamped, 0) == 0.0f);
    cl_input.pad_left_stick.x = -1.0f; /* |value|=1 not < deadzone 1.0 => stays */
    ce_input_map_update(clamped, &cl_input);
    CHECK(nearly(ce_input_map_value(clamped, 0), -1.0f, 1e-5f));
    ce_input_feedback cl_feedback = ce_input_map_feedback(clamped);
    /* negative value drives left trigger; strength 2 clamps to 1, start clamps
     * to 1 and end (< start) clamps up to start. */
    CHECK(cl_feedback.left_trigger.enabled);
    CHECK(nearly(cl_feedback.left_trigger.strength, 1.0f, 1e-5f));
    CHECK(nearly(cl_feedback.left_trigger.start_position, 0.8f, 1e-5f));
    CHECK(nearly(cl_feedback.left_trigger.end_position, 0.8f, 1e-5f));
    /* haptics slot 1: strength 0.5, a clamped to 1, b 0.25; activity 1. */
    CHECK(cl_feedback.haptics_enabled);
    CHECK(nearly(cl_feedback.low_frequency, 0.5f, 1e-5f));
    CHECK(nearly(cl_feedback.high_frequency, 0.125f, 1e-5f));
    ce_input_map_destroy(clamped);

    CHECK(ce_input_map_serialize(NULL) == NULL);
    ce_input_map_destroy(empty);
    ce_input_map_destroy(source);
}

static void test_inputmap_deserialize_rejects_malformed(void)
{
    CHECK(inputmap_rejects(NULL));
    CHECK(inputmap_rejects(""));
    CHECK(inputmap_rejects("cardboard-input-map"));
    CHECK(inputmap_rejects("cardboard-input-map 1\n"));
    CHECK(inputmap_rejects("cardboard-input-maps 1\nactions 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 2\nactions 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions -1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 33\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 0\naction \"extra\" 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 2\naction \"only\" 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 0\n\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 0\ntrailing\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"dup\" 0\naction \"dup\" 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\ngarbage\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\naction \"extra\" 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"unterminated 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"\" 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"0123456789012345678901234567890123\" 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" nan\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" inf\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0 extra\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "binding key 0 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding joystick 0 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding key 99999 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding key -1 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding mouse 3 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding pad 17 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding trigger 2 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding axis 4 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding key 0 nan\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding key 0 inf\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding key 0 1 extra\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\n"
                           "binding key 0 1\nbinding key 1 1\nbinding key 2 1\n"
                           "binding key 3 1\nbinding key 4 1\nbinding key 5 1\n"
                           "binding key 6 1\nbinding key 7 1\nbinding key 8 1\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nhaptics 2 1 0.5 0.5\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nhaptics 0 1 0.5\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nhaptics 0 nan 0.5 0.5\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\ntrigger 0 1 nan 0.5\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nhaptics 0 1 0.5 0.5\n"
                           "haptics 0 0.5 0.5 0.5\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\" 0\nbinding key 0 1\n"
                           "haptics 0 1 0.5 0.5 x\n"));
    /* Long line should be rejected without crashing. */
    {
        char long_line[2100];
        memset(long_line, 'A', sizeof(long_line) - 1);
        long_line[sizeof(long_line) - 1] = '\0';
        ce_input_map *target = inputmap_make_keep_target();
        CHECK(!ce_input_map_deserialize(target, long_line));
        CHECK(inputmap_map_intact(target));
        ce_input_map_destroy(target);
    }
    /* Invalid escape sequence in a quoted name. */
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\\q\" 0\n"));
    CHECK(inputmap_rejects("cardboard-input-map 1\nactions 1\n"
                           "action \"bad\\xZZ\" 0\n"));

    /* NULL targets and text fail safely. */
    ce_input_map *map = ce_input_map_create();
    CHECK(!ce_input_map_deserialize(NULL, "cardboard-input-map 1\nactions 0\n"));
    CHECK(!ce_input_map_deserialize(map, NULL));
    CHECK(ce_input_map_action_count(map) == 0);
    ce_input_map_destroy(map);
}

static void test_inputmap_save_load(void)
{
    ce_input_map *source = ce_input_map_create();
    CHECK(source != NULL);
    int move = ce_input_map_add_action(source, "move \\ forward", 0.25f);
    int attack = ce_input_map_add_action(source, "attack", 0.15f);
    CHECK(move == 0 && attack == 1);
    CHECK(ce_input_map_bind_key(source, move, CE_KEY_W, 1.0f));
    CHECK(ce_input_map_bind_key(source, move, CE_KEY_S, -1.0f));
    CHECK(ce_input_map_bind_pad_axis(source, move, CE_PAD_AXIS_LEFT_Y, -1.0f));
    CHECK(ce_input_map_bind_mouse(source, attack, CE_MOUSE_LEFT, 1.0f));
    CHECK(ce_input_map_bind_pad(source, attack, CE_PAD_CROSS, 1.0f));
    CHECK(ce_input_map_bind_pad_trigger(source, attack, true, 0.5f));
    CHECK(ce_input_map_bind_haptics(source, attack, 0.3f, 0.7f, 0.9f));
    CHECK(ce_input_map_bind_haptics(source, attack, 0.1f, 0.2f, 0.4f));
    CHECK(ce_input_map_bind_trigger_effect(source, attack, true, 0.1f, 0.9f, 0.75f));

    char path[256];
    snprintf(path, sizeof(path), "/tmp/ce_inputmap_%ld_%lu.txt",
             (long)time(NULL), (unsigned long)(uintptr_t)&source);
    char temp_path[300];
    snprintf(temp_path, sizeof(temp_path), "%s.tmp", path);
    remove(path);
    remove(temp_path);

    CHECK(ce_input_map_save(source, path));
    CHECK(!ce_input_map_save(NULL, path));
    CHECK(!ce_input_map_save(source, NULL));
    CHECK(!ce_input_map_save(source, ""));
    CHECK(!ce_input_map_save(source, "/tmp/ce_inputmap_no_such_dir_xyz/file.txt"));

    ce_input_map *target = inputmap_make_keep_target();
    CHECK(ce_input_map_load(target, path));
    CHECK(ce_input_map_action_count(target) == 2);
    CHECK(ce_input_map_find_action(target, "move \\ forward") == 0);
    CHECK(ce_input_map_find_action(target, "attack") == 1);
    CHECK(ce_input_map_binding_count(target, 0) == 3);
    CHECK(ce_input_map_binding_count(target, 1) == 3);
    CHECK(inputmap_same_binding(target, 0, 0, CE_INPUT_BINDING_KEY, CE_KEY_W, 1.0f));
    CHECK(inputmap_same_binding(target, 0, 1, CE_INPUT_BINDING_KEY, CE_KEY_S, -1.0f));
    CHECK(inputmap_same_binding(target, 0, 2, CE_INPUT_BINDING_AXIS,
                                CE_PAD_AXIS_LEFT_Y, -1.0f));
    CHECK(inputmap_same_binding(target, 1, 0, CE_INPUT_BINDING_MOUSE, CE_MOUSE_LEFT,
                                1.0f));
    CHECK(inputmap_same_binding(target, 1, 1, CE_INPUT_BINDING_PAD, CE_PAD_CROSS, 1.0f));
    CHECK(inputmap_same_binding(target, 1, 2, CE_INPUT_BINDING_TRIGGER, 1, 0.5f));

    ce_input input;
    memset(&input, 0, sizeof(input));
    input.mouse_down[CE_MOUSE_LEFT] = true;
    ce_input_map_update(source, &input);
    ce_input_map_update(target, &input);
    ce_input_feedback a = ce_input_map_feedback(source);
    ce_input_feedback b = ce_input_map_feedback(target);
    CHECK(inputmap_feedback_equal(&a, &b));
    CHECK(b.haptics_enabled);
    CHECK(b.right_trigger.enabled);

    /* Nonexistent and invalid paths fail without touching the target. */
    CHECK(!ce_input_map_load(target, "/tmp/ce_inputmap_missing_file_xyz.txt"));
    CHECK(!ce_input_map_load(target, ""));
    CHECK(!ce_input_map_load(target, NULL));
    CHECK(!ce_input_map_load(NULL, path));
    CHECK(ce_input_map_action_count(target) == 2);

    /* Loading a malformed file fails atomically. */
    char bad_path[256];
    snprintf(bad_path, sizeof(bad_path), "/tmp/ce_inputmap_bad_%ld_%lu.txt",
             (long)time(NULL), (unsigned long)(uintptr_t)&target);
    FILE *bad_file = fopen(bad_path, "wb");
    CHECK(bad_file != NULL);
    if (bad_file != NULL) {
        const char *garbage = "cardboard-input-map 1\nactions 1\n"
                              "action \"oops\" 0\nbinding key 999 1\n";
        CHECK(fwrite(garbage, 1, strlen(garbage), bad_file) == strlen(garbage));
        CHECK(fclose(bad_file) == 0);
        CHECK(!ce_input_map_load(target, bad_path));
        CHECK(ce_input_map_action_count(target) == 2);
        CHECK(ce_input_map_find_action(target, "move \\ forward") == 0);
        CHECK(ce_input_map_binding_count(target, 1) == 3);
        remove(bad_path);
    }

    /* Save failure must not leave a misplaced target file behind. */
    char bad_dir_path[256];
    snprintf(bad_dir_path, sizeof(bad_dir_path),
             "/tmp/ce_inputmap_missing_%ld_%lu/file.txt", (long)time(NULL),
             (unsigned long)(uintptr_t)&target);
    CHECK(!ce_input_map_save(source, bad_dir_path));

    remove(path);
    remove(temp_path);
    ce_input_map_destroy(target);
    ce_input_map_destroy(source);
}

static void test_inputmap_persist(void)
{
    test_inputmap_introspection_and_editing();
    test_inputmap_conflicts_and_rebind();
    test_inputmap_serialize_roundtrip();
    test_inputmap_deserialize_rejects_malformed();
    test_inputmap_save_load();
}
