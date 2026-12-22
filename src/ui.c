/*
 * Cardboard Engine - immediate-mode UI widgets drawn with the 2D batcher.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#define CE_UI_ID_CAPACITY 64
#define CE_UI_MAX_WIDGETS 128
#define CE_UI_MAX_CLIPS 32
#define CE_UI_PAD_STICK_THRESHOLD 0.55f

typedef enum ce_ui_widget_kind {
    CE_UI_KIND_BUTTON = 0,
    CE_UI_KIND_TOGGLE,
    CE_UI_KIND_CHECKBOX,
    CE_UI_KIND_SLIDER,
    CE_UI_KIND_SELECTOR,
    CE_UI_KIND_TEXT_INPUT,
    CE_UI_KIND_SCROLL
} ce_ui_widget_kind;

typedef struct ce_ui_widget_record {
    char id[CE_UI_ID_CAPACITY];
    ce_ui_rect rect;
    ce_ui_widget_kind kind;
} ce_ui_widget_record;

struct ce_ui {
    ce_ui_theme theme;

    ce_font *font;
    ce_batcher *batcher;
    float screen_width;
    float screen_height;
    float dt;

    /* Input snapshot for the current frame. */
    float mouse_x;
    float mouse_y;
    bool mouse_down;
    bool mouse_pressed;
    bool mouse_released;
    bool nav_left;
    bool nav_right;
    bool nav_up;
    bool nav_down;
    bool activate_pressed;
    bool back_flag;
    bool stick_left_latched;
    bool stick_right_latched;
    bool stick_up_latched;
    bool stick_down_latched;
    bool nav_up_from_pad;
    bool nav_down_from_pad;
    bool arrow_left;
    bool arrow_right;
    bool arrow_up;
    bool arrow_down;
    bool backspace_pressed;
    bool delete_pressed;
    bool home_pressed;
    bool end_pressed;
    bool enter_pressed;
    float scroll;
    char typed_text[32];
    int typed_text_length;

    char focus_id[CE_UI_ID_CAPACITY];
    char hover_id[CE_UI_ID_CAPACITY];
    char active_id[CE_UI_ID_CAPACITY];
    ce_ui_widget_kind active_kind;
    int active_sub; /* selector direction captured on press */

    char editing_id[CE_UI_ID_CAPACITY];
    int edit_cursor;
    int edit_scroll;

    ce_ui_rect clips[CE_UI_MAX_CLIPS];
    int clip_depth;

    /* Widget rectangles from the previous and current frame. Spatial focus
     * navigation walks the previous frame's rectangles because an
     * immediate-mode widget later in this frame is not known yet. */
    ce_ui_widget_record previous[CE_UI_MAX_WIDGETS];
    int previous_count;
    ce_ui_widget_record current[CE_UI_MAX_WIDGETS];
    int current_count;

    bool in_frame;
};

static void register_widget(ce_ui *ui, const char *id, ce_ui_rect rect,
                            ce_ui_widget_kind kind);

static ce_color color_rgba(float r, float g, float b, float a)
{
    ce_color color = {r, g, b, a};
    return color;
}

static float clampf(float value, float min, float max)
{
    if (value < min)
        return min;
    if (value > max)
        return max;
    return value;
}

static void copy_id(char *destination, const char *source)
{
    if (destination == NULL)
        return;
    if (source == NULL) {
        destination[0] = '\0';
        return;
    }
    size_t length = strlen(source);
    if (length >= CE_UI_ID_CAPACITY)
        length = CE_UI_ID_CAPACITY - 1;
    memcpy(destination, source, length);
    destination[length] = '\0';
}

static bool id_is_empty(const char *id)
{
    return id == NULL || id[0] == '\0';
}

static bool point_in_rect(float x, float y, ce_ui_rect rect)
{
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width &&
           y < rect.y + rect.height;
}

static float rect_center_x(ce_ui_rect rect)
{
    return rect.x + rect.width * 0.5f;
}

static float rect_center_y(ce_ui_rect rect)
{
    return rect.y + rect.height * 0.5f;
}

/* --- default theme ------------------------------------------------------- */

ce_ui_theme ce_ui_theme_default(void)
{
    ce_ui_theme theme;
    memset(&theme, 0, sizeof(theme));
    theme.panel = color_rgba(0.18f, 0.145f, 0.11f, 0.94f);
    theme.panel_header = color_rgba(0.52f, 0.36f, 0.21f, 1.0f);
    theme.border = color_rgba(0.76f, 0.60f, 0.40f, 1.0f);
    theme.text = color_rgba(0.97f, 0.93f, 0.85f, 1.0f);
    theme.text_muted = color_rgba(0.72f, 0.66f, 0.56f, 1.0f);
    theme.button = color_rgba(0.31f, 0.235f, 0.17f, 0.98f);
    theme.button_hover = color_rgba(0.42f, 0.315f, 0.22f, 1.0f);
    theme.button_active = color_rgba(0.61f, 0.43f, 0.25f, 1.0f);
    theme.button_text = color_rgba(0.98f, 0.95f, 0.88f, 1.0f);
    theme.accent = color_rgba(0.95f, 0.66f, 0.28f, 1.0f);
    theme.track = color_rgba(0.10f, 0.085f, 0.07f, 0.92f);
    theme.control_off = color_rgba(0.27f, 0.23f, 0.19f, 1.0f);
    theme.corner_radius = 8.0f;
    theme.font_size = 2.5f;
    theme.padding = 12.0f;
    theme.line_spacing = 4.0f;
    return theme;
}

/* --- lifecycle and state ------------------------------------------------- */

ce_ui *ce_ui_create(void)
{
    ce_ui *ui = (ce_ui *)calloc(1, sizeof(*ui));
    if (ui == NULL)
        return NULL;
    ui->theme = ce_ui_theme_default();
    return ui;
}

void ce_ui_destroy(ce_ui *ui)
{
    free(ui);
}

void ce_ui_set_theme(ce_ui *ui, const ce_ui_theme *theme)
{
    if (ui == NULL)
        return;
    ui->theme = theme != NULL ? *theme : ce_ui_theme_default();
}

ce_ui_theme ce_ui_get_theme(const ce_ui *ui)
{
    if (ui == NULL)
        return ce_ui_theme_default();
    return ui->theme;
}

void ce_ui_set_font(ce_ui *ui, ce_font *font)
{
    if (ui != NULL)
        ui->font = font;
}

ce_font *ce_ui_get_font(const ce_ui *ui)
{
    return ui != NULL ? ui->font : NULL;
}

void ce_ui_reset(ce_ui *ui)
{
    if (ui == NULL)
        return;
    ui->focus_id[0] = '\0';
    ui->hover_id[0] = '\0';
    ui->active_id[0] = '\0';
    ui->active_kind = CE_UI_KIND_BUTTON;
    ui->active_sub = 0;
    ui->editing_id[0] = '\0';
    ui->edit_cursor = 0;
    ui->edit_scroll = 0;
    ui->clip_depth = 0;
    ui->previous_count = 0;
    ui->current_count = 0;
}

