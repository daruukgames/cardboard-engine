/*
 * Cardboard Engine - GPU/CPU ray-tracing parity reporting.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

ce_parity_settings ce_parity_settings_default(void)
{
    ce_parity_settings settings;
    settings.tolerance = 2;
    settings.max_error = 24;
    settings.max_mean_abs_error = 3.0;
    settings.min_psnr = 30.0;
    return settings;
}

static ce_parity_settings parity_sanitize(const ce_parity_settings *source)
{
    ce_parity_settings defaults = ce_parity_settings_default();
    if (source == NULL)
        return defaults;
    ce_parity_settings result = *source;
    if (result.tolerance < 0)
        result.tolerance = 0;
    if (result.tolerance > 255)
        result.tolerance = 255;
    if (result.max_error < 0)
        result.max_error = 0;
    if (result.max_error > 255)
        result.max_error = 255;
    if (!isfinite(result.max_mean_abs_error) || result.max_mean_abs_error < 0.0)
        result.max_mean_abs_error = defaults.max_mean_abs_error;
    if (!isfinite(result.min_psnr) || result.min_psnr < 0.0)
        result.min_psnr = defaults.min_psnr;
    return result;
}

void ce_parity_report_init(ce_parity_report *report, int width, int height,
                           const ce_parity_settings *settings)
{
    if (report == NULL)
        return;
    memset(report, 0, sizeof(*report));
    report->width = width > 0 ? width : 0;
    report->height = height > 0 ? height : 0;
    report->settings = parity_sanitize(settings);
    report->passed = false;
}

bool ce_parity_report_set_reference(ce_parity_report *report, const uint8_t *rgba,
                                    int width, int height, const char *name)
{
    if (report == NULL || rgba == NULL || width <= 0 || height <= 0 ||
        report->kernel_count >= CE_PARITY_MAX_KERNELS)
        return false;
    if (report->kernel_count == 0) {
        report->width = width;
        report->height = height;
    } else if (report->kernels[0].diff.width != width ||
               report->kernels[0].diff.height != height) {
        return false;
    }
    /* The reference is represented by the first slot with an all-zero diff.
     * It is used as the comparison image for every candidate added later. */
    ce_parity_result *result = &report->kernels[0];
    memset(result, 0, sizeof(*result));
    snprintf(result->name, sizeof(result->name), "%s", name != NULL ? name : "cpu");
    result->kernel = CE_RAYTRACE_KERNEL_CPU;
    result->available = true;
    result->within_bounds = true;
    result->diff.width = width;
    result->diff.height = height;
    result->diff.psnr = INFINITY;
    report->kernel_count = 1;
    report->passed = false;
    return true;
}

bool ce_parity_report_add(ce_parity_report *report, const uint8_t *rgba, int width,
                          int height, const char *name, int kernel, bool available)
{
    if (report == NULL || report->kernel_count <= 0 ||
        report->kernel_count >= CE_PARITY_MAX_KERNELS)
        return false;
    ce_parity_result *result = &report->kernels[report->kernel_count];
    memset(result, 0, sizeof(*result));
    snprintf(result->name, sizeof(result->name), "%s", name != NULL ? name : "kernel");
    result->kernel = kernel;
    result->available = available && rgba != NULL && width > 0 && height > 0;
    if (!result->available)
        result->within_bounds = false;
    ++report->kernel_count;
    report->passed = false;
    return true;
}

/* A report cannot store the reference pixels, so diffing happens through the
 * helper below when a candidate image is supplied to the CLI. The public
 * add function above accepts an unavailable marker; image comparison is done
 * with ce_parity_report_compare_image() to keep the report copy-free. */
bool ce_parity_report_compare_image(ce_parity_report *report, const uint8_t *reference,
                                    const uint8_t *candidate, int width, int height,
                                    const char *name, int kernel, bool available);

bool ce_parity_report_compare_image(ce_parity_report *report, const uint8_t *reference,
                                    const uint8_t *candidate, int width, int height,
                                    const char *name, int kernel, bool available)
{
    if (report == NULL || reference == NULL || report->kernel_count <= 0 ||
        report->kernel_count >= CE_PARITY_MAX_KERNELS)
        return false;
    ce_parity_result *result = &report->kernels[report->kernel_count];
    memset(result, 0, sizeof(*result));
    snprintf(result->name, sizeof(result->name), "%s", name != NULL ? name : "kernel");
    result->kernel = kernel;
    result->available = available && candidate != NULL && width > 0 && height > 0;
    if (result->available && width == report->width && height == report->height &&
        ce_image_diff_rgba(reference, candidate, width, height,
                           report->settings.tolerance, &result->diff)) {
        const ce_parity_settings *limits = &report->settings;
        bool psnr_ok = result->diff.mse == 0.0 || result->diff.psnr >= limits->min_psnr;
        result->within_bounds = result->diff.max_error <= limits->max_error &&
                                result->diff.mean_abs_error <= limits->max_mean_abs_error &&
                                psnr_ok;
    } else {
        result->available = false;
        result->within_bounds = false;
    }
    ++report->kernel_count;

    bool passed = true;
    for (int i = 1; i < report->kernel_count; ++i) {
        if (!report->kernels[i].available || !report->kernels[i].within_bounds)
            passed = false;
    }
    report->passed = passed;
    return true;
}

char *ce_parity_report_to_text(const ce_parity_report *report)
{
    if (report == NULL)
        return NULL;
    size_t capacity = 512u + (size_t)report->kernel_count * 256u;
    char *text = (char *)malloc(capacity);
    if (text == NULL)
        return NULL;
    size_t used = 0;
    int written = snprintf(text, capacity,
                           "ray-tracing parity %dx%d tolerance=%d max_error=%d "
                           "max_mae=%.3f min_psnr=%.2f passed=%s\n",
                           report->width, report->height, report->settings.tolerance,
                           report->settings.max_error,
                           report->settings.max_mean_abs_error, report->settings.min_psnr,
                           report->passed ? "yes" : "no");
    if (written < 0 || (size_t)written >= capacity) {
        free(text);
        return NULL;
    }
    used = (size_t)written;
    for (int i = 1; i < report->kernel_count && used < capacity; ++i) {
        const ce_parity_result *result = &report->kernels[i];
        if (result->available) {
            written = snprintf(text + used, capacity - used,
                               "  %-14s available=yes within_bounds=%s mae=%.4f "
                               "psnr=%.2f max_error=%d differing_pixels=%d\n",
                               result->name, result->within_bounds ? "yes" : "no",
                               result->diff.mean_abs_error, result->diff.psnr,
                               result->diff.max_error, result->diff.differing_pixels);
        } else {
            written = snprintf(text + used, capacity - used,
                               "  %-14s available=no within_bounds=no\n", result->name);
        }
        if (written < 0 || (size_t)written >= capacity - used) {
            free(text);
            return NULL;
        }
        used += (size_t)written;
    }
    return text;
}

bool ce_parity_report_save(const ce_parity_report *report, const char *path)
{
    if (path == NULL)
        return false;
    char *text = ce_parity_report_to_text(report);
    if (text == NULL)
        return false;
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        free(text);
        return false;
    }
    size_t length = strlen(text);
    bool ok = fwrite(text, 1u, length, file) == length;
    if (fclose(file) != 0)
        ok = false;
    free(text);
    return ok;
}
