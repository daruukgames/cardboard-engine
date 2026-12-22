/*
 * Cardboard Engine - PlayStation 5 platform backend.
 *
 * Uses the public ps5-opengl EGL facade for a fullscreen OpenGL 4.6 core
 * context and the PS5 payload SDK's ScePad/SceUserService imports for input.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <math.h>
#include <stddef.h>

#ifdef CE_PLATFORM_PS5

/* The payload SDK links these imports but does not install pad headers. The
 * record layout is the native 120-byte ScePadData ABI. */
typedef struct ce_ps5_pad_state {
    uint32_t buttons;
    struct {
        uint8_t x, y;
    } left_stick;
    struct {
        uint8_t x, y;
    } right_stick;
    struct {
        uint8_t l2, r2;
    } analog_buttons;
    uint16_t padding;
    float orientation[4];
    float acceleration[3];
    float angular_velocity[3];
    uint8_t touch_data[24];
    uint8_t connected;
    uint64_t timestamp;
    uint8_t extension_unit_data[16];
    uint8_t connected_count;
    uint8_t reserved[15];
} ce_ps5_pad_state;

_Static_assert(sizeof(ce_ps5_pad_state) == 120, "ScePadData must be 120 bytes");
_Static_assert(offsetof(ce_ps5_pad_state, connected) == 0x4c, "ScePadData connected offset");

extern int sceUserServiceInitialize(const void *param);
extern int sceUserServiceTerminate(void);
extern int sceUserServiceGetInitialUser(int *user_id);
extern int scePadInit(void);
extern int scePadOpen(int user_id, int type, int index, const void *param);
extern int scePadReadState(int handle, ce_ps5_pad_state *data);
extern int scePadClose(int handle);

enum {
    CE_PS5_BUTTON_L3 = 0x00000002u,
    CE_PS5_BUTTON_R3 = 0x00000004u,
    CE_PS5_BUTTON_OPTIONS = 0x00000008u,
    CE_PS5_BUTTON_UP = 0x00000010u,
    CE_PS5_BUTTON_RIGHT = 0x00000020u,
    CE_PS5_BUTTON_DOWN = 0x00000040u,
    CE_PS5_BUTTON_LEFT = 0x00000080u,
    CE_PS5_BUTTON_L2 = 0x00000100u,
    CE_PS5_BUTTON_R2 = 0x00000200u,
    CE_PS5_BUTTON_L1 = 0x00000400u,
    CE_PS5_BUTTON_R1 = 0x00000800u,
    CE_PS5_BUTTON_TRIANGLE = 0x00001000u,
    CE_PS5_BUTTON_CIRCLE = 0x00002000u,
    CE_PS5_BUTTON_CROSS = 0x00004000u,
    CE_PS5_BUTTON_SQUARE = 0x00008000u,
    CE_PS5_BUTTON_CREATE = 0x00010000u,
    CE_PS5_BUTTON_TOUCHPAD = 0x00100000u
};

static EGLDisplay g_display = EGL_NO_DISPLAY;
static EGLSurface g_surface = EGL_NO_SURFACE;
static EGLContext g_context = EGL_NO_CONTEXT;
static int g_pad_handle = -1;
static bool g_user_service_initialized = false;
static ce_input g_input;
static bool g_pad_previous[CE_PAD_COUNT];
static double g_start_time = 0.0;
static double g_last_time = 0.0;
static float g_delta_time = 0.0f;
static uint64_t g_frame = 0;
static int g_width = 0;
static int g_height = 0;
static bool g_should_close = false;
static char g_gpu[256];
static char g_gl_version[256];
static ce_input_feedback g_feedback;

static float stick_axis(uint8_t value)
{
    float axis = ((float)value - 128.0f) / 127.5f;
    return ce_clampf(axis, -1.0f, 1.0f);
}