void ce_ui_focus(ce_ui *ui, const char *id)
{
    if (ui == NULL)
        return;
    if (id_is_empty(id))
        ui->focus_id[0] = '\0';
    else
        copy_id(ui->focus_id, id);
}

bool ce_ui_back_pressed(const ce_ui *ui)
{
    return ui != NULL && ui->back_flag;
}

/* --- clipping and scrolling ---------------------------------------------- */

/* --- input and focus ----------------------------------------------------- */

static float ui_line_height(const ce_ui *ui)
{
    if (ui->font != NULL)
        return ce_font_line_height(ui->font, ui->theme.font_size);
    return ce_batcher_text_height(ui->theme.font_size);
}

static float ui_measure_width(const ce_ui *ui, const char *text)
{
    if (ui == NULL || text == NULL)
        return 0.0f;
    if (ui->font != NULL)
        return ce_font_measure(ui->font, text, ui->theme.font_size);
    return ce_batcher_text_width(text, ui->theme.font_size);
}

void ce_ui_push_clip(ce_ui *ui, ce_ui_rect rect)
{
    if (ui == NULL || ui->clip_depth >= CE_UI_MAX_CLIPS)
        return;
    float x0 = rect.x;
    float y0 = rect.y;
    float x1 = rect.x + rect.width;
    float y1 = rect.y + rect.height;
    if (rect.width <= 0.0f)
        x1 = x0;
    if (rect.height <= 0.0f)
        y1 = y0;

    float clip_x0 = 0.0f;
    float clip_y0 = 0.0f;
    float clip_x1 = ui->screen_width > 0.0f ? ui->screen_width : x1;
    float clip_y1 = ui->screen_height > 0.0f ? ui->screen_height : y1;
    if (ui->clip_depth > 0) {
        const ce_ui_rect *parent = &ui->clips[ui->clip_depth - 1];
        clip_x0 = parent->x;
        clip_y0 = parent->y;
        clip_x1 = parent->x + parent->width;
        clip_y1 = parent->y + parent->height;
    }
    if (x0 < clip_x0)
        x0 = clip_x0;
    if (y0 < clip_y0)
        y0 = clip_y0;
    if (x1 > clip_x1)
        x1 = clip_x1;
    if (y1 > clip_y1)
        y1 = clip_y1;
    if (x1 < x0)
        x1 = x0;
    if (y1 < y0)
        y1 = y0;

    ce_ui_rect clip = {x0, y0, x1 - x0, y1 - y0};
    ui->clips[ui->clip_depth++] = clip;
    if (ui->batcher != NULL)
        ce_batcher_push_clip(ui->batcher, clip.x, clip.y, clip.width, clip.height);
}

void ce_ui_pop_clip(ce_ui *ui)
{
    if (ui == NULL || ui->clip_depth <= 0)
        return;
    --ui->clip_depth;
    if (ui->batcher != NULL)
        ce_batcher_pop_clip(ui->batcher);
}

bool ce_ui_is_clipped(const ce_ui *ui, float x, float y)
{
    if (ui == NULL || ui->clip_depth <= 0)
        return false;
    return !point_in_rect(x, y, ui->clips[ui->clip_depth - 1]);
}

float ce_ui_scroll_begin(ce_ui *ui, const char *id, ce_ui_rect rect,
                         float content_height, float *scroll_offset)
{
    if (ui == NULL)
        return 0.0f;
    bool focused = false;
    if (!id_is_empty(id)) {
        register_widget(ui, id, rect, CE_UI_KIND_SCROLL);
        focused = strcmp(ui->focus_id, id) == 0;
    }
    float offset = scroll_offset != NULL ? *scroll_offset : 0.0f;
    if (!isfinite(offset))
        offset = 0.0f;
    if (!isfinite(content_height))
        content_height = 0.0f;
    float max_offset = content_height - rect.height;
    if (max_offset < 0.0f)
        max_offset = 0.0f;
    if (max_offset > 1.0e9f)
        max_offset = 1.0e9f;

    if (scroll_offset != NULL) {
        float line = ui_line_height(ui);
        if (rect.width > 0.0f && rect.height > 0.0f &&
            point_in_rect(ui->mouse_x, ui->mouse_y, rect) &&
            !ce_ui_is_clipped(ui, ui->mouse_x, ui->mouse_y)) {
            offset -= ui->scroll * fmaxf(line * 3.0f, 32.0f);
        }
        if (focused) {
            float step = fmaxf(rect.height * 0.25f, line * 2.0f);
            if (ui->nav_up)
                offset -= step;
            if (ui->nav_down)
                offset += step;
        }
        offset = clampf(offset, 0.0f, max_offset);
        *scroll_offset = offset;
    }
    ce_ui_push_clip(ui, rect);
    return offset;
}

void ce_ui_scroll_end(ce_ui *ui)
{
    ce_ui_pop_clip(ui);
}

static void clear_active(ce_ui *ui)
{
    ui->active_id[0] = '\0';
    ui->active_kind = CE_UI_KIND_BUTTON;
    ui->active_sub = 0;
}

static void focus_next_in_direction(ce_ui *ui, int direction_x, int direction_y)
{
    if (ui->previous_count <= 0)
        return;

    if (ui->focus_id[0] == '\0') {
        copy_id(ui->focus_id, ui->previous[0].id);
        return;
    }

    const ce_ui_widget_record *current = NULL;
    for (int i = 0; i < ui->previous_count; ++i) {
        if (strcmp(ui->previous[i].id, ui->focus_id) == 0) {
            current = &ui->previous[i];
            break;
        }
    }
    if (current == NULL)
        return;

    float current_x = rect_center_x(current->rect);
    float current_y = rect_center_y(current->rect);
    const ce_ui_widget_record *best = NULL;
    float best_score = 0.0f;

    for (int i = 0; i < ui->previous_count; ++i) {
        const ce_ui_widget_record *candidate = &ui->previous[i];
        if (strcmp(candidate->id, current->id) == 0)
            continue;
        float candidate_x = rect_center_x(candidate->rect);
        float candidate_y = rect_center_y(candidate->rect);
        float dx = candidate_x - current_x;
        float dy = candidate_y - current_y;
        float primary;
        float secondary;
        if (direction_x > 0) {
            primary = dx;
            secondary = fabsf(dy);
        } else if (direction_x < 0) {
            primary = -dx;
            secondary = fabsf(dy);
        } else if (direction_y > 0) {
            primary = dy;
            secondary = fabsf(dx);
        } else {
            primary = -dy;
            secondary = fabsf(dx);
        }
        if (primary <= 1.0f)
            continue;
        float score = primary + secondary * 2.5f;
        if (best == NULL || score < best_score) {
            best = candidate;
            best_score = score;
        }
    }

    if (best != NULL)
        copy_id(ui->focus_id, best->id);
}

