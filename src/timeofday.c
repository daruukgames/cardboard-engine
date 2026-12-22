/*
 * Cardboard Engine - analytic time-of-day sky model.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#define CE_TOD_PI 3.14159265358979323846f
#define CE_TOD_DEG_TO_RAD (CE_TOD_PI / 180.0f)
#define CE_TOD_RAD_TO_DEG (180.0f / CE_TOD_PI)

static float tod_clamp(float value, float lo, float hi)
{
    if (value < lo)
        return lo;
    if (value > hi)
        return hi;
    return value;
}

static float tod_smooth(float t)
{
    t = tod_clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static ce_color tod_lerp_color(ce_color a, ce_color b, float t)
{
    t = tod_clamp(t, 0.0f, 1.0f);
    return ce_color_make(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                         a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}

static float tod_sanitize(float value, float fallback)
{
    return isfinite(value) ? value : fallback;
}

ce_time_of_day_settings ce_time_of_day_settings_default(void)
{
    ce_time_of_day_settings settings;
    settings.time_hours = 12.0f;
    settings.latitude_degrees = 45.0f;
    settings.day_of_year = 172.0f;
    settings.sun_intensity = 3.2f;
    settings.moon_intensity = 0.35f;
    settings.fog_density = 0.012f;
    settings.star_intensity = 1.0f;
    return settings;
}

void ce_time_of_day_eval(const ce_time_of_day_settings *settings,
                         ce_time_of_day *out)
{
    if (out == NULL)
        return;
    ce_time_of_day_settings defaults = ce_time_of_day_settings_default();
    ce_time_of_day_settings s = settings != NULL ? *settings : defaults;
    s.time_hours = tod_sanitize(s.time_hours, defaults.time_hours);
    s.latitude_degrees = tod_sanitize(s.latitude_degrees, defaults.latitude_degrees);
    s.day_of_year = tod_sanitize(s.day_of_year, defaults.day_of_year);
    s.sun_intensity = tod_sanitize(s.sun_intensity, defaults.sun_intensity);
    s.moon_intensity = tod_sanitize(s.moon_intensity, defaults.moon_intensity);
    s.fog_density = tod_sanitize(s.fog_density, defaults.fog_density);
    s.star_intensity = tod_sanitize(s.star_intensity, defaults.star_intensity);

    /* Wrap time into [0, 24) and day into [1, 365]. */
    float time = fmodf(s.time_hours, 24.0f);
    if (time < 0.0f)
        time += 24.0f;
    float day = fmodf(s.day_of_year - 1.0f, 365.0f);
    if (day < 0.0f)
        day += 365.0f;
    day += 1.0f;
    float latitude = tod_clamp(s.latitude_degrees, -66.0f, 66.0f);
    if (s.sun_intensity < 0.0f)
        s.sun_intensity = 0.0f;
    if (s.moon_intensity < 0.0f)
        s.moon_intensity = 0.0f;
    if (s.fog_density < 0.0f)
        s.fog_density = 0.0f;
    if (s.star_intensity < 0.0f)
        s.star_intensity = 0.0f;

    float hour_angle = (time - 12.0f) * 15.0f * CE_TOD_DEG_TO_RAD;
    float declination =
        23.44f * CE_TOD_DEG_TO_RAD *
        sinf(2.0f * CE_TOD_PI * (284.0f + day) / 365.0f);
    float phi = latitude * CE_TOD_DEG_TO_RAD;
    float sin_phi = sinf(phi);
    float cos_phi = cosf(phi);
    float sin_dec = sinf(declination);
    float cos_dec = cosf(declination);
    float sin_h = sinf(hour_angle);
    float cos_h = cosf(hour_angle);

    ce_v3 sun;
    sun.x = -cos_dec * sin_h;
    sun.y = sin_phi * sin_dec + cos_phi * cos_dec * cos_h;
    sun.z = cos_phi * sin_dec - sin_phi * cos_dec * cos_h;
    float sun_length = sqrtf(sun.x * sun.x + sun.y * sun.y + sun.z * sun.z);
    if (sun_length > 1e-6f) {
        sun.x /= sun_length;
        sun.y /= sun_length;
        sun.z /= sun_length;
    } else {
        sun = ce_v3_make(0.0f, 1.0f, 0.0f);
    }
    ce_v3 moon = ce_v3_make(-sun.x, -sun.y, -sun.z);

    float daylight = tod_smooth((sun.y + 0.12f) / 0.30f);
    float night = 1.0f - daylight;

    float sun_up = tod_clamp(sun.y / 0.32f, 0.0f, 1.0f);
    ce_color sun_horizon = ce_color_rgb(1.0f, 0.42f, 0.16f);
    ce_color sun_noon = ce_color_rgb(1.0f, 0.96f, 0.88f);
    ce_color sun_tint = tod_lerp_color(sun_horizon, sun_noon, tod_smooth(sun_up));
    float sun_scale = sun.y > 0.0f ? s.sun_intensity * sun_up * tod_smooth(sun.y / 0.08f)
                                   : 0.0f;
    ce_color sun_color = ce_color_make(sun_tint.r * sun_scale, sun_tint.g * sun_scale,
                                       sun_tint.b * sun_scale, 1.0f);

    float moon_visibility = 1.0f - tod_smooth((daylight - 0.55f) / 0.40f);
    float moon_scale = s.moon_intensity * moon_visibility;
    ce_color moon_tint = ce_color_rgb(0.58f, 0.68f, 0.92f);
    ce_color moon_color = ce_color_make(moon_tint.r * moon_scale,
                                        moon_tint.g * moon_scale,
                                        moon_tint.b * moon_scale, 1.0f);

    bool use_sun = sun.y > 0.0f;
    ce_v3 light_direction = use_sun ? sun : moon;
    ce_color light_color = use_sun ? sun_color : moon_color;

    ce_color ambient_sky = tod_lerp_color(ce_color_rgb(0.055f, 0.075f, 0.14f),
                                          ce_color_rgb(0.42f, 0.52f, 0.68f), daylight);
    ce_color ambient_ground = tod_lerp_color(ce_color_rgb(0.025f, 0.03f, 0.05f),
                                             ce_color_rgb(0.24f, 0.22f, 0.20f),
                                             daylight);
    ce_color sky_top = tod_lerp_color(ce_color_rgb(0.012f, 0.018f, 0.055f),
                                      ce_color_rgb(0.22f, 0.45f, 0.82f), daylight);
    ce_color sky_horizon = tod_lerp_color(ce_color_rgb(0.045f, 0.055f, 0.10f),
                                          ce_color_rgb(0.65f, 0.78f, 0.92f), daylight);
    float glow = 1.0f - tod_clamp(fabsf(sun.y) / 0.28f, 0.0f, 1.0f);
    glow = tod_smooth(glow) * 0.7f;
    ce_color twilight = ce_color_rgb(1.0f, 0.46f, 0.22f);
    sky_horizon = tod_lerp_color(sky_horizon, twilight, glow);

    ce_color fog_color = tod_lerp_color(ce_color_rgb(0.035f, 0.045f, 0.08f),
                                        sky_horizon, daylight);
    float fog_density = s.fog_density * (1.0f + 0.5f * night);
    float stars = tod_clamp(s.star_intensity * night, 0.0f, s.star_intensity);

    float elevation = asinf(tod_clamp(sun.y, -1.0f, 1.0f)) * CE_TOD_RAD_TO_DEG;
    float azimuth = atan2f(sun.x, sun.z) * CE_TOD_RAD_TO_DEG;
    if (azimuth < 0.0f)
        azimuth += 360.0f;

    memset(out, 0, sizeof(*out));
    out->sun_direction = sun;
    out->moon_direction = moon;
    out->light_direction = light_direction;
    out->light_color = light_color;
    out->sun_color = sun_color;
    out->moon_color = moon_color;
    out->ambient_sky = ambient_sky;
    out->ambient_ground = ambient_ground;
    out->sky_top = sky_top;
    out->sky_horizon = sky_horizon;
    out->fog_color = fog_color;
    out->fog_density = fog_density;
    out->sun_elevation_degrees = elevation;
    out->sun_azimuth_degrees = azimuth;
    out->daylight = daylight;
    out->star_intensity = stars;
}