static void update_pad_input(void)
{
    memset(&g_input.pad_down, 0, sizeof(g_input.pad_down));
    memset(&g_input.pad_pressed, 0, sizeof(g_input.pad_pressed));
    memset(&g_input.pad_released, 0, sizeof(g_input.pad_released));
    g_input.pad_connected = false;
    g_input.pad_left_stick = ce_v2_make(0.0f, 0.0f);
    g_input.pad_right_stick = ce_v2_make(0.0f, 0.0f);
    g_input.pad_l2 = 0.0f;
    g_input.pad_r2 = 0.0f;

    if (g_pad_handle < 0)
        return;

    ce_ps5_pad_state state;
    memset(&state, 0, sizeof(state));
    if (scePadReadState(g_pad_handle, &state) < 0 || state.connected == 0)
        return;

    g_input.pad_connected = true;
    g_input.pad_left_stick = ce_v2_make(stick_axis(state.left_stick.x),
                                        -stick_axis(state.left_stick.y));
    g_input.pad_right_stick = ce_v2_make(stick_axis(state.right_stick.x),
                                         -stick_axis(state.right_stick.y));
    g_input.pad_l2 = (float)state.analog_buttons.l2 / 255.0f;
    g_input.pad_r2 = (float)state.analog_buttons.r2 / 255.0f;

    struct {
        uint32_t mask;
        ce_pad_button button;
    } mapping[] = {
        {CE_PS5_BUTTON_CROSS, CE_PAD_CROSS},
        {CE_PS5_BUTTON_CIRCLE, CE_PAD_CIRCLE},
        {CE_PS5_BUTTON_SQUARE, CE_PAD_SQUARE},
        {CE_PS5_BUTTON_TRIANGLE, CE_PAD_TRIANGLE},
        {CE_PS5_BUTTON_L1, CE_PAD_L1},
        {CE_PS5_BUTTON_R1, CE_PAD_R1},
        {CE_PS5_BUTTON_L2, CE_PAD_L2},
        {CE_PS5_BUTTON_R2, CE_PAD_R2},
        {CE_PS5_BUTTON_L3, CE_PAD_L3},
        {CE_PS5_BUTTON_R3, CE_PAD_R3},
        {CE_PS5_BUTTON_UP, CE_PAD_UP},
        {CE_PS5_BUTTON_RIGHT, CE_PAD_RIGHT},
        {CE_PS5_BUTTON_DOWN, CE_PAD_DOWN},
        {CE_PS5_BUTTON_LEFT, CE_PAD_LEFT},
        {CE_PS5_BUTTON_OPTIONS, CE_PAD_OPTIONS},
        {CE_PS5_BUTTON_CREATE, CE_PAD_CREATE},
        {CE_PS5_BUTTON_TOUCHPAD, CE_PAD_TOUCHPAD},
    };
    for (int i = 0; i < CE_ARRAY_COUNT(mapping); ++i) {
        if ((state.buttons & mapping[i].mask) != 0)
            g_input.pad_down[mapping[i].button] = true;
    }
}

static void destroy_context(void)
{
    if (g_display != EGL_NO_DISPLAY) {
        eglMakeCurrent(g_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g_context != EGL_NO_CONTEXT)
            eglDestroyContext(g_display, g_context);
        if (g_surface != EGL_NO_SURFACE)
            eglDestroySurface(g_display, g_surface);
        eglTerminate(g_display);
    }
    g_context = EGL_NO_CONTEXT;
    g_surface = EGL_NO_SURFACE;
    g_display = EGL_NO_DISPLAY;
}

static bool create_context(void)
{
    g_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g_display == EGL_NO_DISPLAY) {
        CE_ERROR("ps5: eglGetDisplay failed");
        return false;
    }

    EGLint major = 0, minor = 0;
    if (!eglInitialize(g_display, &major, &minor)) {
        CE_ERROR("ps5: eglInitialize failed (0x%04x)", (unsigned)eglGetError());
        return false;
    }
    if (!eglBindAPI(EGL_OPENGL_API)) {
        CE_ERROR("ps5: eglBindAPI(EGL_OPENGL_API) failed");
        return false;
    }

    const EGLint config_attributes[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_NONE,
    };
    EGLConfig config = NULL;
    EGLint config_count = 0;
    if (!eglChooseConfig(g_display, config_attributes, &config, 1, &config_count) ||
        config_count < 1 || config == NULL) {
        CE_ERROR("ps5: no matching EGL config");
        return false;
    }

    g_surface = eglCreateWindowSurface(g_display, config, (EGLNativeWindowType)0, NULL);
    if (g_surface == EGL_NO_SURFACE) {
        CE_ERROR("ps5: eglCreateWindowSurface failed (0x%04x)", (unsigned)eglGetError());
        return false;
    }

    const EGLint context_attributes[] = {
        EGL_CONTEXT_MAJOR_VERSION_KHR, 4,
        EGL_CONTEXT_MINOR_VERSION_KHR, 6,
        EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
        EGL_NONE,
    };
    g_context = eglCreateContext(g_display, config, EGL_NO_CONTEXT, context_attributes);
    if (g_context == EGL_NO_CONTEXT) {
        CE_ERROR("ps5: eglCreateContext failed (0x%04x)", (unsigned)eglGetError());
        return false;
    }
    if (!eglMakeCurrent(g_display, g_surface, g_surface, g_context)) {
        CE_ERROR("ps5: eglMakeCurrent failed (0x%04x)", (unsigned)eglGetError());
        return false;
    }

    EGLint width = 0, height = 0;
    if (!eglQuerySurface(g_display, g_surface, EGL_WIDTH, &width) ||
        !eglQuerySurface(g_display, g_surface, EGL_HEIGHT, &height) ||
        width <= 0 || height <= 0) {
        CE_ERROR("ps5: could not query surface size");
        return false;
    }
    g_width = width;
    g_height = height;
    return true;
}