void ce_ui_begin(ce_ui *ui, ce_batcher *batcher, float screen_width,
                 float screen_height, const ce_input *input, float dt)
{
    if (ui == NULL)
        return;

    ui->batcher = batcher;
    ui->screen_width = screen_width > 0.0f ? screen_width : 0.0f;
    ui->screen_height = screen_height > 0.0f ? screen_height : 0.0f;
    ui->dt = dt;
    ui->in_frame = true;
    ui->current_count = 0;
    ui->hover_id[0] = '\0';
    ui->back_flag = false;

    ui->mouse_x = 0.0f;
    ui->mouse_y = 0.0f;
    ui->mouse_down = false;
    ui->mouse_pressed = false;
    ui->mouse_released = false;
    ui->nav_left = false;
    ui->nav_right = false;
    ui->nav_up = false;
    ui->nav_down = false;
    ui->activate_pressed = false;
    ui->nav_up_from_pad = false;
    ui->nav_down_from_pad = false;
    ui->arrow_left = false;
    ui->arrow_right = false;
    ui->arrow_up = false;
    ui->arrow_down = false;
    ui->backspace_pressed = false;
    ui->delete_pressed = false;
    ui->home_pressed = false;
    ui->end_pressed = false;
    ui->enter_pressed = false;
    ui->scroll = 0.0f;
    ui->typed_text_length = 0;
    ui->typed_text[0] = '\0';

    bool stick_left = false;
    bool stick_right = false;
    bool stick_up = false;
    bool stick_down = false;

    if (input != NULL) {
        ui->mouse_x = input->mouse_x;
        ui->mouse_y = input->mouse_y;
        ui->mouse_down = input->mouse_down[CE_MOUSE_LEFT];
        ui->mouse_pressed = input->mouse_pressed[CE_MOUSE_LEFT];
        ui->mouse_released = input->mouse_released[CE_MOUSE_LEFT];

        ui->arrow_left = input->key_pressed[CE_KEY_LEFT];
        ui->arrow_right = input->key_pressed[CE_KEY_RIGHT];
        ui->arrow_up = input->key_pressed[CE_KEY_UP];
        ui->arrow_down = input->key_pressed[CE_KEY_DOWN];
        ui->nav_left = ui->arrow_left || input->key_pressed[CE_KEY_A];
        ui->nav_right = ui->arrow_right || input->key_pressed[CE_KEY_D];
        ui->nav_up = ui->arrow_up || input->key_pressed[CE_KEY_W];
        ui->nav_down = ui->arrow_down || input->key_pressed[CE_KEY_S];
        ui->backspace_pressed = input->key_pressed[CE_KEY_BACKSPACE];
        ui->delete_pressed = input->key_pressed[CE_KEY_DELETE];
        ui->home_pressed = input->key_pressed[CE_KEY_HOME];
        ui->end_pressed = input->key_pressed[CE_KEY_END];
        ui->enter_pressed = input->key_pressed[CE_KEY_ENTER];
        ui->activate_pressed = input->key_pressed[CE_KEY_ENTER] ||
                               input->key_pressed[CE_KEY_SPACE];
        ui->back_flag = input->key_pressed[CE_KEY_ESCAPE];
        ui->scroll = isfinite(input->scroll) ? input->scroll : 0.0f;

        int typed = input->text_length;
        if (typed < 0)
            typed = 0;
        if (typed > (int)sizeof(ui->typed_text) - 1)
            typed = (int)sizeof(ui->typed_text) - 1;
        memcpy(ui->typed_text, input->text, (size_t)typed);
        ui->typed_text[typed] = '\0';
        ui->typed_text_length = typed;

        if (input->pad_connected) {
            ui->nav_left = ui->nav_left || input->pad_pressed[CE_PAD_LEFT];
            ui->nav_right = ui->nav_right || input->pad_pressed[CE_PAD_RIGHT];
            if (input->pad_pressed[CE_PAD_UP]) {
                ui->nav_up = true;
                ui->nav_up_from_pad = true;
            }
            if (input->pad_pressed[CE_PAD_DOWN]) {
                ui->nav_down = true;
                ui->nav_down_from_pad = true;
            }
            ui->activate_pressed = ui->activate_pressed ||
                                   input->pad_pressed[CE_PAD_CROSS];
            ui->back_flag = ui->back_flag || input->pad_pressed[CE_PAD_CIRCLE];

            float stick_x = input->pad_left_stick.x;
            float stick_y = input->pad_left_stick.y;
            stick_left = stick_x < -CE_UI_PAD_STICK_THRESHOLD;
            stick_right = stick_x > CE_UI_PAD_STICK_THRESHOLD;
            stick_up = stick_y > CE_UI_PAD_STICK_THRESHOLD;
            stick_down = stick_y < -CE_UI_PAD_STICK_THRESHOLD;
        }
    }

    /* Analog stick edges act like d-pad presses once per tilt. */
    if (stick_left && !ui->stick_left_latched)
        ui->nav_left = true;
    if (stick_right && !ui->stick_right_latched)
        ui->nav_right = true;
    if (stick_up && !ui->stick_up_latched) {
        ui->nav_up = true;
        ui->nav_up_from_pad = true;
    }
    if (stick_down && !ui->stick_down_latched) {
        ui->nav_down = true;
        ui->nav_down_from_pad = true;
    }
    ui->stick_left_latched = stick_left;
    ui->stick_right_latched = stick_right;
    ui->stick_up_latched = stick_up;
    ui->stick_down_latched = stick_down;

    /* Left and right move the caret in a text input or adjust a focused
     * slider/selector instead of moving focus. Up and down move between
     * widgets, except in a focused scroll container where they scroll. */
    bool horizontal_adjusts = false;
    bool focused_text_input = false;
    bool focused_scroll = false;
    if (ui->focus_id[0] != '\0') {
        for (int i = 0; i < ui->previous_count; ++i) {
            if (strcmp(ui->previous[i].id, ui->focus_id) == 0) {
                ce_ui_widget_kind kind = ui->previous[i].kind;
                horizontal_adjusts = kind == CE_UI_KIND_SLIDER ||
                                     kind == CE_UI_KIND_SELECTOR ||
                                     kind == CE_UI_KIND_TEXT_INPUT;
                focused_text_input = kind == CE_UI_KIND_TEXT_INPUT;
                focused_scroll = kind == CE_UI_KIND_SCROLL;
                break;
            }
        }
    }
    if (focused_text_input) {
        /* Letter keys type text; only real arrows (or the pad) navigate. */
        ui->nav_up = ui->arrow_up || ui->nav_up_from_pad;
        ui->nav_down = ui->arrow_down || ui->nav_down_from_pad;
    }
    if (ui->nav_left && !horizontal_adjusts)
        focus_next_in_direction(ui, -1, 0);
    if (ui->nav_right && !horizontal_adjusts)
        focus_next_in_direction(ui, 1, 0);
    if (ui->nav_up && !focused_scroll)
        focus_next_in_direction(ui, 0, -1);
    if (ui->nav_down && !focused_scroll)
        focus_next_in_direction(ui, 0, 1);
}

