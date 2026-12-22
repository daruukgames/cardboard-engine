/*
 * Cardboard Engine - Cardboard Workshop editor.
 *
 * A standalone OpenGL desktop editor built on Dear ImGui. It wraps the
 * headless Workshop editing core (selection, snapshot undo/redo, scene JSON)
 * around the engine renderer: hierarchy, viewport with transform gizmo and
 * picking, inspector, material/light/motion editing, save/open and capture.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include "cardboard.h"

#include <ctype.h>
#include <dirent.h>
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <algorithm>
#include <deque>
#include <string>
#include <vector>

namespace pal {
static const ImVec4 bg(0.055f, 0.060f, 0.070f, 1.0f);
static const ImVec4 panel(0.090f, 0.098f, 0.112f, 1.0f);
static const ImVec4 panel_hi(0.122f, 0.132f, 0.150f, 1.0f);
static const ImVec4 raised(0.152f, 0.163f, 0.184f, 1.0f);
static const ImVec4 line(0.180f, 0.192f, 0.216f, 1.0f);
static const ImVec4 accent(0.953f, 0.663f, 0.286f, 1.0f);
static const ImVec4 accent_soft(0.953f, 0.663f, 0.286f, 0.15f);
static const ImVec4 text(0.912f, 0.916f, 0.906f, 1.0f);
static const ImVec4 muted(0.575f, 0.592f, 0.624f, 1.0f);
static const ImVec4 faint(0.375f, 0.390f, 0.420f, 1.0f);
static const ImVec4 good(0.420f, 0.780f, 0.543f, 1.0f);
static const ImVec4 danger(0.918f, 0.396f, 0.357f, 1.0f);
static const ImVec4 axis_x(0.930f, 0.360f, 0.330f, 1.0f);
static const ImVec4 axis_y(0.480f, 0.820f, 0.400f, 1.0f);
static const ImVec4 axis_z(0.360f, 0.610f, 0.950f, 1.0f);
static inline ImU32 u(const ImVec4 &c, float alpha = 1.0f)
{
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w * alpha));
}
static inline ImVec4 mix(const ImVec4 &a, const ImVec4 &b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                  a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}
} // namespace pal

enum DragMode { DRAG_NONE = 0, DRAG_ORBIT, DRAG_PAN, DRAG_GIZMO };
enum PendingAction {
    PENDING_NONE = 0,
    PENDING_NEW,
    PENDING_OPEN,
    PENDING_QUIT
};

struct MeshEntry {
    const char *name;
    ce_mesh *mesh;
};
struct TextureEntry {
    const char *name;
    ce_texture *texture;
};
struct MaterialEntry {
    const char *name;
    ce_material material;
};
struct Toast {
    char text[192];
    float ttl;
    float total;
    bool error;
};
struct LogLine {
    std::string text;
    int level; /* 0 info, 1 warn, 2 error, 3 command echo */
};

/* World/render settings edited from the World tab and applied once per frame. */
struct EnvState {
    ce_v3 sun_dir = ce_v3_make(0.42f, 0.72f, 0.52f);
    ce_v3 sun_color = ce_v3_make(1.0f, 0.90f, 0.78f);
    float sun_intensity = 1.22f;
    ce_v3 ambient_sky = ce_v3_make(0.38f, 0.44f, 0.54f);
    ce_v3 ambient_ground = ce_v3_make(0.17f, 0.15f, 0.13f);
    ce_v3 fog_color = ce_v3_make(0.105f, 0.108f, 0.118f);
    float fog_density = 0.020f;
    float height_fog_height = 0.0f;
    float height_fog_falloff = 0.0f;
    ce_v3 backdrop_top = ce_v3_make(0.050f, 0.062f, 0.082f);
    ce_v3 backdrop_horizon = ce_v3_make(0.150f, 0.145f, 0.150f);
    float exposure = 1.0f;
    float contrast = 1.0f;
    float saturation = 1.0f;
    int tone_mapping = CE_TONE_MAPPING_NONE;
    ce_post_fx post_fx;
    ce_bloom_settings bloom;
    bool bloom_enabled = false;
    ce_ssao_settings ssao;
    bool ssao_enabled = false;
    bool gi_enabled = false;
    float gi_strength = 1.0f;
    float shadow_softness = 0.0f;
    int msaa = 4;
    float fov = 44.0f;

    /* Advanced renderer features. */
    ce_taa_settings taa;
    bool ray_tracing = false;
    ce_shadow_settings shadow;
    bool clouds_enabled = false;
    int cloud_preset = 0;
    ce_cloud_settings clouds;
    bool cirrus_enabled = false;
    ce_cirrus_settings cirrus;
    ce_cloud_temporal_settings cloud_temporal;
    ce_light_shaft_settings light_shafts;
    bool tod_enabled = false;
    ce_time_of_day_settings tod;

    EnvState()
    {
        post_fx = ce_post_fx_default();
        bloom = ce_bloom_settings_default();
        ssao = ce_ssao_settings_default();
        taa = ce_taa_settings_default();
        shadow = ce_shadow_settings_default();
        clouds = ce_cloud_settings_default();
        cirrus = ce_cirrus_settings_default();
        cloud_temporal = ce_cloud_temporal_settings_default();
        light_shafts = ce_light_shaft_settings_default();
        tod = ce_time_of_day_settings_default();
    }
};

/* --- Simulation state (play mode, physics, particles, animation, assets) --- */

enum SimState { SIM_STOPPED = 0, SIM_PLAYING, SIM_PAUSED };

struct PhysicsBodyDef {
    ce_entity entity = CE_ENTITY_INVALID;
    char entity_name[64] = "";
    ce_physics_body_desc desc;
    int handle = -1;
};

struct EmitterDef {
    ce_entity entity = CE_ENTITY_INVALID;
    char entity_name[64] = "";
    ce_particle_desc desc;
    bool enabled = true;
    bool burst = false;      /* emit burst_count once per play instead of a stream */
    bool burst_fired = false;
    float rate = 24.0f;      /* particles per second when streaming */
    int burst_count = 24;
    float accum = 0.0f;
    int preset = 0;          /* 0 dust, 1 sparks, 2 smoke, 3 fire */
};

struct AnimKeyDef {
    float time = 0.0f;
    ce_v3 value = ce_v3_make(0.0f, 0.0f, 0.0f);
};
struct AnimTrackDef {
    ce_anim_channel channel = CE_ANIM_POSITION;
    ce_anim_interp interp = CE_ANIM_LINEAR;
    std::vector<AnimKeyDef> keys;
};
struct AnimClipDef {
    char name[48] = "";
    std::vector<AnimTrackDef> tracks;
    ce_anim_clip *clip = nullptr; /* engine mirror, rebuilt on edits */
    float duration = 2.0f;
};
struct AnimPlayerEntry {
    ce_entity entity = CE_ENTITY_INVALID;
    char entity_name[64] = "";
    int clip_index = -1;
    ce_anim_player player;
};

struct ModelEntry {
    char name[48] = "";
    char path[512] = "";
    ce_model *model = nullptr;
    std::vector<std::string> bound_names;
};
struct PrefabEntry {
    char name[48] = "";
    char path[512] = "";
    ce_prefab *prefab = nullptr;
};

static const char *kDefaultScript =
R"PY(# Cardboard Workshop - Python scratchpad
# Helpers: entities(), selected(), spawn(kind, x, y, z), move(id, x, y, z),
# translate(id, dx, dy, dz), rotate(id, rx, ry, rz), scale(id, sx, sy, sz),
# remove(id), set_visible(id, visible), set_selected(id), log(value)
# Simulation: add_body(id, mass), set_gravity(x, y, z), emit(x, y, z, count),
# play(), pause(), stop(), set_time_of_day(hours)
# Kinds: 0 box, 1 sphere, 2 cylinder, 3 cone, 4 torus, 5 capsule, 6 disc,
#        7 point light, 8 empty
count = entities()
print("Entities in scene:", count)
for i in range(3):
    ident = spawn(1, -1.0 + i, 1.6, -1.4)
    rotate(ident, 0, 0, i * 15)
print("Selected entity:", selected())
)PY";

struct Editor {
    ce_scene *scene = nullptr;
    ce_renderer *renderer = nullptr;
    ce_workshop *workshop = nullptr;
    ce_resource_registry *registry = nullptr;
    std::vector<MeshEntry> meshes;
    std::vector<TextureEntry> textures;
    std::vector<MaterialEntry> materials;

    ce_camera camera;
    ce_v3 orbit_target = ce_v3_make(0.0f, 0.8f, 0.0f);
    float orbit_yaw = 36.0f;
    float orbit_pitch = 20.0f;
    float orbit_distance = 8.6f;
    bool focus_active = false;
    ce_v3 focus_target = ce_v3_make(0.0f, 0.85f, 0.0f);
    float focus_distance = 8.8f;

    char file_path[512] = "";
    bool dirty = false;

    ce_workshop_gizmo_mode gizmo_mode = CE_WORKSHOP_GIZMO_TRANSLATE;
    int gizmo_hover = -1;
    int drag_mode = DRAG_NONE;
    int gizmo_axis = -1;
    ce_v3 gizmo_start_world = ce_v3_make(0, 0, 0);
    ce_v3 gizmo_last_world = ce_v3_make(0, 0, 0);
    bool gizmo_changed = false;
    ce_entity inspector_entity = CE_ENTITY_INVALID;
    char name_buf[64] = "";
    bool name_buf_active = false;
    ce_entity name_buf_entity = CE_ENTITY_INVALID;

    char filter[64] = "";

    bool show_about = false;
    bool show_shortcuts = false;
    bool show_open = false;
    bool show_save_as = false;
    bool show_confirm = false;
    bool show_rename = false;
    char save_as_path[512] = "";
    char open_path[512] = "";
    char rename_buf[64] = "";
    ce_entity rename_entity = CE_ENTITY_INVALID;
    std::vector<std::string> open_files;
    bool open_files_scanned = false;
    int pending_action = PENDING_NONE;
    char pending_path[512] = "";

    std::vector<Toast> toasts;

    bool shadows_enabled = true;
    bool post_enabled = true;
    bool wire_grid = true;
    bool show_beacons = true;

    float fps = 60.0f;
    ce_render_stats stats;
    bool have_stats = false;

    ImFont *font_ui = nullptr;
    ImFont *font_bold = nullptr;
    ImFont *font_small = nullptr;

    bool capture_mode = false;
    int spawn_counter = 0;

    /* World / render settings (World tab). */
    EnvState env;
    int right_tab = 0;        /* 0 inspector, 1 world, 2 assets, 3 animate, 4 python */
    int right_tab_request = -1;

    /* Panel layout (0 = automatic; set by dragging the splitters). */
    float left_panel_w = 0.0f;
    float right_panel_w = 0.0f;
    float console_h = 0.0f;

    /* Simulation. */
    int sim_state = SIM_STOPPED;
    double sim_time = 0.0;
    std::string sim_snapshot;
    ce_physics *physics = nullptr;
    ce_particles *particles = nullptr;
    ce_v3 physics_gravity = ce_v3_make(0.0f, -9.81f, 0.0f);
    bool physics_ground_enabled = false;
    float physics_ground_y = 0.0f;
    int particle_capacity = 4096;
    std::vector<PhysicsBodyDef> bodies;
    std::vector<EmitterDef> emitters;
    std::vector<AnimClipDef> clips;
    std::vector<AnimPlayerEntry> anim_players;
    int selected_clip = 0;
    int selected_track = 0;

    /* Asset library (Assets tab). */
    std::vector<ModelEntry> models;
    std::vector<PrefabEntry> prefabs;
    std::deque<std::string> owned_asset_names;
    char model_path[512] = "";
    char texture_path[512] = "";
    char prefab_name[64] = "";
    char prefab_path[512] = "prefab.cepref";
    char clip_name_buf[48] = "";
    bool snap_enabled = false;
    float snap_move = 0.25f;
    float snap_rotate = 15.0f;
    float snap_scale = 0.1f;

    /* Console panel. */
    bool show_console = false;
    std::vector<LogLine> logs;
    char console_input[512] = "";
    std::vector<std::string> console_history;
    int console_hist_pos = -1;
    bool console_focus = false;
    bool console_scroll = true;

    /* Python scratchpad. */
    ce_pyscript *script = nullptr;
    char script_buf[8192] = "";
    char script_status[192] = "";
    bool script_status_error = false;

    /* Material presets created from the inspector. */
    char preset_name[64] = "";
    char owned_preset_names[32][48] = {};
    int owned_preset_count = 0;

    /* Collapsed hierarchy nodes, keyed by (generation << 32) | id. */
    std::vector<uint64_t> collapsed;

};


/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static bool contains_ci(const char *haystack, const char *needle)
{
    if (needle == NULL || needle[0] == '\0')
        return true;
    if (haystack == NULL)
        return false;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p != '\0'; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] != '\0' &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            ++i;
        if (i == nlen)
            return true;
    }
    return false;
}

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0)
        return;
    if (src == NULL)
        src = "";
    snprintf(dst, cap, "%s", src);
}

static void toast(Editor *ed, bool error, const char *fmt, ...)
{
    Toast t;
    va_list args;
    va_start(args, fmt);
    vsnprintf(t.text, sizeof(t.text), fmt, args);
    va_end(args);
    t.total = 3.4f;
    t.ttl = t.total;
    t.error = error;
    ed->toasts.push_back(t);
    if (ed->toasts.size() > 4)
        ed->toasts.erase(ed->toasts.begin());
}

static const char *base_name(const char *path)
{
    if (path == NULL)
        return "";
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

static bool any_modal_open(const Editor *ed)
{
    return ed->show_about || ed->show_shortcuts || ed->show_open || ed->show_save_as ||
           ed->show_confirm || ed->show_rename;
}

static ce_entity selected_entity(const Editor *ed)
{
    if (ed->workshop == NULL)
        return CE_ENTITY_INVALID;
    ce_entity e = ce_workshop_selected(ed->workshop);
    if (e.id == 0 || !ce_scene_alive(ed->scene, e))
        return CE_ENTITY_INVALID;
    return e;
}

static void reset_selection_sync(Editor *ed);

static bool same_entity(ce_entity a, ce_entity b)
{
    return a.id == b.id && a.generation == b.generation;
}

static ce_entity entity_by_id(const Editor *ed, unsigned id)
{
    if (id == 0)
        return CE_ENTITY_INVALID;
    ce_entity list[CE_MAX_ENTITIES];
    int n = ce_scene_list_entities(ed->scene, list, CE_MAX_ENTITIES);
    for (int i = 0; i < n; ++i) {
        if (list[i].id == id)
            return list[i];
    }
    return CE_ENTITY_INVALID;
}

static void restore_selection(ce_workshop *workshop, const ce_entity *list, int count)
{
    ce_workshop_clear_selection(workshop);
    for (int i = 0; i < count; ++i)
        ce_workshop_select_add(workshop, list[i]);
}

static bool set_entity_visible(Editor *ed, ce_entity entity, bool visible)
{
    ce_entity saved[CE_WORKSHOP_SELECTION_MAX];
    int n = ce_workshop_selection(ed->workshop, saved, CE_WORKSHOP_SELECTION_MAX);
    bool ok = ce_workshop_select(ed->workshop, entity) &&
              ce_workshop_set_visible(ed->workshop, visible);
    restore_selection(ed->workshop, saved, n);
    if (ok)
        ed->dirty = true;
    return ok;
}

static bool is_descendant_of(const ce_scene *scene, ce_entity node, ce_entity ancestor)
{
    for (int depth = 0; depth < 64; ++depth) {
        ce_entity parent = ce_scene_get_parent(scene, node);
        if (parent.id == 0)
            return false;
        if (same_entity(parent, ancestor))
            return true;
        node = parent;
    }
    return false;
}

/* Reparents only the primary selection, preserving the rest of the selection. */
static bool reparent_primary_to(Editor *ed, ce_entity parent)
{
    ce_entity sel = selected_entity(ed);
    if (sel.id == 0)
        return false;
    ce_entity saved[CE_WORKSHOP_SELECTION_MAX];
    int n = ce_workshop_selection(ed->workshop, saved, CE_WORKSHOP_SELECTION_MAX);
    bool ok = ce_workshop_select(ed->workshop, sel) &&
              ce_workshop_set_parent(ed->workshop, parent);
    restore_selection(ed->workshop, saved, n);
    if (ok) {
        ed->dirty = true;
        reset_selection_sync(ed);
    }
    return ok;
}

static void console_add(Editor *ed, int level, const char *text)
{
    if (ed == NULL || text == NULL)
        return;
    LogLine line;
    line.text = text;
    line.level = level;
    ed->logs.push_back(line);
    if (ed->logs.size() > 600)
        ed->logs.erase(ed->logs.begin(),
                       ed->logs.begin() + (long)(ed->logs.size() - 600));
    ed->console_scroll = true;
}

static void console_log(Editor *ed, int level, const char *fmt, ...)
{
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    console_add(ed, level, buffer);
}

/* Engine log hook: forwards messages to the console and keeps the terminal
 * output that headless runs rely on. */
static void on_engine_log(ce_log_level level, const char *message, void *user)
{
    Editor *ed = (Editor *)user;
    console_add(ed, (int)level, message);
    const char *tag = level == CE_LOG_WARN ? "warn" : level == CE_LOG_ERROR ? "error" : "info";
    FILE *stream = level == CE_LOG_INFO ? stdout : stderr;
    fprintf(stream, "[cardboard:%s] %s\n", tag, message);
    fflush(stream);
}

static bool material_equal(const ce_material &a, const ce_material &b)
{
    return memcmp(&a, &b, sizeof(ce_material)) == 0;
}

static int material_preset_index(const Editor *ed, const ce_material &m)
{
    for (size_t i = 0; i < ed->materials.size(); ++i) {
        if (material_equal(ed->materials[i].material, m))
            return (int)i;
    }
    return -1;
}

static const ce_material *find_preset(const Editor *ed, const char *name)
{
    for (size_t i = 0; i < ed->materials.size(); ++i) {
        if (strcmp(ed->materials[i].name, name) == 0)
            return &ed->materials[i].material;
    }
    return NULL;
}

static const char *texture_name(const Editor *ed, const ce_texture *texture)
{
    if (texture == NULL)
        return "None";
    for (size_t i = 0; i < ed->textures.size(); ++i) {
        if (ed->textures[i].texture == texture)
            return ed->textures[i].name;
    }
    return "External";
}

static const char *mesh_name(const Editor *ed, const ce_mesh *mesh)
{
    if (mesh == NULL)
        return "None";
    for (size_t i = 0; i < ed->meshes.size(); ++i) {
        if (ed->meshes[i].mesh == mesh)
            return ed->meshes[i].name;
    }
    return "Custom";
}

static ce_v3 to_v3(const float v[3])
{
    return ce_v3_make(v[0], v[1], v[2]);
}
static void from_v3(const ce_v3 &v, float out[3])
{
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}

static void orbit_to_camera(const Editor *ed, float aspect, ce_camera *camera)
{
    float yaw = ed->orbit_yaw * CE_DEG_TO_RAD;
    float pitch = ed->orbit_pitch * CE_DEG_TO_RAD;
    float horizontal = ed->orbit_distance * cosf(pitch);
    ce_v3 offset = ce_v3_make(sinf(yaw) * horizontal, sinf(pitch) * ed->orbit_distance,
                              cosf(yaw) * horizontal);
    *camera = ce_camera_create(ce_v3_add(ed->orbit_target, offset), ed->orbit_target, aspect);
    camera->fov_y_degrees = ce_clampf(ed->env.fov, 20.0f, 100.0f);
    camera->near_z = 0.05f;
    camera->far_z = 300.0f;
}

/* Applies the World tab settings to the renderer. Setters are cheap field
 * stores, so running this every frame keeps the renderer in sync with sliders
 * and lets presets change several values at once. */
static void apply_env(Editor *ed)
{
    if (ed->renderer == NULL)
        return;
    ce_renderer *r = ed->renderer;
    const EnvState &e = ed->env;
    ce_renderer_set_sun(r, e.sun_dir, ce_color_rgb(e.sun_color.x, e.sun_color.y, e.sun_color.z),
                        e.sun_intensity);
    ce_renderer_set_ambient(r, ce_color_rgb(e.ambient_sky.x, e.ambient_sky.y, e.ambient_sky.z),
                            ce_color_rgb(e.ambient_ground.x, e.ambient_ground.y,
                                         e.ambient_ground.z));
    ce_renderer_set_fog(r, ce_color_rgb(e.fog_color.x, e.fog_color.y, e.fog_color.z),
                        e.fog_density);
    ce_renderer_set_height_fog(r, e.height_fog_height, e.height_fog_falloff);
    ce_renderer_set_backdrop(r, ce_color_rgb(e.backdrop_top.x, e.backdrop_top.y, e.backdrop_top.z),
                             ce_color_rgb(e.backdrop_horizon.x, e.backdrop_horizon.y,
                                          e.backdrop_horizon.z));
    ce_renderer_set_shadows_enabled(r, ed->shadows_enabled);
    ce_renderer_set_post_process_enabled(r, ed->post_enabled);
    ce_renderer_set_msaa_samples(r, e.msaa);
    ce_renderer_set_exposure(r, e.exposure);
    ce_renderer_set_color_grade(r, e.contrast, e.saturation);
    ce_renderer_set_tone_mapping(r, (ce_tone_mapping)e.tone_mapping);
    ce_renderer_set_post_fx(r, &e.post_fx);
    ce_renderer_set_bloom(r, &e.bloom);
    ce_renderer_set_bloom_enabled(r, e.bloom_enabled);
    ce_renderer_set_ssao(r, &e.ssao);
    ce_renderer_set_ssao_enabled(r, e.ssao_enabled);
    ce_renderer_set_gi_enabled(r, e.gi_enabled);
    ce_renderer_set_gi_strength(r, e.gi_strength);
    ce_renderer_set_shadow_softness(r, e.shadow_softness);
    {
        ce_shadow_settings shadow = e.shadow;
        shadow.softness = e.shadow_softness;
        ce_renderer_set_shadow_settings(r, &shadow);
    }
    ce_renderer_set_taa(r, &e.taa);
    ce_renderer_set_raytracing_enabled(r, e.ray_tracing);
    ce_renderer_set_clouds(r, &e.clouds);
    ce_renderer_set_clouds_enabled(r, e.clouds_enabled);
    ce_renderer_set_cirrus(r, &e.cirrus);
    ce_renderer_set_cirrus_enabled(r, e.cirrus_enabled);
    ce_renderer_set_cloud_temporal(r, &e.cloud_temporal);
    ce_renderer_set_light_shafts(r, &e.light_shafts);
    if (e.tod_enabled)
        ce_renderer_set_time_of_day(r, &e.tod);
}

static void camera_preset(Editor *ed, int preset)
{
    ed->focus_active = false;
    switch (preset) {
    case 0: /* Front */
        ed->orbit_yaw = 0.0f;
        ed->orbit_pitch = 0.0f;
        break;
    case 1: /* Back */
        ed->orbit_yaw = 180.0f;
        ed->orbit_pitch = 0.0f;
        break;
    case 2: /* Left */
        ed->orbit_yaw = -90.0f;
        ed->orbit_pitch = 0.0f;
        break;
    case 3: /* Right */
        ed->orbit_yaw = 90.0f;
        ed->orbit_pitch = 0.0f;
        break;
    case 4: /* Top */
        ed->orbit_yaw = 36.0f;
        ed->orbit_pitch = 88.0f;
        break;
    default: /* Reset */
        ed->orbit_target = ce_v3_make(0.0f, 0.85f, 0.0f);
        ed->orbit_yaw = 36.0f;
        ed->orbit_pitch = 20.0f;
        ed->orbit_distance = 8.8f;
        break;
    }
}

static void lighting_preset(Editor *ed, int preset)
{
    EnvState &e = ed->env;
    switch (preset) {
    case 0: /* Studio */
        e.sun_dir = ce_v3_make(0.42f, 0.72f, 0.52f);
        e.sun_color = ce_v3_make(1.0f, 0.90f, 0.78f);
        e.sun_intensity = 1.22f;
        e.ambient_sky = ce_v3_make(0.38f, 0.44f, 0.54f);
        e.ambient_ground = ce_v3_make(0.17f, 0.15f, 0.13f);
        e.fog_color = ce_v3_make(0.105f, 0.108f, 0.118f);
        e.fog_density = 0.020f;
        e.backdrop_top = ce_v3_make(0.050f, 0.062f, 0.082f);
        e.backdrop_horizon = ce_v3_make(0.150f, 0.145f, 0.150f);
        break;
    case 1: /* Noon */
        e.sun_dir = ce_v3_make(0.15f, 0.95f, 0.25f);
        e.sun_color = ce_v3_make(1.0f, 0.97f, 0.92f);
        e.sun_intensity = 1.45f;
        e.ambient_sky = ce_v3_make(0.48f, 0.55f, 0.66f);
        e.ambient_ground = ce_v3_make(0.22f, 0.21f, 0.19f);
        e.fog_color = ce_v3_make(0.16f, 0.18f, 0.21f);
        e.fog_density = 0.014f;
        e.backdrop_top = ce_v3_make(0.09f, 0.15f, 0.27f);
        e.backdrop_horizon = ce_v3_make(0.36f, 0.42f, 0.48f);
        break;
    case 2: /* Golden hour */
        e.sun_dir = ce_v3_make(0.65f, 0.38f, 0.35f);
        e.sun_color = ce_v3_make(1.0f, 0.78f, 0.50f);
        e.sun_intensity = 1.50f;
        e.ambient_sky = ce_v3_make(0.42f, 0.40f, 0.46f);
        e.ambient_ground = ce_v3_make(0.20f, 0.15f, 0.11f);
        e.fog_color = ce_v3_make(0.20f, 0.16f, 0.13f);
        e.fog_density = 0.028f;
        e.backdrop_top = ce_v3_make(0.10f, 0.12f, 0.20f);
        e.backdrop_horizon = ce_v3_make(0.42f, 0.30f, 0.22f);
        break;
    case 3: /* Sunset */
        e.sun_dir = ce_v3_make(0.85f, 0.16f, 0.10f);
        e.sun_color = ce_v3_make(1.0f, 0.52f, 0.26f);
        e.sun_intensity = 1.45f;
        e.ambient_sky = ce_v3_make(0.34f, 0.28f, 0.40f);
        e.ambient_ground = ce_v3_make(0.14f, 0.10f, 0.09f);
        e.fog_color = ce_v3_make(0.26f, 0.16f, 0.14f);
        e.fog_density = 0.034f;
        e.backdrop_top = ce_v3_make(0.08f, 0.07f, 0.17f);
        e.backdrop_horizon = ce_v3_make(0.58f, 0.28f, 0.16f);
        break;
    case 4: /* Night */
        e.sun_dir = ce_v3_make(-0.30f, 0.78f, -0.35f);
        e.sun_color = ce_v3_make(0.62f, 0.72f, 1.0f);
        e.sun_intensity = 0.35f;
        e.ambient_sky = ce_v3_make(0.10f, 0.13f, 0.24f);
        e.ambient_ground = ce_v3_make(0.035f, 0.04f, 0.06f);
        e.fog_color = ce_v3_make(0.03f, 0.04f, 0.07f);
        e.fog_density = 0.030f;
        e.backdrop_top = ce_v3_make(0.010f, 0.014f, 0.035f);
        e.backdrop_horizon = ce_v3_make(0.045f, 0.055f, 0.095f);
        break;
    default: /* Overcast */
        e.sun_dir = ce_v3_make(0.20f, 0.86f, 0.30f);
        e.sun_color = ce_v3_make(0.90f, 0.92f, 0.96f);
        e.sun_intensity = 0.65f;
        e.ambient_sky = ce_v3_make(0.52f, 0.55f, 0.60f);
        e.ambient_ground = ce_v3_make(0.24f, 0.24f, 0.24f);
        e.fog_color = ce_v3_make(0.22f, 0.23f, 0.25f);
        e.fog_density = 0.045f;
        e.backdrop_top = ce_v3_make(0.22f, 0.24f, 0.27f);
        e.backdrop_horizon = ce_v3_make(0.36f, 0.38f, 0.40f);
        break;
    }
}

static void reset_env(Editor *ed)
{
    ed->env = EnvState();
    ed->shadows_enabled = true;
    ed->post_enabled = true;
    toast(ed, false, "Environment reset");
}

static void apply_snap(Editor *ed)
{
    ce_workshop_set_snap(ed->workshop, ed->snap_enabled, ed->snap_move, ed->snap_rotate,
                         ed->snap_scale);
}

static void request_right_tab(Editor *ed, int tab)
{
    ed->right_tab = tab;
    ed->right_tab_request = tab;
}

static bool project_point(const ce_camera *camera, ce_v3 world, float width, float height,
                          ImVec2 *out)
{
    float nx = 0.0f, ny = 0.0f, depth = 0.0f;
    if (!ce_camera_project(camera, world, &nx, &ny, &depth))
        return false;
    if (depth < -1.0f || depth > 1.0f)
        return false;
    out->x = (nx * 0.5f + 0.5f) * width;
    out->y = (1.0f - (ny * 0.5f + 0.5f)) * height;
    return true;
}

static float dist_point_segment(ImVec2 p, ImVec2 a, ImVec2 b)
{
    float vx = b.x - a.x, vy = b.y - a.y;
    float wx = p.x - a.x, wy = p.y - a.y;
    float len2 = vx * vx + vy * vy;
    float t = len2 > 1e-6f ? (wx * vx + wy * vy) / len2 : 0.0f;
    t = ce_clampf(t, 0.0f, 1.0f);
    float dx = p.x - (a.x + vx * t), dy = p.y - (a.y + vy * t);
    return sqrtf(dx * dx + dy * dy);
}

/* ------------------------------------------------------------------------- */
/* Theme and fonts                                                           */
/* ------------------------------------------------------------------------- */

static void apply_theme(ImFont *font_small)
{
    ImGuiStyle &s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(12.0f, 11.0f);
    s.FramePadding = ImVec2(9.0f, 5.0f);
    s.ItemSpacing = ImVec2(8.0f, 6.0f);
    s.ItemInnerSpacing = ImVec2(6.0f, 5.0f);
    s.CellPadding = ImVec2(6.0f, 4.0f);
    s.ScrollbarSize = 9.0f;
    s.GrabMinSize = 10.0f;
    s.WindowBorderSize = 1.0f;
    s.ChildBorderSize = 1.0f;
    s.PopupBorderSize = 1.0f;
    s.FrameBorderSize = 0.0f;
    s.WindowRounding = 0.0f;
    s.ChildRounding = 6.0f;
    s.FrameRounding = 5.0f;
    s.PopupRounding = 8.0f;
    s.ScrollbarRounding = 6.0f;
    s.GrabRounding = 5.0f;
    s.TabRounding = 6.0f;
    s.DisabledAlpha = 0.40f;

    ImVec4 *c = s.Colors;
    c[ImGuiCol_Text] = pal::text;
    c[ImGuiCol_TextDisabled] = pal::faint;
    c[ImGuiCol_WindowBg] = pal::panel;
    c[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_PopupBg] = ImVec4(0.085f, 0.091f, 0.104f, 0.985f);
    c[ImGuiCol_Border] = pal::line;
    c[ImGuiCol_BorderShadow] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_FrameBg] = ImVec4(0.132f, 0.143f, 0.164f, 1.0f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.172f, 0.184f, 0.208f, 1.0f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.212f, 0.220f, 0.242f, 1.0f);
    c[ImGuiCol_TitleBg] = ImVec4(0.08f, 0.086f, 0.098f, 1.0f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.11f, 0.117f, 0.132f, 1.0f);
    c[ImGuiCol_TitleBgCollapsed] = ImVec4(0.08f, 0.086f, 0.098f, 1.0f);
    c[ImGuiCol_MenuBarBg] = ImVec4(0.080f, 0.087f, 0.100f, 1.0f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.24f, 0.25f, 0.285f, 1.0f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.32f, 0.33f, 0.37f, 1.0f);
    c[ImGuiCol_ScrollbarGrabActive] = pal::accent;
    c[ImGuiCol_CheckMark] = pal::accent;
    c[ImGuiCol_SliderGrab] = ImVec4(0.78f, 0.54f, 0.24f, 1.0f);
    c[ImGuiCol_SliderGrabActive] = pal::accent;
    c[ImGuiCol_Button] = ImVec4(0.145f, 0.156f, 0.178f, 1.0f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.202f, 0.214f, 0.240f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.255f, 0.258f, 0.256f, 1.0f);
    c[ImGuiCol_Header] = ImVec4(0.953f, 0.663f, 0.286f, 0.17f);
    c[ImGuiCol_HeaderHovered] = ImVec4(1.0f, 1.0f, 1.0f, 0.045f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.953f, 0.663f, 0.286f, 0.26f);
    c[ImGuiCol_Separator] = pal::line;
    c[ImGuiCol_SeparatorHovered] = pal::accent;
    c[ImGuiCol_SeparatorActive] = pal::accent;
    c[ImGuiCol_ResizeGrip] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_ResizeGripHovered] = pal::accent;
    c[ImGuiCol_ResizeGripActive] = pal::accent;
    c[ImGuiCol_Tab] = ImVec4(0.13f, 0.14f, 0.158f, 1.0f);
    c[ImGuiCol_TabHovered] = ImVec4(0.20f, 0.21f, 0.235f, 1.0f);
    c[ImGuiCol_TabSelected] = ImVec4(0.16f, 0.17f, 0.192f, 1.0f);
    c[ImGuiCol_TabSelectedOverline] = pal::accent;
    c[ImGuiCol_TabDimmed] = ImVec4(0.11f, 0.12f, 0.136f, 1.0f);
    c[ImGuiCol_TabDimmedSelected] = ImVec4(0.145f, 0.156f, 0.178f, 1.0f);
    c[ImGuiCol_TabUnfocused] = ImVec4(0.11f, 0.12f, 0.136f, 1.0f);
    c[ImGuiCol_TabUnfocusedActive] = ImVec4(0.145f, 0.156f, 0.178f, 1.0f);
    c[ImGuiCol_TableHeaderBg] = ImVec4(0.12f, 0.128f, 0.145f, 1.0f);
    c[ImGuiCol_TableBorderStrong] = pal::line;
    c[ImGuiCol_TableBorderLight] = ImVec4(0.16f, 0.17f, 0.19f, 1.0f);
    c[ImGuiCol_TableRowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TableRowBgAlt] = ImVec4(1.0f, 1.0f, 1.0f, 0.022f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(0.945f, 0.640f, 0.240f, 0.32f);
    c[ImGuiCol_DragDropTarget] = pal::accent;
    c[ImGuiCol_NavCursor] = pal::accent;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.02f, 0.022f, 0.026f, 0.62f);
    c[ImGuiCol_PlotHistogram] = pal::accent;
    (void)font_small;
}

static ImFont *load_font(float size_px, const char *const *paths, int path_count)
{
    for (int i = 0; i < path_count; ++i) {
        if (paths[i] == NULL)
            continue;
        struct stat st;
        if (stat(paths[i], &st) != 0)
            continue;
        ImFont *font = ImGui::GetIO().Fonts->AddFontFromFileTTF(paths[i], size_px);
        if (font != NULL)
            return font;
    }
    return NULL;
}

static void load_fonts(Editor *ed)
{
    static const char *regular_paths[] = {
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
    };
    static const char *bold_paths[] = {
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
    };
    ImFont *fallback = ImGui::GetIO().Fonts->AddFontDefault();
    ed->font_ui = load_font(15.5f, regular_paths, CE_ARRAY_COUNT(regular_paths));
    if (ed->font_ui == NULL)
        ed->font_ui = fallback;
    ed->font_bold = load_font(15.5f, bold_paths, CE_ARRAY_COUNT(bold_paths));
    if (ed->font_bold == NULL)
        ed->font_bold = ed->font_ui;
    ed->font_small = load_font(12.5f, regular_paths, CE_ARRAY_COUNT(regular_paths));
    if (ed->font_small == NULL)
        ed->font_small = ed->font_ui;
}

/* ------------------------------------------------------------------------- */
/* Assets, starter scene and scene commands                                  */
/* ------------------------------------------------------------------------- */

static ce_mesh *register_mesh(Editor *ed, const char *name, ce_mesh *mesh)
{
    if (mesh == NULL)
        return NULL;
    ed->meshes.push_back(MeshEntry{name, mesh});
    ce_resource_registry_bind_mesh(ed->registry, name, mesh);
    return mesh;
}

static ce_texture *register_texture(Editor *ed, const char *name, ce_texture *texture)
{
    if (texture == NULL)
        return NULL;
    ed->textures.push_back(TextureEntry{name, texture});
    ce_resource_registry_bind_texture(ed->registry, name, texture);
    return texture;
}

static void register_material(Editor *ed, const char *name, const ce_material &material)
{
    ed->materials.push_back(MaterialEntry{name, material});
    ce_resource_registry_bind_material(ed->registry, name, &material);
}

static bool material_preset_exists(const Editor *ed, const char *name)
{
    for (size_t i = 0; i < ed->materials.size(); ++i) {
        if (strcmp(ed->materials[i].name, name) == 0)
            return true;
    }
    return false;
}

/* Creates or updates a named material preset. Custom names are copied into a
 * stable pool because MaterialEntry stores a plain pointer. */
static bool register_or_update_material(Editor *ed, const char *name, const ce_material &material)
{
    if (name == NULL || name[0] == '\0')
        return false;
    for (size_t i = 0; i < ed->materials.size(); ++i) {
        if (strcmp(ed->materials[i].name, name) == 0) {
            ed->materials[i].material = material;
            return ce_resource_registry_bind_material(ed->registry, ed->materials[i].name,
                                                      &ed->materials[i].material);
        }
    }
    if (strlen(name) > 40 || ed->owned_preset_count >= 32)
        return false;
    char *slot = ed->owned_preset_names[ed->owned_preset_count];
    snprintf(slot, 48, "%s", name);
    if (!ce_resource_registry_bind_material(ed->registry, slot, &material))
        return false;
    ++ed->owned_preset_count;
    ed->materials.push_back(MaterialEntry{slot, material});
    return true;
}

/* ------------------------------------------------------------------------- */
/* Simulation: physics bodies, particle emitters, animation and assets       */
/* ------------------------------------------------------------------------- */

static bool resource_name_taken(const Editor *ed, const char *name);

static ce_entity resolve_entity_ref(Editor *ed, ce_entity *slot, const char *name)
{
    if (slot->id != 0 && ce_scene_alive(ed->scene, *slot))
        return *slot;
    ce_entity found = CE_ENTITY_INVALID;
    if (name != NULL && name[0] != '\0')
        found = ce_scene_find(ed->scene, name);
    *slot = found;
    return found;
}

/* --- Physics bodies ------------------------------------------------------ */

static int body_index_for(Editor *ed, ce_entity e)
{
    for (size_t i = 0; i < ed->bodies.size(); ++i) {
        if (ed->bodies[i].entity.id == e.id &&
            ed->bodies[i].entity.generation == e.generation)
            return (int)i;
    }
    return -1;
}

static PhysicsBodyDef *body_for(Editor *ed, ce_entity e)
{
    int i = body_index_for(ed, e);
    return i >= 0 ? &ed->bodies[(size_t)i] : NULL;
}

static void physics_sync_world(Editor *ed)
{
    if (ed->physics == NULL)
        return;
    ce_physics_set_gravity(ed->physics, ed->physics_gravity);
    ce_physics_set_ground(ed->physics, ed->physics_ground_enabled, ed->physics_ground_y);
}

static void physics_rebuild(Editor *ed)
{
    if (ed->physics != NULL)
        ce_physics_destroy(ed->physics);
    ed->physics = ce_physics_create();
    if (ed->physics == NULL)
        return;
    physics_sync_world(ed);
    for (size_t i = 0; i < ed->bodies.size(); ++i) {
        PhysicsBodyDef &b = ed->bodies[i];
        b.handle = -1;
        ce_entity e = resolve_entity_ref(ed, &b.entity, b.entity_name);
        if (e.id == 0)
            continue;
        ce_physics_body_desc d = b.desc;
        d.position = ce_scene_world_position(ed->scene, e);
        d.entity = e;
        b.desc.entity = e;
        b.desc.position = d.position;
        b.handle = ce_physics_add_body(ed->physics, &d);
    }
}

static bool body_add(Editor *ed, ce_entity e, ce_body_shape shape, float mass)
{
    if (e.id == 0 || !ce_scene_alive(ed->scene, e))
        return false;
    if (body_for(ed, e) != NULL)
        return false;
    PhysicsBodyDef def;
    def.entity = e;
    copy_text(def.entity_name, sizeof(def.entity_name), ce_scene_get_name(ed->scene, e));
    def.desc = ce_physics_body_desc_default();
    def.desc.shape = shape;
    def.desc.mass = mass;

    /* Fit the collider to the entity's scaled local bounds. */
    ce_aabb bounds;
    ce_v3 half = ce_v3_make(0.5f, 0.5f, 0.5f);
    if (ce_scene_entity_bounds(ed->scene, e, false, &bounds)) {
        ce_v3 scale = ce_scene_get_local_scale(ed->scene, e);
        half.x = fabsf((bounds.max.x - bounds.min.x) * 0.5f * scale.x);
        half.y = fabsf((bounds.max.y - bounds.min.y) * 0.5f * scale.y);
        half.z = fabsf((bounds.max.z - bounds.min.z) * 0.5f * scale.z);
        if (half.x < 0.05f) half.x = 0.05f;
        if (half.y < 0.05f) half.y = 0.05f;
        if (half.z < 0.05f) half.z = 0.05f;
    }
    def.desc.half_extents = half;
    def.desc.radius = fmaxf(half.x, half.z);
    ed->bodies.push_back(def);
    if (ed->sim_state == SIM_STOPPED)
        physics_rebuild(ed);
    return true;
}

static bool body_remove(Editor *ed, ce_entity e)
{
    int idx = body_index_for(ed, e);
    if (idx < 0)
        return false;
    if (ed->physics != NULL && ed->bodies[(size_t)idx].handle >= 0) {
        ce_physics_remove_body(ed->physics, ed->bodies[(size_t)idx].handle);
    }
    ed->bodies.erase(ed->bodies.begin() + idx);
    if (ed->sim_state == SIM_STOPPED)
        physics_rebuild(ed);
    return true;
}

/* --- Particle emitters --------------------------------------------------- */

static EmitterDef *emitter_for(Editor *ed, ce_entity e)
{
    for (size_t i = 0; i < ed->emitters.size(); ++i) {
        if (ed->emitters[i].entity.id == e.id &&
            ed->emitters[i].entity.generation == e.generation)
            return &ed->emitters[i];
    }
    return NULL;
}

static void emitter_apply_preset(EmitterDef *em, int preset)
{
    ce_particle_desc d = ce_particle_desc_default();
    d.position = ce_v3_make(0.0f, 0.0f, 0.0f);
    em->preset = preset;
    em->burst_fired = false;
    em->accum = 0.0f;
    switch (preset) {
    case 1: /* Sparks - one-shot radial burst */
        d.velocity_min = ce_v3_make(-2.2f, 0.0f, 0.0f);
        d.velocity_max = ce_v3_make(4.5f, 0.0f, 0.0f);
        d.radial = true;
        d.life_min = 0.35f;
        d.life_max = 0.85f;
        d.size_start = 0.075f;
        d.size_end = 0.01f;
        d.color_start = ce_color_make(1.0f, 0.80f, 0.35f, 1.0f);
        d.color_end = ce_color_make(1.0f, 0.22f, 0.05f, 0.0f);
        d.gravity = ce_v3_make(0.0f, -9.8f, 0.0f);
        d.drag = 0.4f;
        em->burst = true;
        em->burst_count = 48;
        em->rate = 0.0f;
        break;
    case 2: /* Smoke - slow buoyant stream */
        d.velocity_min = ce_v3_make(-0.22f, 0.45f, -0.22f);
        d.velocity_max = ce_v3_make(0.22f, 1.0f, 0.22f);
        d.life_min = 2.2f;
        d.life_max = 3.6f;
        d.size_start = 0.16f;
        d.size_end = 0.8f;
        d.color_start = ce_color_make(0.42f, 0.42f, 0.44f, 0.55f);
        d.color_end = ce_color_make(0.22f, 0.22f, 0.24f, 0.0f);
        d.gravity = ce_v3_make(0.0f, 0.35f, 0.0f);
        d.drag = 0.5f;
        em->burst = false;
        em->rate = 14.0f;
        em->burst_count = 14;
        break;
    case 3: /* Fire - fast hot stream */
        d.velocity_min = ce_v3_make(-0.14f, 0.9f, -0.14f);
        d.velocity_max = ce_v3_make(0.14f, 1.8f, 0.14f);
        d.life_min = 0.35f;
        d.life_max = 0.75f;
        d.size_start = 0.17f;
        d.size_end = 0.02f;
        d.color_start = ce_color_make(1.0f, 0.74f, 0.26f, 1.0f);
        d.color_end = ce_color_make(0.85f, 0.12f, 0.02f, 0.0f);
        d.gravity = ce_v3_make(0.0f, 0.8f, 0.0f);
        d.drag = 0.6f;
        em->burst = false;
        em->rate = 44.0f;
        em->burst_count = 24;
        break;
    default: /* Dust - gentle drifting puffs */
        d.velocity_min = ce_v3_make(-0.28f, 0.08f, -0.28f);
        d.velocity_max = ce_v3_make(0.28f, 0.48f, 0.28f);
        d.life_min = 1.2f;
        d.life_max = 2.2f;
        d.size_start = 0.06f;
        d.size_end = 0.20f;
        d.color_start = ce_color_make(0.78f, 0.71f, 0.60f, 0.55f);
        d.color_end = ce_color_make(0.62f, 0.57f, 0.50f, 0.0f);
        d.gravity = ce_v3_make(0.0f, -0.12f, 0.0f);
        d.drag = 0.8f;
        em->burst = false;
        em->rate = 18.0f;
        em->burst_count = 30;
        em->preset = 0;
        break;
    }
    em->desc = d;
}

static bool emitter_add(Editor *ed, ce_entity e, int preset)
{
    if (e.id == 0 || !ce_scene_alive(ed->scene, e))
        return false;
    if (emitter_for(ed, e) != NULL)
        return false;
    EmitterDef def;
    def.entity = e;
    copy_text(def.entity_name, sizeof(def.entity_name), ce_scene_get_name(ed->scene, e));
    emitter_apply_preset(&def, preset);
    ed->emitters.push_back(def);
    return true;
}

static bool emitter_remove(Editor *ed, ce_entity e)
{
    for (size_t i = 0; i < ed->emitters.size(); ++i) {
        if (ed->emitters[i].entity.id == e.id &&
            ed->emitters[i].entity.generation == e.generation) {
            ed->emitters.erase(ed->emitters.begin() + (long)i);
            return true;
        }
    }
    return false;
}

static void emitter_emit(Editor *ed, EmitterDef &em, int count)
{
    if (ed->particles == NULL || count <= 0)
        return;
    ce_entity e = resolve_entity_ref(ed, &em.entity, em.entity_name);
    ce_v3 base = e.id != 0 ? ce_scene_world_position(ed->scene, e) : ce_v3_make(0, 0, 0);
    ce_particle_desc d = em.desc;
    d.position = ce_v3_add(base, em.desc.position);
    ce_particles_emit(ed->particles, &d, count);
}

/* --- Animation clips and players ----------------------------------------- */

static int anim_clip_find(Editor *ed, const char *name)
{
    for (size_t i = 0; i < ed->clips.size(); ++i) {
        if (strcmp(ed->clips[i].name, name) == 0)
            return (int)i;
    }
    return -1;
}

static void anim_clip_rebuild(Editor *ed, int index)
{
    if (index < 0 || (size_t)index >= ed->clips.size())
        return;
    AnimClipDef &c = ed->clips[(size_t)index];
    ce_anim_clip *clip = ce_anim_clip_create(c.name);
    if (clip == NULL)
        return;
    for (size_t t = 0; t < c.tracks.size(); ++t) {
        AnimTrackDef &tr = c.tracks[t];
        int ti = ce_anim_clip_add_track(clip, tr.channel, tr.interp);
        if (ti < 0)
            continue;
        for (size_t k = 0; k < tr.keys.size(); ++k)
            ce_anim_clip_add_key(clip, ti, tr.keys[k].time, tr.keys[k].value);
    }
    float duration = ce_anim_clip_duration(clip);
    c.duration = duration > 0.0f ? duration : 2.0f;
    ce_anim_clip *old = c.clip;
    c.clip = clip;
    ce_resource_registry_bind_anim_clip(ed->registry, c.name, clip);
    for (size_t i = 0; i < ed->anim_players.size(); ++i) {
        AnimPlayerEntry &ap = ed->anim_players[i];
        if (ap.clip_index == index && ap.player.clip == old)
            ap.player.clip = clip;
    }
    if (old != NULL)
        ce_anim_clip_destroy(old);
}

static int anim_clip_add(Editor *ed, const char *name)
{
    char base[48];
    copy_text(base, sizeof(base), (name != NULL && name[0] != '\0') ? name : "Clip");
    char unique[48];
    copy_text(unique, sizeof(unique), base);
    if (anim_clip_find(ed, unique) >= 0 || resource_name_taken(ed, unique)) {
        for (int i = 2; i < 1000; ++i) {
            snprintf(unique, sizeof(unique), "%s %d", base, i);
            if (anim_clip_find(ed, unique) < 0 && !resource_name_taken(ed, unique))
                break;
        }
    }
    AnimClipDef c;
    copy_text(c.name, sizeof(c.name), unique);
    c.duration = 2.0f;
    ed->clips.push_back(c);
    int idx = (int)ed->clips.size() - 1;
    anim_clip_rebuild(ed, idx);
    ed->selected_clip = idx;
    ed->selected_track = 0;
    return idx;
}

static void anim_clip_remove(Editor *ed, int index)
{
    if (index < 0 || (size_t)index >= ed->clips.size())
        return;
    AnimClipDef &c = ed->clips[(size_t)index];
    ce_resource_registry_unbind(ed->registry, c.name);
    if (c.clip != NULL)
        ce_anim_clip_destroy(c.clip);
    /* Drop players bound to the removed clip and shift later clip indices. */
    for (size_t i = 0; i < ed->anim_players.size();) {
        if (ed->anim_players[i].clip_index == index) {
            ed->anim_players.erase(ed->anim_players.begin() + (long)i);
        } else {
            if (ed->anim_players[i].clip_index > index)
                --ed->anim_players[i].clip_index;
            ++i;
        }
    }
    ed->clips.erase(ed->clips.begin() + index);
    if (ed->selected_clip >= (int)ed->clips.size())
        ed->selected_clip = (int)ed->clips.size() - 1;
    if (ed->selected_clip < 0)
        ed->selected_clip = 0;
    ed->selected_track = 0;
}

static int anim_player_find(Editor *ed, ce_entity e)
{
    for (size_t i = 0; i < ed->anim_players.size(); ++i) {
        if (ed->anim_players[i].entity.id == e.id &&
            ed->anim_players[i].entity.generation == e.generation)
            return (int)i;
    }
    return -1;
}

static bool anim_player_bind(Editor *ed, ce_entity e, int clip_index)
{
    if (e.id == 0 || !ce_scene_alive(ed->scene, e))
        return false;
    if (clip_index < 0 || (size_t)clip_index >= ed->clips.size())
        return false;
    ce_anim_clip *clip = ed->clips[(size_t)clip_index].clip;
    int existing = anim_player_find(ed, e);
    if (existing >= 0) {
        AnimPlayerEntry &ap = ed->anim_players[(size_t)existing];
        ap.clip_index = clip_index;
        ap.player.clip = clip;
        ap.player.entity = e;
        ce_anim_player_stop(&ap.player);
        return true;
    }
    AnimPlayerEntry ap;
    memset(&ap.player, 0, sizeof(ap.player));
    ap.entity = e;
    copy_text(ap.entity_name, sizeof(ap.entity_name), ce_scene_get_name(ed->scene, e));
    ap.clip_index = clip_index;
    ce_anim_player_init(&ap.player, clip);
    ap.player.entity = e;
    ap.player.loop = true;
    ed->anim_players.push_back(ap);
    return true;
}

static bool anim_player_unbind(Editor *ed, ce_entity e)
{
    int idx = anim_player_find(ed, e);
    if (idx < 0)
        return false;
    ed->anim_players.erase(ed->anim_players.begin() + idx);
    return true;
}

/* --- Simulation control -------------------------------------------------- */

static void sim_remap_refs(Editor *ed)
{
    for (size_t i = 0; i < ed->bodies.size(); ++i) {
        PhysicsBodyDef &b = ed->bodies[i];
        b.entity = resolve_entity_ref(ed, &b.entity, b.entity_name);
    }
    for (size_t i = 0; i < ed->emitters.size(); ++i) {
        EmitterDef &em = ed->emitters[i];
        em.entity = resolve_entity_ref(ed, &em.entity, em.entity_name);
    }
    for (size_t i = 0; i < ed->anim_players.size(); ++i) {
        AnimPlayerEntry &ap = ed->anim_players[i];
        ap.entity = resolve_entity_ref(ed, &ap.entity, ap.entity_name);
        if (ap.clip_index >= 0 && (size_t)ap.clip_index < ed->clips.size())
            ap.player.clip = ed->clips[(size_t)ap.clip_index].clip;
        ap.player.entity = ap.entity;
    }
}

static void sim_prune_refs(Editor *ed)
{
    for (size_t i = 0; i < ed->bodies.size();) {
        if (!ce_scene_alive(ed->scene, ed->bodies[i].entity)) {
            PhysicsBodyDef &b = ed->bodies[i];
            if (b.entity_name[0] != '\0') {
                ce_entity found = ce_scene_find(ed->scene, b.entity_name);
                if (found.id != 0) {
                    b.entity = found;
                    ++i;
                    continue;
                }
            }
            ed->bodies.erase(ed->bodies.begin() + (long)i);
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < ed->emitters.size();) {
        if (!ce_scene_alive(ed->scene, ed->emitters[i].entity)) {
            EmitterDef &em = ed->emitters[i];
            if (em.entity_name[0] != '\0') {
                ce_entity found = ce_scene_find(ed->scene, em.entity_name);
                if (found.id != 0) {
                    em.entity = found;
                    ++i;
                    continue;
                }
            }
            ed->emitters.erase(ed->emitters.begin() + (long)i);
        } else {
            ++i;
        }
    }
    for (size_t i = 0; i < ed->anim_players.size();) {
        if (!ce_scene_alive(ed->scene, ed->anim_players[i].entity)) {
            AnimPlayerEntry &ap = ed->anim_players[i];
            if (ap.entity_name[0] != '\0') {
                ce_entity found = ce_scene_find(ed->scene, ap.entity_name);
                if (found.id != 0) {
                    ap.entity = found;
                    ap.player.entity = found;
                    ++i;
                    continue;
                }
            }
            ed->anim_players.erase(ed->anim_players.begin() + (long)i);
        } else {
            ++i;
        }
    }
}

static void sim_advance(Editor *ed, float dt)
{
    if (ed->physics == NULL)
        physics_rebuild(ed);
    physics_sync_world(ed);

    for (size_t i = 0; i < ed->emitters.size(); ++i) {
        EmitterDef &em = ed->emitters[i];
        if (!em.enabled)
            continue;
        ce_entity e = resolve_entity_ref(ed, &em.entity, em.entity_name);
        if (e.id == 0)
            continue;
        if (em.burst) {
            if (!em.burst_fired) {
                emitter_emit(ed, em, em.burst_count);
                em.burst_fired = true;
            }
        } else if (em.rate > 0.0f) {
            em.accum += em.rate * dt;
            int count = (int)em.accum;
            if (count > 0) {
                emitter_emit(ed, em, count);
                em.accum -= (float)count;
                if (em.accum > 2.0f)
                    em.accum = 2.0f;
            }
        }
    }

    ce_scene_update(ed->scene, dt);
    ce_physics_update(ed->physics, ed->scene, dt);
    for (size_t i = 0; i < ed->anim_players.size(); ++i) {
        AnimPlayerEntry &ap = ed->anim_players[i];
        if (ap.entity.id != 0 && ce_scene_alive(ed->scene, ap.entity) &&
            ap.player.clip != NULL) {
            ap.player.entity = ap.entity;
            ce_anim_player_update(&ap.player, ed->scene, dt);
        }
    }
    if (ed->particles != NULL)
        ce_particles_update(ed->particles, dt);
    ed->sim_time += (double)dt;
}

static void sim_play(Editor *ed, bool quiet);

static void sim_step(Editor *ed, float dt)
{
    if (ed->sim_state == SIM_PLAYING)
        return;
    if (ed->sim_state == SIM_STOPPED) {
        sim_play(ed, true);
        if (ed->sim_state != SIM_PLAYING)
            return;
        ed->sim_state = SIM_PAUSED;
    }
    sim_advance(ed, dt);
    ed->sim_state = SIM_PAUSED;
    toast(ed, false, "Stepped one frame (paused)");
}

static void sim_play(Editor *ed, bool quiet = false)
{
    if (ed->sim_state == SIM_PLAYING)
        return;
    if (ed->sim_state == SIM_PAUSED) {
        ed->sim_state = SIM_PLAYING;
        if (!quiet)
            toast(ed, false, "Resumed");
        return;
    }
    sim_prune_refs(ed);
    char *json = ce_scene_to_json(ed->scene, ed->registry, NULL);
    if (json == NULL) {
        toast(ed, true, "Could not snapshot the scene for playback");
        return;
    }
    ed->sim_snapshot = json;
    free(json);
    ed->sim_time = 0.0;
    ed->sim_state = SIM_PLAYING;
    if (ed->particles != NULL)
        ce_particles_clear(ed->particles);
    physics_rebuild(ed);
    for (size_t i = 0; i < ed->emitters.size(); ++i) {
        ed->emitters[i].burst_fired = false;
        ed->emitters[i].accum = 0.0f;
    }
    for (size_t i = 0; i < ed->anim_players.size(); ++i) {
        AnimPlayerEntry &ap = ed->anim_players[i];
        if (ap.entity.id != 0 && ap.player.clip != NULL) {
            ap.player.entity = ap.entity;
            ap.player.time = 0.0f;
            ap.player.finished = false;
            ap.player.reverse = false;
            if (!ap.player.playing)
                ce_anim_player_resume(&ap.player);
            if (ap.player.speed == 0.0f)
                ap.player.speed = 1.0f;
        }
    }
    if (!quiet)
        toast(ed, false, "Playing - Stop restores the scene");
}

static void sim_pause(Editor *ed)
{
    if (ed->sim_state != SIM_PLAYING)
        return;
    ed->sim_state = SIM_PAUSED;
    toast(ed, false, "Paused");
}

static void sim_stop(Editor *ed, bool silent = false)
{
    if (ed->sim_state == SIM_STOPPED)
        return;
    bool restored = false;
    if (!ed->sim_snapshot.empty()) {
        if (ce_scene_from_json(ed->scene, ed->registry, ed->sim_snapshot.c_str()))
            restored = true;
    }
    ed->sim_snapshot.clear();
    ed->sim_state = SIM_STOPPED;
    ed->sim_time = 0.0;
    if (ed->particles != NULL)
        ce_particles_clear(ed->particles);
    for (size_t i = 0; i < ed->emitters.size(); ++i) {
        ed->emitters[i].burst_fired = false;
        ed->emitters[i].accum = 0.0f;
    }
    sim_remap_refs(ed);
    physics_rebuild(ed);
    for (size_t i = 0; i < ed->anim_players.size(); ++i)
        ce_anim_player_stop(&ed->anim_players[i].player);
    ce_workshop_clear_selection(ed->workshop);
    ce_entity first[1];
    if (ce_scene_list_entities(ed->scene, first, 1) == 1)
        ce_workshop_select(ed->workshop, first[0]);
    reset_selection_sync(ed);
    ed->gizmo_hover = -1;
    if (!silent)
        toast(ed, !restored, restored ? "Stopped - scene restored"
                                      : "Could not restore the pre-play scene");
}

/* Drops play state and runtime bindings before replacing the scene. */
static void sim_reset_for_new_scene(Editor *ed)
{
    ed->sim_state = SIM_STOPPED;
    ed->sim_snapshot.clear();
    ed->sim_time = 0.0;
    if (ed->particles != NULL)
        ce_particles_clear(ed->particles);
    ed->bodies.clear();
    ed->emitters.clear();
    ed->anim_players.clear();
    physics_rebuild(ed);
}

/* --- Assets: resource names, models, textures, prefabs ------------------- */

static const char *own_asset_name(Editor *ed, const char *name)
{
    ed->owned_asset_names.push_back(std::string(name));
    return ed->owned_asset_names.back().c_str();
}

static bool resource_name_taken(const Editor *ed, const char *name)
{
    if (name == NULL || name[0] == '\0')
        return true;
    const ce_resource_registry *reg = ed->registry;
    return ce_resource_registry_find_mesh(reg, name) != NULL ||
           ce_resource_registry_find_texture(reg, name) != NULL ||
           ce_resource_registry_find_material(reg, name) != NULL ||
           ce_resource_registry_find_anim_clip(reg, name) != NULL;
}

static void unique_resource_name(const Editor *ed, const char *base, char *out, size_t cap)
{
    copy_text(out, cap, base);
    if (out[0] == '\0')
        copy_text(out, cap, "resource");
    if (!resource_name_taken(ed, out))
        return;
    char stem[56];
    copy_text(stem, sizeof(stem), out);
    for (int i = 2; i < 1000; ++i) {
        snprintf(out, cap, "%s_%d", stem, i);
        if (!resource_name_taken(ed, out))
            return;
    }
}

static void file_stem(const char *path, char *out, size_t cap)
{
    copy_text(out, cap, base_name(path));
    char *dot = strrchr(out, '.');
    if (dot != NULL && dot != out)
        *dot = '\0';
    for (char *p = out; *p != '\0'; ++p) {
        if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-')
            *p = '_';
    }
    if (out[0] == '\0')
        copy_text(out, cap, "resource");
}

/* Returns the registry name bound to a texture pointer, or NULL. */
static const char *registry_texture_name(const ce_resource_registry *reg,
                                         const ce_texture *texture)
{
    if (texture == NULL)
        return NULL;
    int count = ce_resource_registry_count(reg);
    for (int i = 0; i < count; ++i) {
        if (ce_resource_registry_kind_at(reg, i) != CE_RESOURCE_TEXTURE)
            continue;
        const char *name = ce_resource_registry_name_at(reg, i);
        if (name != NULL && ce_resource_registry_find_texture(reg, name) == texture)
            return name;
    }
    return NULL;
}

static ce_texture *asset_import_texture(Editor *ed, const char *path)
{
    if (path == NULL || path[0] == '\0') {
        toast(ed, true, "Enter a texture path first");
        return NULL;
    }
    ce_texture *tex = ce_texture_load(path);
    if (tex == NULL) {
        toast(ed, true, "Could not load texture %s", base_name(path));
        return NULL;
    }
    char stem[56], uname[64];
    file_stem(path, stem, sizeof(stem));
    unique_resource_name(ed, stem, uname, sizeof(uname));
    const char *slot = own_asset_name(ed, uname);
    register_texture(ed, slot, tex);
    toast(ed, false, "Imported texture '%s'", uname);
    return tex;
}

static int model_find(Editor *ed, const char *name)
{
    for (size_t i = 0; i < ed->models.size(); ++i) {
        if (strcmp(ed->models[i].name, name) == 0)
            return (int)i;
    }
    return -1;
}

static ce_model *asset_import_model(Editor *ed, const char *path)
{
    if (path == NULL || path[0] == '\0') {
        toast(ed, true, "Enter a model path first");
        return NULL;
    }
    ce_model *model = ce_model_load(path);
    if (model == NULL) {
        toast(ed, true, "Could not load model %s", base_name(path));
        return NULL;
    }
    int parts = ce_model_part_count(model);
    if (parts <= 0) {
        ce_model_destroy(model);
        toast(ed, true, "Model %s has no drawable parts", base_name(path));
        return NULL;
    }
    ModelEntry entry;
    char stem[48];
    file_stem(path, stem, sizeof(stem));
    copy_text(entry.name, sizeof(entry.name), stem);
    for (int n = 2; model_find(ed, entry.name) >= 0 && n < 1000; ++n)
        snprintf(entry.name, sizeof(entry.name), "%s_%d", stem, n);
    copy_text(entry.path, sizeof(entry.path), path);
    entry.model = model;

    for (int i = 0; i < parts; ++i) {
        const ce_model_part *part = ce_model_part_at(model, i);
        if (part == NULL)
            continue;
        char base[64], uname[64];
        snprintf(base, sizeof(base), "%s_%d", entry.name, i);
        unique_resource_name(ed, base, uname, sizeof(uname));
        const char *slot = own_asset_name(ed, uname);
        entry.bound_names.push_back(slot);
        ce_resource_registry_bind_mesh(ed->registry, slot, part->mesh);

        const ce_texture *maps[2] = {part->material.albedo, part->material.normal_map};
        static const char *suffixes[2] = {"_albedo", "_nrm"};
        for (int m = 0; m < 2; ++m) {
            if (maps[m] == NULL || registry_texture_name(ed->registry, maps[m]) != NULL)
                continue;
            snprintf(base, sizeof(base), "%s%s", uname, suffixes[m]);
            unique_resource_name(ed, base, uname, sizeof(uname));
            const char *tslot = own_asset_name(ed, uname);
            entry.bound_names.push_back(tslot);
            ce_resource_registry_bind_texture(ed->registry, tslot,
                                              (ce_texture *)maps[m]);
        }
    }
    ed->models.push_back(entry);
    toast(ed, false, "Imported model '%s' (%d parts)", entry.name, parts);
    return model;
}

static bool model_in_use(const Editor *ed, const ModelEntry &entry)
{
    if (entry.model == NULL)
        return false;
    int parts = ce_model_part_count(entry.model);
    ce_entity entities[CE_MAX_ENTITIES];
    int count = ce_scene_list_entities(ed->scene, entities, CE_MAX_ENTITIES);
    for (int i = 0; i < count; ++i) {
        ce_mesh *mesh = NULL;
        if (!ce_scene_get_mesh(ed->scene, entities[i], &mesh, NULL))
            continue;
        for (int p = 0; p < parts; ++p) {
            const ce_model_part *part = ce_model_part_at(entry.model, p);
            if (part != NULL && part->mesh == mesh)
                return true;
        }
    }
    return false;
}

static bool asset_remove_model(Editor *ed, int index)
{
    if (index < 0 || (size_t)index >= ed->models.size())
        return false;
    ModelEntry &entry = ed->models[(size_t)index];
    if (model_in_use(ed, entry)) {
        toast(ed, true, "Model '%s' is used by scene entities", entry.name);
        return false;
    }
    for (size_t i = 0; i < entry.bound_names.size(); ++i)
        ce_resource_registry_unbind(ed->registry, entry.bound_names[i].c_str());
    if (entry.model != NULL)
        ce_model_destroy(entry.model);
    ed->models.erase(ed->models.begin() + index);
    return true;
}

static ce_entity asset_spawn_model(Editor *ed, int index, ce_v3 position)
{
    if (index < 0 || (size_t)index >= ed->models.size())
        return CE_ENTITY_INVALID;
    ce_model *model = ed->models[(size_t)index].model;
    if (model == NULL || ce_model_part_count(model) <= 0)
        return CE_ENTITY_INVALID;
    if (!ce_workshop_checkpoint_labeled(ed->workshop, "Spawn Model"))
        return CE_ENTITY_INVALID;
    ce_entity root = ce_scene_spawn_model(ed->scene, model, position, ce_v3_make(0, 0, 0),
                                          ce_v3_make(1, 1, 1));
    if (root.id == 0)
        return CE_ENTITY_INVALID;
    ce_workshop_select(ed->workshop, root);
    ed->dirty = true;
    reset_selection_sync(ed);
    return root;
}

static int prefab_find(Editor *ed, const char *name)
{
    for (size_t i = 0; i < ed->prefabs.size(); ++i) {
        if (strcmp(ed->prefabs[i].name, name) == 0)
            return (int)i;
    }
    return -1;
}

static int prefab_store(Editor *ed, const char *name, const char *path, ce_prefab *prefab)
{
    int existing = prefab_find(ed, name);
    if (existing >= 0) {
        PrefabEntry &pe = ed->prefabs[(size_t)existing];
        if (pe.prefab != NULL)
            ce_prefab_destroy(pe.prefab);
        pe.prefab = prefab;
        if (path != NULL)
            copy_text(pe.path, sizeof(pe.path), path);
        return existing;
    }
    PrefabEntry pe;
    copy_text(pe.name, sizeof(pe.name), name);
    if (path != NULL)
        copy_text(pe.path, sizeof(pe.path), path);
    pe.prefab = prefab;
    ed->prefabs.push_back(pe);
    return (int)ed->prefabs.size() - 1;
}

static bool prefab_capture_selected(Editor *ed)
{
    ce_entity sel = selected_entity(ed);
    if (sel.id == 0) {
        toast(ed, true, "Select an entity to capture as a prefab");
        return false;
    }
    ce_prefab *pf = ce_prefab_capture(ed->scene, sel);
    if (pf == NULL) {
        toast(ed, true, "Could not capture the selected entity");
        return false;
    }
    char name[48];
    if (ed->prefab_name[0] != '\0')
        copy_text(name, sizeof(name), ed->prefab_name);
    else
        copy_text(name, sizeof(name), ce_scene_get_name(ed->scene, sel));
    if (name[0] == '\0')
        copy_text(name, sizeof(name), "Prefab");
    prefab_store(ed, name, NULL, pf);
    toast(ed, false, "Captured prefab '%s' (%d entities)", name, ce_prefab_entity_count(pf));
    return true;
}

static bool prefab_instantiate_entry(Editor *ed, int index)
{
    if (index < 0 || (size_t)index >= ed->prefabs.size())
        return false;
    PrefabEntry &pe = ed->prefabs[(size_t)index];
    if (pe.prefab == NULL)
        return false;
    if (!ce_workshop_checkpoint_labeled(ed->workshop, "Instantiate Prefab"))
        return false;
    ce_entity root = CE_ENTITY_INVALID;
    if (ce_prefab_instantiate(ed->scene, pe.prefab, &root).id == 0 || root.id == 0) {
        toast(ed, true, "Could not instantiate prefab '%s'", pe.name);
        return false;
    }
    ce_scene_set_visible(ed->scene, root, true);
    ce_workshop_select(ed->workshop, root);
    ed->dirty = true;
    reset_selection_sync(ed);
    toast(ed, false, "Instantiated prefab '%s'", pe.name);
    return true;
}

static bool prefab_save_entry(Editor *ed, int index, const char *path)
{
    if (index < 0 || (size_t)index >= ed->prefabs.size())
        return false;
    if (path == NULL || path[0] == '\0') {
        toast(ed, true, "Enter a prefab file path");
        return false;
    }
    PrefabEntry &pe = ed->prefabs[(size_t)index];
    if (!ce_prefab_save(pe.prefab, ed->registry, path)) {
        toast(ed, true, "Could not save prefab to %s", base_name(path));
        return false;
    }
    copy_text(pe.path, sizeof(pe.path), path);
    copy_text(ed->prefab_path, sizeof(ed->prefab_path), path);
    toast(ed, false, "Saved prefab '%s' to %s", pe.name, base_name(path));
    return true;
}

static bool prefab_load_file(Editor *ed, const char *path)
{
    if (path == NULL || path[0] == '\0') {
        toast(ed, true, "Enter a prefab file path");
        return false;
    }
    ce_prefab *pf = ce_prefab_load(path, ed->registry);
    if (pf == NULL) {
        toast(ed, true, "Could not load prefab %s", base_name(path));
        return false;
    }
    char name[48];
    file_stem(path, name, sizeof(name));
    int idx = prefab_store(ed, name, path, pf);
    copy_text(ed->prefab_path, sizeof(ed->prefab_path), path);
    toast(ed, false, "Loaded prefab '%s' (%d entities)", ed->prefabs[(size_t)idx].name,
          ce_prefab_entity_count(pf));
    return true;
}

static bool build_assets(Editor *ed)
{
    register_mesh(ed, "crate", ce_mesh_box(ce_v3_make(1.0f, 1.0f, 1.0f), 1.0f));
    register_mesh(ed, "ground", ce_mesh_plane(28.0f, 28.0f, 7.0f));
    register_mesh(ed, "sphere", ce_mesh_sphere(0.6f, 24, 36));
    register_mesh(ed, "cylinder", ce_mesh_cylinder(0.45f, 1.6f, 32));
    register_mesh(ed, "cone", ce_mesh_cone(0.5f, 1.2f, 32));
    register_mesh(ed, "torus", ce_mesh_torus(0.55f, 0.2f, 36, 18));
    register_mesh(ed, "capsule", ce_mesh_capsule(0.35f, 1.4f, 16, 28));
    register_mesh(ed, "disc", ce_mesh_disc(0.6f, 36));
    for (size_t i = 0; i < ed->meshes.size(); ++i) {
        if (ed->meshes[i].mesh == NULL) {
            CE_ERROR("editor: failed to create built-in mesh '%s'", ed->meshes[i].name);
            return false;
        }
    }

    ce_texture *cardboard = register_texture(ed, "cardboard", ce_texture_cardboard(256, 7u));
    ce_texture *checker = register_texture(
        ed, "checker", ce_texture_checker(256, 8, ce_color_rgb(0.30f, 0.295f, 0.29f),
                                          ce_color_rgb(0.215f, 0.212f, 0.212f)));
    if (cardboard == NULL || checker == NULL) {
        CE_ERROR("editor: failed to create built-in textures");
        return false;
    }

    ce_material cardboard_mat = ce_material_default();
    cardboard_mat.albedo = cardboard;
    cardboard_mat.tint = ce_v4_make(1.0f, 0.94f, 0.86f, 1.0f);
    cardboard_mat.roughness = 0.86f;
    register_material(ed, "Cardboard", cardboard_mat);

    ce_material cardboard_dark = cardboard_mat;
    cardboard_dark.tint = ce_v4_make(0.66f, 0.50f, 0.37f, 1.0f);
    register_material(ed, "Cardboard Dark", cardboard_dark);

    ce_material tape = ce_material_default();
    tape.tint = ce_v4_make(0.86f, 0.72f, 0.42f, 1.0f);
    tape.roughness = 0.38f;
    register_material(ed, "Tape", tape);

    ce_material floor_mat = ce_material_default();
    floor_mat.albedo = checker;
    floor_mat.tint = ce_v4_make(1.0f, 0.98f, 0.95f, 1.0f);
    floor_mat.roughness = 0.92f;
    register_material(ed, "Studio Floor", floor_mat);

    ce_material ceramic = ce_material_default();
    ceramic.tint = ce_v4_make(0.92f, 0.90f, 0.86f, 1.0f);
    ceramic.roughness = 0.22f;
    register_material(ed, "Ceramic", ceramic);

    ce_material amber = ce_material_default();
    amber.tint = ce_v4_make(0.96f, 0.58f, 0.16f, 1.0f);
    amber.roughness = 0.36f;
    amber.emissive = ce_v3_make(0.10f, 0.04f, 0.0f);
    register_material(ed, "Amber", amber);

    ce_material teal = ce_material_default();
    teal.tint = ce_v4_make(0.15f, 0.52f, 0.58f, 1.0f);
    teal.roughness = 0.40f;
    teal.metallic = 0.25f;
    register_material(ed, "Teal", teal);

    ce_material hair_mat = ce_material_hair(ce_color_make(0.42f, 0.26f, 0.14f, 1.0f));
    register_material(ed, "Hair", hair_mat);

    return true;
}

static ce_mesh *find_mesh(Editor *ed, const char *name)
{
    for (size_t i = 0; i < ed->meshes.size(); ++i) {
        if (strcmp(ed->meshes[i].name, name) == 0)
            return ed->meshes[i].mesh;
    }
    return NULL;
}

static ce_entity spawn_mesh_entity(Editor *ed, const char *name, const char *mesh,
                                   const char *material, ce_v3 position, ce_v3 rotation,
                                   ce_v3 scale)
{
    ce_entity entity = ce_scene_spawn(ed->scene);
    if (entity.id == 0)
        return entity;
    ce_scene_set_transform(ed->scene, entity, position, rotation, scale);
    ce_scene_set_mesh(ed->scene, entity, find_mesh(ed, mesh), find_preset(ed, material));
    ce_scene_set_name(ed->scene, entity, name);
    return entity;
}

static bool build_starter_scene(Editor *ed)
{
    /* A clean scene: works after first launch and after File > New. */
    ce_entity floor = spawn_mesh_entity(ed, "Studio Floor", "ground", "Studio Floor",
                                        ce_v3_make(0.0f, 0.0f, 0.0f), ce_v3_make(0, 0, 0),
                                        ce_v3_make(1, 1, 1));
    if (floor.id == 0)
        return false;
    ce_scene_set_shadow_caster(ed->scene, floor, false);

    spawn_mesh_entity(ed, "Hero Crate", "crate", "Cardboard", ce_v3_make(-0.35f, 0.65f, 0.25f),
                      ce_v3_make(0.0f, 24.0f, 0.0f), ce_v3_make(1.30f, 1.30f, 1.30f));
    spawn_mesh_entity(ed, "Top Crate", "crate", "Cardboard Dark",
                      ce_v3_make(-0.26f, 1.70f, 0.16f), ce_v3_make(0.0f, -18.0f, 0.0f),
                      ce_v3_make(0.78f, 0.78f, 0.78f));
    spawn_mesh_entity(ed, "Tape Roll", "torus", "Tape", ce_v3_make(1.45f, 0.19f, 0.95f),
                      ce_v3_make(0, 0, 0), ce_v3_make(0.95f, 0.95f, 0.95f));
    spawn_mesh_entity(ed, "Ceramic Sphere", "sphere", "Ceramic", ce_v3_make(1.35f, 0.60f, -0.85f),
                      ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    spawn_mesh_entity(ed, "Amber Cone", "cone", "Amber", ce_v3_make(-1.75f, 0.60f, 1.15f),
                      ce_v3_make(0.0f, -20.0f, 0.0f), ce_v3_make(1, 1, 1));
    spawn_mesh_entity(ed, "Teal Pillar", "cylinder", "Teal", ce_v3_make(-2.05f, 0.80f, -0.85f),
                      ce_v3_make(0, 0, 0), ce_v3_make(0.85f, 1.0f, 0.85f));
    spawn_mesh_entity(ed, "Amber Ring", "torus", "Amber", ce_v3_make(0.45f, 1.02f, -1.95f),
                      ce_v3_make(68.0f, 18.0f, 0.0f), ce_v3_make(0.82f, 0.82f, 0.82f));

    ce_entity key = ce_scene_spawn(ed->scene);
    ce_scene_set_name(ed->scene, key, "Key Light");
    ce_scene_set_transform(ed->scene, key, ce_v3_make(-2.8f, 3.2f, 2.6f), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_light(ed->scene, key, ce_v3_make(1.0f, 0.78f, 0.50f), 2.6f, 12.0f);

    ce_entity rim = ce_scene_spawn(ed->scene);
    ce_scene_set_name(ed->scene, rim, "Rim Light");
    ce_scene_set_transform(ed->scene, rim, ce_v3_make(2.6f, 2.4f, -2.2f), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_light(ed->scene, rim, ce_v3_make(0.45f, 0.62f, 1.0f), 1.6f, 10.0f);

    ed->orbit_target = ce_v3_make(0.0f, 0.85f, 0.0f);
    ed->orbit_yaw = 36.0f;
    ed->orbit_pitch = 20.0f;
    ed->orbit_distance = 8.8f;
    ce_workshop_select_by_name(ed->workshop, "Hero Crate");
    return true;
}

static void reset_selection_sync(Editor *ed)
{
    ed->inspector_entity = CE_ENTITY_INVALID;
    ed->name_buf_entity = CE_ENTITY_INVALID;
    ed->name_buf_active = false;
}

static bool apply_file_title(Editor *ed)
{
    char title[640];
    const char *name = ed->file_path[0] != '\0' ? base_name(ed->file_path) : "Untitled scene";
    snprintf(title, sizeof(title), "Cardboard Workshop%s - %s", ed->dirty ? "*" : "", name);
    if (ed->capture_mode)
        return true;
    ce_platform_set_title(title);
    return true;
}

static void editor_new_scene(Editor *ed)
{
    /* ce_scene_from_json replaces the scene but cannot be called with an empty
     * document, so rebuild by spawning into a cleared scene via a tiny loader
     * helper: create a temporary scene holding the starter, serialize it, then
     * load it into the editor scene. */
    ce_scene *temp = ce_scene_create();
    if (temp != NULL) {
        Editor scratch = *ed;
        scratch.scene = temp;
        scratch.workshop = nullptr;
        if (build_starter_scene(&scratch)) {
            char *json = ce_scene_to_json(temp, ed->registry, NULL);
            if (json != NULL) {
                if (!ce_scene_from_json(ed->scene, ed->registry, json))
                    CE_ERROR("editor: could not reset the scene");
                free(json);
            }
        }
        ce_scene_destroy(temp);
    }
    sim_reset_for_new_scene(ed);
    ed->file_path[0] = '\0';
    ed->dirty = false;
    ed->gizmo_hover = -1;
    reset_selection_sync(ed);
    ed->orbit_target = ce_v3_make(0.0f, 0.85f, 0.0f);
    ed->orbit_yaw = 36.0f;
    ed->orbit_pitch = 20.0f;
    ed->orbit_distance = 8.8f;
    ce_workshop_select_by_name(ed->workshop, "Hero Crate");
    apply_file_title(ed);
    toast(ed, false, "New scene created");
}

static bool editor_open_scene(Editor *ed, const char *path)
{
    if (!ce_workshop_load(ed->workshop, path)) {
        toast(ed, true, "Could not open %s", base_name(path));
        return false;
    }
    sim_reset_for_new_scene(ed);
    copy_text(ed->file_path, sizeof(ed->file_path), path);
    ed->dirty = false;
    ed->gizmo_hover = -1;
    reset_selection_sync(ed);
    if (!ce_workshop_select_by_name(ed->workshop, "Hero Crate")) {
        ce_entity first[1];
        if (ce_scene_list_entities(ed->scene, first, 1) == 1)
            ce_workshop_select(ed->workshop, first[0]);
    }
    apply_file_title(ed);
    toast(ed, false, "Opened %s", base_name(path));
    return true;
}

static bool editor_save_scene_to(Editor *ed, const char *path)
{
    if (path == NULL || path[0] == '\0') {
        toast(ed, true, "Enter a file path first");
        return false;
    }
    char full[600];
    copy_text(full, sizeof(full), path);
    size_t len = strlen(full);
    if (len < 5 || strcmp(full + len - 5, ".json") != 0) {
        if (len + 5 < sizeof(full))
            strcat(full, ".json");
    }
    if (!ce_workshop_save(ed->workshop, full)) {
        toast(ed, true, "Save failed for %s", base_name(full));
        return false;
    }
    copy_text(ed->file_path, sizeof(ed->file_path), full);
    ed->dirty = false;
    apply_file_title(ed);
    toast(ed, false, "Saved to %s", base_name(full));
    return true;
}

static void editor_undo(Editor *ed)
{
    if (ce_workshop_undo(ed->workshop)) {
        ed->dirty = true;
        ed->gizmo_hover = -1;
        reset_selection_sync(ed);
        toast(ed, false, "Undo");
    }
}

static void editor_redo(Editor *ed)
{
    if (ce_workshop_redo(ed->workshop)) {
        ed->dirty = true;
        ed->gizmo_hover = -1;
        reset_selection_sync(ed);
        toast(ed, false, "Redo");
    }
}

static void editor_duplicate(Editor *ed)
{
    ce_entity copy = ce_workshop_duplicate_selected(ed->workshop);
    if (copy.id != 0) {
        ed->dirty = true;
        reset_selection_sync(ed);
        toast(ed, false, "Duplicated entity");
    }
}

static void editor_delete(Editor *ed)
{
    if (selected_entity(ed).id != 0 && ce_workshop_delete_selected(ed->workshop)) {
        ed->dirty = true;
        reset_selection_sync(ed);
        toast(ed, false, "Deleted entity");
    }
}

static void focus_entity(Editor *ed, ce_entity entity)
{
    if (entity.id == 0 || !ce_scene_alive(ed->scene, entity))
        return;
    ce_aabb bounds;
    ce_v3 center = ce_scene_world_position(ed->scene, entity);
    float radius = 1.0f;
    if (ce_scene_entity_bounds(ed->scene, entity, true, &bounds)) {
        center = ce_v3_scale(ce_v3_add(bounds.min, bounds.max), 0.5f);
        radius = ce_v3_length(ce_v3_sub(bounds.max, bounds.min)) * 0.5f;
        if (radius < 0.2f)
            radius = 0.2f;
    }
    ed->focus_target = center;
    ed->focus_distance = ce_clampf(radius * 3.4f, 2.2f, 42.0f);
    ed->focus_active = true;
    ed->gizmo_hover = -1;
}

static void frame_all(Editor *ed)
{
    ce_entity entities[CE_MAX_ENTITIES];
    int count = ce_scene_list_entities(ed->scene, entities, CE_MAX_ENTITIES);
    bool any = false;
    ce_v3 mn = ce_v3_make(0, 0, 0), mx = ce_v3_make(0, 0, 0);
    for (int i = 0; i < count; ++i) {
        ce_aabb b;
        if (!ce_scene_entity_bounds(ed->scene, entities[i], true, &b))
            continue;
        if (!any) {
            mn = b.min;
            mx = b.max;
            any = true;
        } else {
            mn.x = fminf(mn.x, b.min.x); mn.y = fminf(mn.y, b.min.y); mn.z = fminf(mn.z, b.min.z);
            mx.x = fmaxf(mx.x, b.max.x); mx.y = fmaxf(mx.y, b.max.y); mx.z = fmaxf(mx.z, b.max.z);
        }
    }
    if (!any)
        return;
    ed->focus_target = ce_v3_scale(ce_v3_add(mn, mx), 0.5f);
    float radius = ce_v3_length(ce_v3_sub(mx, mn)) * 0.5f;
    ed->focus_distance = ce_clampf(radius * 1.9f, 3.0f, 48.0f);
    ed->focus_active = true;
}

static bool name_exists(Editor *ed, const char *name)
{
    return ce_scene_find(ed->scene, name).id != 0;
}

static void unique_name(Editor *ed, const char *base, char *out, size_t cap)
{
    copy_text(out, cap, base);
    if (!name_exists(ed, out))
        return;
    for (int i = 2; i < 1000; ++i) {
        snprintf(out, cap, "%s %d", base, i);
        if (!name_exists(ed, out))
            return;
    }
}

static ce_v3 placement_spot(Editor *ed, float y)
{
    float x = roundf(ed->orbit_target.x * 2.0f) * 0.5f;
    float z = roundf(ed->orbit_target.z * 2.0f) * 0.5f;
    ce_entity entities[CE_MAX_ENTITIES];
    int count = ce_scene_list_entities(ed->scene, entities, CE_MAX_ENTITIES);
    for (int attempt = 0; attempt < 12; ++attempt) {
        bool clash = false;
        for (int i = 0; i < count; ++i) {
            if (!ce_scene_get_mesh(ed->scene, entities[i], NULL, NULL))
                continue;
            ce_v3 p = ce_scene_world_position(ed->scene, entities[i]);
            if (fabsf(p.y) < 0.01f)
                continue; /* ground plane */
            if (fabsf(p.x - x) < 0.9f && fabsf(p.z - z) < 0.9f) {
                clash = true;
                break;
            }
        }
        if (!clash)
            break;
        x += 1.25f;
        if (x > 4.0f)
            x = -3.75f;
    }
    return ce_v3_make(x, y, z);
}

enum SpawnKind {
    SPAWN_BOX,
    SPAWN_SPHERE,
    SPAWN_CYLINDER,
    SPAWN_CONE,
    SPAWN_TORUS,
    SPAWN_CAPSULE,
    SPAWN_DISC,
    SPAWN_LIGHT,
    SPAWN_EMPTY
};

static ce_entity spawn_primitive_impl(Editor *ed, SpawnKind kind, bool explicit_pos, ce_v3 pos,
                                      bool select_it)
{
    static const struct {
        const char *label;
        const char *mesh;
        float y;
        ce_v3 scale;
    } table[] = {
        {"Box", "crate", 0.5f, {1, 1, 1}},
        {"Sphere", "sphere", 0.6f, {1, 1, 1}},
        {"Cylinder", "cylinder", 0.8f, {1, 1, 1}},
        {"Cone", "cone", 0.6f, {1, 1, 1}},
        {"Torus", "torus", 0.2f, {1, 1, 1}},
        {"Capsule", "capsule", 0.7f, {1, 1, 1}},
        {"Disc", "disc", 0.02f, {1, 1, 1}},
    };
    if (!ce_workshop_checkpoint_labeled(ed->workshop, "Add"))
        return CE_ENTITY_INVALID;
    ce_entity entity = CE_ENTITY_INVALID;
    char name[64];
    if (kind <= SPAWN_DISC) {
        int idx = (int)kind;
        ce_v3 at = explicit_pos ? pos : placement_spot(ed, table[idx].y);
        unique_name(ed, table[idx].label, name, sizeof(name));
        entity = spawn_mesh_entity(ed, name, table[idx].mesh,
                                   (idx % 2) == 0 ? "Cardboard" : "Ceramic", at,
                                   ce_v3_make(0, 0, 0), table[idx].scale);
    } else if (kind == SPAWN_LIGHT) {
        ce_v3 at = explicit_pos ? pos : placement_spot(ed, 2.2f);
        unique_name(ed, "Point Light", name, sizeof(name));
        entity = ce_scene_spawn(ed->scene);
        if (entity.id != 0) {
            ce_scene_set_transform(ed->scene, entity, at, ce_v3_make(0, 0, 0),
                                   ce_v3_make(1, 1, 1));
            ce_scene_set_light(ed->scene, entity, ce_v3_make(1.0f, 0.80f, 0.55f), 2.2f, 10.0f);
            ce_scene_set_name(ed->scene, entity, name);
        }
    } else {
        ce_v3 at = explicit_pos ? pos : placement_spot(ed, 1.0f);
        unique_name(ed, "Empty", name, sizeof(name));
        entity = ce_scene_spawn(ed->scene);
        if (entity.id != 0) {
            ce_scene_set_transform(ed->scene, entity, at, ce_v3_make(0, 0, 0),
                                   ce_v3_make(1, 1, 1));
            ce_scene_set_name(ed->scene, entity, name);
        }
    }
    if (entity.id == 0)
        return CE_ENTITY_INVALID;
    if (select_it)
        ce_workshop_select(ed->workshop, entity);
    ed->dirty = true;
    reset_selection_sync(ed);
    return entity;
}

static void spawn_primitive(Editor *ed, SpawnKind kind)
{
    ce_entity entity = spawn_primitive_impl(ed, kind, false, ce_v3_make(0, 0, 0), true);
    if (entity.id == 0) {
        toast(ed, true, "Could not create entity");
        return;
    }
    toast(ed, false, "Added %s", ce_scene_get_name(ed->scene, entity));
}

/* ------------------------------------------------------------------------- */
/* Commands shared by menus, toolbar and shortcuts                           */
/* ------------------------------------------------------------------------- */

static void scan_scene_files(Editor *ed)
{
    ed->open_files.clear();
    ed->open_files_scanned = true;
    static const char *dirs[] = {"scenes", ".", "examples"};
    for (int d = 0; d < CE_ARRAY_COUNT(dirs); ++d) {
        DIR *dir = opendir(dirs[d]);
        if (dir == NULL)
            continue;
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            const char *n = entry->d_name;
            size_t len = strlen(n);
            if (len < 6 || strcmp(n + len - 5, ".json") != 0)
                continue;
            char path[512];
            if (strcmp(dirs[d], ".") == 0)
                snprintf(path, sizeof(path), "%s", n);
            else
                snprintf(path, sizeof(path), "%s/%s", dirs[d], n);
            struct stat st;
            if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
                continue;
            bool exists = false;
            for (size_t i = 0; i < ed->open_files.size(); ++i) {
                if (ed->open_files[i] == path) {
                    exists = true;
                    break;
                }
            }
            if (!exists && ed->open_files.size() < 60)
                ed->open_files.push_back(path);
        }
        closedir(dir);
    }
    std::sort(ed->open_files.begin(), ed->open_files.end());
}

static void request_save(Editor *ed, bool force_dialog)
{
    if (!force_dialog && ed->file_path[0] != '\0') {
        editor_save_scene_to(ed, ed->file_path);
        return;
    }
    copy_text(ed->save_as_path, sizeof(ed->save_as_path),
              ed->file_path[0] != '\0' ? ed->file_path : "scene.json");
    ed->show_save_as = true;
}

static void request_new(Editor *ed)
{
    if (ed->dirty) {
        ed->pending_action = PENDING_NEW;
        ed->show_confirm = true;
    } else {
        editor_new_scene(ed);
    }
}

static void request_open_modal(Editor *ed)
{
    if (!ed->open_files_scanned)
        scan_scene_files(ed);
    ed->open_path[0] = '\0';
    ed->show_open = true;
}

static void request_open_path(Editor *ed, const char *path)
{
    if (path == NULL || path[0] == '\0')
        return;
    if (ed->dirty) {
        ed->pending_action = PENDING_OPEN;
        copy_text(ed->pending_path, sizeof(ed->pending_path), path);
        ed->show_confirm = true;
    } else {
        editor_open_scene(ed, path);
    }
}

static void request_quit(Editor *ed)
{
    if (ed->dirty) {
        ed->pending_action = PENDING_QUIT;
        ed->show_confirm = true;
    } else {
        ce_platform_request_close();
    }
}

static void request_rename(Editor *ed, ce_entity entity)
{
    if (entity.id == 0)
        return;
    ed->rename_entity = entity;
    copy_text(ed->rename_buf, sizeof(ed->rename_buf), ce_scene_get_name(ed->scene, entity));
    ed->show_rename = true;
}

static void add_menu_items(Editor *ed)
{
    static const struct {
        const char *label;
        SpawnKind kind;
    } items[] = {
        {"Box", SPAWN_BOX},         {"Sphere", SPAWN_SPHERE},
        {"Cylinder", SPAWN_CYLINDER}, {"Cone", SPAWN_CONE},
        {"Torus", SPAWN_TORUS},     {"Capsule", SPAWN_CAPSULE},
        {"Disc", SPAWN_DISC},
    };
    for (int i = 0; i < CE_ARRAY_COUNT(items); ++i) {
        if (ImGui::MenuItem(items[i].label))
            spawn_primitive(ed, items[i].kind);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Point Light"))
        spawn_primitive(ed, SPAWN_LIGHT);
    if (ImGui::MenuItem("Empty"))
        spawn_primitive(ed, SPAWN_EMPTY);
}

static void draw_menu_bar(Editor *ed, float *height_out)
{
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 6.0f));
    if (ImGui::BeginMainMenuBar()) {
        *height_out = ImGui::GetWindowSize().y;
        ImGui::PushStyleColor(ImGuiCol_Text, pal::text);
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New", "Ctrl+N"))
                request_new(ed);
            if (ImGui::MenuItem("Open...", "Ctrl+O"))
                request_open_modal(ed);
            ImGui::Separator();
            if (ImGui::MenuItem("Save", "Ctrl+S"))
                request_save(ed, false);
            if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S"))
                request_save(ed, true);
            ImGui::Separator();
            if (ImGui::MenuItem("Exit", "Ctrl+Q"))
                request_quit(ed);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            bool can_undo = ce_workshop_can_undo(ed->workshop);
            bool can_redo = ce_workshop_can_redo(ed->workshop);
            bool has_sel = ce_workshop_selection_count(ed->workshop) > 0;
            char undo_label[80], redo_label[80];
            const char *ul = ce_workshop_undo_label(ed->workshop);
            const char *rl = ce_workshop_redo_label(ed->workshop);
            snprintf(undo_label, sizeof(undo_label), "Undo %s", ul != NULL && ul[0] != '\0' ? ul : "");
            snprintf(redo_label, sizeof(redo_label), "Redo %s", rl != NULL && rl[0] != '\0' ? rl : "");
            if (ImGui::MenuItem(can_undo ? undo_label : "Undo", "Ctrl+Z", false, can_undo))
                editor_undo(ed);
            if (ImGui::MenuItem(can_redo ? redo_label : "Redo", "Ctrl+Shift+Z", false, can_redo))
                editor_redo(ed);
            ImGui::Separator();
            if (ImGui::MenuItem("Select All", "Ctrl+A"))
                ce_workshop_select_all(ed->workshop);
            if (ImGui::MenuItem("Deselect All", "Esc", false, has_sel))
                ce_workshop_clear_selection(ed->workshop);
            ImGui::Separator();
            if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, has_sel))
                editor_duplicate(ed);
            if (ImGui::MenuItem("Delete", "Del", false, has_sel))
                editor_delete(ed);
            ImGui::Separator();
            if (ImGui::MenuItem("Frame Selected", "F", false, has_sel))
                focus_entity(ed, selected_entity(ed));
            if (ImGui::MenuItem("Frame All", "Shift+F"))
                frame_all(ed);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Create")) {
            add_menu_items(ed);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Simulation")) {
            bool playing = ed->sim_state == SIM_PLAYING;
            if (ImGui::MenuItem(ed->sim_state == SIM_PAUSED ? "Resume" : "Play", "F5", false, !playing))
                sim_play(ed);
            if (ImGui::MenuItem("Pause", "F6", false, playing))
                sim_pause(ed);
            if (ImGui::MenuItem("Stop", "Shift+F5", false, ed->sim_state != SIM_STOPPED))
                sim_stop(ed);
            ImGui::Separator();
            if (ImGui::MenuItem("Step", "F7", false, ed->sim_state != SIM_PLAYING))
                sim_step(ed, 1.0f / 60.0f);
            ImGui::Separator();
            ImGui::MenuItem("Ground plane", NULL, &ed->physics_ground_enabled);
            ImGui::TextDisabled("Bodies added in the Inspector");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            if (ImGui::BeginMenu("Camera")) {
                static const char *names[] = {"Front", "Back", "Left", "Right", "Top", "Reset"};
                for (int i = 0; i < CE_ARRAY_COUNT(names); ++i) {
                    if (ImGui::MenuItem(names[i]))
                        camera_preset(ed, i);
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Snap to Grid", "G", &ed->snap_enabled))
                apply_snap(ed);
            if (ImGui::MenuItem("Console", "`", &ed->show_console))
                ed->console_focus = ed->show_console;
            ImGui::Separator();
            ImGui::MenuItem("Sun Shadows", NULL, &ed->shadows_enabled);
            ImGui::MenuItem("Post Processing", NULL, &ed->post_enabled);
            ImGui::MenuItem("Light Beacons", NULL, &ed->show_beacons);
            ImGui::MenuItem("Ground Grid", NULL, &ed->wire_grid);
            ImGui::Separator();
            if (ImGui::MenuItem("Show Inspector"))
                request_right_tab(ed, 0);
            if (ImGui::MenuItem("Show World Settings"))
                request_right_tab(ed, 1);
            if (ImGui::MenuItem("Show Assets"))
                request_right_tab(ed, 2);
            if (ImGui::MenuItem("Show Animate"))
                request_right_tab(ed, 3);
            if (ImGui::MenuItem("Show Python Scratchpad"))
                request_right_tab(ed, 4);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help")) {
            if (ImGui::MenuItem("Keyboard Shortcuts"))
                ed->show_shortcuts = true;
            if (ImGui::MenuItem("About Cardboard Workshop"))
                ed->show_about = true;
            ImGui::EndMenu();
        }
        ImGui::PopStyleColor();

        /* Right side: a quiet status word. */
        ImGui::SameLine(ImGui::GetWindowWidth() - 150.0f);
        ImGui::PushFont(ed->font_small);
        ImGui::PushStyleColor(ImGuiCol_Text, ed->dirty ? pal::accent : pal::faint);
        ImGui::TextUnformatted(ed->dirty ? "UNSAVED CHANGES" : "ALL CHANGES SAVED");
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::EndMainMenuBar();
    }
    ImGui::PopStyleVar(2);
}

static void toolbar_separator()
{
    ImGui::SameLine(0.0f, 9.0f);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + 7.0f), ImVec2(p.x, p.y + 25.0f),
                                        pal::u(pal::line), 1.0f);
    ImGui::Dummy(ImVec2(1.0f, 32.0f));
    ImGui::SameLine(0.0f, 9.0f);
}

static bool toolbar_button(const char *label, const char *tooltip, bool enabled = true,
                           float width = 0.0f)
{
    if (!enabled)
        ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal::raised);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal::panel_hi);
    ImGui::PushStyleColor(ImGuiCol_Text, enabled ? pal::text : pal::faint);
    bool clicked = ImGui::Button(label, ImVec2(width, 30.0f));
    ImGui::PopStyleColor(4);
    if (!enabled)
        ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && tooltip != NULL)
        ImGui::SetTooltip("%s", tooltip);
    return clicked && enabled;
}

static bool toolbar_toggle_button(const char *label, const char *tooltip, bool active,
                                  float width = 0.0f,
                                  const ImVec4 *active_color = NULL)
{
    const ImVec4 col = active_color != NULL ? *active_color : pal::accent;
    if (active) {
        ImVec4 soft(col.x, col.y, col.z, 0.18f);
        ImVec4 hover(col.x, col.y, col.z, 0.28f);
        ImGui::PushStyleColor(ImGuiCol_Button, soft);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, hover);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal::raised);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal::panel_hi);
        ImGui::PushStyleColor(ImGuiCol_Text, pal::text);
    }
    bool clicked = ImGui::Button(label, ImVec2(width, 30.0f));
    ImGui::PopStyleColor(4);
    if (ImGui::IsItemHovered() && tooltip != NULL)
        ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

static bool toolbar_mode_button(Editor *ed, const char *label, ce_workshop_gizmo_mode mode,
                                const char *tooltip, float width = 58.0f)
{
    bool active = ed->gizmo_mode == mode;
    bool clicked = toolbar_toggle_button(label, tooltip, active, width);
    return clicked;
}

static void draw_toolbar(Editor *ed, float y, float width, float height)
{
    ImGui::SetNextWindowPos(ImVec2(0.0f, y));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 7.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.076f, 0.083f, 0.096f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, pal::line);
    ImGui::Begin("##toolbar", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse);

    /* Brand mark. */
    {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float line_h = ImGui::GetFrameHeight();
        dl->AddRectFilled(ImVec2(p.x, p.y + line_h * 0.5f - 4.0f),
                          ImVec2(p.x + 8.0f, p.y + line_h * 0.5f + 4.0f), pal::u(pal::accent), 2.0f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 13.0f);
    }
    ImGui::AlignTextToFramePadding();
    ImGui::PushFont(ed->font_bold);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::text);
    ImGui::TextUnformatted("CARDBOARD");
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::SameLine(0.0f, 5.0f);
    ImGui::PushFont(ed->font_small);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("WORKSHOP");
    ImGui::PopStyleColor();
    ImGui::PopFont();

    toolbar_separator();

    /* Compact toolbar labels and controls on narrow windows. */
    const bool compact = width < 1180.0f;
    const float k = compact ? 0.82f : 1.0f;
    if (compact)
        ImGui::PushFont(ed->font_small);

    if (toolbar_mode_button(ed, "Move", CE_WORKSHOP_GIZMO_TRANSLATE,
                            "Move tool  -  drag the X/Y/Z arrows  (W)", 58.0f * k))
        ed->gizmo_mode = CE_WORKSHOP_GIZMO_TRANSLATE;
    ImGui::SameLine(0.0f, 2.0f);
    if (toolbar_mode_button(ed, "Rotate", CE_WORKSHOP_GIZMO_ROTATE,
                            "Rotate tool  -  drag the axis rings  (E)", 58.0f * k))
        ed->gizmo_mode = CE_WORKSHOP_GIZMO_ROTATE;
    ImGui::SameLine(0.0f, 2.0f);
    if (toolbar_mode_button(ed, "Scale", CE_WORKSHOP_GIZMO_SCALE,
                            "Scale tool  -  drag the axis handles  (R)", 58.0f * k))
        ed->gizmo_mode = CE_WORKSHOP_GIZMO_SCALE;

    toolbar_separator();

    if (toolbar_button("Add", "Create a primitive, point light or empty", true, 48.0f * k))
        ImGui::OpenPopup("##add_popup");
    if (ImGui::BeginPopup("##add_popup")) {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 8.0f));
        add_menu_items(ed);
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    toolbar_separator();

    {
        bool playing = ed->sim_state == SIM_PLAYING;
        bool active_sim = ed->sim_state != SIM_STOPPED;
        if (toolbar_toggle_button(playing ? "Pause" : "Play",
                                  playing ? "Pause the simulation  (F6)" : "Play the scene  (F5)",
                                  playing, 52.0f * k, &pal::good)) {
            if (playing)
                sim_pause(ed);
            else
                sim_play(ed);
        }
        ImGui::SameLine();
        if (toolbar_button("Stop", "Stop and restore the scene  (Shift+F5)", active_sim, 46.0f * k))
            sim_stop(ed);
        ImGui::SameLine();
        if (toolbar_button("Step", "Advance one 60 Hz frame  (F7)", !playing, 42.0f * k))
            sim_step(ed, 1.0f / 60.0f);
    }

    toolbar_separator();

    int sel_count = ce_workshop_selection_count(ed->workshop);
    bool has_sel = sel_count > 0;
    char undo_tip[128], redo_tip[128];
    const char *ul = ce_workshop_undo_label(ed->workshop);
    const char *rl = ce_workshop_redo_label(ed->workshop);
    snprintf(undo_tip, sizeof(undo_tip), "%s  (Ctrl+Z)",
             ce_workshop_can_undo(ed->workshop) && ul != NULL && ul[0] != '\0' ? ul : "Undo the last edit");
    snprintf(redo_tip, sizeof(redo_tip), "%s  (Ctrl+Shift+Z)",
             ce_workshop_can_redo(ed->workshop) && rl != NULL && rl[0] != '\0' ? rl : "Redo the last undone edit");
    if (toolbar_button("Undo", undo_tip, ce_workshop_can_undo(ed->workshop), 50.0f * k))
        editor_undo(ed);
    ImGui::SameLine();
    if (toolbar_button("Redo", redo_tip, ce_workshop_can_redo(ed->workshop), 50.0f * k))
        editor_redo(ed);
    ImGui::SameLine();
    if (toolbar_button("Duplicate", sel_count > 1 ? "Clone the selected entities  (Ctrl+D)" : "Clone the selected entity  (Ctrl+D)",
                       has_sel, 74.0f * k))
        editor_duplicate(ed);
    ImGui::SameLine();
    if (toolbar_button("Delete", sel_count > 1 ? "Delete the selected entities  (Del)" : "Delete the selected entity  (Del)",
                       has_sel, 52.0f * k))
        editor_delete(ed);

    toolbar_separator();

    if (toolbar_button("Save", "Save the scene as JSON  (Ctrl+S)", true, 48.0f * k))
        request_save(ed, false);
    ImGui::SameLine();
    if (toolbar_button("Open", "Open a saved scene  (Ctrl+O)", true, 48.0f * k))
        request_open_modal(ed);

    toolbar_separator();

    if (toolbar_toggle_button("Snap", "Snap transforms to the grid  (G)", ed->snap_enabled, 48.0f * k)) {
        ed->snap_enabled = !ed->snap_enabled;
        apply_snap(ed);
    }
    ImGui::SameLine();
    if (toolbar_button("Views", "Camera presets and panel toggles", true, 52.0f * k))
        ImGui::OpenPopup("##views_popup");
    if (ImGui::BeginPopup("##views_popup")) {
        static const char *views[] = {"Front", "Back", "Left", "Right", "Top", "Reset Camera"};
        for (int i = 0; i < CE_ARRAY_COUNT(views); ++i) {
            if (ImGui::MenuItem(views[i]))
                camera_preset(ed, i);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("World Settings"))
            request_right_tab(ed, 1);
        if (ImGui::MenuItem("Assets"))
            request_right_tab(ed, 2);
        if (ImGui::MenuItem("Animate"))
            request_right_tab(ed, 3);
        if (ImGui::MenuItem("Python Scratchpad"))
            request_right_tab(ed, 4);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (toolbar_toggle_button("Console", "Toggle the command console  (`)", ed->show_console, 64.0f * k)) {
        ed->show_console = !ed->show_console;
        ed->console_focus = ed->show_console;
    }
    if (compact)
        ImGui::PopFont();

    if (width >= 1160.0f) {
        const char *name = ed->file_path[0] != '\0' ? base_name(ed->file_path) : "Untitled scene";
        char label[160];
        snprintf(label, sizeof(label), "%s%.140s", ed->dirty ? "*  " : "", name);
        ImGui::PushFont(ed->font_small);
        float tw = ImGui::CalcTextSize(label).x;
        float x = width - tw - 16.0f;
        if (x > ImGui::GetCursorPosX() + 10.0f) {
            ImGui::SameLine(x);
            ImGui::AlignTextToFramePadding();
            ImGui::PushStyleColor(ImGuiCol_Text, ed->dirty ? pal::accent : pal::muted);
            ImGui::TextUnformatted(label);
            ImGui::PopStyleColor();
        }
        ImGui::PopFont();
    }

    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
}

static void handle_shortcuts(Editor *ed)
{
    ImGuiIO &io = ImGui::GetIO();
    if (ed->capture_mode || any_modal_open(ed) || io.WantTextInput)
        return;

    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S)) {
        request_save(ed, true);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)) {
        request_save(ed, false);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) {
        editor_undo(ed);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z) ||
        ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y)) {
        editor_redo(ed);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O)) {
        request_open_modal(ed);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_N)) {
        request_new(ed);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_D)) {
        editor_duplicate(ed);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Q)) {
        request_quit(ed);
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_A)) {
        ce_workshop_select_all(ed->workshop);
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_GraveAccent, false)) {
        ed->show_console = !ed->show_console;
        ed->console_focus = ed->show_console;
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
        if (io.KeyShift)
            sim_stop(ed);
        else
            sim_play(ed);
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F6, false)) {
        sim_pause(ed);
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) {
        sim_step(ed, 1.0f / 60.0f);
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_W, false))
        ed->gizmo_mode = CE_WORKSHOP_GIZMO_TRANSLATE;
    if (ImGui::IsKeyPressed(ImGuiKey_E, false))
        ed->gizmo_mode = CE_WORKSHOP_GIZMO_ROTATE;
    if (ImGui::IsKeyPressed(ImGuiKey_R, false))
        ed->gizmo_mode = CE_WORKSHOP_GIZMO_SCALE;
    if (ImGui::IsKeyPressed(ImGuiKey_G, false)) {
        ed->snap_enabled = !ed->snap_enabled;
        apply_snap(ed);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_H, false)) {
        ce_entity sel = selected_entity(ed);
        if (sel.id != 0) {
            bool vis = ce_scene_is_visible(ed->scene, sel);
            if (set_entity_visible(ed, sel, !vis))
                toast(ed, false, vis ? "Hidden %s" : "Shown %s", ce_scene_get_name(ed->scene, sel));
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        if (io.KeyShift)
            frame_all(ed);
        else
            focus_entity(ed, selected_entity(ed));
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
        ce_entity list[CE_MAX_ENTITIES];
        int n = ce_scene_list_entities(ed->scene, list, CE_MAX_ENTITIES);
        if (n > 0) {
            ce_entity cur = selected_entity(ed);
            int index = -1;
            for (int i = 0; i < n; ++i) {
                if (same_entity(list[i], cur)) {
                    index = i;
                    break;
                }
            }
            int next;
            if (index < 0)
                next = io.KeyShift ? n - 1 : 0;
            else
                next = (index + (io.KeyShift ? n - 1 : 1)) % n;
            ce_workshop_select(ed->workshop, list[next]);
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
        if (ed->drag_mode == DRAG_NONE)
            editor_delete(ed);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && ed->drag_mode == DRAG_NONE) {
        if (ed->show_console)
            ed->show_console = false;
        else
            ce_workshop_clear_selection(ed->workshop);
    }
}

/* ------------------------------------------------------------------------- */
/* Shared panel chrome                                                       */
/* ------------------------------------------------------------------------- */

static void panel_header(Editor *ed, const char *title, const char *right,
                         const ImVec4 &right_color)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImGui::Dummy(ImVec2(0.0f, 1.0f));
    ImGui::PushFont(ed->font_small);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float line_h = ImGui::GetTextLineHeight();
    dl->AddRectFilled(ImVec2(p.x, p.y + line_h * 0.5f - 3.0f),
                      ImVec2(p.x + 5.0f, p.y + line_h * 0.5f + 3.0f), pal::u(pal::accent), 1.5f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 11.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::text);
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    if (right != NULL) {
        float tw = ImGui::CalcTextSize(right).x;
        float max_x = ImGui::GetWindowContentRegionMax().x;
        float x = max_x - tw;
        if (x > ImGui::GetCursorPosX()) {
            ImGui::SameLine(x);
            ImGui::PushStyleColor(ImGuiCol_Text, right_color);
            ImGui::TextUnformatted(right);
            ImGui::PopStyleColor();
        }
    }
    ImGui::PopFont();
    ImVec2 q = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    dl->AddLine(ImVec2(q.x, q.y + 4.0f), ImVec2(q.x + w, q.y + 4.0f),
                pal::u(pal::line, 0.85f), 1.0f);
    ImGui::Dummy(ImVec2(0.0f, 7.0f));
}

static void section_header(Editor *ed, const char *title)
{
    ImGui::Dummy(ImVec2(0.0f, 2.0f));
    ImGui::PushFont(ed->font_small);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float line_h = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + line_h * 0.5f - 2.5f),
                                              ImVec2(p.x + 3.0f, p.y + line_h * 0.5f + 2.5f),
                                              pal::u(pal::accent), 1.5f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 9.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImVec2 q = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(q.x, q.y + 2.0f), ImVec2(q.x + w, q.y + 2.0f),
                                        pal::u(pal::line, 0.6f), 1.0f);
    ImGui::Dummy(ImVec2(0.0f, 5.0f));
}

/* ------------------------------------------------------------------------- */
/* Hierarchy panel                                                           */
/* ------------------------------------------------------------------------- */

enum EntityKind { KIND_MESH = 0, KIND_LIGHT, KIND_EMPTY };

static int entity_kind(const Editor *ed, ce_entity entity)
{
    if (ce_scene_get_mesh(ed->scene, entity, NULL, NULL))
        return KIND_MESH;
    if (ce_scene_has_light(ed->scene, entity))
        return KIND_LIGHT;
    return KIND_EMPTY;
}

static void draw_entity_icon(ImDrawList *dl, ImVec2 c, int kind, ImU32 color)
{
    if (kind == KIND_MESH) {
        ImVec2 pts[4] = {ImVec2(c.x, c.y - 5.5f), ImVec2(c.x + 5.5f, c.y - 1.5f),
                         ImVec2(c.x, c.y + 5.5f), ImVec2(c.x - 5.5f, c.y - 1.5f)};
        dl->AddConvexPolyFilled(pts, 4, color);
        dl->AddLine(pts[0], ImVec2(c.x, c.y + 1.0f), pal::u(pal::panel, 0.85f), 1.2f);
        dl->AddLine(pts[3], ImVec2(c.x, c.y + 1.0f), pal::u(pal::panel, 0.85f), 1.2f);
        dl->AddLine(pts[1], ImVec2(c.x, c.y + 1.0f), pal::u(pal::panel, 0.85f), 1.2f);
    } else if (kind == KIND_LIGHT) {
        dl->AddCircleFilled(c, 3.0f, color, 12);
        for (int i = 0; i < 4; ++i) {
            float a = (float)i * (CE_PI * 0.5f) + CE_PI * 0.25f;
            ImVec2 d(cosf(a), sinf(a));
            dl->AddLine(ImVec2(c.x + d.x * 4.6f, c.y + d.y * 4.6f),
                        ImVec2(c.x + d.x * 6.8f, c.y + d.y * 6.8f), color, 1.4f);
        }
    } else {
        dl->AddCircle(c, 4.5f, color, 14, 1.5f);
        dl->AddCircleFilled(c, 1.4f, color, 8);
    }
}

static uint64_t hierarchy_key(ce_entity e)
{
    return ((uint64_t)e.generation << 32) | (uint64_t)e.id;
}

static bool hierarchy_collapsed(const Editor *ed, ce_entity e)
{
    uint64_t key = hierarchy_key(e);
    return std::find(ed->collapsed.begin(), ed->collapsed.end(), key) != ed->collapsed.end();
}

static void hierarchy_toggle_collapsed(Editor *ed, ce_entity e)
{
    uint64_t key = hierarchy_key(e);
    std::vector<uint64_t>::iterator it = std::find(ed->collapsed.begin(), ed->collapsed.end(), key);
    if (it != ed->collapsed.end())
        ed->collapsed.erase(it);
    else
        ed->collapsed.push_back(key);
}

static bool hierarchy_match(const Editor *ed, ce_entity e, const char *filter)
{
    if (filter == NULL || filter[0] == '\0')
        return true;
    if (contains_ci(ce_scene_get_name(ed->scene, e), filter))
        return true;
    int kind = entity_kind(ed, e);
    return contains_ci(kind == KIND_LIGHT ? "light" : kind == KIND_MESH ? "mesh" : "empty", filter);
}

/* Reparents one entity while preserving the rest of the selection. */
static bool hierarchy_reparent(Editor *ed, ce_entity child, ce_entity parent)
{
    if (child.id == 0 || same_entity(child, parent))
        return false;
    if (same_entity(ce_scene_get_parent(ed->scene, child), parent))
        return false;
    if (parent.id != 0 && is_descendant_of(ed->scene, parent, child)) {
        toast(ed, true, "Cannot parent an entity to its own child");
        return false;
    }
    ce_entity saved[CE_WORKSHOP_SELECTION_MAX];
    int n = ce_workshop_selection(ed->workshop, saved, CE_WORKSHOP_SELECTION_MAX);
    bool ok = ce_workshop_select(ed->workshop, child) &&
              ce_workshop_set_parent(ed->workshop, parent);
    restore_selection(ed->workshop, saved, n);
    if (ok) {
        ed->dirty = true;
        reset_selection_sync(ed);
        if (parent.id != 0)
            toast(ed, false, "Parented %s to %s", ce_scene_get_name(ed->scene, child),
                  ce_scene_get_name(ed->scene, parent));
        else
            toast(ed, false, "Unparented %s", ce_scene_get_name(ed->scene, child));
    }
    return ok;
}

struct HierarchyView {
    Editor *ed;
    ce_entity entities[CE_MAX_ENTITIES];
    int total;
    bool flat;
    bool anything;
};

static bool hierarchy_has_children(const HierarchyView &view, ce_entity parent)
{
    for (int i = 0; i < view.total; ++i) {
        ce_entity c = view.entities[i];
        if (!same_entity(c, parent) &&
            same_entity(ce_scene_get_parent(view.ed->scene, c), parent))
            return true;
    }
    return false;
}

static void hierarchy_row(HierarchyView &view, ce_entity e, int depth, bool has_children,
                          bool collapsed)
{
    Editor *ed = view.ed;
    ce_scene *scene = ed->scene;
    const char *name = ce_scene_get_name(scene, e);
    int kind = entity_kind(ed, e);
    ce_entity sel = selected_entity(ed);
    bool is_selected = ce_workshop_is_selected(ed->workshop, e);
    bool is_primary = same_entity(sel, e);
    bool visible = ce_scene_is_visible(scene, e);
    bool active = ce_scene_is_active(scene, e);

    ImGui::PushID((int)e.id);
    ImVec2 row_min = ImGui::GetCursorScreenPos();
    const float row_h = 26.0f;
    const float eye_w = 26.0f;
    float full_w = ImGui::GetContentRegionAvail().x;
    float sel_w = fmaxf(full_w - eye_w, 20.0f);
    float indent = 8.0f + (float)depth * 14.0f;
    float arrow_x = row_min.x + indent;

    if (ImGui::Selectable("##row", is_selected,
                          ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_SpanAllColumns,
                          ImVec2(sel_w, row_h))) {
        ImVec2 mouse = ImGui::GetIO().MousePos;
        bool on_arrow = has_children && mouse.x >= arrow_x - 3.0f &&
                        mouse.x <= arrow_x + 15.0f && mouse.y >= row_min.y &&
                        mouse.y <= row_min.y + row_h;
        if (on_arrow) {
            hierarchy_toggle_collapsed(ed, e);
        } else if (ImGui::GetIO().KeyCtrl) {
            ce_workshop_select_toggle(ed->workshop, e);
        } else {
            ce_workshop_select(ed->workshop, e);
        }
        sel = selected_entity(ed);
        is_selected = ce_workshop_is_selected(ed->workshop, e);
        is_primary = same_entity(sel, e);
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        focus_entity(ed, e);

    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !is_selected)
        ce_workshop_select(ed->workshop, e);

    if (ImGui::BeginDragDropSource()) {
        ce_entity payload = e;
        ImGui::SetDragDropPayload("CW_ENTITY", &payload, sizeof(payload));
        ImGui::TextUnformatted(name);
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
        const ImGuiPayload *p = ImGui::AcceptDragDropPayload("CW_ENTITY");
        if (p != NULL && p->DataSize == (int)sizeof(ce_entity) && p->IsDelivery()) {
            ce_entity dragged;
            memcpy(&dragged, p->Data, sizeof(dragged));
            if (!same_entity(dragged, e))
                hierarchy_reparent(ed, dragged, e);
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem("##row_ctx")) {
        ce_entity parent = ce_scene_get_parent(scene, e);
        if (ImGui::MenuItem("Rename"))
            request_rename(ed, e);
        if (ImGui::MenuItem("Duplicate", "Ctrl+D")) {
            if (!is_selected)
                ce_workshop_select(ed->workshop, e);
            editor_duplicate(ed);
        }
        if (ImGui::MenuItem("Delete", "Del")) {
            if (!is_selected)
                ce_workshop_select(ed->workshop, e);
            editor_delete(ed);
        }
        bool vis = visible;
        if (ImGui::MenuItem("Visible", "H", &vis) && vis != visible)
            set_entity_visible(ed, e, vis);
        if (parent.id != 0) {
            if (ImGui::MenuItem("Unparent"))
                hierarchy_reparent(ed, e, CE_ENTITY_INVALID);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Frame Selected", "F"))
            focus_entity(ed, e);
        ImGui::EndPopup();
    }

    ImVec2 row_max(row_min.x + full_w, row_min.y + row_h);
    ImDrawList *dl = ImGui::GetWindowDrawList();

    if (is_selected) {
        ImVec4 bar = is_primary ? pal::accent : pal::mix(pal::accent, pal::bg, 0.45f);
        dl->AddRectFilled(ImVec2(row_min.x + 1.0f, row_min.y + 4.0f),
                          ImVec2(row_min.x + 4.0f, row_max.y - 4.0f), pal::u(bar), 2.0f);
    }

    if (has_children) {
        ImVec2 c(arrow_x + 5.0f, row_min.y + row_h * 0.5f);
        ImU32 arrow_col = pal::u(is_selected ? pal::text : pal::muted);
        if (collapsed) {
            ImVec2 pts[3] = {ImVec2(c.x - 2.5f, c.y - 4.5f), ImVec2(c.x + 3.5f, c.y),
                             ImVec2(c.x - 2.5f, c.y + 4.5f)};
            dl->AddTriangleFilled(pts[0], pts[1], pts[2], arrow_col);
        } else {
            ImVec2 pts[3] = {ImVec2(c.x - 4.5f, c.y - 2.5f), ImVec2(c.x + 4.5f, c.y - 2.5f),
                             ImVec2(c.x, c.y + 3.5f)};
            dl->AddTriangleFilled(pts[0], pts[1], pts[2], arrow_col);
        }
    }

    ImVec4 icon_col = kind == KIND_LIGHT ? pal::accent
                     : kind == KIND_MESH ? ImVec4(0.76f, 0.78f, 0.82f, 1.0f)
                                         : pal::muted;
    if (!visible || !active)
        icon_col = pal::mix(icon_col, pal::bg, 0.55f);
    ImVec2 icon_c(arrow_x + 20.0f, row_min.y + row_h * 0.5f);
    draw_entity_icon(dl, icon_c, kind, pal::u(icon_col));

    ImVec4 text_col = is_primary ? pal::text
                     : is_selected ? ImVec4(0.90f, 0.90f, 0.88f, 1.0f)
                                   : ImVec4(0.80f, 0.81f, 0.82f, 1.0f);
    if (!visible || !active)
        text_col = pal::faint;
    float fs = ImGui::GetFontSize();
    dl->PushClipRect(ImVec2(arrow_x + 32.0f, row_min.y),
                     ImVec2(row_min.x + sel_w - 4.0f, row_max.y), true);
    dl->AddText(ed->font_ui, fs, ImVec2(arrow_x + 34.0f, row_min.y + (row_h - fs) * 0.5f + 0.5f),
                pal::u(text_col), name);
    dl->PopClipRect();

    ImGui::SetCursorScreenPos(ImVec2(row_min.x + sel_w, row_min.y));
    if (ImGui::InvisibleButton("##eye", ImVec2(eye_w, row_h))) {
        if (set_entity_visible(ed, e, !visible))
            ed->dirty = true;
    }
    bool eye_hover = ImGui::IsItemHovered();
    if (eye_hover)
        ImGui::SetTooltip(visible ? "Hide entity  (H)" : "Show entity  (H)");
    {
        ImVec2 ic(row_min.x + sel_w + eye_w * 0.5f, row_min.y + row_h * 0.5f);
        if (visible) {
            ImU32 col = pal::u(eye_hover ? pal::accent : (active ? pal::muted : pal::faint));
            dl->AddCircle(ic, 5.5f, col, 14, 1.4f);
            if (active)
                dl->AddCircleFilled(ic, 2.0f, col, 8);
        } else {
            ImU32 col = pal::u(eye_hover ? pal::accent : pal::faint);
            dl->AddCircle(ic, 5.5f, col, 14, 1.2f);
            dl->AddLine(ImVec2(ic.x - 5.0f, ic.y + 4.5f), ImVec2(ic.x + 5.0f, ic.y - 4.5f), col,
                        1.5f);
        }
    }
    ImGui::PopID();
}

static void hierarchy_node(HierarchyView &view, ce_entity e, int depth)
{
    if (depth > 64)
        return;
    Editor *ed = view.ed;
    bool has_children = hierarchy_has_children(view, e);
    bool collapsed = has_children && hierarchy_collapsed(ed, e);
    hierarchy_row(view, e, depth, has_children, collapsed);
    if (!has_children || collapsed)
        return;
    for (int i = 0; i < view.total; ++i) {
        ce_entity c = view.entities[i];
        if (!same_entity(c, e) && same_entity(ce_scene_get_parent(ed->scene, c), e)) {
            view.anything = true;
            hierarchy_node(view, c, depth + 1);
        }
    }
}

static void draw_hierarchy(Editor *ed, float x, float y, float width, float height)
{
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal::panel);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::Begin("##hierarchy", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse);

    HierarchyView view;
    view.ed = ed;
    view.total = ce_scene_list_entities(ed->scene, view.entities, CE_MAX_ENTITIES);
    view.flat = ed->filter[0] != '\0';
    view.anything = false;

    int visible_count = 0;
    for (int i = 0; i < view.total; ++i) {
        if (hierarchy_match(ed, view.entities[i], ed->filter))
            ++visible_count;
    }
    char count_label[64];
    snprintf(count_label, sizeof(count_label), "%d / %d", visible_count, view.total);
    panel_header(ed, "HIERARCHY", count_label, pal::muted);

    /* Search */
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, pal::bg);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.080f, 0.087f, 0.100f, 1.0f));
    ImGui::InputTextWithHint("##hier_search", "Search entities...", ed->filter, sizeof(ed->filter));
    ImGui::PopStyleColor(2);
    ImGui::Dummy(ImVec2(0.0f, 3.0f));

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 4.0f));
    ImGui::BeginChild("##hier_list", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_None);

    if (view.flat) {
        for (int i = 0; i < view.total; ++i) {
            ce_entity e = view.entities[i];
            if (!hierarchy_match(ed, e, ed->filter))
                continue;
            view.anything = true;
            hierarchy_row(view, e, 0, false, false);
        }
    } else {
        for (int i = 0; i < view.total; ++i) {
            ce_entity e = view.entities[i];
            if (ce_scene_get_parent(ed->scene, e).id != 0)
                continue;
            view.anything = true;
            hierarchy_node(view, e, 0);
        }
    }

    if (!view.anything) {
        ImVec2 c = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::PushFont(ed->font_small);
        const char *msg = ed->filter[0] != '\0' ? "No entities match the search" : "Scene is empty";
        float tw = ImGui::CalcTextSize(msg).x;
        ImGui::GetWindowDrawList()->AddText(ed->font_small, ImGui::GetFontSize(),
                                            ImVec2(c.x + (w - tw) * 0.5f, c.y + 26.0f),
                                            pal::u(pal::faint), msg);
        ImGui::PopFont();
    }

    if (ImGui::BeginPopupContextWindow("##hier_ctx",
                                       ImGuiPopupFlags_MouseButtonRight |
                                           ImGuiPopupFlags_NoOpenOverItems)) {
        if (ImGui::MenuItem("Select All", "Ctrl+A"))
            ce_workshop_select_all(ed->workshop);
        if (ImGui::MenuItem("Deselect All", "Esc"))
            ce_workshop_clear_selection(ed->workshop);
        ImGui::Separator();
        if (ImGui::MenuItem("Expand All")) {
            ed->collapsed.clear();
        }
        if (ImGui::MenuItem("Collapse All")) {
            ed->collapsed.clear();
            for (int i = 0; i < view.total; ++i) {
                if (hierarchy_has_children(view, view.entities[i]))
                    ed->collapsed.push_back(hierarchy_key(view.entities[i]));
            }
        }
        ImGui::Separator();
        add_menu_items(ed);
        ImGui::EndPopup();
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);

    ImGui::End();
    ImGui::PopStyleColor(2);
}

/* ------------------------------------------------------------------------- */
/* Inspector panel                                                           */
/* ------------------------------------------------------------------------- */

static const float kInspectorLabelX = 66.0f;

static void inspector_label(Editor *ed, const char *label)
{
    (void)ed;
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::SameLine(kInspectorLabelX);
}

static bool inspector_drag3(Editor *ed, const char *id, float v[3], float speed, float lo,
                            float hi, const char *fmt, const char *label = NULL)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool changed = ImGui::DragFloat3(id, v, speed, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemActivated()) {
        if (label != NULL)
            ce_workshop_checkpoint_labeled(ed->workshop, label);
        else
            ce_workshop_checkpoint(ed->workshop);
    }
    return changed;
}

static bool inspector_slider(Editor *ed, const char *id, float *v, float lo, float hi,
                             const char *fmt = "%.2f", const char *label = NULL)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool changed = ImGui::SliderFloat(id, v, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemActivated()) {
        if (label != NULL)
            ce_workshop_checkpoint_labeled(ed->workshop, label);
        else
            ce_workshop_checkpoint(ed->workshop);
    }
    return changed;
}

static bool inspector_checkbox(Editor *ed, const char *label, bool *v,
                               const char *checkpoint_label = NULL)
{
    bool changed = ImGui::Checkbox(label, v);
    if (ImGui::IsItemActivated()) {
        if (checkpoint_label != NULL)
            ce_workshop_checkpoint_labeled(ed->workshop, checkpoint_label);
        else
            ce_workshop_checkpoint(ed->workshop);
    }
    return changed;
}

static void draw_inspector_empty(Editor *ed)
{
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float center_x = ImGui::GetCursorPosX() + avail.x * 0.5f;
    ImGui::Dummy(ImVec2(0.0f, 54.0f));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 c(p.x + avail.x * 0.5f, p.y + 26.0f);
    dl->AddCircle(c, 26.0f, pal::u(pal::line), 32, 2.0f);
    dl->AddLine(ImVec2(c.x - 10.0f, c.y), ImVec2(c.x + 10.0f, c.y), pal::u(pal::faint), 2.0f);
    dl->AddLine(ImVec2(c.x, c.y - 10.0f), ImVec2(c.x, c.y + 10.0f), pal::u(pal::faint), 2.0f);
    ImGui::Dummy(ImVec2(0.0f, 58.0f));

    ImGui::PushFont(ed->font_bold);
    const char *title = "Nothing selected";
    float tw = ImGui::CalcTextSize(title).x;
    ImGui::SetCursorPosX(center_x - tw * 0.5f);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    ImGui::PopFont();

    ImGui::PushFont(ed->font_small);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
    const char *lines[] = {
        "Click an object in the viewport,",
        "or pick one from the hierarchy.",
        "",
        "Ctrl+click rows to multi-select,",
        "Tab cycles, Ctrl+A selects all.",
        "",
        "Right-drag orbits, middle-drag pans,",
        "the wheel zooms, F frames the selection.",
    };
    for (int i = 0; i < CE_ARRAY_COUNT(lines); ++i) {
        float w = ImGui::CalcTextSize(lines[i]).x;
        ImGui::SetCursorPosX(center_x - w * 0.5f);
        ImGui::TextUnformatted(lines[i]);
    }
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

/* ------------------------------------------------------------------------- */
/* Inspector tab                                                             */
/* ------------------------------------------------------------------------- */

static void draw_inspector_tab(Editor *ed)
{
    ce_scene *scene = ed->scene;
    ce_entity sel = selected_entity(ed);
    int sel_count = ce_workshop_selection_count(ed->workshop);

    char right_label[64];
    if (sel.id != 0)
        snprintf(right_label, sizeof(right_label), "#%03u", (unsigned)sel.id);
    else
        snprintf(right_label, sizeof(right_label), "NO SELECTION");
    panel_header(ed, "INSPECTOR", right_label, sel.id != 0 ? pal::muted : pal::faint);

    if (sel.id == 0) {
        draw_inspector_empty(ed);
        return;
    }

    if (ed->inspector_entity.id != sel.id || ed->inspector_entity.generation != sel.generation) {
        ed->inspector_entity = sel;
        copy_text(ed->name_buf, sizeof(ed->name_buf), ce_scene_get_name(scene, sel));
    }

    if (sel_count > 1) {
        char banner[160];
        snprintf(banner, sizeof(banner), "MULTI-SELECT  /  %d entities  /  editing %s", sel_count,
                 ce_scene_get_name(scene, sel));
        ImGui::PushFont(ed->font_small);
        ImGui::PushStyleColor(ImGuiCol_Text, pal::accent);
        ImGui::TextWrapped("%s", banner);
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
    }

    /* --- identity ------------------------------------------------------- */
    ce_mesh *mesh = NULL;
    ce_material mat = ce_material_default();
    bool has_mesh = ce_scene_get_mesh(scene, sel, &mesh, &mat);
    ce_v3 light_color = ce_v3_make(0, 0, 0);
    float light_intensity = 0.0f, light_range = 10.0f;
    bool has_light = ce_scene_get_light(scene, sel, &light_color, &light_intensity, &light_range);

    char kind_line[96];
    if (has_mesh)
        snprintf(kind_line, sizeof(kind_line), "MESH  /  %s", mesh_name(ed, mesh));
    else if (has_light)
        snprintf(kind_line, sizeof(kind_line), "POINT LIGHT");
    else
        snprintf(kind_line, sizeof(kind_line), "EMPTY TRANSFORM");
    ImGui::PushFont(ed->font_small);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::accent);
    ImGui::TextUnformatted(kind_line);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f, 1.0f));

    inspector_label(ed, "Name");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputText("##name", ed->name_buf, sizeof(ed->name_buf));
    if (ImGui::IsItemActivated())
        ce_workshop_checkpoint_labeled(ed->workshop, "Rename");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        const char *new_name = ed->name_buf[0] != '\0' ? ed->name_buf : "Entity";
        ce_scene_set_name(scene, sel, new_name);
        copy_text(ed->name_buf, sizeof(ed->name_buf), ce_scene_get_name(scene, sel));
        ed->dirty = true;
    }

    ImGui::Dummy(ImVec2(0.0f, 2.0f));
    {
        float half = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
        char dup_label[48], del_label[48];
        if (sel_count > 1) {
            snprintf(dup_label, sizeof(dup_label), "Duplicate (%d)", sel_count);
            snprintf(del_label, sizeof(del_label), "Delete (%d)", sel_count);
        } else {
            snprintf(dup_label, sizeof(dup_label), "Duplicate");
            snprintf(del_label, sizeof(del_label), "Delete");
        }
        if (ImGui::Button(dup_label, ImVec2(half, 28.0f)))
            editor_duplicate(ed);
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.15f, 0.14f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.42f, 0.19f, 0.17f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.52f, 0.22f, 0.19f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.98f, 0.84f, 0.82f, 1.0f));
        if (ImGui::Button(del_label, ImVec2(half, 28.0f)))
            editor_delete(ed);
        ImGui::PopStyleColor(4);
    }

    /* --- transform ------------------------------------------------------ */
    section_header(ed, "TRANSFORM");
    {
        ce_v3 p = ce_scene_get_local_position(scene, sel);
        float v[3] = {p.x, p.y, p.z};
        inspector_label(ed, "Position");
        if (inspector_drag3(ed, "##pos", v, 0.02f, -200.0f, 200.0f, "%.2f", "Transform")) {
            ce_scene_set_local_position(scene, sel, to_v3(v));
            ed->dirty = true;
        }
        ce_v3 r = ce_scene_get_local_rotation(scene, sel);
        from_v3(r, v);
        inspector_label(ed, "Rotation");
        if (inspector_drag3(ed, "##rot", v, 0.25f, -3600.0f, 3600.0f, "%.1f", "Transform")) {
            ce_scene_set_local_rotation(scene, sel, to_v3(v));
            ed->dirty = true;
        }
        ce_v3 s = ce_scene_get_local_scale(scene, sel);
        from_v3(s, v);
        inspector_label(ed, "Scale");
        if (inspector_drag3(ed, "##scale", v, 0.01f, 0.01f, 100.0f, "%.2f", "Transform")) {
            ce_scene_set_local_scale(scene, sel, to_v3(v));
            ed->dirty = true;
        }
    }

    ce_entity parent = ce_scene_get_parent(scene, sel);
    {
        ce_entity list[CE_MAX_ENTITIES];
        int total = ce_scene_list_entities(scene, list, CE_MAX_ENTITIES);
        const char *preview = parent.id != 0 ? ce_scene_get_name(scene, parent) : "None";
        inspector_label(ed, "Parent");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##parent", preview, ImGuiComboFlags_HeightLarge)) {
            if (ImGui::Selectable("None", parent.id == 0) && parent.id != 0)
                reparent_primary_to(ed, CE_ENTITY_INVALID);
            for (int i = 0; i < total; ++i) {
                ce_entity cand = list[i];
                if (same_entity(cand, sel) || is_descendant_of(scene, cand, sel))
                    continue;
                bool is_sel = same_entity(cand, parent);
                ImGui::PushID((int)cand.id);
                if (ImGui::Selectable(ce_scene_get_name(scene, cand), is_sel) && !is_sel)
                    reparent_primary_to(ed, cand);
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }

    /* --- material ------------------------------------------------------- */
    if (has_mesh) {
        section_header(ed, "MATERIAL");
        int preset_index = material_preset_index(ed, mat);
        const char *preview = preset_index >= 0 ? ed->materials[(size_t)preset_index].name : "Custom";
        inspector_label(ed, "Preset");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##preset", preview, ImGuiComboFlags_HeightLarge)) {
            for (size_t i = 0; i < ed->materials.size(); ++i) {
                bool is_sel = (int)i == preset_index;
                ImGui::PushID((int)i);
                if (ImGui::Selectable(ed->materials[i].name, is_sel)) {
                    if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                        ce_scene_set_material(scene, sel, &ed->materials[i].material);
                        mat = ed->materials[i].material;
                        ed->dirty = true;
                    }
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }

        bool mat_changed = false;

        inspector_label(ed, "Albedo");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##albedo", texture_name(ed, mat.albedo))) {
            if (ImGui::Selectable("None", mat.albedo == NULL)) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                    mat.albedo = NULL;
                    mat_changed = true;
                }
            }
            for (size_t i = 0; i < ed->textures.size(); ++i) {
                bool is_sel = mat.albedo == ed->textures[i].texture;
                ImGui::PushID((int)i);
                if (ImGui::Selectable(ed->textures[i].name, is_sel) && !is_sel) {
                    if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                        mat.albedo = ed->textures[i].texture;
                        mat_changed = true;
                    }
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }

        float tint[4] = {mat.tint.x, mat.tint.y, mat.tint.z, mat.tint.w};
        inspector_label(ed, "Tint");
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool tint_changed = ImGui::ColorEdit4(
            "##tint", tint, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf);
        if (ImGui::IsItemActivated())
            ce_workshop_checkpoint_labeled(ed->workshop, "Tint");
        if (tint_changed) {
            mat.tint = ce_v4_make(tint[0], tint[1], tint[2], tint[3]);
            mat_changed = true;
        }

        float rough = mat.roughness;
        inspector_label(ed, "Rough");
        if (inspector_slider(ed, "##rough", &rough, 0.0f, 1.0f, "%.2f", "Material")) {
            mat.roughness = rough;
            mat_changed = true;
        }

        float metal = mat.metallic;
        inspector_label(ed, "Metal");
        if (inspector_slider(ed, "##metal", &metal, 0.0f, 1.0f, "%.2f", "Material")) {
            mat.metallic = metal;
            mat_changed = true;
        }

        float emissive[3] = {mat.emissive.x, mat.emissive.y, mat.emissive.z};
        inspector_label(ed, "Emit");
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool emissive_changed = ImGui::ColorEdit3("##emit", emissive, 0);
        if (ImGui::IsItemActivated())
            ce_workshop_checkpoint_labeled(ed->workshop, "Emissive");
        if (emissive_changed) {
            mat.emissive = ce_v3_make(emissive[0], emissive[1], emissive[2]);
            mat_changed = true;
        }

        float cutoff = mat.alpha_cutoff;
        inspector_label(ed, "Cutoff");
        if (inspector_slider(ed, "##cutoff", &cutoff, 0.0f, 1.0f, "%.2f", "Material")) {
            mat.alpha_cutoff = cutoff;
            mat_changed = true;
        }

        inspector_label(ed, "Normal");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##normal", texture_name(ed, mat.normal_map))) {
            if (ImGui::Selectable("None", mat.normal_map == NULL)) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                    mat.normal_map = NULL;
                    mat_changed = true;
                }
            }
            for (size_t i = 0; i < ed->textures.size(); ++i) {
                bool is_sel = mat.normal_map == ed->textures[i].texture;
                ImGui::PushID((int)i);
                if (ImGui::Selectable(ed->textures[i].name, is_sel) && !is_sel) {
                    if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                        mat.normal_map = ed->textures[i].texture;
                        mat_changed = true;
                    }
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        float nstr = mat.normal_strength;
        inspector_label(ed, "N Strength");
        if (inspector_slider(ed, "##nstr", &nstr, 0.0f, 4.0f, "%.2f", "Material")) {
            mat.normal_strength = nstr;
            mat_changed = true;
        }

        {
            bool water = mat.water_enabled;
            if (ImGui::Checkbox("Water material", &water) && water != mat.water_enabled) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                    if (water)
                        mat = ce_material_water();
                    else
                        mat.water_enabled = false;
                    mat_changed = true;
                }
            }
            if (mat.water_enabled) {
                float sc[4] = {mat.water.shallow_color.r, mat.water.shallow_color.g,
                               mat.water.shallow_color.b, mat.water.shallow_color.a};
                inspector_label(ed, "Shallow");
                if (ImGui::ColorEdit4("##water_shallow", sc, ImGuiColorEditFlags_AlphaBar)) {
                    mat.water.shallow_color = ce_color_make(sc[0], sc[1], sc[2], sc[3]);
                    mat_changed = true;
                }
                float dc[4] = {mat.water.deep_color.r, mat.water.deep_color.g,
                               mat.water.deep_color.b, mat.water.deep_color.a};
                inspector_label(ed, "Deep");
                if (ImGui::ColorEdit4("##water_deep", dc, ImGuiColorEditFlags_AlphaBar)) {
                    mat.water.deep_color = ce_color_make(dc[0], dc[1], dc[2], dc[3]);
                    mat_changed = true;
                }
                struct WaterField { const char *label; const char *id; float *value; float lo; float hi; };
                WaterField wf[] = {
                    {"Clarity", "##w_clarity", &mat.water.clarity, 0.1f, 20.0f},
                    {"Wave Scale", "##w_wscale", &mat.water.wave_scale, 0.1f, 8.0f},
                    {"Wave Str", "##w_wstr", &mat.water.wave_strength, 0.0f, 2.0f},
                    {"Wave Spd", "##w_wspd", &mat.water.wave_speed, 0.0f, 4.0f},
                    {"Refraction", "##w_refr", &mat.water.refraction, 0.0f, 0.1f},
                    {"Dispersion", "##w_disp", &mat.water.dispersion, 0.0f, 1.0f},
                    {"Reflection", "##w_refl", &mat.water.reflection, 0.0f, 1.0f},
                    {"Foam", "##w_foam", &mat.water.foam, 0.0f, 1.0f},
                    {"Specular", "##w_spec", &mat.water.specular, 0.0f, 4.0f},
                    {"Caustics", "##w_caust", &mat.water.caustics, 0.0f, 2.0f},
                };
                for (int i = 0; i < CE_ARRAY_COUNT(wf); ++i) {
                    inspector_label(ed, wf[i].label);
                    if (inspector_slider(ed, wf[i].id, wf[i].value, wf[i].lo, wf[i].hi, "%.3f",
                                         "Material"))
                        mat_changed = true;
                }
            }
        }

        {
            bool hair = mat.hair_enabled;
            if (ImGui::Checkbox("Hair strands", &hair) && hair != mat.hair_enabled) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                    mat.hair_enabled = hair;
                    mat_changed = true;
                }
            }
            if (mat.hair_enabled) {
                float hc[4] = {mat.hair.tint.r, mat.hair.tint.g, mat.hair.tint.b,
                               mat.hair.tint.a};
                inspector_label(ed, "Hair Color");
                ImGui::SetNextItemWidth(-FLT_MIN);
                bool hc_changed = ImGui::ColorEdit4(
                    "##hair_tint", hc,
                    ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf);
                if (ImGui::IsItemActivated())
                    ce_workshop_checkpoint_labeled(ed->workshop, "Hair Color");
                ImGui::SetItemTooltip("Strand colour, multiplied by the material Tint");
                if (hc_changed) {
                    mat.hair.tint = ce_color_make(hc[0], hc[1], hc[2], hc[3]);
                    mat_changed = true;
                }
                struct HairField { const char *label; const char *id; float *value; float lo; float hi; const char *fmt; };
                HairField hf[] = {
                    {"Density", "##h_density", &mat.hair.density, 1.0f, 2000.0f, "%.0f"},
                    {"Length", "##h_length", &mat.hair.length, 0.01f, 2.0f, "%.2f"},
                    {"Thickness", "##h_thick", &mat.hair.thickness, 0.001f, 0.1f, "%.4f"},
                    {"Taper", "##h_taper", &mat.hair.taper, 0.0f, 1.0f, "%.2f"},
                    {"Clump", "##h_clump", &mat.hair.clump, 0.0f, 1.0f, "%.2f"},
                    {"Clump Scale", "##h_cscale", &mat.hair.clump_scale, 0.5f, 40.0f, "%.2f"},
                    {"Frizz", "##h_frizz", &mat.hair.frizz, 0.0f, 1.0f, "%.2f"},
                    {"Flow", "##h_flow", &mat.hair.flow, 0.0f, 1.0f, "%.2f"},
                    {"Gravity", "##h_gravity", &mat.hair.gravity, 0.0f, 2.0f, "%.2f"},
                    {"Wind Str", "##h_wstr", &mat.hair.wind_strength, 0.0f, 2.0f, "%.2f"},
                    {"Roughness", "##h_rough", &mat.hair.roughness, 0.05f, 1.0f, "%.2f"},
                };
                for (int i = 0; i < CE_ARRAY_COUNT(hf); ++i) {
                    inspector_label(ed, hf[i].label);
                    if (inspector_slider(ed, hf[i].id, hf[i].value, hf[i].lo, hf[i].hi,
                                         hf[i].fmt, "Material"))
                        mat_changed = true;
                }
                float segs = (float)mat.hair.segments;
                inspector_label(ed, "Segments");
                if (inspector_slider(ed, "##h_segments", &segs, 2.0f, 12.0f, "%.0f",
                                     "Material")) {
                    int s = (int)(segs + 0.5f);
                    if (s < 2)
                        s = 2;
                    if (s > 12)
                        s = 12;
                    mat.hair.segments = s;
                    mat_changed = true;
                }
                int seed = (int)mat.hair.seed;
                inspector_label(ed, "Seed");
                ImGui::SetNextItemWidth(-FLT_MIN);
                bool seed_changed = ImGui::InputInt("##h_seed", &seed, 1, 16);
                if (ImGui::IsItemActivated())
                    ce_workshop_checkpoint_labeled(ed->workshop, "Material");
                if (seed_changed) {
                    mat.hair.seed = (uint32_t)seed;
                    mat_changed = true;
                }
                float wind[3] = {mat.hair.wind.x, mat.hair.wind.y, mat.hair.wind.z};
                inspector_label(ed, "Wind");
                if (inspector_drag3(ed, "##h_wind", wind, 0.01f, -4.0f, 4.0f, "%.2f",
                                    "Material")) {
                    mat.hair.wind = ce_v3_make(wind[0], wind[1], wind[2]);
                    mat_changed = true;
                }
            }
        }

        {
            static const char *cull_names[] = {"None", "Back", "Front"};
            static const char *blend_names[] = {"Opaque", "Alpha", "Additive", "Multiply"};
            bool depth_test = mat.state.depth_test;
            if (ImGui::Checkbox("Depth test", &depth_test)) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                    mat.state.depth_test = depth_test;
                    mat_changed = true;
                }
            }
            bool depth_write = mat.state.depth_write;
            if (ImGui::Checkbox("Depth write", &depth_write)) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                    mat.state.depth_write = depth_write;
                    mat_changed = true;
                }
            }
            int cull = (int)mat.state.cull;
            if (cull < 0 || cull > 2)
                cull = 1;
            inspector_label(ed, "Cull");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##mat_cull", cull_names[cull])) {
                for (int i = 0; i < 3; ++i) {
                    if (ImGui::Selectable(cull_names[i], i == cull) && i != cull) {
                        if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                            mat.state.cull = (ce_cull_mode)i;
                            mat_changed = true;
                        }
                    }
                }
                ImGui::EndCombo();
            }
            int blend = (int)mat.state.blend;
            if (blend < 0 || blend > 3)
                blend = 0;
            inspector_label(ed, "Blend");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##mat_blend", blend_names[blend])) {
                for (int i = 0; i < 4; ++i) {
                    if (ImGui::Selectable(blend_names[i], i == blend) && i != blend) {
                        if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                            mat.state.blend = (ce_blend_mode)i;
                            mat_changed = true;
                        }
                    }
                }
                ImGui::EndCombo();
            }
        }

        if (mat_changed) {
            ce_scene_set_material(scene, sel, &mat);
            ed->dirty = true;
        }

        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        inspector_label(ed, "Save As");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##preset_name", "material preset name", ed->preset_name,
                                 sizeof(ed->preset_name));
        float half = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
        if (ImGui::Button("New Preset", ImVec2(half, 24.0f))) {
            if (ed->preset_name[0] == '\0')
                toast(ed, true, "Enter a preset name first");
            else if (material_preset_exists(ed, ed->preset_name))
                toast(ed, true, "Preset '%s' already exists - use Update", ed->preset_name);
            else if (register_or_update_material(ed, ed->preset_name, mat))
                toast(ed, false, "Created preset '%s'", ed->preset_name);
            else
                toast(ed, true, "Could not create preset (limit or bad name)");
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Button("Update Preset", ImVec2(half, 24.0f))) {
            if (ed->preset_name[0] == '\0')
                toast(ed, true, "Enter a preset name first");
            else if (!material_preset_exists(ed, ed->preset_name))
                toast(ed, true, "No preset named '%s' - use New", ed->preset_name);
            else if (register_or_update_material(ed, ed->preset_name, mat))
                toast(ed, false, "Updated preset '%s'", ed->preset_name);
            else
                toast(ed, true, "Could not update preset");
        }
    }

    /* --- light ---------------------------------------------------------- */
    if (has_light || has_mesh) {
        section_header(ed, "POINT LIGHT");
        if (has_light) {
            bool light_changed = false;
            float lc[3] = {light_color.x, light_color.y, light_color.z};
            inspector_label(ed, "Color");
            ImGui::SetNextItemWidth(-FLT_MIN);
            bool color_changed = ImGui::ColorEdit3("##light_color", lc, 0);
            if (ImGui::IsItemActivated())
                ce_workshop_checkpoint_labeled(ed->workshop, "Light Color");
            if (color_changed) {
                light_color = ce_v3_make(lc[0], lc[1], lc[2]);
                light_changed = true;
            }

            float intensity = light_intensity;
            inspector_label(ed, "Intensity");
            if (inspector_slider(ed, "##light_intensity", &intensity, 0.0f, 10.0f, "%.2f", "Light")) {
                light_intensity = intensity;
                light_changed = true;
            }

            float range = light_range;
            inspector_label(ed, "Range");
            if (inspector_slider(ed, "##light_range", &range, 0.5f, 40.0f, "%.1f", "Light")) {
                light_range = range;
                light_changed = true;
            }

            if (light_changed) {
                ce_scene_set_light(scene, sel, light_color, light_intensity, light_range);
                ed->dirty = true;
            }

            if (ImGui::SmallButton("Remove light")) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Light")) {
                    ce_scene_clear_light(scene, sel);
                    ed->dirty = true;
                }
            }
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
            ImGui::TextWrapped("No light on this entity.");
            ImGui::PopStyleColor();
            if (ImGui::Button("Add Point Light", ImVec2(-FLT_MIN, 0.0f))) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Light")) {
                    ce_scene_set_light(scene, sel, ce_v3_make(1.0f, 0.80f, 0.55f), 2.2f, 10.0f);
                    ed->dirty = true;
                }
            }
        }
    }

    /* --- contact shadow ------------------------------------------------- */
    {
        float gy = 0.0f, rx = 0.5f, rz = 0.5f, op = 0.35f;
        bool has_cs = ce_scene_get_shadow(scene, sel, &gy, &rx, &rz, &op);
        section_header(ed, "CONTACT SHADOW");
        if (has_cs) {
            bool cs_changed = false;
            float v[3] = {gy, rx, rz};
            inspector_label(ed, "Ground/Radii");
            if (inspector_drag3(ed, "##cs_g", v, 0.02f, -100.0f, 100.0f, "%.2f", "Shadow")) {
                gy = v[0]; rx = fmaxf(v[1], 0.01f); rz = fmaxf(v[2], 0.01f);
                cs_changed = true;
            }
            inspector_label(ed, "Opacity");
            if (inspector_slider(ed, "##cs_op", &op, 0.0f, 1.0f, "%.2f", "Shadow"))
                cs_changed = true;
            if (cs_changed) {
                ce_scene_set_shadow(scene, sel, gy, rx, rz, op);
                ed->dirty = true;
            }
            if (ImGui::SmallButton("Remove contact shadow")) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Shadow")) {
                    ce_scene_clear_shadow(scene, sel);
                    ed->dirty = true;
                }
            }
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
            ImGui::TextWrapped("No baked contact shadow.");
            ImGui::PopStyleColor();
            if (ImGui::Button("Add Contact Shadow", ImVec2(-FLT_MIN, 0.0f))) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Shadow")) {
                    ce_scene_set_shadow(scene, sel, 0.0f, 0.5f, 0.5f, 0.35f);
                    ed->dirty = true;
                }
            }
        }
    }

    /* --- motion --------------------------------------------------------- */
    {
        ce_v3 velocity = ce_v3_make(0, 0, 0), spin = ce_v3_make(0, 0, 0);
        float bob_amp = 0.0f, bob_speed = 0.0f;
        bool has_motion =
            ce_scene_get_motion(scene, sel, &velocity, &spin, &bob_amp, &bob_speed);
        if (has_motion || has_mesh) {
            section_header(ed, "MOTION");
            if (has_motion) {
                bool motion_changed = false;
                float v[3];
                from_v3(velocity, v);
                inspector_label(ed, "Velocity");
                if (inspector_drag3(ed, "##vel", v, 0.02f, -50.0f, 50.0f, "%.2f", "Motion")) {
                    velocity = to_v3(v);
                    motion_changed = true;
                }
                from_v3(spin, v);
                inspector_label(ed, "Spin");
                if (inspector_drag3(ed, "##spin", v, 0.5f, -3600.0f, 3600.0f, "%.0f", "Motion")) {
                    spin = to_v3(v);
                    motion_changed = true;
                }
                float amp = bob_amp;
                inspector_label(ed, "Bob amp");
                if (inspector_slider(ed, "##bob_amp", &amp, 0.0f, 2.0f, "%.2f", "Motion")) {
                    bob_amp = amp;
                    motion_changed = true;
                }
                float speed = bob_speed;
                inspector_label(ed, "Bob spd");
                if (inspector_slider(ed, "##bob_speed", &speed, 0.0f, 6.0f, "%.2f", "Motion")) {
                    bob_speed = speed;
                    motion_changed = true;
                }
                if (motion_changed) {
                    ce_scene_set_motion(scene, sel, velocity, spin, bob_amp, bob_speed);
                    ed->dirty = true;
                }
                if (ImGui::SmallButton("Remove motion")) {
                    if (ce_workshop_checkpoint_labeled(ed->workshop, "Motion")) {
                        ce_scene_clear_motion(scene, sel);
                        ed->dirty = true;
                    }
                }
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
                ImGui::TextWrapped("Static: velocity and bob motion are off.");
                ImGui::PopStyleColor();
                if (ImGui::Button("Add Motion", ImVec2(-FLT_MIN, 0.0f))) {
                    if (ce_workshop_checkpoint_labeled(ed->workshop, "Motion")) {
                        ce_scene_set_motion(scene, sel, ce_v3_make(0, 0, 0), ce_v3_make(0, 20.0f, 0),
                                            0.05f, 1.0f);
                        ed->dirty = true;
                    }
                }
            }
        }
    }

    /* --- physics body --------------------------------------------------- */
    section_header(ed, "PHYSICS BODY");
    {
        PhysicsBodyDef *body = body_for(ed, sel);
        if (body == NULL) {
            static const char *shape_names[] = {"Box", "Sphere", "Capsule"};
            static const ce_body_shape shape_values[] = {CE_BODY_BOX, CE_BODY_SPHERE,
                                                         CE_BODY_CAPSULE};
            static int new_shape = 0;
            inspector_label(ed, "Shape");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##body_shape_new", shape_names[new_shape])) {
                for (int i = 0; i < 3; ++i) {
                    if (ImGui::Selectable(shape_names[i], i == new_shape))
                        new_shape = i;
                }
                ImGui::EndCombo();
            }
            if (ImGui::Button("Add Rigid Body", ImVec2(-FLT_MIN, 0.0f))) {
                if (body_add(ed, sel, shape_values[new_shape], 1.0f))
                    toast(ed, false, "Added %s body to %s", shape_names[new_shape],
                          ce_scene_get_name(scene, sel));
            }
        } else {
            ce_physics_body_desc &d = body->desc;
            bool changed = false;
            static const char *shape_names[] = {"Sphere", "Box", "Capsule"};
            int shape = (int)d.shape;
            if (shape < 0 || shape > 2)
                shape = 1;
            inspector_label(ed, "Shape");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##body_shape", shape_names[shape])) {
                for (int i = 0; i < 3; ++i) {
                    if (ImGui::Selectable(shape_names[i], i == shape) && i != shape) {
                        d.shape = (ce_body_shape)i;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            inspector_label(ed, "Mass");
            if (inspector_slider(ed, "##body_mass", &d.mass, 0.0f, 100.0f, "%.2f", "Body"))
                changed = true;
            inspector_label(ed, "Radius");
            if (inspector_slider(ed, "##body_radius", &d.radius, 0.05f, 10.0f, "%.2f", "Body"))
                changed = true;
            float he[3] = {d.half_extents.x, d.half_extents.y, d.half_extents.z};
            inspector_label(ed, "Half Ext");
            if (inspector_drag3(ed, "##body_half", he, 0.02f, 0.02f, 50.0f, "%.2f", "Body")) {
                d.half_extents = to_v3(he);
                changed = true;
            }
            inspector_label(ed, "Restitution");
            if (inspector_slider(ed, "##body_rest", &d.restitution, 0.0f, 1.0f, "%.2f", "Body"))
                changed = true;
            inspector_label(ed, "Friction");
            if (inspector_slider(ed, "##body_fric", &d.friction, 0.0f, 1.0f, "%.2f", "Body"))
                changed = true;
            inspector_label(ed, "Damping");
            if (inspector_slider(ed, "##body_damp", &d.linear_damping, 0.0f, 10.0f, "%.2f",
                                 "Body"))
                changed = true;
            float vel[3] = {d.velocity.x, d.velocity.y, d.velocity.z};
            inspector_label(ed, "Velocity");
            if (inspector_drag3(ed, "##body_vel", vel, 0.02f, -100.0f, 100.0f, "%.2f", "Body")) {
                d.velocity = to_v3(vel);
                changed = true;
            }
            bool g = d.use_gravity;
            if (ImGui::Checkbox("Gravity", &g) && g != d.use_gravity) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Body")) {
                    d.use_gravity = g;
                    ed->dirty = true;
                }
            }
            bool trig = d.is_trigger;
            if (ImGui::Checkbox("Trigger volume", &trig) && trig != d.is_trigger) {
                if (ce_workshop_checkpoint_labeled(ed->workshop, "Body")) {
                    d.is_trigger = trig;
                    ed->dirty = true;
                }
            }
            if (changed) {
                ed->dirty = true;
                if (ed->sim_state == SIM_STOPPED)
                    physics_rebuild(ed);
            }
            if (ed->sim_state != SIM_STOPPED) {
                ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
                ImGui::TextWrapped("Stop playback to rebuild bodies from these edits.");
                ImGui::PopStyleColor();
            }
            if (ImGui::SmallButton("Remove body"))
                body_remove(ed, sel);
        }
    }

    /* --- particle emitter ----------------------------------------------- */
    section_header(ed, "PARTICLE EMITTER");
    {
        EmitterDef *em = emitter_for(ed, sel);
        static const char *preset_names[] = {"Dust", "Sparks", "Smoke", "Fire"};
        if (em == NULL) {
            static int new_preset = 0;
            inspector_label(ed, "Preset");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##emitter_preset_new", preset_names[new_preset])) {
                for (int i = 0; i < 4; ++i) {
                    if (ImGui::Selectable(preset_names[i], i == new_preset))
                        new_preset = i;
                }
                ImGui::EndCombo();
            }
            if (ImGui::Button("Add Emitter", ImVec2(-FLT_MIN, 0.0f))) {
                if (emitter_add(ed, sel, new_preset))
                    toast(ed, false, "Added %s emitter to %s", preset_names[new_preset],
                          ce_scene_get_name(scene, sel));
            }
        } else {
            ce_particle_desc &d = em->desc;
            bool enabled = em->enabled;
            if (ImGui::Checkbox("Enabled", &enabled))
                em->enabled = enabled;
            inspector_label(ed, "Preset");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##emitter_preset", preset_names[em->preset & 3])) {
                for (int i = 0; i < 4; ++i) {
                    if (ImGui::Selectable(preset_names[i], i == (em->preset & 3)) &&
                        i != (em->preset & 3))
                        emitter_apply_preset(em, i);
                }
                ImGui::EndCombo();
            }
            bool burst = em->burst;
            if (ImGui::Checkbox("One-shot burst", &burst)) {
                em->burst = burst;
                em->burst_fired = false;
            }
            if (em->burst) {
                inspector_label(ed, "Burst Count");
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::SliderInt("##em_burst_count", &em->burst_count, 1, 512);
            } else {
                inspector_label(ed, "Rate /s");
                if (inspector_slider(ed, "##em_rate", &em->rate, 0.0f, 200.0f, "%.0f"))
                    em->accum = 0.0f;
                inspector_label(ed, "Burst Count");
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::SliderInt("##em_burst_count", &em->burst_count, 1, 512);
            }
            if (ImGui::Button("Burst Now", ImVec2(-FLT_MIN, 0.0f)))
                emitter_emit(ed, *em, em->burst_count > 0 ? em->burst_count : 24);

            inspector_label(ed, "Size Start");
            inspector_slider(ed, "##em_s0", &d.size_start, 0.005f, 4.0f, "%.3f");
            inspector_label(ed, "Size End");
            inspector_slider(ed, "##em_s1", &d.size_end, 0.0f, 4.0f, "%.3f");
            inspector_label(ed, "Life Min");
            inspector_slider(ed, "##em_l0", &d.life_min, 0.05f, 20.0f, "%.2f");
            inspector_label(ed, "Life Max");
            inspector_slider(ed, "##em_l1", &d.life_max, 0.05f, 20.0f, "%.2f");
            float vmin[3] = {d.velocity_min.x, d.velocity_min.y, d.velocity_min.z};
            float vmax[3] = {d.velocity_max.x, d.velocity_max.y, d.velocity_max.z};
            inspector_label(ed, "Vel Min");
            if (inspector_drag3(ed, "##em_vmin", vmin, 0.02f, -50.0f, 50.0f, "%.2f"))
                d.velocity_min = to_v3(vmin);
            inspector_label(ed, "Vel Max");
            if (inspector_drag3(ed, "##em_vmax", vmax, 0.02f, -50.0f, 50.0f, "%.2f"))
                d.velocity_max = to_v3(vmax);
            inspector_label(ed, "Gravity");
            float grav[3] = {d.gravity.x, d.gravity.y, d.gravity.z};
            if (inspector_drag3(ed, "##em_grav", grav, 0.02f, -100.0f, 100.0f, "%.2f"))
                d.gravity = to_v3(grav);
            inspector_label(ed, "Drag");
            inspector_slider(ed, "##em_drag", &d.drag, 0.0f, 10.0f, "%.2f");
            bool radial = d.radial;
            if (ImGui::Checkbox("Radial", &radial))
                d.radial = radial;
            float cs[4] = {d.color_start.r, d.color_start.g, d.color_start.b, d.color_start.a};
            inspector_label(ed, "Color Start");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::ColorEdit4("##em_cs", cs, ImGuiColorEditFlags_AlphaBar))
                d.color_start = ce_color_make(cs[0], cs[1], cs[2], cs[3]);
            float ce[4] = {d.color_end.r, d.color_end.g, d.color_end.b, d.color_end.a};
            inspector_label(ed, "Color End");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::ColorEdit4("##em_ce", ce, ImGuiColorEditFlags_AlphaBar))
                d.color_end = ce_color_make(ce[0], ce[1], ce[2], ce[3]);
            float rmin = d.rotation_min, rmax = d.rotation_max;
            inspector_label(ed, "Spin Min");
            inspector_slider(ed, "##em_rotmin", &rmin, -20.0f, 20.0f, "%.1f");
            inspector_label(ed, "Spin Max");
            inspector_slider(ed, "##em_rotmax", &rmax, -20.0f, 20.0f, "%.1f");
            d.rotation_min = rmin;
            d.rotation_max = rmax;
            if (ImGui::SmallButton("Remove emitter"))
                emitter_remove(ed, sel);
        }
    }

    /* --- animation binding ---------------------------------------------- */
    section_header(ed, "ANIMATION");
    {
        int ap_index = anim_player_find(ed, sel);
        if (ap_index >= 0) {
            AnimPlayerEntry &ap = ed->anim_players[(size_t)ap_index];
            const char *cname = ap.clip_index >= 0 && (size_t)ap.clip_index < ed->clips.size()
                                    ? ed->clips[(size_t)ap.clip_index].name
                                    : "None";
            ImGui::PushStyleColor(ImGuiCol_Text, pal::accent);
            ImGui::TextWrapped("Bound to clip '%s'", cname);
            ImGui::PopStyleColor();
            if (ImGui::SmallButton("Unbind animation"))
                anim_player_unbind(ed, sel);
        } else if (ed->clips.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
            ImGui::TextWrapped("No clips yet - create one in the Animate tab.");
            ImGui::PopStyleColor();
        } else {
            if (ed->selected_clip < 0 || (size_t)ed->selected_clip >= ed->clips.size())
                ed->selected_clip = 0;
            const char *preview = ed->clips[(size_t)ed->selected_clip].name;
            inspector_label(ed, "Clip");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##anim_bind_clip", preview)) {
                for (size_t i = 0; i < ed->clips.size(); ++i) {
                    bool is_sel = (int)i == ed->selected_clip;
                    if (ImGui::Selectable(ed->clips[i].name, is_sel))
                        ed->selected_clip = (int)i;
                }
                ImGui::EndCombo();
            }
            if (ImGui::Button("Bind to Clip", ImVec2(-FLT_MIN, 0.0f))) {
                if (anim_player_bind(ed, sel, ed->selected_clip))
                    toast(ed, false, "Bound %s to '%s'", ce_scene_get_name(scene, sel),
                          ed->clips[(size_t)ed->selected_clip].name);
            }
        }
        if (ed->sim_state == SIM_PLAYING && ap_index >= 0) {
            AnimPlayerEntry &ap = ed->anim_players[(size_t)ap_index];
            ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
            ImGui::Text("t = %.2f s  speed %.2f", ap.player.time, ap.player.speed);
            ImGui::PopStyleColor();
        }
    }

    /* --- flags and tags ------------------------------------------------- */
    section_header(ed, "ENTITY");
    {
        bool visible = ce_scene_is_visible(scene, sel);
        bool v = visible;
        if (ImGui::Checkbox("Visible", &v) && v != visible) {
            if (ce_workshop_set_visible(ed->workshop, v))
                ed->dirty = true;
        }
        bool active = ce_scene_is_active(scene, sel);
        bool a = active;
        if (ImGui::Checkbox("Active", &a) && a != active) {
            if (ce_workshop_set_active(ed->workshop, a))
                ed->dirty = true;
        }
        if (has_mesh) {
            bool shadow = ce_scene_casts_shadow(scene, sel);
            bool sc = shadow;
            if (inspector_checkbox(ed, "Casts shadow", &sc, "Shadow") && sc != shadow) {
                ce_scene_set_shadow_caster(scene, sel, sc);
                ed->dirty = true;
            }
        }

        uint32_t tags = ce_scene_get_tags(scene, sel);
        float row_x = ImGui::GetCursorPosX();
        inspector_label(ed, "Tags");
        for (int bit = 0; bit < 8; ++bit) {
            if (bit == 4)
                ImGui::SetCursorPosX(row_x + kInspectorLabelX);
            else if (bit != 0 && bit != 4)
                ImGui::SameLine(0.0f, 4.0f);
            bool on = (tags & (1u << bit)) != 0;
            ImGui::PushID(bit);
            if (on) {
                ImGui::PushStyleColor(ImGuiCol_Button, pal::accent);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal::mix(pal::accent, pal::text, 0.2f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal::accent);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.09f, 0.075f, 0.05f, 1.0f));
            }
            char label[8];
            snprintf(label, sizeof(label), "%d", bit + 1);
            if (ImGui::Button(label, ImVec2(24.0f, 24.0f))) {
                uint32_t next = on ? (tags & ~(1u << bit)) : (tags | (1u << bit));
                if (ce_workshop_set_tags(ed->workshop, next))
                    ed->dirty = true;
            }
            if (on)
                ImGui::PopStyleColor(4);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Tag bit %d", bit);
            ImGui::PopID();
        }
    }

    ImGui::Dummy(ImVec2(0.0f, 8.0f));
}

/* ------------------------------------------------------------------------- */
/* World / render settings tab                                               */
/* ------------------------------------------------------------------------- */

static bool world_slider(const char *id, float *v, float lo, float hi, const char *fmt = "%.2f")
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::SliderFloat(id, v, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp);
}

static bool world_drag3(const char *id, float v[3], float speed, float lo, float hi,
                        const char *fmt)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::DragFloat3(id, v, speed, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp);
}

static bool world_color3(const char *id, float v[3])
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::ColorEdit3(id, v, 0);
}

static int world_button_grid(const char *const *labels, int count, int columns)
{
    int clicked = -1;
    const float spacing = 4.0f;
    float avail = ImGui::GetContentRegionAvail().x;
    float bw = (avail - spacing * (float)(columns - 1)) / (float)columns;
    if (bw < 20.0f)
        bw = 20.0f;
    for (int i = 0; i < count; ++i) {
        if ((i % columns) != 0)
            ImGui::SameLine(0.0f, spacing);
        ImGui::PushID(i);
        if (ImGui::Button(labels[i], ImVec2(bw, 24.0f)))
            clicked = i;
        ImGui::PopID();
    }
    return clicked;
}

static void draw_world_tab(Editor *ed)
{
    EnvState &e = ed->env;
    panel_header(ed, "WORLD", "LIVE", pal::good);

    section_header(ed, "CAMERA");
    inspector_label(ed, "FOV");
    world_slider("##fov", &e.fov, 20.0f, 100.0f, "%.0f");
    {
        static const char *views[] = {"Front", "Back", "Left", "Right", "Top", "Reset"};
        int clicked = world_button_grid(views, 6, 3);
        if (clicked >= 0)
            camera_preset(ed, clicked);
    }

    section_header(ed, "LIGHTING");
    inspector_label(ed, "Look");
    {
        static const char *looks[] = {"Studio", "Noon", "Golden", "Sunset", "Night", "Overcast"};
        int clicked = world_button_grid(looks, 6, 3);
        if (clicked >= 0) {
            lighting_preset(ed, clicked);
            toast(ed, false, "%s lighting", looks[clicked]);
        }
    }
    {
        float v[3] = {e.sun_dir.x, e.sun_dir.y, e.sun_dir.z};
        inspector_label(ed, "Sun Dir");
        if (world_drag3("##sun_dir", v, 0.02f, -1.0f, 1.0f, "%.2f")) {
            if (fabsf(v[0]) + fabsf(v[1]) + fabsf(v[2]) > 0.0001f)
                e.sun_dir = ce_v3_make(v[0], v[1], v[2]);
        }
        float c[3] = {e.sun_color.x, e.sun_color.y, e.sun_color.z};
        inspector_label(ed, "Sun Col");
        if (world_color3("##sun_color", c))
            e.sun_color = ce_v3_make(c[0], c[1], c[2]);
        inspector_label(ed, "Sun Int");
        world_slider("##sun_int", &e.sun_intensity, 0.0f, 4.0f);

        c[0] = e.ambient_sky.x; c[1] = e.ambient_sky.y; c[2] = e.ambient_sky.z;
        inspector_label(ed, "Amb Sky");
        if (world_color3("##amb_sky", c))
            e.ambient_sky = ce_v3_make(c[0], c[1], c[2]);
        c[0] = e.ambient_ground.x; c[1] = e.ambient_ground.y; c[2] = e.ambient_ground.z;
        inspector_label(ed, "Amb Gnd");
        if (world_color3("##amb_gnd", c))
            e.ambient_ground = ce_v3_make(c[0], c[1], c[2]);

        c[0] = e.fog_color.x; c[1] = e.fog_color.y; c[2] = e.fog_color.z;
        inspector_label(ed, "Fog Col");
        if (world_color3("##fog_col", c))
            e.fog_color = ce_v3_make(c[0], c[1], c[2]);
        inspector_label(ed, "Fog Dens");
        world_slider("##fog_dens", &e.fog_density, 0.0f, 0.2f, "%.3f");

        inspector_label(ed, "Height");
        world_slider("##hfog_h", &e.height_fog_height, -10.0f, 40.0f, "%.1f");
        inspector_label(ed, "Falloff");
        world_slider("##hfog_f", &e.height_fog_falloff, 0.0f, 4.0f, "%.2f");

        c[0] = e.backdrop_top.x; c[1] = e.backdrop_top.y; c[2] = e.backdrop_top.z;
        inspector_label(ed, "Back Top");
        if (world_color3("##back_top", c))
            e.backdrop_top = ce_v3_make(c[0], c[1], c[2]);
        c[0] = e.backdrop_horizon.x; c[1] = e.backdrop_horizon.y; c[2] = e.backdrop_horizon.z;
        inspector_label(ed, "Horizon");
        if (world_color3("##back_hor", c))
            e.backdrop_horizon = ce_v3_make(c[0], c[1], c[2]);
    }

    section_header(ed, "POST PROCESSING");
    ImGui::Checkbox("Post processing", &ed->post_enabled);
    inspector_label(ed, "Exposure");
    world_slider("##exposure", &e.exposure, 0.0f, 4.0f);
    inspector_label(ed, "Contrast");
    world_slider("##contrast", &e.contrast, 0.0f, 2.0f);
    inspector_label(ed, "Saturate");
    world_slider("##saturation", &e.saturation, 0.0f, 2.0f);
    inspector_label(ed, "Tone Map");
    {
        static const char *maps[] = {"None", "Reinhard", "ACES", "AgX"};
        int current = e.tone_mapping;
        if (current < 0 || current > 3)
            current = 0;
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##tone_map", maps[current])) {
            for (int i = 0; i < 4; ++i) {
                if (ImGui::Selectable(maps[i], i == current))
                    e.tone_mapping = i;
            }
            ImGui::EndCombo();
        }
    }
    inspector_label(ed, "Vignette");
    world_slider("##vignette", &e.post_fx.vignette, 0.0f, 1.0f);
    inspector_label(ed, "Grain");
    world_slider("##grain", &e.post_fx.grain, 0.0f, 0.05f, "%.3f");
    inspector_label(ed, "Chroma");
    world_slider("##chroma", &e.post_fx.chromatic_aberration, 0.0f, 0.05f, "%.3f");
    inspector_label(ed, "Scanline");
    world_slider("##scanlines", &e.post_fx.scanlines, 0.0f, 1.0f);

    section_header(ed, "EFFECTS");
    ImGui::Checkbox("Bloom", &e.bloom_enabled);
    inspector_label(ed, "Intensity");
    world_slider("##bloom_i", &e.bloom.intensity, 0.0f, 4.0f);
    inspector_label(ed, "Threshold");
    world_slider("##bloom_t", &e.bloom.threshold, 0.0f, 4.0f);
    inspector_label(ed, "Knee");
    world_slider("##bloom_k", &e.bloom.knee, 0.0f, 1.0f);
    inspector_label(ed, "Radius");
    world_slider("##bloom_r", &e.bloom.radius, 0.25f, 3.0f);

    ImGui::Checkbox("SSAO", &e.ssao_enabled);
    inspector_label(ed, "AO Radius");
    world_slider("##ssao_r", &e.ssao.radius, 0.05f, 8.0f);
    inspector_label(ed, "AO Int");
    world_slider("##ssao_i", &e.ssao.intensity, 0.0f, 4.0f);
    inspector_label(ed, "AO Bias");
    world_slider("##ssao_b", &e.ssao.bias, 0.0f, 1.0f, "%.3f");
    inspector_label(ed, "AO Power");
    world_slider("##ssao_p", &e.ssao.power, 0.25f, 4.0f);

    ImGui::Checkbox("Global illumination", &e.gi_enabled);
    inspector_label(ed, "GI Strength");
    world_slider("##gi_strength", &e.gi_strength, 0.0f, 2.0f);

    section_header(ed, "SHADOWS & AA");
    ImGui::Checkbox("Sun shadows", &ed->shadows_enabled);
    inspector_label(ed, "Shadow Soft");
    world_slider("##shadow_soft", &e.shadow_softness, 0.0f, 1.0f);
    inspector_label(ed, "MSAA");
    {
        static const struct {
            const char *label;
            int samples;
        } options[] = {{"Off", 0}, {"2x", 2}, {"4x", 4}, {"8x", 8}};
        int current = 0;
        for (int i = 0; i < CE_ARRAY_COUNT(options); ++i) {
            if (options[i].samples == e.msaa)
                current = i;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##msaa", options[current].label)) {
            for (int i = 0; i < CE_ARRAY_COUNT(options); ++i) {
                if (ImGui::Selectable(options[i].label, i == current))
                    e.msaa = options[i].samples;
            }
            ImGui::EndCombo();
        }
    }
    ImGui::Checkbox("Light beacons", &ed->show_beacons);
    ImGui::Checkbox("Ground grid", &ed->wire_grid);

    {
        const char *mode_names[] = {"Fitted", "Cascaded"};
        int mode = (e.shadow.mode == CE_SHADOW_MODE_CASCADED) ? 1 : 0;
        inspector_label(ed, "Shadow Mode");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##shadow_mode", mode_names[mode])) {
            for (int i = 0; i < 2; ++i) {
                if (ImGui::Selectable(mode_names[i], i == mode))
                    e.shadow.mode = i == 0 ? CE_SHADOW_MODE_FITTED : CE_SHADOW_MODE_CASCADED;
            }
            ImGui::EndCombo();
        }
        inspector_label(ed, "Cascades");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("##shadow_cascades", &e.shadow.cascade_count, 1, 4);
        inspector_label(ed, "Split Lambda");
        world_slider("##shadow_lambda", &e.shadow.split_lambda, 0.0f, 1.0f);
        inspector_label(ed, "Max Distance");
        world_slider("##shadow_dist", &e.shadow.max_distance, 0.0f, 200.0f, "%.0f");
        inspector_label(ed, "Bias");
        world_slider("##shadow_bias", &e.shadow.bias, 0.0f, 0.02f, "%.4f");
        ImGui::Checkbox("Point light shadows", &e.shadow.point_shadows);
        inspector_label(ed, "Point Res");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("##shadow_pres", &e.shadow.point_resolution, 128, 1024);
        inspector_label(ed, "Point Range");
        world_slider("##shadow_prange", &e.shadow.point_range, 1.0f, 60.0f, "%.1f");
    }

    ImGui::Checkbox("TAA", &e.taa.enabled);
    if (e.taa.enabled) {
        inspector_label(ed, "History");
        world_slider("##taa_hist", &e.taa.history_weight, 0.0f, 0.98f);
        inspector_label(ed, "Jitter");
        world_slider("##taa_jitter", &e.taa.jitter_scale, 0.0f, 1.0f);
        inspector_label(ed, "Motion Scale");
        world_slider("##taa_motion", &e.taa.motion_scale, 0.25f, 2.0f);
        inspector_label(ed, "Neighborhood");
        world_slider("##taa_clamp", &e.taa.neighborhood_clamp, 0.0f, 1.0f);
        inspector_label(ed, "Max History");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("##taa_max", &e.taa.max_history, 1, 64);
    }

    section_header(ed, "SKY & CLOUDS");
    ImGui::Checkbox("Volumetric clouds", &e.clouds_enabled);
    if (e.clouds_enabled) {
        static const char *cloud_presets[] = {"Cumulus", "Stratus", "Cumulonimbus",
                                              "Cirrus deck", "Stratocumulus"};
        inspector_label(ed, "Preset");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##cloud_preset", cloud_presets[e.cloud_preset])) {
            for (int i = 0; i < 5; ++i) {
                if (ImGui::Selectable(cloud_presets[i], i == e.cloud_preset) &&
                    i != e.cloud_preset) {
                    e.cloud_preset = i;
                    e.clouds = ce_cloud_settings_preset((ce_cloud_preset)i);
                }
            }
            ImGui::EndCombo();
        }
        inspector_label(ed, "Coverage");
        world_slider("##cloud_cov", &e.clouds.coverage, 0.0f, 1.0f);
        inspector_label(ed, "Density");
        world_slider("##cloud_dens", &e.clouds.density, 0.0f, 0.2f, "%.3f");
        inspector_label(ed, "Speed");
        world_slider("##cloud_speed", &e.clouds.speed, 0.0f, 60.0f, "%.1f");
        inspector_label(ed, "Steps");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("##cloud_steps", &e.clouds.steps, 8, 64);
        inspector_label(ed, "Brightness");
        world_slider("##cloud_bright", &e.clouds.brightness, 0.0f, 4.0f);
        inspector_label(ed, "Scattering");
        world_slider("##cloud_scat", &e.clouds.scattering, 0.0f, 2.0f);
        inspector_label(ed, "Silver Lining");
        world_slider("##cloud_silver", &e.clouds.silver_lining, 0.0f, 2.0f);
        inspector_label(ed, "Warp");
        world_slider("##cloud_warp", &e.clouds.warp, 0.0f, 2.0f);
        inspector_label(ed, "Detail");
        world_slider("##cloud_detail", &e.clouds.detail, 0.0f, 1.0f);
        inspector_label(ed, "Shadow Str");
        world_slider("##cloud_shadow", &e.clouds.shadow_strength, 0.0f, 1.0f);
    }

    ImGui::Checkbox("Cirrus layer", &e.cirrus_enabled);
    if (e.cirrus_enabled) {
        static const char *patterns[] = {"Cirrus", "Cirrocumulus"};
        int pat = (int)e.cirrus.pattern;
        if (pat < 0 || pat > 1)
            pat = 0;
        inspector_label(ed, "Pattern");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##cirrus_pattern", patterns[pat])) {
            for (int i = 0; i < 2; ++i) {
                if (ImGui::Selectable(patterns[i], i == pat) && i != pat)
                    e.cirrus = ce_cirrus_settings_preset((ce_cirrus_pattern)i);
            }
            ImGui::EndCombo();
        }
        inspector_label(ed, "Coverage");
        world_slider("##cirrus_cov", &e.cirrus.coverage, 0.0f, 1.0f);
        inspector_label(ed, "Density");
        world_slider("##cirrus_dens", &e.cirrus.density, 0.0f, 0.1f, "%.4f");
        inspector_label(ed, "Speed");
        world_slider("##cirrus_speed", &e.cirrus.speed, 0.0f, 20.0f, "%.1f");
        inspector_label(ed, "Stretch");
        world_slider("##cirrus_stretch", &e.cirrus.stretch, 1.0f, 16.0f, "%.1f");
        inspector_label(ed, "Brightness");
        world_slider("##cirrus_bright", &e.cirrus.brightness, 0.0f, 4.0f);
    }

    section_header(ed, "TIME OF DAY");
    ImGui::Checkbox("Use time of day", &e.tod_enabled);
    if (e.tod_enabled) {
        inspector_label(ed, "Time (hours)");
        world_slider("##tod_time", &e.tod.time_hours, 0.0f, 24.0f, "%.2f");
        inspector_label(ed, "Latitude");
        world_slider("##tod_lat", &e.tod.latitude_degrees, -66.0f, 66.0f, "%.1f");
        inspector_label(ed, "Day of Year");
        world_slider("##tod_day", &e.tod.day_of_year, 1.0f, 365.0f, "%.0f");
        inspector_label(ed, "Sun Intensity");
        world_slider("##tod_sun", &e.tod.sun_intensity, 0.0f, 8.0f);
        inspector_label(ed, "Moon Intensity");
        world_slider("##tod_moon", &e.tod.moon_intensity, 0.0f, 2.0f);
        inspector_label(ed, "Fog Density");
        world_slider("##tod_fog", &e.tod.fog_density, 0.0f, 0.1f, "%.4f");
        inspector_label(ed, "Stars");
        world_slider("##tod_stars", &e.tod.star_intensity, 0.0f, 4.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("Time of day overrides the manual sun, ambient, fog and backdrop "
                           "above while enabled.");
        ImGui::PopStyleColor();
    }

    section_header(ed, "ATMOSPHERE FX");
    ImGui::Checkbox("Light shafts", &e.light_shafts.enabled);
    if (e.light_shafts.enabled) {
        inspector_label(ed, "Strength");
        world_slider("##shafts_strength", &e.light_shafts.strength, 0.0f, 4.0f);
        inspector_label(ed, "Density");
        world_slider("##shafts_density", &e.light_shafts.density, 0.0f, 0.2f, "%.3f");
        inspector_label(ed, "Samples");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderInt("##shafts_samples", &e.light_shafts.samples, 1, 64);
        inspector_label(ed, "Decay");
        world_slider("##shafts_decay", &e.light_shafts.decay, 0.0f, 1.0f);
        inspector_label(ed, "Max Distance");
        world_slider("##shafts_dist", &e.light_shafts.max_distance, 1.0f, 500.0f, "%.0f");
    }
    ImGui::Checkbox("Cloud temporal reprojection", &e.cloud_temporal.enabled);
    if (e.cloud_temporal.enabled) {
        inspector_label(ed, "History");
        world_slider("##ct_hist", &e.cloud_temporal.history_weight, 0.0f, 0.98f);
        inspector_label(ed, "Clamp");
        world_slider("##ct_clamp", &e.cloud_temporal.clamp_strength, 0.0f, 1.0f);
        inspector_label(ed, "Reprojection");
        world_slider("##ct_reproj", &e.cloud_temporal.reprojection_scale, 0.0f, 2.0f);
    }
    ImGui::Checkbox("Ray tracing", &e.ray_tracing);

    section_header(ed, "SIMULATION");
    {
        float g[3] = {ed->physics_gravity.x, ed->physics_gravity.y, ed->physics_gravity.z};
        inspector_label(ed, "Gravity");
        if (world_drag3("##sim_gravity", g, 0.05f, -100.0f, 100.0f, "%.2f"))
            ed->physics_gravity = ce_v3_make(g[0], g[1], g[2]);
        ImGui::Checkbox("Ground plane", &ed->physics_ground_enabled);
        inspector_label(ed, "Ground Y");
        world_slider("##sim_ground_y", &ed->physics_ground_y, -20.0f, 20.0f, "%.2f");
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("Add rigid bodies and emitters per entity in the Inspector, bind "
                           "clips in Animate, then press Play (F5).");
        ImGui::PopStyleColor();
    }

    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    if (ImGui::Button("Reset Environment", ImVec2(-FLT_MIN, 28.0f)))
        reset_env(ed);
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
}

/* ------------------------------------------------------------------------- */
/* Assets tab                                                                */
/* ------------------------------------------------------------------------- */

static void draw_assets_tab(Editor *ed)
{
    panel_header(ed, "ASSETS", "LIBRARY", pal::good);
    ce_scene *scene = ed->scene;
    ce_entity sel = selected_entity(ed);

    section_header(ed, "MODEL IMPORT");
    inspector_label(ed, "Model Path");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##model_path", "models/thing.obj", ed->model_path,
                             sizeof(ed->model_path));
    if (ImGui::Button("Import Model", ImVec2(-FLT_MIN, 26.0f)))
        asset_import_model(ed, ed->model_path);
    if (!ed->models.empty()) {
        for (size_t i = 0; i < ed->models.size(); ++i) {
            ModelEntry &m = ed->models[i];
            ImGui::PushID((int)i);
            ImGui::PushStyleColor(ImGuiCol_Text, pal::text);
            ImGui::TextUnformatted(m.name);
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
            ImGui::Text("%d parts", m.model != NULL ? ce_model_part_count(m.model) : 0);
            ImGui::PopStyleColor();
            float half = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
            if (ImGui::Button("Spawn", ImVec2(half, 22.0f))) {
                ce_v3 at = placement_spot(ed, 0.0f);
                ce_entity e = asset_spawn_model(ed, (int)i, at);
                if (e.id != 0)
                    toast(ed, false, "Spawned model '%s'", m.name);
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::Button("Remove", ImVec2(half, 22.0f))) {
                if (asset_remove_model(ed, (int)i)) {
                    ImGui::PopID();
                    break;
                }
            }
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            ImGui::PopID();
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("No imported models yet.");
        ImGui::PopStyleColor();
    }

    section_header(ed, "TEXTURE IMPORT");
    inspector_label(ed, "Texture Path");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##texture_path", "textures/wood.png", ed->texture_path,
                             sizeof(ed->texture_path));
    if (ImGui::Button("Import Texture", ImVec2(-FLT_MIN, 26.0f)))
        asset_import_texture(ed, ed->texture_path);

    if (ImGui::CollapsingHeader("Registered textures")) {
        ce_mesh *sel_mesh = NULL;
        ce_material sel_mat = ce_material_default();
        bool sel_has_mesh = sel.id != 0 && ce_scene_get_mesh(scene, sel, &sel_mesh, &sel_mat);
        for (size_t i = 0; i < ed->textures.size(); ++i) {
            ImGui::PushID((int)i + 1000);
            ImGui::TextUnformatted(ed->textures[i].name);
            ImGui::SameLine();
            if (ImGui::SmallButton("Apply Albedo")) {
                if (!sel_has_mesh) {
                    toast(ed, true, "Select a mesh entity first");
                } else if (ce_workshop_checkpoint_labeled(ed->workshop, "Material")) {
                    sel_mat.albedo = ed->textures[i].texture;
                    ce_scene_set_material(scene, sel, &sel_mat);
                    ed->dirty = true;
                    toast(ed, false, "Applied '%s' to selected material", ed->textures[i].name);
                }
            }
            ImGui::PopID();
        }
    }

    section_header(ed, "PREFABS");
    inspector_label(ed, "Prefab Name");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##prefab_name", "optional capture name", ed->prefab_name,
                             sizeof(ed->prefab_name));
    if (ImGui::Button("Capture Selected", ImVec2(-FLT_MIN, 26.0f)))
        prefab_capture_selected(ed);
    inspector_label(ed, "Prefab File");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##prefab_path", "prefab.cepref", ed->prefab_path,
                             sizeof(ed->prefab_path));
    if (ImGui::Button("Load Prefab File", ImVec2(-FLT_MIN, 26.0f)))
        prefab_load_file(ed, ed->prefab_path);

    if (!ed->prefabs.empty()) {
        for (size_t i = 0; i < ed->prefabs.size(); ++i) {
            PrefabEntry &pe = ed->prefabs[i];
            ImGui::PushID((int)i + 2000);
            ImGui::TextUnformatted(pe.name);
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
            ImGui::Text("%d ent", pe.prefab != NULL ? ce_prefab_entity_count(pe.prefab) : 0);
            ImGui::PopStyleColor();
            float half = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
            if (ImGui::Button("Instantiate", ImVec2(half, 22.0f)))
                prefab_instantiate_entry(ed, (int)i);
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::Button("Save", ImVec2(half, 22.0f)))
                prefab_save_entry(ed, (int)i, ed->prefab_path);
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            ImGui::PopID();
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("No prefabs captured or loaded.");
        ImGui::PopStyleColor();
    }

    ImGui::Dummy(ImVec2(0.0f, 8.0f));
}

/* ------------------------------------------------------------------------- */
/* Animate tab                                                               */
/* ------------------------------------------------------------------------- */

static void draw_anim_tab(Editor *ed)
{
    char right[32];
    snprintf(right, sizeof(right), "%d CLIPS", (int)ed->clips.size());
    panel_header(ed, "ANIMATE", right, ed->clips.empty() ? pal::faint : pal::good);
    ce_scene *scene = ed->scene;

    section_header(ed, "CLIPS");
    inspector_label(ed, "New Clip");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##clip_name", "Clip name", ed->clip_name_buf,
                             sizeof(ed->clip_name_buf));
    {
        float half = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
        if (ImGui::Button("New Clip", ImVec2(half, 24.0f))) {
            anim_clip_add(ed, ed->clip_name_buf);
            ed->clip_name_buf[0] = '\0';
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Button("Delete Clip", ImVec2(half, 24.0f)) && !ed->clips.empty()) {
            char removed[48];
            copy_text(removed, sizeof(removed), ed->clips[(size_t)ed->selected_clip].name);
            anim_clip_remove(ed, ed->selected_clip);
            toast(ed, false, "Deleted clip '%s'", removed);
        }
    }

    if (ed->clips.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("Create a clip to author position, rotation or scale keyframes, "
                           "then bind it to an entity.");
        ImGui::PopStyleColor();
        return;
    }

    if (ed->selected_clip < 0 || (size_t)ed->selected_clip >= ed->clips.size())
        ed->selected_clip = 0;

    ImGui::BeginChild("##clip_list", ImVec2(0.0f, 84.0f), ImGuiChildFlags_Borders);
    for (size_t i = 0; i < ed->clips.size(); ++i) {
        ImGui::PushID((int)i);
        bool selected = (int)i == ed->selected_clip;
        if (ImGui::Selectable(ed->clips[i].name, selected) && !selected) {
            ed->selected_clip = (int)i;
            ed->selected_track = 0;
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::Text("%.2fs", ed->clips[i].duration);
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::EndChild();

    int ci = ed->selected_clip;
    if (ed->selected_track < 0)
        ed->selected_track = 0;
    if (!ed->clips[(size_t)ci].tracks.empty() &&
        (size_t)ed->selected_track >= ed->clips[(size_t)ci].tracks.size())
        ed->selected_track = (int)ed->clips[(size_t)ci].tracks.size() - 1;

    /* Value helper: start new keys at the bound entity's current transform. */
    auto default_value = [&](ce_anim_channel ch) -> ce_v3 {
        ce_v3 v = ch == CE_ANIM_SCALE ? ce_v3_make(1.0f, 1.0f, 1.0f) : ce_v3_make(0, 0, 0);
        for (size_t i = 0; i < ed->anim_players.size(); ++i) {
            AnimPlayerEntry &ap = ed->anim_players[i];
            if (ap.clip_index != ci)
                continue;
            ce_entity e = resolve_entity_ref(ed, &ap.entity, ap.entity_name);
            if (e.id == 0)
                continue;
            if (ch == CE_ANIM_POSITION)
                v = ce_scene_get_local_position(scene, e);
            else if (ch == CE_ANIM_ROTATION)
                v = ce_scene_get_local_rotation(scene, e);
            else if (ch == CE_ANIM_SCALE)
                v = ce_scene_get_local_scale(scene, e);
            break;
        }
        return v;
    };

    section_header(ed, "TRACKS");
    {
        static const char *ch_names[] = {"Position", "Rotation", "Scale"};
        static int new_channel = 0;
        static int new_interp = CE_ANIM_LINEAR;
        static const char *interp_names[] = {"Step", "Linear", "Smooth"};
        inspector_label(ed, "Channel");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##track_channel", ch_names[new_channel])) {
            for (int i = 0; i < 3; ++i) {
                if (ImGui::Selectable(ch_names[i], i == new_channel))
                    new_channel = i;
            }
            ImGui::EndCombo();
        }
        inspector_label(ed, "Interp");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##track_interp", interp_names[new_interp])) {
            for (int i = 0; i < 3; ++i) {
                if (ImGui::Selectable(interp_names[i], i == new_interp))
                    new_interp = i;
            }
            ImGui::EndCombo();
        }
        if (ImGui::Button("Add Track", ImVec2(-FLT_MIN, 24.0f))) {
            AnimTrackDef tr;
            tr.channel = (ce_anim_channel)new_channel;
            tr.interp = (ce_anim_interp)new_interp;
            AnimKeyDef key;
            key.time = 0.0f;
            key.value = default_value(tr.channel);
            tr.keys.push_back(key);
            ed->clips[(size_t)ci].tracks.push_back(tr);
            ed->selected_track = (int)ed->clips[(size_t)ci].tracks.size() - 1;
            anim_clip_rebuild(ed, ci);
        }
    }

    if (ed->clips[(size_t)ci].tracks.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("No tracks in this clip.");
        ImGui::PopStyleColor();
    } else {
        ImGui::BeginChild("##track_list", ImVec2(0.0f, 74.0f), ImGuiChildFlags_Borders);
        static const char *ch_names[] = {"Position", "Rotation", "Scale"};
        for (size_t t = 0; t < ed->clips[(size_t)ci].tracks.size(); ++t) {
            AnimTrackDef &tr = ed->clips[(size_t)ci].tracks[t];
            ImGui::PushID((int)t);
            char label[64];
            int ch = (int)tr.channel;
            if (ch < 0 || ch > 2)
                ch = 0;
            snprintf(label, sizeof(label), "%s  (%d keys)", ch_names[ch], (int)tr.keys.size());
            bool selected = (int)t == ed->selected_track;
            if (ImGui::Selectable(label, selected) && !selected)
                ed->selected_track = (int)t;
            ImGui::PopID();
        }
        ImGui::EndChild();

        if (ImGui::SmallButton("Delete Track")) {
            ed->clips[(size_t)ci].tracks.erase(ed->clips[(size_t)ci].tracks.begin() +
                                               ed->selected_track);
            if (ed->selected_track >= (int)ed->clips[(size_t)ci].tracks.size())
                ed->selected_track = (int)ed->clips[(size_t)ci].tracks.size() - 1;
            if (ed->selected_track < 0)
                ed->selected_track = 0;
            anim_clip_rebuild(ed, ci);
        }

        if (!ed->clips[(size_t)ci].tracks.empty()) {
            AnimTrackDef &tr = ed->clips[(size_t)ci].tracks[(size_t)ed->selected_track];
            static const char *interp_names[] = {"Step", "Linear", "Smooth"};
            int interp = (int)tr.interp;
            if (interp < 0 || interp > 2)
                interp = 1;
            bool rebuild = false;
            inspector_label(ed, "Interp");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##track_interp_sel", interp_names[interp])) {
                for (int i = 0; i < 3; ++i) {
                    if (ImGui::Selectable(interp_names[i], i == interp) && i != interp) {
                        tr.interp = (ce_anim_interp)i;
                        rebuild = true;
                    }
                }
                ImGui::EndCombo();
            }

            section_header(ed, "KEYS");
            int delete_key = -1;
            for (size_t k = 0; k < tr.keys.size(); ++k) {
                AnimKeyDef &key = tr.keys[k];
                ImGui::PushID((int)k);
                float kv[3] = {key.value.x, key.value.y, key.value.z};
                ImGui::SetNextItemWidth(62.0f);
                if (ImGui::DragFloat("##kt", &key.time, 0.02f, 0.0f, 3600.0f, "%.2f",
                                     ImGuiSliderFlags_AlwaysClamp))
                    rebuild = true;
                ImGui::SameLine(0.0f, 4.0f);
                ImGui::SetNextItemWidth(-64.0f);
                if (ImGui::DragFloat3("##kv", kv, 0.02f, -2000.0f, 2000.0f, "%.2f",
                                      ImGuiSliderFlags_AlwaysClamp)) {
                    key.value = to_v3(kv);
                    rebuild = true;
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::SmallButton("x"))
                    delete_key = (int)k;
                ImGui::PopID();
            }
            if (delete_key >= 0) {
                tr.keys.erase(tr.keys.begin() + delete_key);
                rebuild = true;
            }
            if (ImGui::Button("Add Key", ImVec2(-FLT_MIN, 24.0f))) {
                AnimKeyDef key;
                key.time = tr.keys.empty() ? 0.0f : tr.keys.back().time + 0.5f;
                key.value = default_value(tr.channel);
                tr.keys.push_back(key);
                rebuild = true;
            }
            if (rebuild) {
                anim_clip_rebuild(ed, ci);
                for (size_t i = 0; i < ed->anim_players.size(); ++i) {
                    AnimPlayerEntry &ap = ed->anim_players[i];
                    if (ap.clip_index == ci && ap.player.clip != NULL) {
                        ap.player.entity = resolve_entity_ref(ed, &ap.entity, ap.entity_name);
                        ce_anim_player_update(&ap.player, scene, 0.0f);
                    }
                }
            }
        }
    }

    section_header(ed, "BOUND ENTITIES");
    ce_entity sel = selected_entity(ed);
    if (sel.id != 0) {
        if (ImGui::Button("Bind Selected Entity", ImVec2(-FLT_MIN, 24.0f))) {
            if (anim_player_bind(ed, sel, ci)) {
                int pidx = anim_player_find(ed, sel);
                if (pidx >= 0) {
                    AnimPlayerEntry &ap = ed->anim_players[(size_t)pidx];
                    ap.player.entity = sel;
                    ce_anim_player_update(&ap.player, scene, 0.0f);
                }
                toast(ed, false, "Bound '%s' to '%s'", ce_scene_get_name(scene, sel),
                      ed->clips[(size_t)ci].name);
            }
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("Select an entity to bind it to this clip.");
        ImGui::PopStyleColor();
    }

    bool any_bound = false;
    for (size_t i = 0; i < ed->anim_players.size(); ++i) {
        AnimPlayerEntry &ap = ed->anim_players[i];
        if (ap.clip_index != ci)
            continue;
        any_bound = true;
        ImGui::PushID((int)i + 3000);
        ce_entity e = resolve_entity_ref(ed, &ap.entity, ap.entity_name);
        const char *ename = e.id != 0 ? ce_scene_get_name(scene, e) : ap.entity_name;
        ImGui::PushStyleColor(ImGuiCol_Text, pal::accent);
        ImGui::TextUnformatted(ename[0] != '\0' ? ename : "(missing entity)");
        ImGui::PopStyleColor();
        float dur = ed->clips[(size_t)ci].duration;
        if (dur <= 0.0f)
            dur = 1.0f;
        float t = ap.player.time;
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::SliderFloat("##scrub", &t, 0.0f, dur, "%.2f s",
                               ImGuiSliderFlags_AlwaysClamp)) {
            ap.player.entity = e;
            ce_anim_player_seek(&ap.player, t);
            ce_anim_player_update(&ap.player, scene, 0.0f);
        }
        bool loop = ap.player.loop;
        if (ImGui::Checkbox("Loop", &loop))
            ap.player.loop = loop;
        ImGui::SameLine();
        bool playing = ap.player.playing;
        if (ImGui::Checkbox("Playing", &playing)) {
            if (playing)
                ce_anim_player_resume(&ap.player);
            else
                ce_anim_player_pause(&ap.player);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Unbind"))
            anim_player_unbind(ed, e);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::PopID();
    }
    if (!any_bound) {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("No entities bound to this clip.");
        ImGui::PopStyleColor();
    }
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
}

/* ------------------------------------------------------------------------- */
/* Python scratchpad tab                                                     */
/* ------------------------------------------------------------------------- */

static bool script_host_log(ce_pyscript *script, const char *name, const double *args,
                            int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    char buffer[512];
    size_t used = 0;
    buffer[0] = '\0';
    for (int i = 0; i < arg_count && used + 4 < sizeof(buffer); ++i) {
        int wrote = snprintf(buffer + used, sizeof(buffer) - used, "%s%.6g", i > 0 ? " " : "",
                             args[i]);
        if (wrote < 0)
            break;
        used += (size_t)wrote;
        if (used >= sizeof(buffer))
            used = sizeof(buffer) - 1;
    }
    console_log(ed, 0, "%s", buffer);
    if (result != NULL)
        *result = 0.0;
    return true;
}

static bool script_host_entities(ce_pyscript *script, const char *name, const double *args,
                                 int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    (void)args;
    (void)arg_count;
    Editor *ed = (Editor *)user;
    if (result != NULL)
        *result = (double)ce_scene_entity_count(ed->scene);
    return true;
}

static bool script_host_selected(ce_pyscript *script, const char *name, const double *args,
                                 int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    (void)args;
    (void)arg_count;
    Editor *ed = (Editor *)user;
    if (result != NULL)
        *result = (double)selected_entity(ed).id;
    return true;
}

static bool script_host_spawn(ce_pyscript *script, const char *name, const double *args,
                              int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    if (arg_count < 4)
        return false;
    int kind = (int)args[0];
    if (result != NULL)
        *result = 0.0;
    if (kind < 0 || kind > 8)
        return true;
    ce_v3 pos = ce_v3_make((float)args[1], (float)args[2], (float)args[3]);
    ce_entity e = spawn_primitive_impl(ed, (SpawnKind)kind, true, pos, false);
    if (e.id != 0 && result != NULL)
        *result = (double)e.id;
    return true;
}

static bool script_host_move(ce_pyscript *script, const char *name, const double *args,
                             int arg_count, double *result, void *user)
{
    (void)script;
    Editor *ed = (Editor *)user;
    if (result != NULL)
        *result = 0.0;
    if (arg_count < 4)
        return false;
    ce_entity e = entity_by_id(ed, (unsigned)args[0]);
    if (e.id == 0)
        return true;
    if (!ce_workshop_checkpoint_labeled(ed->workshop, "Script Move"))
        return true;
    if (strcmp(name, "translate") == 0) {
        ce_v3 p = ce_scene_get_local_position(ed->scene, e);
        ce_scene_set_local_position(ed->scene, e, ce_v3_add(p, ce_v3_make((float)args[1],
                                                                          (float)args[2],
                                                                          (float)args[3])));
    } else {
        ce_scene_set_local_position(ed->scene, e,
                                    ce_v3_make((float)args[1], (float)args[2], (float)args[3]));
    }
    ed->dirty = true;
    reset_selection_sync(ed);
    if (result != NULL)
        *result = 1.0;
    return true;
}

static bool script_host_rotate(ce_pyscript *script, const char *name, const double *args,
                               int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    if (result != NULL)
        *result = 0.0;
    if (arg_count < 4)
        return false;
    ce_entity e = entity_by_id(ed, (unsigned)args[0]);
    if (e.id == 0)
        return true;
    if (!ce_workshop_checkpoint_labeled(ed->workshop, "Script Rotate"))
        return true;
    ce_scene_set_local_rotation(ed->scene, e,
                                ce_v3_make((float)args[1], (float)args[2], (float)args[3]));
    ed->dirty = true;
    reset_selection_sync(ed);
    if (result != NULL)
        *result = 1.0;
    return true;
}

static bool script_host_scale(ce_pyscript *script, const char *name, const double *args,
                              int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    if (result != NULL)
        *result = 0.0;
    if (arg_count < 4)
        return false;
    ce_entity e = entity_by_id(ed, (unsigned)args[0]);
    if (e.id == 0)
        return true;
    if (!ce_workshop_checkpoint_labeled(ed->workshop, "Script Scale"))
        return true;
    ce_scene_set_local_scale(ed->scene, e,
                             ce_v3_make((float)args[1], (float)args[2], (float)args[3]));
    ed->dirty = true;
    reset_selection_sync(ed);
    if (result != NULL)
        *result = 1.0;
    return true;
}

static bool script_host_remove(ce_pyscript *script, const char *name, const double *args,
                               int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    if (result != NULL)
        *result = 0.0;
    if (arg_count < 1)
        return false;
    ce_entity e = entity_by_id(ed, (unsigned)args[0]);
    if (e.id == 0)
        return true;
    ce_entity saved[CE_WORKSHOP_SELECTION_MAX];
    int n = ce_workshop_selection(ed->workshop, saved, CE_WORKSHOP_SELECTION_MAX);
    bool ok = ce_workshop_select(ed->workshop, e) && ce_workshop_delete_selected(ed->workshop);
    if (!ok)
        restore_selection(ed->workshop, saved, n);
    else
        ed->dirty = true;
    reset_selection_sync(ed);
    if (result != NULL)
        *result = ok ? 1.0 : 0.0;
    return true;
}

static bool script_host_set_visible(ce_pyscript *script, const char *name, const double *args,
                                    int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    if (result != NULL)
        *result = 0.0;
    if (arg_count < 2)
        return false;
    ce_entity e = entity_by_id(ed, (unsigned)args[0]);
    if (e.id == 0)
        return true;
    bool ok = set_entity_visible(ed, e, args[1] != 0.0);
    if (result != NULL)
        *result = ok ? 1.0 : 0.0;
    return true;
}

static bool script_host_set_selected(ce_pyscript *script, const char *name, const double *args,
                                     int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    if (result != NULL)
        *result = 0.0;
    if (arg_count < 1)
        return false;
    ce_entity e = entity_by_id(ed, (unsigned)args[0]);
    bool ok = e.id != 0 && ce_workshop_select(ed->workshop, e);
    if (ok)
        reset_selection_sync(ed);
    if (result != NULL)
        *result = ok ? 1.0 : 0.0;
    return true;
}

static bool script_host_sim_ctl(ce_pyscript *script, const char *name, const double *args,
                                 int arg_count, double *result, void *user)
{
    (void)script;
    (void)args;
    (void)arg_count;
    Editor *ed = (Editor *)user;
    if (strcmp(name, "play") == 0)
        sim_play(ed);
    else if (strcmp(name, "pause") == 0)
        sim_pause(ed);
    else if (strcmp(name, "stop") == 0)
        sim_stop(ed);
    if (result != NULL)
        *result = (double)ed->sim_state;
    return true;
}

static bool script_host_add_body(ce_pyscript *script, const char *name, const double *args,
                                 int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    double ok = 0.0;
    if (arg_count >= 1) {
        ce_entity e = entity_by_id(ed, (unsigned)args[0]);
        double mass = arg_count >= 2 ? args[1] : 1.0;
        if (mass <= 0.0)
            mass = 0.0;
        if (body_add(ed, e, CE_BODY_BOX, (float)mass))
            ok = 1.0;
    }
    if (result != NULL)
        *result = ok;
    return true;
}

static bool script_host_set_gravity(ce_pyscript *script, const char *name, const double *args,
                                    int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    if (arg_count >= 3)
        ed->physics_gravity = ce_v3_make((float)args[0], (float)args[1], (float)args[2]);
    if (result != NULL)
        *result = 0.0;
    return true;
}

static bool script_host_emit(ce_pyscript *script, const char *name, const double *args,
                             int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    int spawned = 0;
    if (ed->particles != NULL && arg_count >= 3) {
        ce_particle_desc d = ce_particle_desc_default();
        d.position = ce_v3_make((float)args[0], (float)args[1], (float)args[2]);
        int count = arg_count >= 4 ? (int)args[3] : 16;
        if (count < 1)
            count = 1;
        spawned = ce_particles_emit(ed->particles, &d, count);
    }
    if (result != NULL)
        *result = (double)spawned;
    return true;
}

static bool script_host_time_of_day(ce_pyscript *script, const char *name, const double *args,
                                    int arg_count, double *result, void *user)
{
    (void)script;
    (void)name;
    Editor *ed = (Editor *)user;
    if (arg_count >= 1) {
        ed->env.tod_enabled = true;
        ed->env.tod.time_hours = (float)args[0];
    }
    if (result != NULL)
        *result = (double)ed->env.tod.time_hours;
    return true;
}

static ce_pyscript *script_ensure(Editor *ed)
{
    if (ed->script != NULL)
        return ed->script;
    if (!ce_pyscript_available()) {
        snprintf(ed->script_status, sizeof(ed->script_status), "Python is not available in this build");
        ed->script_status_error = true;
        return NULL;
    }
    ce_pyscript *s = ce_pyscript_create();
    if (s == NULL) {
        snprintf(ed->script_status, sizeof(ed->script_status), "Could not start the Python runtime");
        ed->script_status_error = true;
        return NULL;
    }
    ce_pyscript_register_host(s, "log", script_host_log, ed);
    ce_pyscript_register_host(s, "entities", script_host_entities, ed);
    ce_pyscript_register_host(s, "selected", script_host_selected, ed);
    ce_pyscript_register_host(s, "spawn", script_host_spawn, ed);
    ce_pyscript_register_host(s, "move", script_host_move, ed);
    ce_pyscript_register_host(s, "translate", script_host_move, ed);
    ce_pyscript_register_host(s, "rotate", script_host_rotate, ed);
    ce_pyscript_register_host(s, "scale", script_host_scale, ed);
    ce_pyscript_register_host(s, "remove", script_host_remove, ed);
    ce_pyscript_register_host(s, "set_visible", script_host_set_visible, ed);
    ce_pyscript_register_host(s, "set_selected", script_host_set_selected, ed);
    ce_pyscript_register_host(s, "play", script_host_sim_ctl, ed);
    ce_pyscript_register_host(s, "pause", script_host_sim_ctl, ed);
    ce_pyscript_register_host(s, "stop", script_host_sim_ctl, ed);
    ce_pyscript_register_host(s, "add_body", script_host_add_body, ed);
    ce_pyscript_register_host(s, "set_gravity", script_host_set_gravity, ed);
    ce_pyscript_register_host(s, "emit", script_host_emit, ed);
    ce_pyscript_register_host(s, "set_time_of_day", script_host_time_of_day, ed);
    ed->script = s;
    return s;
}

static bool script_run(Editor *ed, const char *source)
{
    ce_pyscript *s = script_ensure(ed);
    if (s == NULL)
        return false;
    if (!ce_pyscript_exec(s, source)) {
        int line = ce_pyscript_error_line(s);
        const char *msg = ce_pyscript_error_message(s);
        if (msg == NULL || msg[0] == '\0')
            msg = "unknown error";
        snprintf(ed->script_status, sizeof(ed->script_status), "Line %d: %s", line, msg);
        ed->script_status_error = true;
        console_log(ed, 2, "Python error (line %d): %s", line, msg);
        return false;
    }
    snprintf(ed->script_status, sizeof(ed->script_status), "Ran successfully");
    ed->script_status_error = false;
    return true;
}

static void draw_script_tab(Editor *ed)
{
    panel_header(ed, "PYTHON", ce_pyscript_available() ? "SCRATCHPAD" : "UNAVAILABLE",
                 ce_pyscript_available() ? pal::good : pal::danger);

    if (!ce_pyscript_available()) {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("This build does not embed CPython, so the Python scratchpad is "
                           "disabled. Build the desktop editor with a CPython 3 development "
                           "package installed to enable it.");
        ImGui::PopStyleColor();
        return;
    }

    ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
    ImGui::PushFont(ed->font_small);
    ImGui::TextWrapped("Numeric helpers: entities(), selected(), spawn(kind,x,y,z), "
                       "move(id,x,y,z), translate(id,dx,dy,dz), rotate(id,rx,ry,rz), "
                       "scale(id,sx,sy,sz), remove(id), set_visible(id,v), "
                       "set_selected(id), log(v). Simulation: add_body(id,mass), "
                       "set_gravity(x,y,z), emit(x,y,z,count), play(), pause(), stop(), "
                       "set_time_of_day(h). print() goes to the Console.");
    ImGui::PopFont();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    float footer = 92.0f;
    float editor_h = ImGui::GetContentRegionAvail().y - footer;
    if (editor_h < 120.0f)
        editor_h = 120.0f;
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.058f, 0.063f, 0.074f, 1.0f));
    ImGui::InputTextMultiline("##script_buf", ed->script_buf, sizeof(ed->script_buf),
                              ImVec2(-FLT_MIN, editor_h));
    ImGui::PopStyleColor();
    bool run = ImGui::IsItemActive() &&
               ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Enter);

    ImGui::Dummy(ImVec2(0.0f, 2.0f));
    {
        float spacing = 6.0f;
        float avail = ImGui::GetContentRegionAvail().x;
        float w = (avail - spacing * 2.0f) / 3.0f;
        if (ImGui::Button("Run", ImVec2(w, 28.0f)))
            run = true;
        ImGui::SameLine(0.0f, spacing);
        if (ImGui::Button("Clear", ImVec2(w, 28.0f))) {
            ed->script_buf[0] = '\0';
            snprintf(ed->script_status, sizeof(ed->script_status), "Cleared");
            ed->script_status_error = false;
        }
        ImGui::SameLine(0.0f, spacing);
        if (ImGui::Button("Example", ImVec2(w, 28.0f))) {
            copy_text(ed->script_buf, sizeof(ed->script_buf), kDefaultScript);
            snprintf(ed->script_status, sizeof(ed->script_status), "Loaded the example script");
            ed->script_status_error = false;
        }
    }
    if (run)
        script_run(ed, ed->script_buf);

    if (ed->script_status[0] != '\0') {
        ImGui::PushFont(ed->font_small);
        ImGui::PushStyleColor(ImGuiCol_Text, ed->script_status_error ? pal::danger : pal::good);
        ImGui::TextWrapped("%s", ed->script_status);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    } else {
        ImGui::PushFont(ed->font_small);
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextWrapped("Ctrl+Enter runs the script. Output appears in the Console (`).");
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
}

/* ------------------------------------------------------------------------- */
/* Console panel                                                             */
/* ------------------------------------------------------------------------- */

static bool parse_float_arg(const char *tok, float *out)
{
    if (tok == NULL || tok[0] == '\0')
        return false;
    char *end = NULL;
    float v = strtof(tok, &end);
    if (end == tok || *end != '\0' || !isfinite(v))
        return false;
    *out = v;
    return true;
}

static bool parse_bool_arg(const char *tok, bool *out)
{
    if (tok == NULL)
        return false;
    if (strcmp(tok, "on") == 0 || strcmp(tok, "1") == 0 || strcmp(tok, "true") == 0) {
        *out = true;
        return true;
    }
    if (strcmp(tok, "off") == 0 || strcmp(tok, "0") == 0 || strcmp(tok, "false") == 0) {
        *out = false;
        return true;
    }
    return false;
}

static bool parse_vec3_args(char **tokens, int count, ce_v3 *out)
{
    float v[3];
    if (count < 3)
        return false;
    for (int i = 0; i < 3; ++i) {
        if (!parse_float_arg(tokens[i], &v[i]))
            return false;
    }
    *out = ce_v3_make(v[0], v[1], v[2]);
    return true;
}

static void console_history_push(Editor *ed, const char *cmd)
{
    if (cmd[0] == '\0')
        return;
    if (!ed->console_history.empty() && ed->console_history.back() == cmd) {
        ed->console_hist_pos = -1;
        return;
    }
    ed->console_history.push_back(cmd);
    if (ed->console_history.size() > 64)
        ed->console_history.erase(ed->console_history.begin());
    ed->console_hist_pos = -1;
}

static int console_history_cb(ImGuiInputTextCallbackData *data)
{
    Editor *ed = (Editor *)data->UserData;
    if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        int count = (int)ed->console_history.size();
        if (count <= 0)
            return 0;
        int pos = ed->console_hist_pos;
        if (data->EventKey == ImGuiKey_UpArrow) {
            if (pos == -1)
                pos = count - 1;
            else if (pos > 0)
                --pos;
        } else if (data->EventKey == ImGuiKey_DownArrow) {
            if (pos != -1) {
                ++pos;
                if (pos >= count)
                    pos = -1;
            }
        }
        ed->console_hist_pos = pos;
        const char *text = pos >= 0 ? ed->console_history[(size_t)pos].c_str() : "";
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, text);
    }
    return 0;
}

static int console_spawn_kind(const char *word)
{
    static const struct {
        const char *name;
        SpawnKind kind;
    } map[] = {
        {"box", SPAWN_BOX},         {"cube", SPAWN_BOX},     {"sphere", SPAWN_SPHERE},
        {"cylinder", SPAWN_CYLINDER}, {"cone", SPAWN_CONE},  {"torus", SPAWN_TORUS},
        {"capsule", SPAWN_CAPSULE}, {"disc", SPAWN_DISC},    {"light", SPAWN_LIGHT},
        {"empty", SPAWN_EMPTY},
    };
    for (int i = 0; i < CE_ARRAY_COUNT(map); ++i) {
        if (strcmp(word, map[i].name) == 0)
            return (int)map[i].kind;
    }
    return -1;
}

static void console_help(Editor *ed)
{
    static const char *lines[] = {
        "Commands:",
        "  help                                  show this list",
        "  select <name> | all | none            change the selection",
        "  spawn <kind> [x y z]                  add box/sphere/cylinder/cone/torus/",
        "                                        capsule/disc/light/empty",
        "  delete | duplicate                    edit the selection",
        "  move x y z | setpos x y z             translate / set the selection",
        "  setrot rx ry rz | rotate ax deg       set / rotate the selection",
        "  setscale sx sy sz | scale f           set / multiply the selection scale",
        "  name <text>                           rename the primary entity",
        "  vis on|off | active on|off            toggle visible / active",
        "  snap [on|off] | grid/beacons/shadows/post on|off",
        "  lighting <look> | cam <view>          lighting and camera presets",
        "  frame | stats | undo | redo           view and history helpers",
        "  save [path] | open <path> | new       scene files",
        "  py <code> | clear                     run Python / clear the console",
        "  sim play|pause|stop|step              control playback (snapshot restored)",
        "  body add [sphere|box|capsule] [mass]  rigid body on the selection",
        "  body remove                           remove the selection's body",
        "  emitter add [dust|sparks|smoke|fire]  particle emitter on the selection",
        "  emitter remove | emit [count]         remove / burst the emitter now",
        "  anim new [name] | list | remove       animation clip library",
        "  anim bind [clip] | unbind             bind / unbind selected entity",
        "  tod <hours>|off | taa on|off | rt on|off",
        "  clouds on|off|<preset> | cirrus on|off | shafts on|off",
        "  model import <path> | texture import <path>",
        "  prefab capture [name] | load <path> | spawn [name]",
    };
    for (int i = 0; i < CE_ARRAY_COUNT(lines); ++i)
        console_log(ed, 0, "%s", lines[i]);
}

static void console_execute(Editor *ed, const char *line)
{
    char work[512];
    copy_text(work, sizeof(work), line);
    /* Strip leading whitespace and split the command word. */
    char *p = work;
    while (*p != '\0' && isspace((unsigned char)*p))
        ++p;
    if (*p == '\0')
        return;
    char cmd[64];
    size_t ci = 0;
    while (*p != '\0' && !isspace((unsigned char)*p) && ci + 1 < sizeof(cmd))
        cmd[ci++] = *p++;
    cmd[ci] = '\0';
    while (*p != '\0' && isspace((unsigned char)*p))
        ++p;
    char rest[512];
    copy_text(rest, sizeof(rest), p);

    console_history_push(ed, line);

    char argbuf[512];
    copy_text(argbuf, sizeof(argbuf), rest);
    char *tokens[16];
    int count = 0;
    char *save = NULL;
    for (char *t = strtok_r(argbuf, " \t", &save); t != NULL && count < 16;
         t = strtok_r(NULL, " \t", &save))
        tokens[count++] = t;

    ce_scene *scene = ed->scene;
    ce_entity sel = selected_entity(ed);
    int sel_count = ce_workshop_selection_count(ed->workshop);

    if (strcmp(cmd, "help") == 0) {
        console_help(ed);
    } else if (strcmp(cmd, "select") == 0) {
        if (count < 1) {
            console_log(ed, 2, "Usage: select <name> | all | none");
        } else if (strcmp(tokens[0], "all") == 0) {
            int n = ce_workshop_select_all(ed->workshop);
            console_log(ed, 0, "Selected %d entities", n);
        } else if (strcmp(tokens[0], "none") == 0) {
            ce_workshop_clear_selection(ed->workshop);
            console_log(ed, 0, "Selection cleared");
        } else {
            ce_entity e = ce_scene_find(scene, tokens[0]);
            if (e.id != 0 && ce_workshop_select(ed->workshop, e))
                console_log(ed, 0, "Selected %s (#%u)", ce_scene_get_name(scene, e),
                            (unsigned)e.id);
            else
                console_log(ed, 2, "No entity named '%s'", tokens[0]);
        }
    } else if (strcmp(cmd, "spawn") == 0) {
        if (count < 1) {
            console_log(ed, 2, "Usage: spawn <kind> [x y z]");
        } else {
            int kind = console_spawn_kind(tokens[0]);
            if (kind < 0) {
                console_log(ed, 2, "Unknown kind '%s'", tokens[0]);
            } else {
                bool explicit_pos = count >= 4;
                ce_v3 pos = ce_v3_make(0, 0, 0);
                if (explicit_pos && !parse_vec3_args(tokens + 1, count - 1, &pos)) {
                    console_log(ed, 2, "spawn position needs three numbers");
                    explicit_pos = false;
                    kind = -1;
                }
                if (kind >= 0) {
                    ce_entity e =
                        spawn_primitive_impl(ed, (SpawnKind)kind, explicit_pos, pos, true);
                    if (e.id != 0)
                        console_log(ed, 0, "Added %s (#%u)", ce_scene_get_name(scene, e),
                                    (unsigned)e.id);
                    else
                        console_log(ed, 2, "Could not create entity");
                }
            }
        }
    } else if (strcmp(cmd, "delete") == 0) {
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else {
            editor_delete(ed);
            console_log(ed, 0, "Deleted %d entities", sel_count);
        }
    } else if (strcmp(cmd, "duplicate") == 0) {
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else {
            editor_duplicate(ed);
            console_log(ed, 0, "Duplicated %d entities", sel_count);
        }
    } else if (strcmp(cmd, "move") == 0 || strcmp(cmd, "translate") == 0) {
        ce_v3 v;
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (count < 3 || !parse_vec3_args(tokens, 3, &v))
            console_log(ed, 2, "Usage: move x y z");
        else if (ce_workshop_translate_selected(ed->workshop, v)) {
            ed->dirty = true;
            console_log(ed, 0, "Moved by %.2f %.2f %.2f", v.x, v.y, v.z);
        }
    } else if (strcmp(cmd, "setpos") == 0) {
        ce_v3 v;
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (count < 3 || !parse_vec3_args(tokens, 3, &v))
            console_log(ed, 2, "Usage: setpos x y z");
        else if (ce_workshop_checkpoint_labeled(ed->workshop, "Set Position")) {
            ce_entity list[CE_WORKSHOP_SELECTION_MAX];
            int n = ce_workshop_selection(ed->workshop, list, CE_WORKSHOP_SELECTION_MAX);
            for (int i = 0; i < n; ++i)
                ce_scene_set_local_position(scene, list[i], v);
            ed->dirty = true;
            console_log(ed, 0, "Position set to %.2f %.2f %.2f", v.x, v.y, v.z);
        }
    } else if (strcmp(cmd, "setrot") == 0) {
        ce_v3 v;
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (count < 3 || !parse_vec3_args(tokens, 3, &v))
            console_log(ed, 2, "Usage: setrot rx ry rz");
        else if (ce_workshop_checkpoint_labeled(ed->workshop, "Set Rotation")) {
            ce_entity list[CE_WORKSHOP_SELECTION_MAX];
            int n = ce_workshop_selection(ed->workshop, list, CE_WORKSHOP_SELECTION_MAX);
            for (int i = 0; i < n; ++i)
                ce_scene_set_local_rotation(scene, list[i], v);
            ed->dirty = true;
            console_log(ed, 0, "Rotation set to %.1f %.1f %.1f", v.x, v.y, v.z);
        }
    } else if (strcmp(cmd, "setscale") == 0) {
        ce_v3 v;
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (count < 3 || !parse_vec3_args(tokens, 3, &v))
            console_log(ed, 2, "Usage: setscale sx sy sz");
        else if (ce_workshop_checkpoint_labeled(ed->workshop, "Set Scale")) {
            ce_entity list[CE_WORKSHOP_SELECTION_MAX];
            int n = ce_workshop_selection(ed->workshop, list, CE_WORKSHOP_SELECTION_MAX);
            for (int i = 0; i < n; ++i)
                ce_scene_set_local_scale(scene, list[i], v);
            ed->dirty = true;
            console_log(ed, 0, "Scale set to %.2f %.2f %.2f", v.x, v.y, v.z);
        }
    } else if (strcmp(cmd, "rotate") == 0) {
        float degrees = 0.0f;
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (count < 2 || !parse_float_arg(tokens[1], &degrees))
            console_log(ed, 2, "Usage: rotate <x|y|z> <degrees>");
        else {
            ce_v3 axis = ce_v3_make(0, 0, 0);
            if (strcmp(tokens[0], "x") == 0)
                axis.x = 1.0f;
            else if (strcmp(tokens[0], "y") == 0)
                axis.y = 1.0f;
            else if (strcmp(tokens[0], "z") == 0)
                axis.z = 1.0f;
            if (axis.x + axis.y + axis.z == 0.0f)
                console_log(ed, 2, "Axis must be x, y or z");
            else if (ce_workshop_rotate_selected(ed->workshop, axis, degrees)) {
                ed->dirty = true;
                console_log(ed, 0, "Rotated %.1f degrees around %s", degrees, tokens[0]);
            }
        }
    } else if (strcmp(cmd, "scale") == 0) {
        float factor = 0.0f;
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (count < 1 || !parse_float_arg(tokens[0], &factor) || factor <= 0.0f)
            console_log(ed, 2, "Usage: scale <positive factor>");
        else if (ce_workshop_scale_selected(ed->workshop, factor)) {
            ed->dirty = true;
            console_log(ed, 0, "Scaled by %.2f", factor);
        }
    } else if (strcmp(cmd, "name") == 0) {
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (rest[0] == '\0')
            console_log(ed, 2, "Usage: name <text>");
        else if (ce_workshop_set_name(ed->workshop, rest)) {
            ed->dirty = true;
            reset_selection_sync(ed);
            console_log(ed, 0, "Renamed to %s", rest);
        }
    } else if (strcmp(cmd, "vis") == 0) {
        bool on = false;
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (count < 1 || !parse_bool_arg(tokens[0], &on))
            console_log(ed, 2, "Usage: vis on|off");
        else if (ce_workshop_set_visible(ed->workshop, on)) {
            ed->dirty = true;
            console_log(ed, 0, "Visible %s", on ? "on" : "off");
        }
    } else if (strcmp(cmd, "active") == 0) {
        bool on = false;
        if (sel_count == 0)
            console_log(ed, 2, "Nothing selected");
        else if (count < 1 || !parse_bool_arg(tokens[0], &on))
            console_log(ed, 2, "Usage: active on|off");
        else if (ce_workshop_set_active(ed->workshop, on)) {
            ed->dirty = true;
            console_log(ed, 0, "Active %s", on ? "on" : "off");
        }
    } else if (strcmp(cmd, "snap") == 0) {
        bool on = !ed->snap_enabled;
        if (count >= 1 && parse_bool_arg(tokens[0], &on)) {
            /* parsed */
        } else if (count >= 3) {
            float mv = ed->snap_move, rv = ed->snap_rotate, sv = ed->snap_scale;
            if (parse_float_arg(tokens[0], &mv) && parse_float_arg(tokens[1], &rv) &&
                parse_float_arg(tokens[2], &sv)) {
                ed->snap_move = mv;
                ed->snap_rotate = rv;
                ed->snap_scale = sv;
            } else {
                console_log(ed, 2, "Usage: snap [on|off] | snap <move> <rotate> <scale>");
                on = ed->snap_enabled;
            }
        } else if (count >= 1) {
            console_log(ed, 2, "Usage: snap [on|off] | snap <move> <rotate> <scale>");
            on = ed->snap_enabled;
        }
        ed->snap_enabled = on;
        apply_snap(ed);
        console_log(ed, 0, "Snap %s (move %.2f, rotate %.0f, scale %.2f)", on ? "on" : "off",
                    ed->snap_move, ed->snap_rotate, ed->snap_scale);
    } else if (strcmp(cmd, "grid") == 0 || strcmp(cmd, "beacons") == 0 ||
               strcmp(cmd, "shadows") == 0 || strcmp(cmd, "post") == 0) {
        bool *target = strcmp(cmd, "grid") == 0     ? &ed->wire_grid
                       : strcmp(cmd, "beacons") == 0 ? &ed->show_beacons
                       : strcmp(cmd, "shadows") == 0 ? &ed->shadows_enabled
                                                     : &ed->post_enabled;
        bool on = !*target;
        if (count >= 1 && !parse_bool_arg(tokens[0], &on))
            console_log(ed, 2, "Usage: %s on|off", cmd);
        else {
            *target = on;
            console_log(ed, 0, "%s %s", cmd, on ? "on" : "off");
        }
    } else if (strcmp(cmd, "undo") == 0) {
        if (ce_workshop_can_undo(ed->workshop)) {
            editor_undo(ed);
            console_log(ed, 0, "Undo");
        } else {
            console_log(ed, 2, "Nothing to undo");
        }
    } else if (strcmp(cmd, "redo") == 0) {
        if (ce_workshop_can_redo(ed->workshop)) {
            editor_redo(ed);
            console_log(ed, 0, "Redo");
        } else {
            console_log(ed, 2, "Nothing to redo");
        }
    } else if (strcmp(cmd, "save") == 0) {
        if (rest[0] != '\0') {
            if (editor_save_scene_to(ed, rest))
                console_log(ed, 0, "Saved %s", rest);
            else
                console_log(ed, 2, "Could not save %s", rest);
        } else {
            request_save(ed, false);
        }
    } else if (strcmp(cmd, "open") == 0) {
        if (count < 1) {
            request_open_modal(ed);
        } else if (editor_open_scene(ed, tokens[0])) {
            console_log(ed, 0, "Opened %s", tokens[0]);
        } else {
            console_log(ed, 2, "Could not open %s", tokens[0]);
        }
    } else if (strcmp(cmd, "new") == 0) {
        request_new(ed);
    } else if (strcmp(cmd, "frame") == 0) {
        if (selected_entity(ed).id != 0)
            focus_entity(ed, selected_entity(ed));
        else
            frame_all(ed);
        console_log(ed, 0, "Framed %s", selected_entity(ed).id != 0 ? "selection" : "scene");
    } else if (strcmp(cmd, "stats") == 0) {
        console_log(ed, 0, "Entities %d | selected %d | draws %d | tris %d | fps %.0f",
                    ce_scene_entity_count(scene), sel_count, ed->stats.mesh_draws,
                    ed->stats.triangles, ed->fps);
        console_log(ed, 0, "Undo %d (%s) | redo %d (%s)", ce_workshop_undo_count(ed->workshop),
                    ce_workshop_undo_label(ed->workshop) != NULL
                        ? ce_workshop_undo_label(ed->workshop)
                        : "-",
                    ce_workshop_redo_count(ed->workshop),
                    ce_workshop_redo_label(ed->workshop) != NULL
                        ? ce_workshop_redo_label(ed->workshop)
                        : "-");
    } else if (strcmp(cmd, "py") == 0) {
        if (rest[0] == '\0')
            console_log(ed, 2, "Usage: py <python code>");
        else
            script_run(ed, rest);
    } else if (strcmp(cmd, "clear") == 0) {
        ed->logs.clear();
    } else if (strcmp(cmd, "lighting") == 0) {
        static const char *looks[] = {"studio", "noon", "golden", "sunset", "night", "overcast"};
        int found = -1;
        if (count >= 1) {
            for (int i = 0; i < CE_ARRAY_COUNT(looks); ++i) {
                if (strcmp(tokens[0], looks[i]) == 0)
                    found = i;
            }
            if (strcmp(tokens[0], "goldenhour") == 0)
                found = 2;
        }
        if (found < 0)
            console_log(ed, 2, "Usage: lighting studio|noon|golden|sunset|night|overcast");
        else {
            lighting_preset(ed, found);
            console_log(ed, 0, "Lighting: %s", looks[found]);
        }
    } else if (strcmp(cmd, "cam") == 0 || strcmp(cmd, "camera") == 0) {
        static const char *views[] = {"front", "back", "left", "right", "top", "reset"};
        int found = -1;
        if (count >= 1) {
            for (int i = 0; i < CE_ARRAY_COUNT(views); ++i) {
                if (strcmp(tokens[0], views[i]) == 0)
                    found = i;
            }
        }
        if (found < 0)
            console_log(ed, 2, "Usage: cam front|back|left|right|top|reset");
        else {
            camera_preset(ed, found);
            console_log(ed, 0, "Camera: %s", views[found]);
        }
    } else if (strcmp(cmd, "sim") == 0 || strcmp(cmd, "play") == 0 ||
               strcmp(cmd, "pause") == 0 || strcmp(cmd, "stop") == 0 ||
               strcmp(cmd, "step") == 0) {
        const char *action = strcmp(cmd, "sim") == 0 ? (count >= 1 ? tokens[0] : "") : cmd;
        if (strcmp(action, "play") == 0) {
            sim_play(ed);
            console_log(ed, 0, "Playing");
        } else if (strcmp(action, "pause") == 0) {
            sim_pause(ed);
            console_log(ed, 0, "Paused");
        } else if (strcmp(action, "stop") == 0) {
            sim_stop(ed);
            console_log(ed, 0, "Stopped");
        } else if (strcmp(action, "step") == 0) {
            sim_step(ed, 1.0f / 60.0f);
            console_log(ed, 0, "Stepped one frame");
        } else {
            console_log(ed, 2, "Usage: sim play|pause|stop|step");
        }
    } else if (strcmp(cmd, "body") == 0) {
        if (count < 1) {
            console_log(ed, 2, "Usage: body add [sphere|box|capsule] [mass] | body remove");
        } else if (strcmp(tokens[0], "remove") == 0) {
            if (sel.id == 0 || !body_remove(ed, sel))
                console_log(ed, 2, "Selection has no rigid body");
            else
                console_log(ed, 0, "Removed rigid body");
        } else if (strcmp(tokens[0], "add") == 0) {
            if (sel.id == 0) {
                console_log(ed, 2, "Select an entity first");
            } else {
                ce_body_shape shape = CE_BODY_BOX;
                float mass = 1.0f;
                for (int i = 1; i < count; ++i) {
                    if (strcmp(tokens[i], "sphere") == 0)
                        shape = CE_BODY_SPHERE;
                    else if (strcmp(tokens[i], "box") == 0)
                        shape = CE_BODY_BOX;
                    else if (strcmp(tokens[i], "capsule") == 0)
                        shape = CE_BODY_CAPSULE;
                    else
                        mass = (float)atof(tokens[i]);
                }
                if (body_add(ed, sel, shape, mass))
                    console_log(ed, 0, "Added rigid body to %s", ce_scene_get_name(scene, sel));
                else
                    console_log(ed, 2, "Entity already has a body");
            }
        } else {
            console_log(ed, 2, "Usage: body add [sphere|box|capsule] [mass] | body remove");
        }
    } else if (strcmp(cmd, "emitter") == 0 || strcmp(cmd, "emit") == 0) {
        if (strcmp(cmd, "emit") == 0) {
            EmitterDef *em = emitter_for(ed, sel);
            int n = count >= 1 ? atoi(tokens[0]) : (em != NULL ? em->burst_count : 24);
            if (n < 1)
                n = 1;
            if (em == NULL) {
                if (sel.id != 0) {
                    emitter_add(ed, sel, 1);
                    em = emitter_for(ed, sel);
                }
            }
            if (em != NULL) {
                emitter_emit(ed, *em, n);
                console_log(ed, 0, "Emitted %d particles", n);
            } else {
                console_log(ed, 2, "Select an entity or add an emitter first");
            }
        } else if (count < 1) {
            console_log(ed, 2, "Usage: emitter add [dust|sparks|smoke|fire] | emitter remove");
        } else if (strcmp(tokens[0], "remove") == 0) {
            if (sel.id == 0 || !emitter_remove(ed, sel))
                console_log(ed, 2, "Selection has no emitter");
            else
                console_log(ed, 0, "Removed emitter");
        } else if (strcmp(tokens[0], "add") == 0) {
            static const char *presets[] = {"dust", "sparks", "smoke", "fire"};
            int preset = 0;
            if (count >= 2) {
                for (int i = 0; i < 4; ++i) {
                    if (strcmp(tokens[1], presets[i]) == 0)
                        preset = i;
                }
            }
            if (sel.id == 0)
                console_log(ed, 2, "Select an entity first");
            else if (emitter_add(ed, sel, preset))
                console_log(ed, 0, "Added %s emitter to %s", presets[preset],
                            ce_scene_get_name(scene, sel));
            else
                console_log(ed, 2, "Entity already has an emitter");
        } else {
            console_log(ed, 2, "Usage: emitter add [dust|sparks|smoke|fire] | emitter remove");
        }
    } else if (strcmp(cmd, "anim") == 0) {
        if (count < 1) {
            console_log(ed, 2, "Usage: anim new [name] | list | remove | bind [clip] | unbind");
        } else if (strcmp(tokens[0], "new") == 0) {
            int idx = anim_clip_add(ed, count >= 2 ? tokens[1] : NULL);
            console_log(ed, 0, "Created clip '%s'", ed->clips[(size_t)idx].name);
        } else if (strcmp(tokens[0], "list") == 0) {
            if (ed->clips.empty())
                console_log(ed, 0, "No clips");
            for (size_t i = 0; i < ed->clips.size(); ++i)
                console_log(ed, 0, "  %s  %.2fs  %d tracks%s", ed->clips[i].name,
                            ed->clips[i].duration, (int)ed->clips[i].tracks.size(),
                            (int)i == ed->selected_clip ? "  [selected]" : "");
        } else if (strcmp(tokens[0], "remove") == 0) {
            if (ed->clips.empty()) {
                console_log(ed, 2, "No clips");
            } else {
                char removed[48];
                copy_text(removed, sizeof(removed), ed->clips[(size_t)ed->selected_clip].name);
                anim_clip_remove(ed, ed->selected_clip);
                console_log(ed, 0, "Removed clip '%s'", removed);
            }
        } else if (strcmp(tokens[0], "bind") == 0) {
            if (sel.id == 0) {
                console_log(ed, 2, "Select an entity first");
            } else {
                int ci = ed->selected_clip;
                if (count >= 2) {
                    int found = anim_clip_find(ed, tokens[1]);
                    if (found >= 0)
                        ci = found;
                    else
                        console_log(ed, 2, "No clip named '%s'", tokens[1]);
                }
                if (ci >= 0 && (size_t)ci < ed->clips.size() &&
                    anim_player_bind(ed, sel, ci))
                    console_log(ed, 0, "Bound %s to '%s'", ce_scene_get_name(scene, sel),
                                ed->clips[(size_t)ci].name);
                else if (ed->clips.empty())
                    console_log(ed, 2, "Create a clip with anim new first");
            }
        } else if (strcmp(tokens[0], "unbind") == 0) {
            if (sel.id != 0 && anim_player_unbind(ed, sel))
                console_log(ed, 0, "Unbound animation");
            else
                console_log(ed, 2, "Selection has no animation binding");
        } else {
            console_log(ed, 2, "Usage: anim new [name] | list | remove | bind [clip] | unbind");
        }
    } else if (strcmp(cmd, "tod") == 0) {
        if (count >= 1 && strcmp(tokens[0], "off") == 0) {
            ed->env.tod_enabled = false;
            console_log(ed, 0, "Time of day off");
        } else if (count >= 1) {
            ed->env.tod = ce_time_of_day_settings_default();
            ed->env.tod.time_hours = (float)atof(tokens[0]);
            ed->env.tod_enabled = true;
            console_log(ed, 0, "Time of day %.2f h", ed->env.tod.time_hours);
        } else {
            console_log(ed, 2, "Usage: tod <hours> | tod off");
        }
    } else if (strcmp(cmd, "taa") == 0) {
        if (count >= 1 && parse_bool_arg(tokens[0], &ed->env.taa.enabled))
            console_log(ed, 0, "TAA %s", ed->env.taa.enabled ? "on" : "off");
        else
            console_log(ed, 2, "Usage: taa on|off");
    } else if (strcmp(cmd, "rt") == 0) {
        if (count >= 1 && parse_bool_arg(tokens[0], &ed->env.ray_tracing))
            console_log(ed, 0, "Ray tracing %s", ed->env.ray_tracing ? "on" : "off");
        else
            console_log(ed, 2, "Usage: rt on|off");
    } else if (strcmp(cmd, "clouds") == 0) {
        if (count < 1) {
            console_log(ed, 2, "Usage: clouds on|off|cumulus|stratus|cumulonimbus|cirrus|stratocumulus");
        } else if (strcmp(tokens[0], "on") == 0 || strcmp(tokens[0], "off") == 0) {
            ed->env.clouds_enabled = strcmp(tokens[0], "on") == 0;
            console_log(ed, 0, "Clouds %s", ed->env.clouds_enabled ? "on" : "off");
        } else {
            static const char *names[] = {"cumulus", "stratus", "cumulonimbus", "cirrus",
                                          "stratocumulus"};
            int found = -1;
            for (int i = 0; i < 5; ++i) {
                if (strcmp(tokens[0], names[i]) == 0)
                    found = i;
            }
            if (found < 0) {
                console_log(ed, 2, "Unknown cloud preset '%s'", tokens[0]);
            } else {
                ed->env.cloud_preset = found;
                ed->env.clouds = ce_cloud_settings_preset((ce_cloud_preset)found);
                ed->env.clouds_enabled = true;
                console_log(ed, 0, "Clouds preset: %s", names[found]);
            }
        }
    } else if (strcmp(cmd, "cirrus") == 0) {
        if (count >= 1 && parse_bool_arg(tokens[0], &ed->env.cirrus_enabled))
            console_log(ed, 0, "Cirrus %s", ed->env.cirrus_enabled ? "on" : "off");
        else
            console_log(ed, 2, "Usage: cirrus on|off");
    } else if (strcmp(cmd, "shafts") == 0) {
        if (count >= 1 && parse_bool_arg(tokens[0], &ed->env.light_shafts.enabled))
            console_log(ed, 0, "Light shafts %s", ed->env.light_shafts.enabled ? "on" : "off");
        else
            console_log(ed, 2, "Usage: shafts on|off");
    } else if (strcmp(cmd, "model") == 0) {
        if (count >= 2 && strcmp(tokens[0], "import") == 0)
            asset_import_model(ed, tokens[1]);
        else
            console_log(ed, 2, "Usage: model import <path>");
    } else if (strcmp(cmd, "texture") == 0) {
        if (count >= 2 && strcmp(tokens[0], "import") == 0)
            asset_import_texture(ed, tokens[1]);
        else
            console_log(ed, 2, "Usage: texture import <path>");
    } else if (strcmp(cmd, "prefab") == 0) {
        if (count < 1) {
            console_log(ed, 2, "Usage: prefab capture [name] | load <path> | spawn [name]");
        } else if (strcmp(tokens[0], "capture") == 0) {
            if (count >= 2)
                copy_text(ed->prefab_name, sizeof(ed->prefab_name), tokens[1]);
            prefab_capture_selected(ed);
        } else if (strcmp(tokens[0], "load") == 0) {
            if (count >= 2)
                prefab_load_file(ed, tokens[1]);
            else
                console_log(ed, 2, "Usage: prefab load <path>");
        } else if (strcmp(tokens[0], "spawn") == 0) {
            int idx = count >= 2 ? prefab_find(ed, tokens[1]) : (ed->prefabs.empty() ? -1 : 0);
            if (idx < 0)
                console_log(ed, 2, "No matching prefab");
            else if (prefab_instantiate_entry(ed, idx))
                console_log(ed, 0, "Instantiated prefab '%s'", ed->prefabs[(size_t)idx].name);
        } else {
            console_log(ed, 2, "Usage: prefab capture [name] | load <path> | spawn [name]");
        }
    } else {
        console_log(ed, 2, "Unknown command '%s' - type help", cmd);
    }
    (void)sel;
}

static void draw_console_window(Editor *ed, float x, float y, float width, float height)
{
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 9.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal::panel);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::Begin("##console", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

    ImGui::PushFont(ed->font_small);
    {
        ImDrawList *hdl = ImGui::GetWindowDrawList();
        ImVec2 hp = ImGui::GetCursorScreenPos();
        float hl = ImGui::GetTextLineHeight();
        hdl->AddRectFilled(ImVec2(hp.x, hp.y + hl * 0.5f - 3.0f),
                           ImVec2(hp.x + 5.0f, hp.y + hl * 0.5f + 3.0f), pal::u(pal::accent), 1.5f);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 11.0f);
    }
    ImGui::PushStyleColor(ImGuiCol_Text, pal::text);
    ImGui::TextUnformatted("CONSOLE");
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, 8.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
    ImGui::TextUnformatted("type help for commands");
    ImGui::PopStyleColor();
    {
        const char *clear_label = "Clear";
        float tw = ImGui::CalcTextSize(clear_label).x + 12.0f;
        float bx = ImGui::GetWindowContentRegionMax().x - tw;
        if (bx > ImGui::GetCursorPosX() + 8.0f) {
            ImGui::SameLine(bx);
            if (ImGui::SmallButton(clear_label))
                ed->logs.clear();
        }
    }
    ImGui::PopFont();

    float input_h = ImGui::GetFrameHeightWithSpacing() + 4.0f;
    float log_h = ImGui::GetContentRegionAvail().y - input_h;
    if (log_h < 20.0f)
        log_h = 20.0f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, pal::bg);
    ImGui::BeginChild("##console_log", ImVec2(0.0f, log_h), ImGuiChildFlags_None,
                      ImGuiWindowFlags_HorizontalScrollbar);
    {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 1.0f));
        for (size_t i = 0; i < ed->logs.size(); ++i) {
            const LogLine &ln = ed->logs[i];
            ImVec4 col;
            switch (ln.level) {
            case 1: col = ImVec4(0.95f, 0.76f, 0.36f, 1.0f); break;
            case 2: col = pal::danger; break;
            case 3: col = pal::accent; break;
            default: col = ImVec4(0.78f, 0.80f, 0.82f, 1.0f); break;
            }
            ImGui::PushStyleColor(ImGuiCol_Text, col);
            ImGui::TextUnformatted(ln.text.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PopStyleVar();
    }
    if (ed->console_scroll) {
        ImGui::SetScrollHereY(1.0f);
        ed->console_scroll = false;
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ed->console_focus) {
        ImGui::SetKeyboardFocusHere();
        ed->console_focus = false;
    }
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.070f, 0.076f, 0.088f, 1.0f));
    bool submit = ImGui::InputText("##console_input", ed->console_input, sizeof(ed->console_input),
                                   ImGuiInputTextFlags_EnterReturnsTrue |
                                       ImGuiInputTextFlags_CallbackHistory,
                                   console_history_cb, ed);
    ImGui::PopStyleColor();
    if (submit) {
        char line[512];
        copy_text(line, sizeof(line), ed->console_input);
        ed->console_input[0] = '\0';
        const char *start = line;
        while (*start != '\0' && isspace((unsigned char)*start))
            ++start;
        if (*start != '\0') {
            console_log(ed, 3, "> %s", start);
            console_execute(ed, start);
        }
        ed->console_focus = true;
    }

    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}

static void draw_panel_tabs(Editor *ed)
{
    static const char *const kTabNames[5] = {"Inspector", "World", "Assets", "Animate", "Python"};
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImGui::PushFont(ed->font_small);
    const int count = 5;
    float gap = 4.0f;
    const float h = 30.0f;

    float text_w[5];
    float text_total = 0.0f;
    for (int i = 0; i < count; ++i) {
        text_w[i] = ImGui::CalcTextSize(kTabNames[i]).x;
        text_total += text_w[i];
    }
    ImVec2 start = ImGui::GetCursorScreenPos();
    float avail = ImGui::GetContentRegionAvail().x;
    float pad = (avail - text_total - gap * (float)(count - 1)) / (float)(count * 2);
    pad = ce_clampf(pad, 2.0f, 10.0f);
    float widths[5];
    float used = 0.0f;
    for (int i = 0; i < count; ++i) {
        widths[i] = text_w[i] + pad * 2.0f;
        used += widths[i];
    }
    used += gap * (float)(count - 1);
    if (used < avail) {
        float extra = (avail - used) / (float)count;
        for (int i = 0; i < count; ++i)
            widths[i] += extra;
    } else if (used > avail) {
        gap = 2.0f;
        float budget = fmaxf(avail - gap * (float)(count - 1), 40.0f);
        float wsum = 0.0f;
        for (int i = 0; i < count; ++i)
            wsum += widths[i];
        float k = wsum > 0.0f ? budget / wsum : 1.0f;
        for (int i = 0; i < count; ++i)
            widths[i] *= k;
    }

    float x = start.x;
    for (int tab = 0; tab < count; ++tab) {
        bool active = ed->right_tab == tab;
        ImGui::PushID(tab);
        ImGui::SetCursorScreenPos(ImVec2(x, start.y));
        ImGui::InvisibleButton("##tab", ImVec2(widths[tab], h));
        bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked())
            ed->right_tab = tab;
        ImVec2 tab_min(x, start.y + 2.0f);
        ImVec2 tab_max(x + widths[tab], start.y + h - 2.0f);
        if (active) {
            dl->AddRectFilled(tab_min, tab_max, pal::u(pal::mix(pal::panel_hi, pal::panel, 0.25f)),
                              5.0f);
            dl->AddRectFilled(ImVec2(tab_min.x + 5.0f, tab_max.y - 2.0f),
                              ImVec2(tab_max.x - 5.0f, tab_max.y), pal::u(pal::accent), 1.0f);
        } else if (hovered) {
            dl->AddRectFilled(tab_min, tab_max, pal::u(pal::panel_hi, 0.65f), 5.0f);
        }
        ImVec2 ts = ImGui::CalcTextSize(kTabNames[tab]);
        ImU32 tc = pal::u(active || hovered ? pal::text : pal::muted);
        dl->PushClipRect(tab_min, tab_max, true);
        dl->AddText(ImVec2(x + (widths[tab] - ts.x) * 0.5f, start.y + (h - ts.y) * 0.5f), tc,
                    kTabNames[tab]);
        dl->PopClipRect();
        ImGui::PopID();
        x += widths[tab] + gap;
    }

    float line_y = start.y + h + 3.0f;
    dl->AddLine(ImVec2(start.x, line_y), ImVec2(start.x + avail, line_y), pal::u(pal::line), 1.0f);
    ImGui::SetCursorScreenPos(ImVec2(start.x, line_y + 7.0f));
    ImGui::PopFont();
}

static void draw_inspector(Editor *ed, float x, float y, float width, float height)
{
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal::panel);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::Begin("##inspector", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

    if (ed->right_tab < 0 || ed->right_tab > 4)
        ed->right_tab = 0;
    if (ed->right_tab_request >= 0 && ed->right_tab_request <= 4)
        ed->right_tab = ed->right_tab_request;
    ed->right_tab_request = -1;
    draw_panel_tabs(ed);
    switch (ed->right_tab) {
    case 0: draw_inspector_tab(ed); break;
    case 1: draw_world_tab(ed); break;
    case 2: draw_assets_tab(ed); break;
    case 3: draw_anim_tab(ed); break;
    default: draw_script_tab(ed); break;
    }

    ImGui::End();
    ImGui::PopStyleColor(2);
}

/* ------------------------------------------------------------------------- */
/* Viewport: camera input, gizmo, picking and overlays                       */
/* ------------------------------------------------------------------------- */

static const ce_v3 kAxes[3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};

static float gizmo_world_length(const ce_camera *camera, ce_v3 pivot)
{
    float d = ce_v3_length(ce_v3_sub(camera->position, pivot));
    return ce_clampf(d * 0.17f, 0.4f, 7.0f);
}

static void axis_basis(ce_v3 axis, ce_v3 *u, ce_v3 *v)
{
    ce_v3 tmp = fabsf(axis.y) < 0.9f ? ce_v3_make(0.0f, 1.0f, 0.0f) : ce_v3_make(1.0f, 0.0f, 0.0f);
    *u = ce_v3_normalize(ce_v3_cross(axis, tmp));
    *v = ce_v3_cross(axis, *u);
}

static bool ray_from_screen(const ce_camera *camera, float width, float height, ImVec2 mouse,
                            ce_v3 *origin, ce_v3 *direction)
{
    return ce_camera_screen_ray(camera, mouse.x, mouse.y, width, height, origin, direction);
}

/* Intersects the mouse ray with a plane through point with the given normal. */
static bool ray_plane(const ce_camera *camera, float width, float height, ImVec2 mouse,
                      ce_v3 point, ce_v3 normal, ce_v3 *out)
{
    ce_v3 ro, rd;
    if (!ray_from_screen(camera, width, height, mouse, &ro, &rd))
        return false;
    float denom = ce_v3_dot(rd, normal);
    if (fabsf(denom) < 1e-5f)
        return false;
    float t = ce_v3_dot(ce_v3_sub(point, ro), normal) / denom;
    if (t < 0.0f)
        return false;
    *out = ce_v3_add(ro, ce_v3_scale(rd, t));
    return true;
}

/* Point on the axis line closest to the mouse for translate/scale drags. */
static bool ray_axis_point(const ce_camera *camera, float width, float height, ImVec2 mouse,
                           ce_v3 pivot, ce_v3 axis, ce_v3 *out)
{
    ce_v3 ro, rd;
    if (!ray_from_screen(camera, width, height, mouse, &ro, &rd))
        return false;
    ce_v3 to_pivot = ce_v3_sub(pivot, ro);
    float dist = ce_v3_length(to_pivot);
    if (dist < 1e-5f)
        return false;
    ce_v3 view = ce_v3_scale(to_pivot, 1.0f / dist);
    ce_v3 n = ce_v3_sub(view, ce_v3_scale(axis, ce_v3_dot(view, axis)));
    float nl = ce_v3_length(n);
    if (nl < 0.2f) {
        ce_v3 tmp = fabsf(axis.y) < 0.9f ? ce_v3_make(0.0f, 1.0f, 0.0f) : ce_v3_make(1.0f, 0.0f, 0.0f);
        n = ce_v3_normalize(ce_v3_cross(axis, tmp));
    } else {
        n = ce_v3_scale(n, 1.0f / nl);
    }
    return ray_plane(camera, width, height, mouse, pivot, n, out);
}

static int gizmo_pick_axis(const Editor *ed, ImVec2 mouse, float width, float height, ce_v3 pivot)
{
    float len = gizmo_world_length(&ed->camera, pivot);
    ImVec2 p0;
    if (!project_point(&ed->camera, pivot, width, height, &p0))
        return -1;
    float best = 1e9f;
    int pick = -1;
    for (int a = 0; a < 3; ++a) {
        if (ed->gizmo_mode == CE_WORKSHOP_GIZMO_ROTATE) {
            ce_v3 u, v;
            axis_basis(kAxes[a], &u, &v);
            float radius = len * 0.92f;
            const int segs = 56;
            ImVec2 prev(0.0f, 0.0f);
            bool prev_ok = false;
            float dmin = 1e9f;
            for (int i = 0; i <= segs; ++i) {
                float t = (float)i / (float)segs * 2.0f * CE_PI;
                ce_v3 wp = ce_v3_add(
                    pivot, ce_v3_add(ce_v3_scale(u, cosf(t) * radius),
                                     ce_v3_scale(v, sinf(t) * radius)));
                ImVec2 sp;
                bool ok = project_point(&ed->camera, wp, width, height, &sp);
                if (ok && prev_ok) {
                    float d = dist_point_segment(mouse, prev, sp);
                    if (d < dmin)
                        dmin = d;
                }
                prev = sp;
                prev_ok = ok;
            }
            if (dmin < 10.0f && dmin < best) {
                best = dmin;
                pick = a;
            }
        } else {
            ce_v3 end = ce_v3_add(pivot, ce_v3_scale(kAxes[a], len));
            ImVec2 p1;
            if (!project_point(&ed->camera, end, width, height, &p1))
                continue;
            float d = dist_point_segment(mouse, p0, p1);
            if (d < 12.0f && d < best) {
                best = d;
                pick = a;
            }
        }
    }
    return pick;
}

static void draw_gizmo(Editor *ed, ImDrawList *dl, float width, float height, ce_entity sel)
{
    ce_v3 pivot = ce_scene_world_position(ed->scene, sel);
    float len = gizmo_world_length(&ed->camera, pivot);
    ImVec2 p0;
    if (!project_point(&ed->camera, pivot, width, height, &p0))
        return;
    static const ImVec4 colors[3] = {pal::axis_x, pal::axis_y, pal::axis_z};
    int active = ed->drag_mode == DRAG_GIZMO ? ed->gizmo_axis : ed->gizmo_hover;

    for (int a = 0; a < 3; ++a) {
        bool hot = a == active;
        ImU32 col = pal::u(hot ? pal::mix(colors[a], ImVec4(1, 1, 1, 1), 0.38f) : colors[a]);
        float thickness = hot ? 4.2f : 2.8f;
        if (ed->gizmo_mode == CE_WORKSHOP_GIZMO_ROTATE) {
            ce_v3 u, v;
            axis_basis(kAxes[a], &u, &v);
            float radius = len * 0.92f;
            const int segs = 64;
            ImVec2 prev(0.0f, 0.0f);
            bool prev_ok = false;
            for (int i = 0; i <= segs; ++i) {
                float t = (float)i / (float)segs * 2.0f * CE_PI;
                ce_v3 wp = ce_v3_add(
                    pivot, ce_v3_add(ce_v3_scale(u, cosf(t) * radius),
                                     ce_v3_scale(v, sinf(t) * radius)));
                ImVec2 sp;
                bool ok = project_point(&ed->camera, wp, width, height, &sp);
                if (ok && prev_ok)
                    dl->AddLine(prev, sp, col, thickness);
                prev = sp;
                prev_ok = ok;
            }
        } else {
            ce_v3 end = ce_v3_add(pivot, ce_v3_scale(kAxes[a], len));
            ImVec2 p1;
            if (!project_point(&ed->camera, end, width, height, &p1))
                continue;
            dl->AddLine(p0, p1, col, thickness);
            if (ed->gizmo_mode == CE_WORKSHOP_GIZMO_TRANSLATE) {
                dl->AddCircleFilled(p1, hot ? 6.6f : 5.0f, col, 18);
            } else {
                float hs = hot ? 5.6f : 4.2f;
                dl->AddRectFilled(ImVec2(p1.x - hs, p1.y - hs), ImVec2(p1.x + hs, p1.y + hs), col,
                                  1.5f);
            }
        }
    }
    dl->AddCircleFilled(p0, 5.5f, pal::u(ImVec4(0.07f, 0.075f, 0.086f, 0.94f)), 20);
    dl->AddCircle(p0, 5.5f, active >= 0 ? pal::u(pal::text) : pal::u(pal::muted), 20, 1.6f);
}

static void draw_centered_text(ImDrawList *dl, ImFont *font, float size, ImVec2 center, ImU32 col,
                               const char *text)
{
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    dl->AddText(font, size, ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f), col, text);
}

static void draw_pill(ImDrawList *dl, Editor *ed, ImVec2 pos, const char *text,
                      const ImVec4 &text_col, const ImVec4 &bg_col, const ImVec4 &border_col,
                      ImVec2 *size_out = NULL)
{
    float fs = 12.5f;
    ImVec2 ts = ed->font_small->CalcTextSizeA(fs, FLT_MAX, 0.0f, text);
    float w = ts.x + 22.0f, h = 26.0f;
    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), pal::u(bg_col, bg_col.w), h * 0.5f);
    dl->AddRect(pos, ImVec2(pos.x + w, pos.y + h), pal::u(border_col, border_col.w), h * 0.5f, 0, 1.0f);
    draw_centered_text(dl, ed->font_small, fs, ImVec2(pos.x + w * 0.5f, pos.y + h * 0.5f),
                       pal::u(text_col), text);
    if (size_out != NULL)
        *size_out = ImVec2(w, h);
}

static void draw_viewport_overlays(Editor *ed, ImDrawList *dl, ImVec2 vp_min, ImVec2 vp_max,
                                   float width, float height)
{
    ce_scene *scene = ed->scene;
    ce_entity sel = selected_entity(ed);
    const float pad = 8.0f;

    /* Selected entity bounds brackets. */
    if (sel.id != 0) {
        ce_aabb bounds;
        if (ce_scene_entity_bounds(scene, sel, false, &bounds)) {
            ce_mat4 model = ce_scene_world_matrix(scene, sel);
            ce_v3 mn = bounds.min, mx = bounds.max;
            ce_v3 local[8] = {
                ce_v3_make(mn.x, mn.y, mn.z), ce_v3_make(mx.x, mn.y, mn.z),
                ce_v3_make(mn.x, mx.y, mn.z), ce_v3_make(mx.x, mx.y, mn.z),
                ce_v3_make(mn.x, mn.y, mx.z), ce_v3_make(mx.x, mn.y, mx.z),
                ce_v3_make(mn.x, mx.y, mx.z), ce_v3_make(mx.x, mx.y, mx.z),
            };
            float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
            bool ok = true;
            for (int i = 0; i < 8; ++i) {
                ImVec2 sp;
                if (!project_point(&ed->camera, ce_mat4_point(model, local[i]), width, height, &sp)) {
                    ok = false;
                    break;
                }
                min_x = fminf(min_x, sp.x);
                max_x = fmaxf(max_x, sp.x);
                min_y = fminf(min_y, sp.y);
                max_y = fmaxf(max_y, sp.y);
            }
            if (ok) {
                min_x = ce_clampf(min_x - 5.0f, vp_min.x + pad, vp_max.x - pad);
                max_x = ce_clampf(max_x + 5.0f, vp_min.x + pad, vp_max.x - pad);
                min_y = ce_clampf(min_y - 5.0f, vp_min.y + pad, vp_max.y - pad);
                max_y = ce_clampf(max_y + 5.0f, vp_min.y + pad, vp_max.y - pad);
                if (max_x - min_x > 14.0f && max_y - min_y > 14.0f) {
                    float arm = fminf(14.0f, fminf(max_x - min_x, max_y - min_y) * 0.35f);
                    ImU32 col = pal::u(pal::accent, 0.85f);
                    ImVec2 tl(min_x, min_y), tr(max_x, min_y), bl(min_x, max_y), br(max_x, max_y);
                    dl->AddLine(tl, ImVec2(tl.x + arm, tl.y), col, 2.0f);
                    dl->AddLine(tl, ImVec2(tl.x, tl.y + arm), col, 2.0f);
                    dl->AddLine(tr, ImVec2(tr.x - arm, tr.y), col, 2.0f);
                    dl->AddLine(tr, ImVec2(tr.x, tr.y + arm), col, 2.0f);
                    dl->AddLine(bl, ImVec2(bl.x + arm, bl.y), col, 2.0f);
                    dl->AddLine(bl, ImVec2(bl.x, bl.y - arm), col, 2.0f);
                    dl->AddLine(br, ImVec2(br.x - arm, br.y), col, 2.0f);
                    dl->AddLine(br, ImVec2(br.x, br.y - arm), col, 2.0f);

                    const char *name = ce_scene_get_name(scene, sel);
                    if (name[0] != '\0') {
                        ImVec2 ts = ed->font_small->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, name);
                        float lw = ts.x + 16.0f, lh = 22.0f;
                        float lx = ce_clampf(min_x, vp_min.x + pad, vp_max.x - pad - lw);
                        float ly = min_y - lh - 6.0f;
                        if (ly < vp_min.y + pad + 34.0f)
                            ly = ce_clampf(max_y + 6.0f, vp_min.y + pad, vp_max.y - pad - lh);
                        dl->AddRectFilled(ImVec2(lx, ly), ImVec2(lx + lw, ly + lh),
                                          pal::u(ImVec4(0.06f, 0.065f, 0.075f, 0.86f)), 5.0f);
                        dl->AddRect(ImVec2(lx, ly), ImVec2(lx + lw, ly + lh), pal::u(pal::accent, 0.45f),
                                    5.0f, 0, 1.0f);
                        draw_centered_text(dl, ed->font_small, 12.5f,
                                           ImVec2(lx + lw * 0.5f, ly + lh * 0.5f), pal::u(pal::text),
                                           name);
                    }
                }
            }
        } else {
            /* Empty or light selection: a simple reticle at the pivot. */
            ImVec2 p;
            if (project_point(&ed->camera, ce_scene_world_position(scene, sel), width, height, &p) &&
                p.x > vp_min.x && p.x < vp_max.x && p.y > vp_min.y && p.y < vp_max.y) {
                ImU32 col = pal::u(pal::accent, 0.9f);
                dl->AddCircle(p, 15.0f, col, 28, 1.8f);
                dl->AddLine(ImVec2(p.x - 21.0f, p.y), ImVec2(p.x - 9.0f, p.y), col, 1.8f);
                dl->AddLine(ImVec2(p.x + 9.0f, p.y), ImVec2(p.x + 21.0f, p.y), col, 1.8f);
                dl->AddLine(ImVec2(p.x, p.y - 21.0f), ImVec2(p.x, p.y - 9.0f), col, 1.8f);
                dl->AddLine(ImVec2(p.x, p.y + 9.0f), ImVec2(p.x, p.y + 21.0f), col, 1.8f);
            }
        }
    }

    /* Light beacons. */
    if (ed->show_beacons) {
        ce_entity entities[CE_MAX_ENTITIES];
        int count = ce_scene_list_entities(scene, entities, CE_MAX_ENTITIES);
        for (int i = 0; i < count; ++i) {
            ce_entity e = entities[i];
            if (!ce_scene_has_light(scene, e) || !ce_scene_is_visible(scene, e) ||
                !ce_scene_is_active(scene, e))
                continue;
            ImVec2 p;
            if (!project_point(&ed->camera, ce_scene_world_position(scene, e), width, height, &p))
                continue;
            if (p.x < vp_min.x + 6.0f || p.x > vp_max.x - 6.0f || p.y < vp_min.y + 6.0f ||
                p.y > vp_max.y - 6.0f)
                continue;
            bool is_sel = sel.id == e.id && sel.generation == e.generation;
            ImU32 col = pal::u(is_sel ? pal::text : pal::accent, is_sel ? 0.95f : 0.80f);
            float r = is_sel ? 11.0f : 9.0f;
            dl->AddCircleFilled(p, r * 0.72f, pal::u(ImVec4(0.06f, 0.065f, 0.075f, 0.6f)), 20);
            dl->AddCircle(p, r, col, 24, 1.7f);
            dl->AddCircleFilled(p, 3.4f, col, 12);
            for (int k = 0; k < 4; ++k) {
                float ang = (float)k * (CE_PI * 0.5f) + CE_PI * 0.25f;
                ImVec2 d(cosf(ang), sinf(ang));
                dl->AddLine(ImVec2(p.x + d.x * (r + 3.0f), p.y + d.y * (r + 3.0f)),
                            ImVec2(p.x + d.x * (r + 7.0f), p.y + d.y * (r + 7.0f)), col, 1.7f);
            }
        }
    }

    /* Ground grid centred on the origin, drawn where it does not hide props. */
    if (ed->wire_grid) {
        const int half = 8;
        const float step = 1.0f;
        ImU32 grid_col = pal::u(ImVec4(0.85f, 0.87f, 0.92f, 0.10f));
        ImU32 grid_axis_x = pal::u(pal::axis_x, 0.28f);
        ImU32 grid_axis_z = pal::u(pal::axis_z, 0.28f);
        for (int i = -half; i <= half; ++i) {
            ImVec2 a, b;
            float f = (float)i * step;
            if (project_point(&ed->camera, ce_v3_make(f, 0.012f, -half * step), width, height, &a) &&
                project_point(&ed->camera, ce_v3_make(f, 0.012f, half * step), width, height, &b))
                dl->AddLine(a, b, i == 0 ? grid_axis_z : grid_col, i == 0 ? 1.4f : 1.0f);
            if (project_point(&ed->camera, ce_v3_make(-half * step, 0.012f, f), width, height, &a) &&
                project_point(&ed->camera, ce_v3_make(half * step, 0.012f, f), width, height, &b))
                dl->AddLine(a, b, i == 0 ? grid_axis_x : grid_col, i == 0 ? 1.4f : 1.0f);
        }
    }

    if (sel.id != 0)
        draw_gizmo(ed, dl, width, height, sel);

    /* Top-left pills. */
    static const char *mode_names[] = {"MOVE", "ROTATE", "SCALE"};
    ImVec2 pill_pos(vp_min.x + 14.0f, vp_min.y + 14.0f);
    ImVec2 pill_size;
    draw_pill(dl, ed, pill_pos, "PERSPECTIVE", ImVec4(0.84f, 0.86f, 0.90f, 1.0f),
              ImVec4(0.055f, 0.060f, 0.070f, 0.72f), ImVec4(1.0f, 1.0f, 1.0f, 0.10f), &pill_size);
    pill_pos.x += pill_size.x + 8.0f;
    draw_pill(dl, ed, pill_pos, mode_names[(int)ed->gizmo_mode], pal::accent,
              ImVec4(0.055f, 0.060f, 0.070f, 0.72f), ImVec4(0.945f, 0.640f, 0.240f, 0.35f));

    /* Axis orientator, top-right. */
    {
        ImVec2 c(vp_max.x - 66.0f, vp_min.y + 66.0f);
        float radius = 34.0f;
        dl->AddCircleFilled(c, radius, pal::u(ImVec4(0.055f, 0.060f, 0.070f, 0.62f)), 40);
        dl->AddCircle(c, radius, pal::u(ImVec4(1.0f, 1.0f, 1.0f, 0.10f)), 40, 1.0f);
        ce_v3 fwd = ce_v3_normalize(ce_v3_sub(ed->camera.target, ed->camera.position));
        ce_v3 right = ce_v3_normalize(ce_v3_cross(fwd, ce_v3_make(0.0f, 1.0f, 0.0f)));
        ce_v3 up = ce_v3_cross(right, fwd);
        static const ImVec4 axis_cols[3] = {pal::axis_x, pal::axis_y, pal::axis_z};
        static const char *axis_names[3] = {"X", "Y", "Z"};
        float proj[3];
        for (int a = 0; a < 3; ++a)
            proj[a] = ce_v3_dot(kAxes[a], fwd);
        /* Draw the axis pointing away from the camera first. */
        int order[3] = {0, 1, 2};
        for (int i = 0; i < 3; ++i) {
            for (int j = i + 1; j < 3; ++j) {
                if (proj[order[j]] < proj[order[i]]) {
                    int t = order[i];
                    order[i] = order[j];
                    order[j] = t;
                }
            }
        }
        for (int oi = 0; oi < 3; ++oi) {
            int a = order[oi];
            float dx = ce_v3_dot(kAxes[a], right);
            float dy = -ce_v3_dot(kAxes[a], up);
            float len = 21.0f;
            ImVec2 e(c.x + dx * len, c.y + dy * len);
            ImU32 col = pal::u(axis_cols[a], proj[a] < 0.0f ? 0.55f : 1.0f);
            dl->AddLine(ImVec2(c.x - dx * 9.0f, c.y - dy * 9.0f), e, col, 1.6f);
            dl->AddCircleFilled(e, 8.5f, col, 18);
            draw_centered_text(dl, ed->font_small, 11.5f, e, pal::u(ImVec4(0.07f, 0.07f, 0.08f, 1.0f)),
                               axis_names[a]);
        }
    }

    /* Bottom-left hint pill. */
    {
        const char *hint = "RMB Orbit   MMB Pan   Wheel Zoom   F Frame   W/E/R Gizmo";
        ImVec2 ts = ed->font_small->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, hint);
        if (ts.x + 22.0f < (vp_max.x - vp_min.x) - 28.0f) {
            ImVec2 pos(vp_min.x + 14.0f, vp_max.y - 40.0f);
            draw_pill(dl, ed, pos, hint, ImVec4(0.80f, 0.82f, 0.86f, 1.0f),
                      ImVec4(0.055f, 0.060f, 0.070f, 0.66f), ImVec4(1.0f, 1.0f, 1.0f, 0.08f));
        }
    }
}

static void viewport_input(Editor *ed, float width, float height, float dt)
{
    ImGuiIO &io = ImGui::GetIO();
    bool hovered = ImGui::IsItemHovered();
    ce_scene *scene = ed->scene;
    ce_entity sel = selected_entity(ed);

    /* Focus animation glides the orbit towards the goal. */
    if (ed->focus_active) {
        float k = 1.0f - expf(-dt * 12.0f);
        ed->orbit_target = ce_v3_add(ed->orbit_target,
                                     ce_v3_scale(ce_v3_sub(ed->focus_target, ed->orbit_target), k));
        ed->orbit_distance += (ed->focus_distance - ed->orbit_distance) * k;
        if (ce_v3_length(ce_v3_sub(ed->focus_target, ed->orbit_target)) < 0.005f &&
            fabsf(ed->focus_distance - ed->orbit_distance) < 0.01f) {
            ed->focus_active = false;
        }
    }

    /* Hover highlight for the gizmo. */
    ce_v3 pivot = ce_v3_make(0, 0, 0);
    bool has_sel = sel.id != 0;
    if (has_sel)
        pivot = ce_scene_world_position(scene, sel);
    if (ed->drag_mode == DRAG_NONE) {
        if (hovered && has_sel && !io.KeyAlt && !any_modal_open(ed)) {
            ed->gizmo_hover = gizmo_pick_axis(ed, io.MousePos, width, height, pivot);
        } else {
            ed->gizmo_hover = -1;
        }
    }

    /* Start drags on mouse press inside the viewport. */
    if (ed->drag_mode == DRAG_NONE && hovered && !any_modal_open(ed)) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (io.KeyAlt) {
                ed->drag_mode = DRAG_ORBIT;
                ed->focus_active = false;
            } else if (ed->gizmo_hover >= 0 && has_sel) {
                int axis = ed->gizmo_hover;
                ce_v3 start_world;
                bool ok = false;
                if (ed->gizmo_mode == CE_WORKSHOP_GIZMO_ROTATE)
                    ok = ray_plane(&ed->camera, width, height, io.MousePos, pivot, kAxes[axis],
                                   &start_world);
                else
                    ok = ray_axis_point(&ed->camera, width, height, io.MousePos, pivot, kAxes[axis],
                                        &start_world);
                if (ok && ce_workshop_gizmo_begin(ed->workshop, ed->gizmo_mode, kAxes[axis],
                                                  start_world)) {
                    ed->drag_mode = DRAG_GIZMO;
                    ed->gizmo_axis = axis;
                    ed->gizmo_last_world = start_world;
                    ed->gizmo_changed = false;
                }
            } else {
                ce_v3 ro, rd;
                if (ray_from_screen(&ed->camera, width, height, io.MousePos, &ro, &rd)) {
                    ce_raycast_hit hit;
                    if (ce_scene_raycast(scene, ro, rd, 400.0f, &hit))
                        ce_workshop_select(ed->workshop, hit.entity);
                    else
                        ce_workshop_clear_selection(ed->workshop);
                }
            }
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            ed->drag_mode = DRAG_ORBIT;
            ed->focus_active = false;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            ed->drag_mode = DRAG_PAN;
            ed->focus_active = false;
        }
    }

    if (ed->drag_mode == DRAG_ORBIT) {
        if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) {
            ed->orbit_yaw += io.MouseDelta.x * 0.22f;
            ed->orbit_pitch = ce_clampf(ed->orbit_pitch + io.MouseDelta.y * 0.22f, -8.0f, 82.0f);
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Right))
            ed->drag_mode = DRAG_NONE;
    } else if (ed->drag_mode == DRAG_PAN) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            ed->drag_mode = DRAG_NONE;
        } else if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) {
            ce_v3 fwd = ce_v3_normalize(ce_v3_sub(ed->camera.target, ed->camera.position));
            ce_v3 right = ce_v3_normalize(ce_v3_cross(fwd, ce_v3_make(0.0f, 1.0f, 0.0f)));
            ce_v3 up = ce_v3_cross(right, fwd);
            float k = 2.0f * ed->orbit_distance * tanf(ed->camera.fov_y_degrees * 0.5f * CE_DEG_TO_RAD) /
                      fmaxf(height, 1.0f);
            ed->orbit_target = ce_v3_add(ed->orbit_target,
                                         ce_v3_scale(right, -io.MouseDelta.x * k));
            ed->orbit_target = ce_v3_add(ed->orbit_target, ce_v3_scale(up, io.MouseDelta.y * k));
        }
    } else if (ed->drag_mode == DRAG_GIZMO) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            ce_workshop_gizmo_end(ed->workshop);
            ed->drag_mode = DRAG_NONE;
            if (ed->gizmo_changed)
                ed->dirty = true;
            ed->gizmo_changed = false;
        } else {
            ce_v3 current;
            bool ok = false;
            if (ed->gizmo_mode == CE_WORKSHOP_GIZMO_ROTATE)
                ok = ray_plane(&ed->camera, width, height, io.MousePos, pivot, kAxes[ed->gizmo_axis],
                               &current);
            else
                ok = ray_axis_point(&ed->camera, width, height, io.MousePos, pivot,
                                    kAxes[ed->gizmo_axis], &current);
            if (ok)
                ed->gizmo_last_world = current;
            if (ce_workshop_gizmo_update(ed->workshop, ed->gizmo_last_world))
                ed->gizmo_changed = true;
        }
    }

    if (hovered && io.MouseWheel != 0.0f) {
        ed->focus_active = false;
        ed->orbit_distance =
            ce_clampf(ed->orbit_distance * expf(-io.MouseWheel * 0.12f), 1.2f, 80.0f);
    }

    if (ed->gizmo_hover >= 0 && ed->drag_mode == DRAG_NONE)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
}

static void draw_viewport_window(Editor *ed, float x, float y, float width, float height,
                                 float full_width, float full_height, float dt, bool interactive)
{
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##viewport", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::InvisibleButton("##canvas", ImVec2(width, height),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    if (interactive) {
        viewport_input(ed, full_width, full_height, dt);
        orbit_to_camera(ed, full_width / fmaxf(full_height, 1.0f), &ed->camera);
    } else {
        ed->gizmo_hover = -1;
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(ImVec2(x, y), ImVec2(x + width, y + height), true);
    draw_viewport_overlays(ed, dl, ImVec2(x, y), ImVec2(x + width, y + height), full_width,
                           full_height);
    dl->PopClipRect();
    ImGui::End();
    ImGui::PopStyleVar();
}

/* ------------------------------------------------------------------------- */
/* Status bar, toasts and modals                                             */
/* ------------------------------------------------------------------------- */

static void draw_status_bar(Editor *ed, float y, float width, float height)
{
    ImGui::SetNextWindowPos(ImVec2(0.0f, y));
    ImGui::SetNextWindowSize(ImVec2(width, height));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 3.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, pal::bg);
    ImGui::PushStyleColor(ImGuiCol_Border, pal::line);
    ImGui::Begin("##status", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushFont(ed->font_small);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 start = ImGui::GetCursorScreenPos();
    float line_h = ImGui::GetTextLineHeight();

    ImVec4 state_col = ed->dirty ? pal::accent : pal::good;
    dl->AddCircleFilled(ImVec2(start.x + 4.0f, start.y + line_h * 0.5f), 3.0f,
                        pal::u(state_col), 14);
    ImGui::Dummy(ImVec2(12.0f, 0.0f));
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, state_col);
    ImGui::TextUnformatted(ed->dirty ? "Unsaved" : "Saved");
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 8.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
    ImGui::TextUnformatted("·");
    ImGui::PopStyleColor();

    const char *file_label = ed->file_path[0] != '\0' ? base_name(ed->file_path) : "Untitled scene";
    ImGui::SameLine(0.0f, 8.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
    ImGui::TextUnformatted(file_label);
    ImGui::PopStyleColor();

    /* Right cluster: simulation state, scene stats and version. */
    const ce_render_stats *st = &ed->stats;
    int entities = ce_scene_entity_count(ed->scene);
    int selected = ce_workshop_selection_count(ed->workshop);
    int alive_particles = ed->particles != NULL ? ce_particles_count(ed->particles) : 0;
    char stats_buf[256];
    snprintf(stats_buf, sizeof(stats_buf), "FPS %.0f  ·  TRIS %d  ·  ENT %d  ·  SEL %d  ·  BODIES %d  ·  PARTICLES %d",
             ed->fps, st->triangles, entities, selected, (int)ed->bodies.size(), alive_particles);
    char ver[64];
    snprintf(ver, sizeof(ver), "v%s", CE_VERSION_STATUS);

    const bool sim_active = ed->sim_state != SIM_STOPPED;
    const char *sim_label = ed->sim_state == SIM_PLAYING ? "PLAYING"
                            : ed->sim_state == SIM_PAUSED ? "PAUSED"
                                                          : "";
    ImVec4 sim_col = ed->sim_state == SIM_PLAYING ? pal::good : pal::accent;

    float stats_w = ImGui::CalcTextSize(stats_buf).x;
    float ver_w = ImGui::CalcTextSize(ver).x;
    float sim_w = sim_active ? ImGui::CalcTextSize(sim_label).x + 18.0f : 0.0f;
    float right_total = stats_w + ver_w + sim_w + 14.0f + (sim_active ? 8.0f : 0.0f);
    float cluster_x = width - right_total - 12.0f;
    if (cluster_x > ImGui::GetCursorPosX() + 12.0f) {
        ImGui::SameLine(cluster_x);
        if (sim_active) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddCircleFilled(ImVec2(p.x + 4.0f, p.y + line_h * 0.5f), 3.0f, pal::u(sim_col), 12);
            ImGui::Dummy(ImVec2(11.0f, 0.0f));
            ImGui::SameLine(0.0f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, sim_col);
            ImGui::TextUnformatted(sim_label);
            ImGui::PopStyleColor();
            ImGui::SameLine(0.0f, 9.0f);
        }
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::TextUnformatted(stats_buf);
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
        ImGui::TextUnformatted(ver);
        ImGui::PopStyleColor();
    } else {
        float ver_x = width - ver_w - 12.0f;
        if (ver_x > ImGui::GetCursorPosX() + 8.0f) {
            ImGui::SameLine(ver_x);
            ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
            ImGui::TextUnformatted(ver);
            ImGui::PopStyleColor();
        }
    }

    ImGui::PopFont();
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}

static void draw_toasts(const Editor *ed, ImVec2 vp_min, ImVec2 vp_max)
{
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    float y = vp_max.y - 54.0f;
    float cx = (vp_min.x + vp_max.x) * 0.5f;
    for (int i = (int)ed->toasts.size() - 1; i >= 0; --i) {
        const Toast &t = ed->toasts[(size_t)i];
        float fade_in = ce_clampf((t.total - t.ttl) / 0.16f, 0.0f, 1.0f);
        float fade_out = ce_clampf(t.ttl / 0.35f, 0.0f, 1.0f);
        float alpha = fminf(fade_in, fade_out);
        if (alpha <= 0.01f)
            continue;
        ImVec2 ts = ed->font_small->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, t.text);
        float max_w = (vp_max.x - vp_min.x) - 28.0f;
        float w = fminf(ts.x + 36.0f, max_w);
        float h = 32.0f;
        float x = cx - w * 0.5f;
        float off = (1.0f - alpha) * 8.0f;
        ImVec2 a(x, y + off), b(x + w, y + off + h);
        dl->AddRectFilled(ImVec2(a.x + 1.0f, a.y + 3.0f), ImVec2(b.x + 1.0f, b.y + 3.0f),
                          pal::u(ImVec4(0.0f, 0.0f, 0.0f, 0.35f * alpha)), 8.0f);
        dl->AddRectFilled(a, b, pal::u(ImVec4(0.075f, 0.082f, 0.096f, 0.96f * alpha)), 8.0f);
        ImVec4 accent_col = t.error ? pal::danger : pal::accent;
        dl->AddRectFilled(ImVec2(a.x + 1.0f, a.y + 7.0f), ImVec2(a.x + 4.5f, b.y - 7.0f),
                          pal::u(accent_col, alpha), 2.0f);
        dl->AddRect(a, b, pal::u(ImVec4(1.0f, 1.0f, 1.0f, 0.10f * alpha)), 8.0f, 0, 1.0f);
        dl->PushClipRect(ImVec2(a.x + 8.0f, a.y), ImVec2(b.x - 6.0f, b.y), true);
        draw_centered_text(dl, ed->font_small, 12.5f,
                           ImVec2((a.x + b.x) * 0.5f + 2.0f, (a.y + b.y) * 0.5f),
                           pal::u(pal::text, alpha), t.text);
        dl->PopClipRect();
        y -= 40.0f;
    }
}

static void modal_close_button()
{
    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    float w = 96.0f;
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - w);
    if (ImGui::Button("Close", ImVec2(w, 0.0f)))
        ImGui::CloseCurrentPopup();
}

static void run_pending_action(Editor *ed)
{
    int action = ed->pending_action;
    ed->pending_action = PENDING_NONE;
    if (action == PENDING_NEW) {
        editor_new_scene(ed);
    } else if (action == PENDING_OPEN) {
        char path[512];
        copy_text(path, sizeof(path), ed->pending_path);
        editor_open_scene(ed, path);
    } else if (action == PENDING_QUIT) {
        ce_platform_request_close();
    }
}

static void draw_modals(Editor *ed)
{
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(ImVec2(1.0f, 1.0f));
    ImGui::Begin("##modal_host", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

    if (ed->show_about) {
        ed->show_about = false;
        ImGui::OpenPopup("About Cardboard Workshop");
    }
    if (ed->show_shortcuts) {
        ed->show_shortcuts = false;
        ImGui::OpenPopup("Keyboard Shortcuts");
    }
    if (ed->show_open) {
        ed->show_open = false;
        ImGui::OpenPopup("Open Scene");
    }
    if (ed->show_save_as) {
        ed->show_save_as = false;
        ImGui::OpenPopup("Save Scene As");
    }
    if (ed->show_confirm) {
        ed->show_confirm = false;
        ImGui::OpenPopup("Unsaved Changes");
    }
    if (ed->show_rename) {
        ed->show_rename = false;
        ImGui::OpenPopup("Rename Entity");
    }

    /* --- About ---------------------------------------------------------- */
    if (ImGui::BeginPopupModal("About Cardboard Workshop", NULL,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PushFont(ed->font_bold);
        ImGui::PushStyleColor(ImGuiCol_Text, pal::accent);
        ImGui::TextUnformatted("CARDBOARD WORKSHOP");
        ImGui::PopStyleColor();
        ImGui::PopFont();
        char version_line[64];
        snprintf(version_line, sizeof(version_line), "Cardboard Engine %s", CE_VERSION_STRING);
        ImGui::TextUnformatted(version_line);
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::Text("Version %s (%s)", CE_VERSION_STRING, CE_VERSION_STATUS);
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::PushTextWrapPos(520.0f);
        ImGui::TextUnformatted(
            "A standalone OpenGL scene editor built on the Cardboard Engine renderer and the "
            "headless Workshop editing core. Scenes are saved as portable cardboard-scene JSON "
            "that reference meshes and materials by name. Play mode simulates physics, "
            "particles, motion and animation players; bodies, emitters and clips are kept as "
            "editor session data.");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0.0f, 6.0f));

        if (ImGui::BeginTable("##about_info", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, 112.0f);
            ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
            const char *keys[] = {"Renderer", "GPU",       "Graphics API", "Interface",
                                  "Scene format", "Scripting"};
            char ui_version[64];
            snprintf(ui_version, sizeof(ui_version), "Dear ImGui %s", IMGUI_VERSION);
            const char *scripting =
                ce_pyscript_available() ? "Python 3 scratchpad (sandboxed)" : "Not built with CPython";
            const char *values[] = {ce_platform_name(), ce_platform_gpu(), ce_platform_gl_version(),
                                    ui_version, "cardboard-scene JSON v1", scripting};
            for (int i = 0; i < 6; ++i) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
                ImGui::TextUnformatted(keys[i]);
                ImGui::PopStyleColor();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(values[i] != NULL ? values[i] : "Unknown");
            }
            ImGui::EndTable();
        }
        modal_close_button();
        ImGui::EndPopup();
    }

    /* --- Keyboard shortcuts --------------------------------------------- */
    if (ImGui::BeginPopupModal("Keyboard Shortcuts", NULL,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PushFont(ed->font_bold);
        ImGui::TextUnformatted("Viewport");
        ImGui::PopFont();
        static const char *shortcut_rows[][2] = {
            {"Orbit camera", "Right-drag  /  Alt + Left-drag"},
            {"Pan camera", "Middle-drag"},
            {"Zoom camera", "Mouse wheel"},
            {"Select entity", "Left-click in viewport"},
            {"Multi-select", "Ctrl + click hierarchy row"},
            {"Select all / clear", "Ctrl + A  /  Esc"},
            {"Cycle selection", "Tab  /  Shift + Tab"},
            {"Frame selected", "F"},
            {"Frame everything", "Shift + F"},
            {"Move / Rotate / Scale gizmo", "W  /  E  /  R"},
            {"Snap to grid", "G"},
            {"Toggle visibility", "H"},
            {"Play / resume simulation", "F5"},
            {"Pause simulation", "F6"},
            {"Stop and restore scene", "Shift + F5"},
            {"Step one simulation frame", "F7"},
            {"Command console", "`  (grave accent)"},
        };
        static const char *edit_rows[][2] = {
            {"Duplicate selection", "Ctrl + D"},
            {"Delete selection", "Delete  /  Backspace"},
            {"Undo / Redo", "Ctrl + Z  /  Ctrl + Shift + Z"},
            {"New / Open scene", "Ctrl + N  /  Ctrl + O"},
            {"Save / Save as", "Ctrl + S  /  Ctrl + Shift + S"},
            {"Run Python scratchpad", "Ctrl + Enter"},
            {"Quit", "Ctrl + Q"},
        };
        auto draw_rows = [](const char *const rows[][2], int count) {
            if (ImGui::BeginTable("##shortcut_table", 2,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Keys", ImGuiTableColumnFlags_WidthFixed, 232.0f);
                for (int i = 0; i < count; ++i) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(rows[i][0]);
                    ImGui::TableNextColumn();
                    ImGui::PushStyleColor(ImGuiCol_Text, pal::accent);
                    ImGui::TextUnformatted(rows[i][1]);
                    ImGui::PopStyleColor();
                }
                ImGui::EndTable();
            }
        };
        draw_rows(shortcut_rows, CE_ARRAY_COUNT(shortcut_rows));
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::PushFont(ed->font_bold);
        ImGui::TextUnformatted("Editing");
        ImGui::PopFont();
        draw_rows(edit_rows, CE_ARRAY_COUNT(edit_rows));
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::TextWrapped("In the viewport, drag the coloured X/Y/Z handles of the active gizmo. "
                           "In the inspector, edits live-update the scene and each widget change "
                           "is a separate undo step. The right panel switches between Inspector, "
                           "World settings, Assets, Animate and the Python scratchpad.");
        ImGui::PopStyleColor();
        modal_close_button();
        ImGui::EndPopup();
    }

    /* --- Open ----------------------------------------------------------- */
    ImGui::SetNextWindowSize(ImVec2(600.0f, 0.0f), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Open Scene", NULL,
                               ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::TextUnformatted("Scenes found in ./scenes and the working directory:");
        ImGui::PopStyleColor();
        ImGui::BeginChild("##open_list", ImVec2(0.0f, 230.0f), ImGuiChildFlags_Borders);
        if (ed->open_files.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, pal::faint);
            ImGui::TextWrapped("No .json scene files found. Save a scene first, or type its path "
                               "below.");
            ImGui::PopStyleColor();
        }
        for (size_t i = 0; i < ed->open_files.size(); ++i) {
            const std::string &f = ed->open_files[i];
            bool selected = strcmp(ed->open_path, f.c_str()) == 0;
            if (ImGui::Selectable(f.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick)) {
                copy_text(ed->open_path, sizeof(ed->open_path), f.c_str());
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    char path[512];
                    copy_text(path, sizeof(path), f.c_str());
                    ImGui::CloseCurrentPopup();
                    request_open_path(ed, path);
                }
            }
        }
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::TextUnformatted("Scene path");
        ImGui::PopStyleColor();
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool enter = ImGui::InputTextWithHint("##open_path", "scenes/example.json", ed->open_path,
                                              sizeof(ed->open_path),
                                              ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        bool has_path = ed->open_path[0] != '\0';
        if (ImGui::Button("Cancel", ImVec2(92.0f, 0.0f)))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ImGui::Button("Refresh", ImVec2(92.0f, 0.0f))) {
            scan_scene_files(ed);
        }
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - 108.0f);
        if (!has_path)
            ImGui::BeginDisabled();
        bool open_clicked = ImGui::Button("Open", ImVec2(108.0f, 0.0f)) || (enter && has_path);
        if (!has_path)
            ImGui::EndDisabled();
        if (open_clicked && has_path) {
            char path[512];
            copy_text(path, sizeof(path), ed->open_path);
            ImGui::CloseCurrentPopup();
            request_open_path(ed, path);
        }
        ImGui::EndPopup();
    }

    /* --- Save As -------------------------------------------------------- */
    ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Save Scene As", NULL,
                               ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::TextWrapped("The scene is stored as JSON. Meshes, textures and material presets are "
                           "written by registry name so the file stays portable.");
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::TextUnformatted("File path");
        ImGui::PopStyleColor();
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::IsWindowAppearing())
            ImGui::SetKeyboardFocusHere();
        bool enter = ImGui::InputTextWithHint("##save_path", "scenes/my_scene.json", ed->save_as_path,
                                              sizeof(ed->save_as_path),
                                              ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        if (ImGui::Button("Cancel", ImVec2(96.0f, 0.0f))) {
            ed->pending_action = PENDING_NONE;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - 120.0f);
        bool save_clicked = ImGui::Button("Save", ImVec2(120.0f, 0.0f)) || enter;
        if (save_clicked) {
            char path[512];
            copy_text(path, sizeof(path), ed->save_as_path);
            if (editor_save_scene_to(ed, path)) {
                ImGui::CloseCurrentPopup();
                if (ed->pending_action != PENDING_NONE)
                    run_pending_action(ed);
            }
        }
        ImGui::EndPopup();
    }

    /* --- Unsaved changes confirm ---------------------------------------- */
    if (ImGui::BeginPopupModal("Unsaved Changes", NULL,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        const char *name = ed->file_path[0] != '\0' ? base_name(ed->file_path) : "this scene";
        ImGui::PushFont(ed->font_bold);
        ImGui::TextUnformatted("Save changes before continuing?");
        ImGui::PopFont();
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::TextWrapped("\"%s\" has unsaved edits. If you discard them, they cannot be recovered.", name);
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0.0f, 6.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, pal::accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pal::mix(pal::accent, pal::text, 0.18f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, pal::accent);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.09f, 0.075f, 0.05f, 1.0f));
        bool save_clicked = ImGui::Button("Save", ImVec2(104.0f, 0.0f));
        ImGui::PopStyleColor(4);
        ImGui::SameLine();
        bool discard_clicked = ImGui::Button("Discard", ImVec2(104.0f, 0.0f));
        ImGui::SameLine();
        bool cancel_clicked = ImGui::Button("Cancel", ImVec2(104.0f, 0.0f));
        if (save_clicked) {
            ImGui::CloseCurrentPopup();
            if (ed->file_path[0] != '\0') {
                if (editor_save_scene_to(ed, ed->file_path))
                    run_pending_action(ed);
                else
                    ed->pending_action = PENDING_NONE;
            } else {
                copy_text(ed->save_as_path, sizeof(ed->save_as_path), "scene.json");
                ed->show_save_as = true;
            }
        } else if (discard_clicked) {
            ImGui::CloseCurrentPopup();
            run_pending_action(ed);
        } else if (cancel_clicked) {
            ed->pending_action = PENDING_NONE;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    /* --- Rename --------------------------------------------------------- */
    if (ImGui::BeginPopupModal("Rename Entity", NULL,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PushStyleColor(ImGuiCol_Text, pal::muted);
        ImGui::TextUnformatted("Entity name (up to 31 characters)");
        ImGui::PopStyleColor();
        ImGui::SetNextItemWidth(320.0f);
        if (ImGui::IsWindowAppearing())
            ImGui::SetKeyboardFocusHere();
        bool enter = ImGui::InputText("##rename", ed->rename_buf, sizeof(ed->rename_buf),
                                      ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        if (ImGui::Button("Cancel", ImVec2(92.0f, 0.0f))) {
            ed->rename_entity = CE_ENTITY_INVALID;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - 104.0f);
        bool apply = ImGui::Button("Rename", ImVec2(104.0f, 0.0f)) || enter;
        if (apply) {
            ce_entity target = ed->rename_entity;
            if (target.id != 0 && ce_scene_alive(ed->scene, target)) {
                const char *new_name = ed->rename_buf[0] != '\0' ? ed->rename_buf : "Entity";
                if (strcmp(new_name, ce_scene_get_name(ed->scene, target)) != 0) {
                    if (ce_workshop_checkpoint(ed->workshop)) {
                        ce_scene_set_name(ed->scene, target, new_name);
                        ed->dirty = true;
                        if (ed->inspector_entity.id == target.id &&
                            ed->inspector_entity.generation == target.generation)
                            ed->inspector_entity = CE_ENTITY_INVALID;
                    }
                }
            }
            ed->rename_entity = CE_ENTITY_INVALID;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::End();
}

/* ------------------------------------------------------------------------- */
/* Frame assembly and app entry                                              */
/* ------------------------------------------------------------------------- */

static bool draw_splitter(const char *id, float x, float y, float w, float h, bool vertical)
{
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::Begin(id, NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::InvisibleButton("##grip", ImVec2(w, h));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    bool hot = hovered || active;
    if (vertical) {
        float cx = x + w * 0.5f;
        dl->AddLine(ImVec2(cx, y + 2.0f), ImVec2(cx, y + h - 2.0f),
                    pal::u(hot ? pal::accent : pal::line, hot ? 0.95f : 0.8f),
                    hot ? 2.0f : 1.0f);
        if (hovered)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    } else {
        float cy = y + h * 0.5f;
        dl->AddLine(ImVec2(x + 2.0f, cy), ImVec2(x + w - 2.0f, cy),
                    pal::u(hot ? pal::accent : pal::line, hot ? 0.95f : 0.8f),
                    hot ? 2.0f : 1.0f);
        if (hovered)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    return active;
}

static void draw_frame(Editor *ed, int width, int height, float dt)
{
    float W = (float)width, H = (float)height;
    float menu_h = 28.0f;
    draw_menu_bar(ed, &menu_h);
    float toolbar_h = 44.0f;
    float status_h = 24.0f;
    float gutter = 6.0f;
    float content_y = menu_h + toolbar_h;
    float content_h = fmaxf(H - content_y - status_h, 100.0f);

    float center_min = W >= 900.0f ? 300.0f : 100.0f;
    float left = ed->left_panel_w > 0.0f ? ed->left_panel_w : ce_clampf(W * 0.205f, 236.0f, 340.0f);
    float right = ed->right_panel_w > 0.0f ? ed->right_panel_w : ce_clampf(W * 0.235f, 292.0f, 396.0f);
    float side_budget = fmaxf(W - gutter * 2.0f - center_min, 120.0f);
    if (left + right > side_budget) {
        float k = side_budget / (left + right);
        left = fmaxf(k * left, 90.0f);
        right = fmaxf(side_budget - left, 90.0f);
    }

    float center_x = left + gutter;
    float right_x = W - right;
    float center_w = fmaxf(W - left - right - gutter * 2.0f, 40.0f);

    float viewport_h = content_h;
    float console_h = 0.0f;
    bool show_console = ed->show_console && content_h > 150.0f;
    if (show_console) {
        float auto_h = ce_clampf(content_h * 0.28f, 130.0f, 260.0f);
        float max_console = fmaxf(content_h - gutter - fminf(80.0f, content_h * 0.4f), 50.0f);
        console_h = ed->console_h > 0.0f ? ed->console_h : auto_h;
        console_h = ce_clampf(console_h, 50.0f, max_console);
        viewport_h = content_h - console_h - gutter;
    }

    draw_toolbar(ed, menu_h, W, toolbar_h);
    draw_hierarchy(ed, 0.0f, content_y, left, content_h);
    draw_inspector(ed, right_x, content_y, right, content_h);
    draw_viewport_window(ed, center_x, content_y, center_w, viewport_h, W, H, dt,
                         !ed->capture_mode);
    if (show_console)
        draw_console_window(ed, center_x, content_y + viewport_h + gutter, center_w, console_h);

    /* Draggable splitters sit in the gutters between panels. */
    ImGuiIO &io = ImGui::GetIO();
    if (draw_splitter("##split_left", left, content_y, gutter, content_h, true)) {
        float max_left = fmaxf(W - right - gutter * 2.0f - center_min, 150.0f);
        ed->left_panel_w = ce_clampf(left + io.MouseDelta.x, 150.0f, max_left);
    }
    if (draw_splitter("##split_right", right_x - gutter, content_y, gutter, content_h, true)) {
        float max_right = fmaxf(W - left - gutter * 2.0f - center_min, 220.0f);
        ed->right_panel_w = ce_clampf(right - io.MouseDelta.x, 256.0f, max_right);
    }
    if (show_console &&
        draw_splitter("##split_console", center_x, content_y + viewport_h, center_w, gutter,
                      false)) {
        float max_console = fmaxf(content_h - gutter - 80.0f, 60.0f);
        ed->console_h = ce_clampf(console_h - io.MouseDelta.y, 60.0f, max_console);
    }

    draw_status_bar(ed, H - status_h, W, status_h);
    draw_toasts(ed, ImVec2(center_x, content_y),
                ImVec2(center_x + center_w, content_y + viewport_h));
    handle_shortcuts(ed);
    draw_modals(ed);
}


static bool capture_frame(ce_framebuffer *framebuffer, const char *path)
{
    int width = ce_framebuffer_width(framebuffer);
    int height = ce_framebuffer_height(framebuffer);
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *pixels = (uint8_t *)malloc(bytes);
    if (pixels == NULL)
        return false;
    bool ok = ce_framebuffer_read_pixels(framebuffer, pixels);
    if (ok) {
        size_t length = strlen(path);
        bool png = length > 4 && strcmp(path + length - 4, ".png") == 0;
        ok = png ? ce_image_write_png(path, width, height, pixels, true)
                 : ce_image_write_tga(path, width, height, pixels, false);
    }
    if (ok) {
        int differing = 0, sampled = 0;
        for (int y = 0; y < height; y += 4) {
            for (int x = 0; x < width; x += 4) {
                const uint8_t *pixel = pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                if (abs((int)pixel[0] - (int)pixels[0]) > 6 ||
                    abs((int)pixel[1] - (int)pixels[1]) > 6 ||
                    abs((int)pixel[2] - (int)pixels[2]) > 6)
                    ++differing;
                ++sampled;
            }
        }
        int non_uniform = sampled > 0 ? (differing * 100) / sampled : 0;
        printf("[editor] captured %dx%d to %s (%d%% non-uniform samples)\n", width, height, path,
               non_uniform);
        if (non_uniform < 20) {
            CE_ERROR("editor: captured frame looks blank");
            ok = false;
        }
    }
    free(pixels);
    return ok;
}

static void print_usage(const char *program)
{
    printf("Cardboard Workshop - Cardboard Engine editor\n");
    printf("  %s [--open FILE] [--capture PATH] [--size WxH] [--frames N] [--hidden] [--tab N|NAME]\n",
           program);
    printf("  Controls: RMB or Alt+LMB orbit, MMB pan, wheel zoom, LMB select, Ctrl+LMB multi-select,\n");
    printf("            W/E/R move/rotate/scale, F frame, Shift+F frame all, Tab cycle selection,\n");
    printf("            G snap, H hide, Ctrl+D duplicate, Del delete, Ctrl+A select all,\n");
    printf("            F5 play/resume, F6 pause, Shift+F5 stop, F7 step,\n");
    printf("            Ctrl+Z undo, Ctrl+Shift+Z redo, Ctrl+S save, Ctrl+O open,\n");
    printf("            ` toggles the command console (type help there).\n");
    printf("  Right panel tabs: Inspector, World, Assets, Animate, Python.\n");
}

int main(int argc, char **argv)
{
    const char *capture_path = NULL;
    const char *open_at_start = NULL;
    int capture_width = 1600;
    int capture_height = 900;
    int frames = 3;
    bool hidden = false;
    int start_tab = -1;
    static const char *const kStartTabNames[5] = {
        "inspector", "world", "assets", "animate", "python"};

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--open") == 0 && i + 1 < argc) {
            open_at_start = argv[++i];
        } else if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture_path = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &capture_width, &capture_height) != 2 ||
                capture_width < 320 || capture_height < 240) {
                CE_ERROR("editor: invalid --size (expected WxH, at least 320x240)");
                return 2;
            }
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frames = atoi(argv[++i]);
            if (frames < 1)
                frames = 1;
        } else if (strcmp(argv[i], "--hidden") == 0) {
            hidden = true;
        } else if (strcmp(argv[i], "--tab") == 0 && i + 1 < argc) {
            const char *value = argv[++i];
            start_tab = -1;
            if (value[0] >= '0' && value[0] <= '9') {
                start_tab = atoi(value);
            } else {
                for (int t = 0; t < 5; ++t)
                    if (contains_ci(kStartTabNames[t], value) && strlen(kStartTabNames[t]) == strlen(value))
                        start_tab = t;
            }
            if (start_tab < 0 || start_tab > 4) {
                CE_ERROR("editor: invalid --tab (expected 0..4 or a tab name)");
                return 2;
            }
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            CE_ERROR("editor: unknown argument '%s'", argv[i]);
            print_usage(argv[0]);
            return 2;
        }
    }

    bool capture_mode = capture_path != NULL;
    ce_app_config config;
    memset(&config, 0, sizeof(config));
    char title[96];
    snprintf(title, sizeof(title), "Cardboard Workshop - Cardboard Engine %s", CE_VERSION_STRING);
    config.title = title;
    config.width = capture_mode ? capture_width : 1600;
    config.height = capture_mode ? capture_height : 900;
    config.vsync = !capture_mode;
    config.hidden = hidden || capture_mode;
    config.resizable = true;
    if (!ce_platform_init(&config))
        return 1;

    Editor ed;
    ed.capture_mode = capture_mode;
    ed.scene = ce_scene_create();
    ed.renderer = ce_renderer_create();
    ed.registry = ce_resource_registry_create();
    bool ok = ed.scene != NULL && ed.renderer != NULL && ed.registry != NULL;
    if (ok)
        ed.workshop = ce_workshop_create(ed.scene, ed.registry);
    if (!ok || ed.workshop == NULL) {
        CE_ERROR("editor: could not create engine objects");
        return 1;
    }
    ed.physics = ce_physics_create();
    ed.particles = ce_particles_create(ed.particle_capacity);
    if (ed.particles != NULL)
        ce_scene_set_particles(ed.scene, ed.particles);

    ce_log_set_callback(on_engine_log, &ed);
    copy_text(ed.script_buf, sizeof(ed.script_buf), kDefaultScript);
    console_add(&ed, 0, "Cardboard Workshop ready - type help for console commands.");
    apply_env(&ed);
    apply_snap(&ed);

    GLFWwindow *window = (GLFWwindow *)ce_platform_native_window();
    if (window == NULL) {
        CE_ERROR("editor: no native window from the platform layer");
        ce_platform_shutdown();
        return 1;
    }
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    load_fonts(&ed);
    apply_theme(ed.font_small);
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    if (!build_assets(&ed) || !build_starter_scene(&ed)) {
        CE_ERROR("editor: could not build the starter scene");
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        ce_platform_shutdown();
        return 1;
    }
    ed.name_buf_entity = CE_ENTITY_INVALID;
    if (start_tab >= 0) {
        ed.right_tab = start_tab;
        ed.right_tab_request = start_tab;
    }
    if (open_at_start != NULL) {
        /* A failed --open is reported but the starter scene stays usable. */
        if (ce_workshop_load(ed.workshop, open_at_start)) {
            copy_text(ed.file_path, sizeof(ed.file_path), open_at_start);
            ed.dirty = false;
            reset_selection_sync(&ed);
            if (!ce_workshop_select_by_name(ed.workshop, "Hero Crate")) {
                ce_entity first[1];
                if (ce_scene_list_entities(ed.scene, first, 1) == 1)
                    ce_workshop_select(ed.workshop, first[0]);
            }
        } else {
            toast(&ed, true, "Could not open %s", base_name(open_at_start));
        }
    }
    apply_file_title(&ed);

    ce_framebuffer *capture_target = NULL;
    if (capture_mode) {
        capture_target = ce_framebuffer_create(capture_width, capture_height, true);
        if (capture_target == NULL) {
            CE_ERROR("editor: could not create capture framebuffer");
            ImGui_ImplOpenGL3_Shutdown();
            ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext();
            ce_platform_shutdown();
            return 1;
        }
    }

    int rendered = 0;
    bool failed = false;
    while (ce_platform_poll()) {
        int width = capture_mode ? capture_width : ce_platform_width();
        int height = capture_mode ? capture_height : ce_platform_height();
        if (width <= 0 || height <= 0)
            continue;
        float dt = capture_mode ? (1.0f / 60.0f) : ce_clampf(ce_platform_delta_time(), 0.0f, 0.1f);
        if (!capture_mode && dt > 0.0001f) {
            float inst = 1.0f / dt;
            ed.fps += (inst - ed.fps) * 0.08f;
        } else if (capture_mode) {
            ed.fps = 60.0f;
        }
        for (size_t i = 0; i < ed.toasts.size();) {
            ed.toasts[i].ttl -= dt;
            if (ed.toasts[i].ttl <= 0.0f)
                ed.toasts.erase(ed.toasts.begin() + (long)i);
            else
                ++i;
        }

        if (ed.sim_state == SIM_PLAYING)
            sim_advance(&ed, dt);
        if (ed.sim_state == SIM_STOPPED && ed.particles != NULL)
            ce_particles_update(ed.particles, dt);

        apply_env(&ed);
        orbit_to_camera(&ed, (float)width / (float)height, &ed.camera);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        draw_frame(&ed, width, height, dt);
        ImGui::Render();

        if (capture_mode)
            ce_framebuffer_bind(capture_target);
        ce_renderer_begin(ed.renderer, &ed.camera, width, height,
                          capture_mode ? (float)rendered / 60.0f : (float)ce_platform_time());
        ce_renderer_draw_scene(ed.renderer, ed.scene);
        ce_renderer_end(ed.renderer);
        ce_renderer_get_stats(ed.renderer, &ed.stats);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        if (capture_mode) {
            ++rendered;
            if (rendered >= frames) {
                if (!capture_frame(capture_target, capture_path))
                    failed = true;
                ce_framebuffer_bind_default();
                break;
            }
        } else {
            ce_platform_present();
        }
    }

    ce_framebuffer_destroy(capture_target);
    if (ed.script != NULL)
        ce_pyscript_destroy(ed.script);
    ce_log_set_callback(NULL, NULL);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    ce_workshop_destroy(ed.workshop);
    for (size_t i = 0; i < ed.prefabs.size(); ++i) {
        if (ed.prefabs[i].prefab != NULL)
            ce_prefab_destroy(ed.prefabs[i].prefab);
    }
    for (size_t i = 0; i < ed.models.size(); ++i) {
        if (ed.models[i].model != NULL)
            ce_model_destroy(ed.models[i].model);
    }
    for (size_t i = 0; i < ed.clips.size(); ++i) {
        if (ed.clips[i].clip != NULL)
            ce_anim_clip_destroy(ed.clips[i].clip);
    }
    ce_resource_registry_destroy(ed.registry);
    for (size_t i = 0; i < ed.textures.size(); ++i)
        ce_texture_destroy(ed.textures[i].texture);
    for (size_t i = 0; i < ed.meshes.size(); ++i)
        ce_mesh_destroy(ed.meshes[i].mesh);
    ce_particles_destroy(ed.particles);
    ce_physics_destroy(ed.physics);
    ce_renderer_destroy(ed.renderer);
    ce_scene_destroy(ed.scene);
    ce_platform_shutdown();
    return failed ? 1 : 0;
}