bool ce_platform_init(const ce_app_config *config)
{
    (void)config;
    memset(&g_input, 0, sizeof(g_input));
    memset(g_pad_previous, 0, sizeof(g_pad_previous));
    memset(&g_feedback, 0, sizeof(g_feedback));

    if (!create_context()) {
        destroy_context();
        return false;
    }

    const GLubyte *gpu = glGetString(GL_RENDERER);
    const GLubyte *version = glGetString(GL_VERSION);
    snprintf(g_gpu, sizeof(g_gpu), "%s", gpu != NULL ? (const char *)gpu : "unknown");
    snprintf(g_gl_version, sizeof(g_gl_version), "%s",
             version != NULL ? (const char *)version : "unknown");
    CE_INFO("platform: PS5 EGL surface %dx%d", g_width, g_height);
    CE_INFO("platform: %s", g_gl_version);
    CE_INFO("renderer: %s", g_gpu);

    if (!ce__gfx_init()) {
        CE_ERROR("ps5: graphics initialisation failed");
        destroy_context();
        return false;
    }

    g_user_service_initialized = sceUserServiceInitialize(NULL) == 0;
    int user_id = -1;
    if (sceUserServiceGetInitialUser(&user_id) == 0 && scePadInit() >= 0) {
        g_pad_handle = scePadOpen(user_id, 0, 0, NULL);
        if (g_pad_handle < 0) {
            CE_WARN("ps5: controller unavailable (scePadOpen 0x%08x)",
                    (unsigned)g_pad_handle);
        } else {
            CE_INFO("ps5: controller connected (user %d)", user_id);
        }
    } else {
        CE_WARN("ps5: controller service unavailable");
    }

    g_start_time = ce_time_now();
    g_last_time = g_start_time;
    g_delta_time = 1.0f / 60.0f;
    g_frame = 0;
    g_should_close = false;
    return true;
}

void ce_platform_shutdown(void)
{
    if (g_pad_handle >= 0) {
        scePadClose(g_pad_handle);
        g_pad_handle = -1;
    }
    memset(&g_feedback, 0, sizeof(g_feedback));
    if (g_user_service_initialized) {
        sceUserServiceTerminate();
        g_user_service_initialized = false;
    }
    if (g_display != EGL_NO_DISPLAY && g_context != EGL_NO_CONTEXT)
        ce__gfx_shutdown();
    destroy_context();
}

bool ce_platform_poll(void)
{
    if (g_display == EGL_NO_DISPLAY)
        return false;

    update_pad_input();
    for (int i = 0; i < CE_PAD_COUNT; ++i) {
        g_input.pad_pressed[i] = g_input.pad_down[i] && !g_pad_previous[i];
        g_input.pad_released[i] = !g_input.pad_down[i] && g_pad_previous[i];
        g_pad_previous[i] = g_input.pad_down[i];
    }
    memset(g_input.key_down, 0, sizeof(g_input.key_down));
    memset(g_input.key_pressed, 0, sizeof(g_input.key_pressed));
    memset(g_input.key_released, 0, sizeof(g_input.key_released));
    memset(g_input.mouse_down, 0, sizeof(g_input.mouse_down));
    memset(g_input.mouse_pressed, 0, sizeof(g_input.mouse_pressed));
    memset(g_input.mouse_released, 0, sizeof(g_input.mouse_released));
    g_input.mouse_dx = 0.0f;
    g_input.mouse_dy = 0.0f;
    g_input.scroll = 0.0f;
    g_input.text[0] = '\0';
    g_input.text_length = 0;
    g_input.text_overflow = false;

    double now = ce_time_now();
    g_delta_time = (float)(now - g_last_time);
    g_last_time = now;
    if (g_delta_time < 0.0f)
        g_delta_time = 0.0f;
    if (g_delta_time > 0.1f)
        g_delta_time = 0.1f;
    return !g_should_close;
}

void ce_platform_present(void)
{
    if (g_display == EGL_NO_DISPLAY)
        return;
    if (!eglSwapBuffers(g_display, g_surface)) {
        CE_ERROR("ps5: eglSwapBuffers failed (0x%04x)", (unsigned)eglGetError());
        g_should_close = true;
        return;
    }
    ++g_frame;
}

void ce_platform_request_close(void)
{
    g_should_close = true;
}

bool ce_platform_should_close(void)
{
    return g_should_close;
}

double ce_platform_time(void)
{
    return ce_time_now() - g_start_time;
}

float ce_platform_delta_time(void)
{
    return g_delta_time;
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
    return "PlayStation 5 (ps5-opengl)";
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
    return NULL;
}

void ce_platform_set_title(const char *title)
{
    (void)title;
}

void ce_platform_set_mouse_capture(bool capture)
{
    (void)capture;
}

bool ce_platform_mouse_captured(void)
{
    return false;
}

bool ce_platform_apply_feedback(const ce_input_feedback *feedback)
{
    if (feedback == NULL || g_pad_handle < 0 || !g_input.pad_connected) {
        memset(&g_feedback, 0, sizeof(g_feedback));
        return false;
    }
    g_feedback = *feedback;
    /* The payload SDK's DualSense vibration/trigger-zone setter bindings vary
     * between releases, so the sampled state is retained here for the native
     * pad backend. Haptics/adaptive trigger output is unvalidated on hardware;
     * see docs/ps5.md. */
    return true;
}

#endif /* CE_PLATFORM_PS5 */