void ce_ui_end(ce_ui *ui)
{
    if (ui == NULL)
        return;

    /* A press that never saw its release (for example because the active
     * widget disappeared during a screen change) is dropped here. */
    if (ui->active_id[0] != '\0' && !ui->mouse_down && !ui->mouse_pressed)
        clear_active(ui);
    while (ui->clip_depth > 0) {
        --ui->clip_depth;
        if (ui->batcher != NULL)
            ce_batcher_pop_clip(ui->batcher);
    }
    if (ui->editing_id[0] != '\0' && strcmp(ui->editing_id, ui->focus_id) != 0) {
        ui->editing_id[0] = '\0';
        ui->edit_cursor = 0;
        ui->edit_scroll = 0;
    }
    int count = ui->current_count;
    if (count > CE_UI_MAX_WIDGETS)
        count = CE_UI_MAX_WIDGETS;
    if (count > 0)
        memcpy(ui->previous, ui->current, (size_t)count * sizeof(ui->previous[0]));
    ui->previous_count = count;
    ui->current_count = 0;
    ui->in_frame = false;
}

/* --- per-widget interaction ---------------------------------------------- */

static void register_widget(ce_ui *ui, const char *id, ce_ui_rect rect,
                            ce_ui_widget_kind kind)
{
    if (ui->current_count >= CE_UI_MAX_WIDGETS)
        return;
    ce_ui_widget_record *record = &ui->current[ui->current_count++];
    copy_id(record->id, id);
    record->rect = rect;
    record->kind = kind;
}

typedef struct ce_ui_hit {
    bool focused;
    bool hovered;
    bool pressed;
    bool released;
} ce_ui_hit;

static ce_ui_hit widget_hit(ce_ui *ui, const char *id, ce_ui_rect rect,
                            ce_ui_widget_kind kind)
{
    ce_ui_hit hit;
    memset(&hit, 0, sizeof(hit));
    if (id_is_empty(id))
        return hit;

    register_widget(ui, id, rect, kind);
    hit.hovered = point_in_rect(ui->mouse_x, ui->mouse_y, rect) &&
                  !ce_ui_is_clipped(ui, ui->mouse_x, ui->mouse_y);
    if (hit.hovered)
        copy_id(ui->hover_id, id);
    hit.focused = strcmp(ui->focus_id, id) == 0;

    if (hit.hovered && ui->mouse_pressed) {
        copy_id(ui->focus_id, id);
        hit.focused = true;
        copy_id(ui->active_id, id);
        ui->active_kind = kind;
        ui->active_sub = 0;
        hit.pressed = true;
    }
    if (strcmp(ui->active_id, id) == 0 && ui->mouse_released) {
        hit.released = hit.hovered;
        clear_active(ui);
    }
    return hit;
}

/* --- drawing helpers ----------------------------------------------------- */

static bool ui_can_draw(const ce_ui *ui)
{
    return ui != NULL && ui->batcher != NULL;
}

/* Returns how many characters of text fit into max_width. The first glyph is
 * five cells wide and every following glyph advances by six cells. */
static size_t fit_character_count(const ce_ui *ui, const char *text,
                                  float max_width)
{
    float pixel_size = ui->theme.font_size;
    if (text == NULL || *text == '\0' || max_width <= 0.0f || pixel_size <= 0.0f)
        return 0;
    size_t length = strlen(text);
    size_t fit = 0;
    for (size_t i = 1; i <= length; ++i) {
        float width;
        if (ui->font != NULL)
            width = ce_font_measure_n(ui->font, text, i, pixel_size);
        else
            width = ((float)i * (float)CE_FONT_CELL_WIDTH - 1.0f) * pixel_size;
        if (width > max_width + 0.01f)
            break;
        fit = i;
    }
    return fit;
}

static void truncate_text(const ce_ui *ui, char *destination, size_t capacity,
                          const char *text, float max_width)
{
    if (destination == NULL || capacity == 0)
        return;
    destination[0] = '\0';
    if (text == NULL)
        return;
    size_t length = strlen(text);
    size_t fit = fit_character_count(ui, text, max_width);
    if (fit >= length) {
        if (length >= capacity)
            length = capacity - 1;
        memcpy(destination, text, length);
        destination[length] = '\0';
        return;
    }
    const char *ellipsis = "...";
    size_t ellipsis_fit = fit_character_count(ui, ellipsis, max_width);
    if (ellipsis_fit >= 3 && fit >= 3) {
        size_t prefix = fit - 3;
        if (prefix > capacity - 4)
            prefix = capacity - 4;
        memcpy(destination, text, prefix);
        memcpy(destination + prefix, ellipsis, 3);
        destination[prefix + 3] = '\0';
        return;
    }
    if (fit >= capacity)
        fit = capacity - 1;
    memcpy(destination, text, fit);
    destination[fit] = '\0';
}

static void draw_text(ce_ui *ui, float x, float y, const char *text, ce_color color)
{
    if (!ui_can_draw(ui) || text == NULL)
        return;
    if (ui->font != NULL)
        ce_font_draw(ui->batcher, ui->font, x, y, text, ui->theme.font_size, color);
    else
        ce_batcher_text(ui->batcher, x, y, text, ui->theme.font_size, color);
}

static void draw_text_centered(ce_ui *ui, float center_x, float y, const char *text,
                               ce_color color)
{
    if (!ui_can_draw(ui) || text == NULL)
        return;
    if (ui->font != NULL)
        ce_font_draw(ui->batcher, ui->font,
                     center_x - ui_measure_width(ui, text) * 0.5f, y, text,
                     ui->theme.font_size, color);
    else
        ce_batcher_text_centered(ui->batcher, center_x, y, text, ui->theme.font_size,
                                 color);
}

static void draw_text_centered_in(ce_ui *ui, ce_ui_rect rect, const char *text,
                                  ce_color color, float horizontal_padding)
{
    if (!ui_can_draw(ui) || text == NULL)
        return;
    float max_width = rect.width - horizontal_padding * 2.0f;
    char buffer[192];
    truncate_text(ui, buffer, sizeof(buffer), text, max_width);
    float text_height = ui_line_height(ui);
    float y = rect.y + (rect.height - text_height) * 0.5f;
    draw_text_centered(ui, rect_center_x(rect), y, buffer, color);
}

static void draw_text_left_in(ce_ui *ui, ce_ui_rect rect, const char *text,
                              ce_color color, float horizontal_padding)
{
    if (!ui_can_draw(ui) || text == NULL)
        return;
    float max_width = rect.width - horizontal_padding * 2.0f;
    char buffer[192];
    truncate_text(ui, buffer, sizeof(buffer), text, max_width);
    float text_height = ui_line_height(ui);
    float y = rect.y + (rect.height - text_height) * 0.5f;
    draw_text(ui, rect.x + horizontal_padding, y, buffer, color);
}

