/*
 * Cardboard Engine - desktop platform backend (GLFW 3, OpenGL 4.6 core).
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "internal.h"

#include <math.h>

static GLFWwindow *g_window = NULL;
static ce_input g_input;
static bool g_key_state[CE_KEY_COUNT];
static bool g_key_previous[CE_KEY_COUNT];
static bool g_mouse_state[CE_MOUSE_COUNT];
static bool g_mouse_previous[CE_MOUSE_COUNT];
static bool g_pad_state[CE_PAD_COUNT];
static bool g_pad_previous[CE_PAD_COUNT];
static double g_start_time = 0.0;
static double g_last_time = 0.0;
static double g_delta_time = 0.0;
static uint64_t g_frame = 0;
static int g_width = 0;
static int g_height = 0;
static bool g_should_close = false;
static bool g_mouse_captured = false;
static float g_pending_mouse_dx = 0.0f;
static float g_pending_mouse_dy = 0.0f;
static float g_pending_scroll = 0.0f;
static char g_pending_text[sizeof(((ce_input *)0)->text)];
static int g_pending_text_length = 0;
static bool g_pending_text_overflow = false;
static double g_last_cursor_x = 0.0;
static double g_last_cursor_y = 0.0;
static bool g_have_cursor = false;
static char g_gpu[256];
static char g_gl_version[256];

static ce_key map_key(int key)
{
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
        return (ce_key)(CE_KEY_A + (key - GLFW_KEY_A));
    if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)
        return (ce_key)(CE_KEY_0 + (key - GLFW_KEY_0));
    if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12)
        return (ce_key)(CE_KEY_F1 + (key - GLFW_KEY_F1));

    switch (key) {
    case GLFW_KEY_SPACE: return CE_KEY_SPACE;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER: return CE_KEY_ENTER;
    case GLFW_KEY_ESCAPE: return CE_KEY_ESCAPE;
    case GLFW_KEY_TAB: return CE_KEY_TAB;
    case GLFW_KEY_BACKSPACE: return CE_KEY_BACKSPACE;
    case GLFW_KEY_DELETE: return CE_KEY_DELETE;
    case GLFW_KEY_HOME: return CE_KEY_HOME;
    case GLFW_KEY_END: return CE_KEY_END;
    case GLFW_KEY_LEFT: return CE_KEY_LEFT;
    case GLFW_KEY_RIGHT: return CE_KEY_RIGHT;
    case GLFW_KEY_UP: return CE_KEY_UP;
    case GLFW_KEY_DOWN: return CE_KEY_DOWN;
    case GLFW_KEY_LEFT_SHIFT: return CE_KEY_LEFT_SHIFT;
    case GLFW_KEY_LEFT_CONTROL: return CE_KEY_LEFT_CONTROL;
    case GLFW_KEY_LEFT_ALT: return CE_KEY_LEFT_ALT;
    default: return CE_KEY_UNKNOWN;
    }
}

static void error_callback(int code, const char *description)
{
    CE_ERROR("GLFW error %d: %s", code, description);
}

static void key_callback(GLFWwindow *window, int key, int scancode, int action, int mods)
{
    (void)window;
    (void)scancode;
    (void)mods;
    ce_key mapped = map_key(key);
    if (mapped == CE_KEY_UNKNOWN)
        return;
    if (action == GLFW_PRESS)
        g_key_state[mapped] = true;
    else if (action == GLFW_RELEASE)
        g_key_state[mapped] = false;
}

static void char_callback(GLFWwindow *window, unsigned int codepoint)
{
    (void)window;
    if (codepoint < 0x20u || codepoint == 0x7fu)
        return;
    unsigned char encoded[4];
    int length = 0;
    if (codepoint <= 0x7fu) {
        encoded[0] = (unsigned char)codepoint;
        length = 1;
    } else if (codepoint <= 0x7ffu) {
        encoded[0] = (unsigned char)(0xC0u | (codepoint >> 6));
        encoded[1] = (unsigned char)(0x80u | (codepoint & 0x3Fu));
        length = 2;
    } else if (codepoint <= 0xffffu) {
        encoded[0] = (unsigned char)(0xE0u | (codepoint >> 12));
        encoded[1] = (unsigned char)(0x80u | ((codepoint >> 6) & 0x3Fu));
        encoded[2] = (unsigned char)(0x80u | (codepoint & 0x3Fu));
        length = 3;
    } else if (codepoint <= 0x10ffffu) {
        encoded[0] = (unsigned char)(0xF0u | (codepoint >> 18));
        encoded[1] = (unsigned char)(0x80u | ((codepoint >> 12) & 0x3Fu));
        encoded[2] = (unsigned char)(0x80u | ((codepoint >> 6) & 0x3Fu));
        encoded[3] = (unsigned char)(0x80u | (codepoint & 0x3Fu));
        length = 4;
    } else {
        return;
    }
    int capacity = (int)sizeof(g_pending_text) - 1;
    if (g_pending_text_length + length > capacity) {
        g_pending_text_overflow = true;
        return;
    }
    memcpy(g_pending_text + g_pending_text_length, encoded, (size_t)length);
    g_pending_text_length += length;
    g_pending_text[g_pending_text_length] = '\0';
}

static void mouse_button_callback(GLFWwindow *window, int button, int action, int mods)
{
    (void)window;
    (void)mods;
    int index = -1;
    if (button == GLFW_MOUSE_BUTTON_LEFT)
        index = CE_MOUSE_LEFT;
    else if (button == GLFW_MOUSE_BUTTON_RIGHT)
        index = CE_MOUSE_RIGHT;
    else if (button == GLFW_MOUSE_BUTTON_MIDDLE)
        index = CE_MOUSE_MIDDLE;
    if (index < 0)
        return;
    if (action == GLFW_PRESS)
        g_mouse_state[index] = true;
    else if (action == GLFW_RELEASE)
        g_mouse_state[index] = false;
}

static void cursor_callback(GLFWwindow *window, double x, double y)
{
    (void)window;
    if (!g_have_cursor) {
        g_last_cursor_x = x;
        g_last_cursor_y = y;
        g_have_cursor = true;
    }
    float dx = (float)(x - g_last_cursor_x);
    float dy = (float)(y - g_last_cursor_y);
    g_last_cursor_x = x;
    g_last_cursor_y = y;
    g_input.mouse_x = (float)x;
    g_input.mouse_y = (float)y;
    if (g_mouse_captured || g_mouse_state[CE_MOUSE_LEFT] ||
        g_mouse_state[CE_MOUSE_RIGHT]) {
        g_pending_mouse_dx += dx;
        g_pending_mouse_dy += dy;
    }
}

static void scroll_callback(GLFWwindow *window, double x, double y)
{
    (void)window;
    (void)x;
    g_pending_scroll += (float)y;
}

static void resize_callback(GLFWwindow *window, int width, int height)
{
    (void)window;
    g_width = width;
    g_height = height;
}

bool ce_platform_init(const ce_app_config *config)
{
    if (config == NULL)
        return false;

    memset(&g_input, 0, sizeof(g_input));
    memset(g_pending_text, 0, sizeof(g_pending_text));
    g_pending_text_length = 0;
    g_pending_text_overflow = false;
    memset(g_key_state, 0, sizeof(g_key_state));
    memset(g_key_previous, 0, sizeof(g_key_previous));
    memset(g_mouse_state, 0, sizeof(g_mouse_state));
    memset(g_mouse_previous, 0, sizeof(g_mouse_previous));
    memset(g_pad_state, 0, sizeof(g_pad_state));
    memset(g_pad_previous, 0, sizeof(g_pad_previous));

    glfwSetErrorCallback(error_callback);
    if (!glfwInit()) {
        CE_ERROR("platform: glfwInit failed");
        return false;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_DEPTH_BITS, 24);
    glfwWindowHint(GLFW_VISIBLE, config->hidden ? GLFW_FALSE : GLFW_TRUE);
    glfwWindowHint(GLFW_RESIZABLE, config->resizable ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_SAMPLES, 0);

    const char *title = config->title != NULL ? config->title : "Cardboard Engine";
    int width = config->width > 0 ? config->width : 1280;
    int height = config->height > 0 ? config->height : 720;
    g_window = glfwCreateWindow(width, height, title, NULL, NULL);
    if (g_window == NULL) {
        CE_ERROR("platform: could not create an OpenGL 4.6 core window");
        glfwTerminate();
        return false;
    }

    glfwMakeContextCurrent(g_window);
    glfwSwapInterval(config->vsync ? 1 : 0);
    glfwSetKeyCallback(g_window, key_callback);
    glfwSetCharCallback(g_window, char_callback);
    glfwSetMouseButtonCallback(g_window, mouse_button_callback);
    glfwSetCursorPosCallback(g_window, cursor_callback);
    glfwSetScrollCallback(g_window, scroll_callback);
    glfwSetFramebufferSizeCallback(g_window, resize_callback);
    glfwGetFramebufferSize(g_window, &g_width, &g_height);

    const GLubyte *gpu = glGetString(GL_RENDERER);
    const GLubyte *version = glGetString(GL_VERSION);
    snprintf(g_gpu, sizeof(g_gpu), "%s", gpu != NULL ? (const char *)gpu : "unknown");
    snprintf(g_gl_version, sizeof(g_gl_version), "%s",
             version != NULL ? (const char *)version : "unknown");
    CE_INFO("platform: %s", g_gl_version);
    CE_INFO("renderer: %s", g_gpu);

    if (!ce__gfx_init()) {
        CE_ERROR("platform: graphics initialisation failed");
        glfwDestroyWindow(g_window);
        g_window = NULL;
        glfwTerminate();
        return false;
    }

    g_start_time = ce_time_now();
    g_last_time = g_start_time;
    g_delta_time = 1.0 / 60.0;
    g_frame = 0;
    g_should_close = false;
    g_have_cursor = false;
    return true;
}

void ce_platform_shutdown(void)
{
    if (g_window != NULL) {
        glfwMakeContextCurrent(g_window);
        ce__gfx_shutdown();
        glfwDestroyWindow(g_window);
        g_window = NULL;
        glfwTerminate();
    }
}

static void update_pad_input(void)
{
    memset(g_pad_state, 0, sizeof(g_pad_state));
    memset(&g_input.pad_left_stick, 0, sizeof(g_input.pad_left_stick));
    memset(&g_input.pad_right_stick, 0, sizeof(g_input.pad_right_stick));
    g_input.pad_l2 = 0.0f;
    g_input.pad_r2 = 0.0f;
    g_input.pad_connected = false;

    int joystick = -1;
    for (int i = GLFW_JOYSTICK_1; i <= GLFW_JOYSTICK_4; ++i) {
        if (glfwJoystickIsGamepad(i)) {
            joystick = i;
            break;
        }
    }
    if (joystick < 0)
        return;

    GLFWgamepadstate state;
    if (!glfwGetGamepadState(joystick, &state))
        return;

    g_input.pad_connected = true;
    struct {
        int glfw_button;
        ce_pad_button button;
    } mapping[] = {
        {GLFW_GAMEPAD_BUTTON_A, CE_PAD_CROSS},
        {GLFW_GAMEPAD_BUTTON_B, CE_PAD_CIRCLE},
        {GLFW_GAMEPAD_BUTTON_X, CE_PAD_SQUARE},
        {GLFW_GAMEPAD_BUTTON_Y, CE_PAD_TRIANGLE},
        {GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, CE_PAD_L1},
        {GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, CE_PAD_R1},
        {GLFW_GAMEPAD_BUTTON_LEFT_THUMB, CE_PAD_L3},
        {GLFW_GAMEPAD_BUTTON_RIGHT_THUMB, CE_PAD_R3},
        {GLFW_GAMEPAD_BUTTON_BACK, CE_PAD_CREATE},
        {GLFW_GAMEPAD_BUTTON_START, CE_PAD_OPTIONS},
        {GLFW_GAMEPAD_BUTTON_GUIDE, CE_PAD_TOUCHPAD},
        {GLFW_GAMEPAD_BUTTON_DPAD_UP, CE_PAD_UP},
        {GLFW_GAMEPAD_BUTTON_DPAD_RIGHT, CE_PAD_RIGHT},
        {GLFW_GAMEPAD_BUTTON_DPAD_DOWN, CE_PAD_DOWN},
        {GLFW_GAMEPAD_BUTTON_DPAD_LEFT, CE_PAD_LEFT},
    };
    for (int i = 0; i < CE_ARRAY_COUNT(mapping); ++i) {
        if (state.buttons[mapping[i].glfw_button] == GLFW_PRESS)
            g_pad_state[mapping[i].button] = true;
    }

    g_input.pad_left_stick.x = state.axes[GLFW_GAMEPAD_AXIS_LEFT_X];
    g_input.pad_left_stick.y = -state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
    g_input.pad_right_stick.x = state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X];
    g_input.pad_right_stick.y = -state.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y];
    g_input.pad_l2 = (state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] + 1.0f) * 0.5f;
    g_input.pad_r2 = (state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] + 1.0f) * 0.5f;
    if (g_input.pad_l2 > 0.45f)
        g_pad_state[CE_PAD_L2] = true;
    if (g_input.pad_r2 > 0.45f)
        g_pad_state[CE_PAD_R2] = true;
}

bool ce_platform_poll(void)
{
    if (g_window == NULL || g_should_close)
        return false;

    glfwPollEvents();

    for (int i = 0; i < CE_ARRAY_COUNT(g_key_state); ++i) {
        g_input.key_down[i] = g_key_state[i];
        g_input.key_pressed[i] = g_key_state[i] && !g_key_previous[i];
        g_input.key_released[i] = !g_key_state[i] && g_key_previous[i];
        g_key_previous[i] = g_key_state[i];
    }
    for (int i = 0; i < CE_MOUSE_COUNT; ++i) {
        g_input.mouse_down[i] = g_mouse_state[i];
        g_input.mouse_pressed[i] = g_mouse_state[i] && !g_mouse_previous[i];
        g_input.mouse_released[i] = !g_mouse_state[i] && g_mouse_previous[i];
        g_mouse_previous[i] = g_mouse_state[i];
    }

    update_pad_input();
    for (int i = 0; i < CE_PAD_COUNT; ++i) {
        g_input.pad_down[i] = g_pad_state[i];
        g_input.pad_pressed[i] = g_pad_state[i] && !g_pad_previous[i];
        g_input.pad_released[i] = !g_pad_state[i] && g_pad_previous[i];
        g_pad_previous[i] = g_pad_state[i];
    }

    g_input.mouse_dx = g_pending_mouse_dx;
    g_input.mouse_dy = g_pending_mouse_dy;
    g_input.scroll = g_pending_scroll;
    g_pending_mouse_dx = 0.0f;
    g_pending_mouse_dy = 0.0f;
    g_pending_scroll = 0.0f;

    g_input.text_length = g_pending_text_length;
    g_input.text_overflow = g_pending_text_overflow;
    memcpy(g_input.text, g_pending_text, (size_t)g_pending_text_length);
    g_input.text[g_pending_text_length] = '\0';
    memset(g_pending_text, 0, sizeof(g_pending_text));
    g_pending_text_length = 0;
    g_pending_text_overflow = false;

    double now = ce_time_now();
    g_delta_time = now - g_last_time;
    g_last_time = now;
    if (g_delta_time < 0.0)
        g_delta_time = 0.0;
    if (g_delta_time > 0.1)
        g_delta_time = 0.1;

    glfwGetFramebufferSize(g_window, &g_width, &g_height);
    if (g_width <= 0 || g_height <= 0)
        return false;
    return true;
}

void ce_platform_present(void)
{
    if (g_window == NULL)
        return;
    glfwSwapBuffers(g_window);
    ++g_frame;
}

void ce_platform_request_close(void)
{
    g_should_close = true;
}

bool ce_platform_should_close(void)
{
    if (g_window != NULL && glfwWindowShouldClose(g_window))
        return true;
    return g_should_close;
}

double ce_platform_time(void)
{
    return ce_time_now() - g_start_time;
}

float ce_platform_delta_time(void)
{
    return (float)g_delta_time;
}

uint64_t ce_platform_frame_index(void)
{
    return g_frame;
}

const ce_input *ce_platform_input(void)
{
    return &g_input;
}

int ce_platform_width(void)
{
    return g_width;
}

int ce_platform_height(void)
{
    return g_height;
}

const char *ce_platform_name(void)
{
    return "Desktop (GLFW)";
}

const char *ce_platform_gpu(void)
{
    return g_gpu;
}

const char *ce_platform_gl_version(void)
{
    return g_gl_version;
}

void *ce_platform_native_window(void)
{
    return (void *)g_window;
}

void ce_platform_set_title(const char *title)
{
    if (g_window != NULL && title != NULL)
        glfwSetWindowTitle(g_window, title);
}

void ce_platform_set_mouse_capture(bool capture)
{
    if (g_window == NULL)
        return;
    g_mouse_captured = capture;
    glfwSetInputMode(g_window, GLFW_CURSOR, capture ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    g_have_cursor = false;
}

bool ce_platform_mouse_captured(void)
{
    return g_mouse_captured;
}

bool ce_platform_apply_feedback(const ce_input_feedback *feedback)
{
    (void)feedback;
    return false;
}