static void draw_rounded(ce_ui *ui, float x, float y, float width, float height,
                         float radius, ce_color color)
{
    if (!ui_can_draw(ui))
        return;
    if (width <= 0.0f || height <= 0.0f)
        return;
    ce_batcher_rounded_rect(ui->batcher, x, y, width, height, radius, color);
}

static float ui_radius(const ce_ui *ui, float height)
{
    float radius = ui->theme.corner_radius;
    float half = fminf(height * 0.5f, 14.0f);
    if (radius > half)
        radius = half;
    if (radius < 0.0f)
        radius = 0.0f;
    return radius;
}

static void draw_focus_ring(ce_ui *ui, ce_ui_rect rect, float radius)
{
    if (!ui_can_draw(ui))
        return;
    float grow = 3.0f;
    draw_rounded(ui, rect.x - grow, rect.y - grow, rect.width + grow * 2.0f,
                 rect.height + grow * 2.0f, radius + grow, ui->theme.accent);
}

static void draw_interactive_background(ce_ui *ui, ce_ui_rect rect, float radius,
                                        bool focused, bool hovered, bool pressed)
{
    if (!ui_can_draw(ui))
        return;
    draw_focus_ring(ui, rect, radius);
    ce_color fill = ui->theme.button;
    if (pressed)
        fill = ui->theme.button_active;
    else if (hovered)
        fill = ui->theme.button_hover;
    draw_rounded(ui, rect.x, rect.y, rect.width, rect.height, radius, fill);
}

/* --- non-interactive pieces ---------------------------------------------- */

void ce_ui_panel(ce_ui *ui, ce_ui_rect rect, const char *title)
{
    if (ui == NULL || !ui_can_draw(ui) || rect.width <= 0.0f || rect.height <= 0.0f)
        return;

    float radius = ui_radius(ui, rect.height);
    float border = 2.0f;
    draw_rounded(ui, rect.x - border, rect.y - border, rect.width + border * 2.0f,
                 rect.height + border * 2.0f, radius + border, ui->theme.border);
    draw_rounded(ui, rect.x, rect.y, rect.width, rect.height, radius, ui->theme.panel);

    float text_height = ui_line_height(ui);
    if (title != NULL && title[0] != '\0') {
        float header_height = text_height + ui->theme.padding * 1.4f;
        if (header_height > rect.height)
            header_height = rect.height;
        float header_radius = fminf(radius, header_height * 0.5f);
        draw_rounded(ui, rect.x, rect.y, rect.width, header_height, header_radius,
                     ui->theme.panel_header);
        ce_ui_rect title_rect = {rect.x, rect.y, rect.width, header_height};
        draw_text_left_in(ui, title_rect, title, ui->theme.text, ui->theme.padding);
    }
}

ce_ui_rect ce_ui_panel_content(const ce_ui *ui, ce_ui_rect panel, const char *title)
{
    if (ui == NULL)
        return panel;
    float padding = ui->theme.padding;
    if (!isfinite(padding) || padding < 0.0f)
        padding = 0.0f;
    float top = panel.y + padding;
    if (title != NULL && title[0] != '\0') {
        float header_height = ui_line_height(ui) + padding * 1.4f;
        if (header_height > panel.height)
            header_height = fmaxf(panel.height, 0.0f);
        top = panel.y + header_height + padding;
    }
    float bottom = panel.y + panel.height - padding;
    ce_ui_rect content;
    content.x = panel.x + padding;
    content.y = top;
    content.width = fmaxf(0.0f, panel.width - padding * 2.0f);
    content.height = fmaxf(0.0f, bottom - top);
    return content;
}

void ce_ui_label(ce_ui *ui, float x, float y, const char *text, ce_color color)
{
    draw_text(ui, x, y, text, color);
}

void ce_ui_label_centered(ce_ui *ui, ce_ui_rect rect, const char *text, ce_color color)
{
    draw_text_centered_in(ui, rect, text, color, 0.0f);
}

float ce_ui_text_wrapped(ce_ui *ui, float x, float y, float max_width, const char *text,
                         ce_color color)
{
    if (ui == NULL)
        return 0.0f;
    ce_batcher *batcher = ui_can_draw(ui) ? ui->batcher : NULL;
    int lines;
    if (ui->font != NULL)
        lines = ce_font_draw_wrapped(batcher, ui->font, x, y, text, ui->theme.font_size,
                                     max_width, ui->theme.line_spacing, color);
    else
        lines = ce_batcher_text_wrapped(batcher, x, y, text, ui->theme.font_size,
                                        max_width, ui->theme.line_spacing, color);
    if (lines <= 0)
        return 0.0f;
    float spacing = ui->theme.line_spacing;
    if (!isfinite(spacing) || spacing < 0.0f)
        spacing = 0.0f;
    return (float)lines * ui_line_height(ui) + (float)(lines - 1) * spacing;
}

float ce_ui_text_wrap_height(const ce_ui *ui, const char *text, float max_width)
{
    if (ui == NULL)
        return 0.0f;
    if (ui->font != NULL)
        return ce_font_wrap_height(ui->font, text, ui->theme.font_size, max_width,
                                   ui->theme.line_spacing);
    return ce_batcher_text_wrap_height(text, ui->theme.font_size, max_width,
                                       ui->theme.line_spacing);
}

static float layout_gap(float gap)
{
    if (!isfinite(gap) || gap < 0.0f)
        return 0.0f;
    return gap;
}

ce_ui_layout ce_ui_layout_make(ce_ui_rect area, float gap)
{
    ce_ui_layout layout;
    layout.area = area;
    layout.cursor_y = area.y;
    layout.gap = layout_gap(gap);
    return layout;
}

ce_ui_rect ce_ui_layout_row(ce_ui_layout *layout, float height)
{
    ce_ui_rect row = {0.0f, 0.0f, 0.0f, 0.0f};
    if (layout == NULL)
        return row;
    if (!isfinite(height) || height < 0.0f)
        height = 0.0f;
    row.x = layout->area.x;
    row.y = layout->cursor_y;
    row.width = fmaxf(layout->area.width, 0.0f);
    row.height = height;
    layout->cursor_y += height + layout->gap;
    return row;
}

int ce_ui_layout_columns(ce_ui_layout *layout, float height, int count, float gap,
                         ce_ui_rect *out_rects, int out_capacity)
{
    if (layout == NULL || count <= 0 || out_rects == NULL || out_capacity <= 0)
        return 0;
    if (!isfinite(height) || height < 0.0f)
        height = 0.0f;
    gap = layout_gap(gap);
    float area_width = fmaxf(layout->area.width, 0.0f);
    if (count > 1) {
        float total_gap = gap * (float)(count - 1);
        if (total_gap > area_width) {
            gap = area_width / (float)(count - 1);
            total_gap = gap * (float)(count - 1);
        }
    } else {
        gap = 0.0f;
    }
    float column_width = fmaxf(0.0f, (area_width - gap * (float)(count - 1)) /
                                         (float)count);
    int written = count < out_capacity ? count : out_capacity;
    for (int i = 0; i < written; ++i) {
        out_rects[i].x = layout->area.x + (float)i * (column_width + gap);
        out_rects[i].y = layout->cursor_y;
        out_rects[i].width = column_width;
        out_rects[i].height = height;
    }
    layout->cursor_y += height + layout->gap;
    return written;
}

void ce_ui_layout_space(ce_ui_layout *layout, float amount)
{
    if (layout == NULL || !isfinite(amount) || amount <= 0.0f)
        return;
    layout->cursor_y += amount;
}

float ce_ui_layout_remaining(const ce_ui_layout *layout)
{
    if (layout == NULL)
        return 0.0f;
    float remaining = layout->area.y + layout->area.height - layout->cursor_y;
    return remaining > 0.0f ? remaining : 0.0f;
}

void ce_ui_progress(ce_ui *ui, const char *label, ce_ui_rect rect, float value)
{
    if (ui == NULL)
        return;
    value = clampf(value, 0.0f, 1.0f);
    if (!ui_can_draw(ui))
        return;

    float text_height = ui_line_height(ui);
    float track_height = clampf(rect.height * 0.22f, 8.0f, 16.0f);
    float track_y = rect.y + rect.height - track_height;
    float label_y = clampf(rect.y, rect.y, fmaxf(rect.y, track_y - text_height - 4.0f));

    char percent[16];
    snprintf(percent, sizeof(percent), "%d%%", (int)(value * 100.0f + 0.5f));
    float percent_width = ui_measure_width(ui, percent);
    float percent_x = rect.x + rect.width - percent_width;

    if (label != NULL && label[0] != '\0') {
        float available = fmaxf(0.0f, percent_x - rect.x - 8.0f);
        char buffer[192];
        truncate_text(ui, buffer, sizeof(buffer), label, available);
        draw_text(ui, rect.x, label_y, buffer, ui->theme.text);
    }
    draw_text(ui, percent_x, label_y, percent, ui->theme.text_muted);

    float radius = fminf(track_height * 0.5f, ui->theme.corner_radius);
    draw_rounded(ui, rect.x, track_y, rect.width, track_height, radius, ui->theme.track);
    float fill_width = rect.width * value;
    if (fill_width > 0.0f) {
        if (fill_width < track_height)
            fill_width = fminf(track_height, rect.width);
        draw_rounded(ui, rect.x, track_y, fill_width, track_height,
                     fminf(radius, fill_width * 0.5f), ui->theme.accent);
    }
}

/* --- interactive widgets -------------------------------------------------- */

bool ce_ui_button(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect)
{
    if (ui == NULL || id_is_empty(id))
        return false;
    ce_ui_hit hit = widget_hit(ui, id, rect, CE_UI_KIND_BUTTON);
    bool activated = hit.focused && ui->activate_pressed && !hit.pressed;
    if (hit.released)
        activated = true;

    if (ui_can_draw(ui)) {
        float radius = ui_radius(ui, rect.height);
        bool pressed = strcmp(ui->active_id, id) == 0 && ui->mouse_down;
        draw_interactive_background(ui, rect, radius, hit.focused, hit.hovered, pressed);
        draw_text_centered_in(ui, rect, label != NULL ? label : "",
                              ui->theme.button_text, ui->theme.padding);
    }
    return activated;
}

static bool bool_widget(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                        bool *value, ce_ui_widget_kind kind)
{
    if (ui == NULL || value == NULL || id_is_empty(id))
        return false;
    ce_ui_hit hit = widget_hit(ui, id, rect, kind);
    bool activated = hit.focused && ui->activate_pressed && !hit.pressed;
    if (hit.released)
        activated = true;
    if (activated)
        *value = !*value;

    if (ui_can_draw(ui)) {
        float radius = ui_radius(ui, rect.height);
        bool hovered = hit.hovered;
        draw_focus_ring(ui, rect, radius);
        draw_rounded(ui, rect.x, rect.y, rect.width, rect.height, radius,
                     hovered ? ui->theme.button_hover : ui->theme.button);

        float padding = ui->theme.padding;
        if (kind == CE_UI_KIND_TOGGLE) {
            float track_width = clampf(rect.width * 0.26f, 42.0f, 60.0f);
            float track_height = clampf(rect.height - padding, 20.0f, 28.0f);
            track_height = fminf(track_height, rect.height - 6.0f);
            float track_x = rect.x + rect.width - padding - track_width;
            float track_y = rect_center_y(rect) - track_height * 0.5f;
            float track_radius = fminf(track_height * 0.5f, ui->theme.corner_radius);
            draw_rounded(ui, track_x, track_y, track_width, track_height, track_radius,
                         *value ? ui->theme.accent : ui->theme.control_off);
            float knob = track_height - 6.0f;
            float knob_x = *value ? track_x + track_width - knob - 3.0f
                                  : track_x + 3.0f;
            draw_rounded(ui, knob_x, track_y + 3.0f, knob, knob, knob * 0.5f,
                         ui->theme.button_text);

            ce_ui_rect label_rect = {rect.x, rect.y,
                                     track_x - rect.x - padding * 0.5f, rect.height};
            draw_text_left_in(ui, label_rect, label, ui->theme.text, padding);
        } else {
            float box = fminf(rect.height - padding, 26.0f);
            if (box < 12.0f)
                box = fmaxf(6.0f, rect.height - 6.0f);
            float box_x = rect.x + padding;
            float box_y = rect_center_y(rect) - box * 0.5f;
            float box_radius = fminf(box * 0.28f, ui->theme.corner_radius);
            draw_rounded(ui, box_x, box_y, box, box, box_radius,
                         *value ? ui->theme.accent : ui->theme.control_off);
            if (*value) {
                float inset = box * 0.24f;
                draw_rounded(ui, box_x + inset, box_y + inset, box - inset * 2.0f,
                             box - inset * 2.0f, fminf(box_radius, inset * 1.5f),
                             ui->theme.button_text);
            }
            ce_ui_rect label_rect = {box_x + box + padding * 0.5f, rect.y,
                                     rect.x + rect.width - (box_x + box + padding * 0.5f) -
                                         padding * 0.5f,
                                     rect.height};
            draw_text_left_in(ui, label_rect, label, ui->theme.text, 0.0f);
        }
    }
    return activated;
}

bool ce_ui_toggle(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                  bool *value)
{
    return bool_widget(ui, id, label, rect, value, CE_UI_KIND_TOGGLE);
}

bool ce_ui_checkbox(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                    bool *value)
{
    return bool_widget(ui, id, label, rect, value, CE_UI_KIND_CHECKBOX);
}

bool ce_ui_slider(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                  float *value, float min, float max)
{
    if (ui == NULL || value == NULL || id_is_empty(id))
        return false;
    if (max < min) {
        float swap = min;
        min = max;
        max = swap;
    }

    ce_ui_hit hit = widget_hit(ui, id, rect, CE_UI_KIND_SLIDER);
    bool focused = hit.focused || strcmp(ui->focus_id, id) == 0;
    bool active = strcmp(ui->active_id, id) == 0;
    float old_value = *value;

    float text_height = ui_line_height(ui);
    float track_height = clampf(rect.height * 0.2f, 8.0f, 14.0f);
    float track_y = rect.y + rect.height - track_height;
    float thumb_radius = fminf(track_height * 0.5f + 3.0f, rect.height * 0.2f + 2.0f);
    float track_top = fmaxf(rect.y, rect.y + rect.height * 0.42f);
    float span = max - min;
    float inner_left = rect.x + thumb_radius;
    float inner_right = rect.x + rect.width - thumb_radius;
    if (inner_right < inner_left)
        inner_left = inner_right = rect.x + rect.width * 0.5f;

    if (span > 0.0f && rect.width > 0.0f) {
        bool press_on_track = hit.pressed && ui->mouse_y >= track_top;
        /* Do not start dragging on the initial press frame unless the press
         * landed on the track; pressing the label row only focuses. */
        bool dragging = active && ui->mouse_down && !hit.pressed &&
                        ui->active_kind == CE_UI_KIND_SLIDER;
        if (press_on_track || dragging) {
            float t = (ui->mouse_x - inner_left) / (inner_right - inner_left);
            t = clampf(t, 0.0f, 1.0f);
            *value = min + span * t;
        } else if (focused && ui->nav_left && !hit.pressed) {
            *value -= span * 0.05f;
        } else if (focused && ui->nav_right && !hit.pressed) {
            *value += span * 0.05f;
        }
    }
    *value = clampf(*value, min, max);
    bool changed = *value != old_value;

    if (ui_can_draw(ui)) {
        float radius = ui_radius(ui, rect.height);
        draw_focus_ring(ui, rect, radius);
        draw_rounded(ui, rect.x, rect.y, rect.width, rect.height, radius,
                     hit.hovered ? ui->theme.button_hover : ui->theme.button);

        if (label != NULL && label[0] != '\0') {
            char buffer[160];
            truncate_text(ui, buffer, sizeof(buffer), label,
                          rect.width - ui->theme.padding * 2.0f);
            float label_y = rect.y + (track_top - rect.y - text_height) * 0.5f;
            draw_text(ui, rect.x + ui->theme.padding, fmaxf(rect.y + 2.0f, label_y),
                      buffer, ui->theme.text);
        }

        float track_radius = fminf(track_height * 0.5f, ui->theme.corner_radius);
        draw_rounded(ui, rect.x, track_y, rect.width, track_height, track_radius,
                     ui->theme.track);
        float normalized = span > 0.0f ? (*value - min) / span : 0.0f;
        normalized = clampf(normalized, 0.0f, 1.0f);
        float thumb_x = inner_left + (inner_right - inner_left) * normalized;
        if (thumb_x > inner_left) {
            draw_rounded(ui, rect.x, track_y, thumb_x - rect.x, track_height,
                         track_radius, ui->theme.accent);
        }
        draw_rounded(ui, thumb_x - thumb_radius, rect_center_y(
                         (ce_ui_rect){rect.x, track_y, rect.width, track_height}) -
                         thumb_radius,
                     thumb_radius * 2.0f, thumb_radius * 2.0f, thumb_radius,
                     ui->theme.button_text);

        char value_text[32];
        snprintf(value_text, sizeof(value_text), "%.2f", *value);
        float value_width = ui_measure_width(ui, value_text);
        float value_y = rect.y + (track_top - rect.y - text_height) * 0.5f;
        draw_text(ui, rect.x + rect.width - ui->theme.padding - value_width,
                  fmaxf(rect.y + 2.0f, value_y), value_text, ui->theme.text_muted);
    }
    return changed;
}

static int selector_step(int index, int option_count, int delta)
{
    int current = index % option_count;
    if (current < 0)
        current += option_count;
    int next = (current + delta) % option_count;
    if (next < 0)
        next += option_count;
    return next;
}

bool ce_ui_selector(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                    const char *const *options, int option_count, int *index)
{
    if (ui == NULL || index == NULL || id_is_empty(id) || options == NULL ||
        option_count <= 0)
        return false;

    ce_ui_hit hit = widget_hit(ui, id, rect, CE_UI_KIND_SELECTOR);
    bool focused = hit.focused || strcmp(ui->focus_id, id) == 0;

    float text_height = ui_line_height(ui);
    float padding = ui->theme.padding;
    float row_height = fminf(fmaxf(text_height + padding * 0.9f, 30.0f),
                             rect.height * 0.58f);
    if (row_height > rect.height)
        row_height = rect.height;
    ce_ui_rect row = {rect.x, rect.y + rect.height - row_height, rect.width, row_height};

    int delta = 0;
    if (hit.pressed) {
        delta = ui->mouse_x < rect_center_x(rect) ? -1 : 1;
    } else if (focused) {
        if (ui->nav_left)
            delta = -1;
        else if (ui->nav_right)
            delta = 1;
    }

    bool changed = false;
    if (delta != 0) {
        int next = selector_step(*index, option_count, delta);
        if (next != *index) {
            *index = next;
            changed = true;
        }
    }

    if (ui_can_draw(ui)) {
        draw_rounded(ui, rect.x, rect.y, rect.width, rect.height,
                     ui_radius(ui, rect.height),
                     hit.hovered ? ui->theme.button_hover : ui->theme.button);

        if (label != NULL && label[0] != '\0') {
            ce_ui_rect label_rect = {rect.x, rect.y, rect.width,
                                     rect.height - row_height};
            draw_text_left_in(ui, label_rect, label, ui->theme.text, padding);
        }

        float row_radius = ui_radius(ui, row_height);
        draw_focus_ring(ui, row, row_radius);
        draw_rounded(ui, row.x, row.y, row.width, row.height, row_radius,
                     focused ? ui->theme.button_active : ui->theme.track);

        float arrow_zone = fminf(row.width * 0.18f, 34.0f);
        draw_text_centered_in(ui, (ce_ui_rect){row.x, row.y, arrow_zone, row.height},
                              "<", ui->theme.accent, 0.0f);
        draw_text_centered_in(ui,
                              (ce_ui_rect){row.x + row.width - arrow_zone, row.y,
                                           arrow_zone, row.height},
                              ">", ui->theme.accent, 0.0f);

        int safe_index = *index % option_count;
        if (safe_index < 0)
            safe_index += option_count;
        const char *option = options[safe_index] != NULL ? options[safe_index] : "";
        ce_ui_rect value_rect = {row.x + arrow_zone, row.y,
                                 fmaxf(0.0f, row.width - arrow_zone * 2.0f), row.height};
        draw_text_centered_in(ui, value_rect, option, ui->theme.button_text, 4.0f);
    }
    return changed;
}

/* Width of the first count glyphs of a string (all ASCII in text inputs). */
static float text_prefix_width(size_t count, float pixel_size)
{
    if (count == 0)
        return 0.0f;
    return ((float)count * (float)CE_FONT_CELL_WIDTH - 1.0f) * pixel_size;
}

static size_t text_fit_count(float max_width, float pixel_size)
{
    if (max_width <= 0.0f || pixel_size <= 0.0f)
        return 0;
    size_t fit = 0;
    while (text_prefix_width(fit + 1, pixel_size) <= max_width + 0.01f && fit < 4096)
        ++fit;
    return fit;
}

static void text_input_delete_range(char *buffer, size_t *length, size_t start,
                                    size_t count)
{
    if (start >= *length || count == 0)
        return;
    if (start + count > *length)
        count = *length - start;
    memmove(buffer + start, buffer + start + count, *length - start - count + 1);
    *length -= count;
}

bool ce_ui_text_input(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                      char *buffer, size_t capacity, bool *submitted)
{
    if (submitted != NULL)
        *submitted = false;
    if (ui == NULL || buffer == NULL || capacity == 0 || id_is_empty(id))
        return false;

    size_t length = strlen(buffer);
    if (length >= capacity) {
        length = capacity - 1;
        buffer[length] = '\0';
    }

    ce_ui_hit hit = widget_hit(ui, id, rect, CE_UI_KIND_TEXT_INPUT);
    bool focused = hit.focused || strcmp(ui->focus_id, id) == 0;

    float padding = ui->theme.padding;
    float text_height = ui_line_height(ui);
    float row_height = rect.height;
    ce_ui_rect box = rect;
    if (label != NULL && label[0] != '\0') {
        row_height = fminf(fmaxf(text_height + padding * 0.9f, 30.0f),
                           rect.height * 0.58f);
        if (row_height > rect.height)
            row_height = rect.height;
        box.y = rect.y + rect.height - row_height;
        box.height = row_height;
    }
    float inner_left = box.x + padding;
    float inner_width = fmaxf(0.0f, box.width - padding * 2.0f);

    if (focused && strcmp(ui->editing_id, id) != 0) {
        copy_id(ui->editing_id, id);
        ui->edit_cursor = (int)length;
        ui->edit_scroll = 0;
    }
    if (!focused && strcmp(ui->editing_id, id) == 0) {
        ui->editing_id[0] = '\0';
        ui->edit_cursor = 0;
        ui->edit_scroll = 0;
    }

    if (hit.pressed && point_in_rect(ui->mouse_x, ui->mouse_y, box)) {
        float local = (ui->mouse_x - inner_left) / (6.0f * ui->theme.font_size);
        int index = (int)floorf(local + 0.5f) + ui->edit_scroll;
        if (index < 0)
            index = 0;
        if (index > (int)length)
            index = (int)length;
        ui->edit_cursor = index;
    }
    bool changed = false;
    bool editing = focused && strcmp(ui->editing_id, id) == 0;
    if (editing) {
        if (ui->edit_cursor < 0)
            ui->edit_cursor = 0;
        if (ui->edit_cursor > (int)length)
            ui->edit_cursor = (int)length;
        if (ui->arrow_left && ui->edit_cursor > 0) {
            --ui->edit_cursor;
        }
        if (ui->arrow_right && ui->edit_cursor < (int)length) {
            ++ui->edit_cursor;
        }
        if (ui->home_pressed)
            ui->edit_cursor = 0;
        if (ui->end_pressed)
            ui->edit_cursor = (int)length;

        if (ui->backspace_pressed && ui->edit_cursor > 0) {
            size_t cursor = (size_t)ui->edit_cursor;
            text_input_delete_range(buffer, &length, cursor - 1, 1);
            --ui->edit_cursor;
            changed = true;
        }
        if (ui->delete_pressed && ui->edit_cursor < (int)length) {
            text_input_delete_range(buffer, &length, (size_t)ui->edit_cursor, 1);
            changed = true;
        }

        for (int i = 0; i < ui->typed_text_length; ++i) {
            unsigned char c = (unsigned char)ui->typed_text[i];
            if (c < 0x20u || c > 0x7eu)
                continue;
            if (length + 1 >= capacity)
                break;
            size_t cursor = (size_t)ui->edit_cursor;
            memmove(buffer + cursor + 1, buffer + cursor, length - cursor + 1);
            buffer[cursor] = (char)c;
            ++length;
            ++ui->edit_cursor;
            changed = true;
        }

        if (ui->enter_pressed) {
            if (submitted != NULL)
                *submitted = true;
        }
    }

    /* Keep the caret inside the visible window. */
    size_t visible = text_fit_count(inner_width, ui->theme.font_size);
    if (visible == 0 && inner_width > 0.0f)
        visible = 1;
    if (editing) {
        if (ui->edit_cursor < ui->edit_scroll)
            ui->edit_scroll = ui->edit_cursor;
        if ((size_t)ui->edit_cursor - (size_t)ui->edit_scroll > visible)
            ui->edit_scroll = ui->edit_cursor - (int)visible;
        if (ui->edit_scroll < 0)
            ui->edit_scroll = 0;
        if (ui->edit_scroll > (int)length)
            ui->edit_scroll = (int)length;
    }

    if (ui_can_draw(ui)) {
        float radius = ui_radius(ui, rect.height);
        draw_rounded(ui, rect.x, rect.y, rect.width, rect.height, radius,
                     hit.hovered ? ui->theme.button_hover : ui->theme.button);
        if (label != NULL && label[0] != '\0') {
            ce_ui_rect label_rect = {rect.x, rect.y, rect.width, rect.height - row_height};
            draw_text_left_in(ui, label_rect, label, ui->theme.text, padding);
        }

        float box_radius = ui_radius(ui, box.height);
        draw_focus_ring(ui, box, box_radius);
        draw_rounded(ui, box.x, box.y, box.width, box.height, box_radius,
                     focused ? ui->theme.track : ui->theme.control_off);

        if (inner_width > 0.0f) {
            int scroll = editing ? ui->edit_scroll : 0;
            if (scroll < 0)
                scroll = 0;
            if (scroll > (int)length)
                scroll = (int)length;
            size_t shown = length - (size_t)scroll;
            if (shown > visible)
                shown = visible;
            char snippet[192];
            if (shown >= sizeof(snippet))
                shown = sizeof(snippet) - 1;
            memcpy(snippet, buffer + scroll, shown);
            snippet[shown] = '\0';
            float text_y = box.y + (box.height - text_height) * 0.5f;
            draw_text(ui, inner_left, text_y, snippet, ui->theme.button_text);

            if (editing && ui->batcher != NULL) {
                float caret_x = inner_left + text_prefix_width(
                    (size_t)(ui->edit_cursor - ui->edit_scroll), ui->theme.font_size);
                ce_batcher_rect(ui->batcher, caret_x, box.y + 4.0f, 1.5f,
                                box.height - 8.0f, ui->theme.accent);
            }
        }
    }

    return changed;
}
