/*
 * Cardboard Engine - desktop/PS5 frame-diff CLI using the parity report.
 * Usage: cardboard_image_diff REFERENCE CANDIDATE [REPORT] [options]
 */
#include "cardboard.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *program)
{
    printf("usage: %s REFERENCE CANDIDATE [REPORT]\n"
           "       [--tolerance N] [--max-error N] [--max-mae F] [--min-psnr F]\n",
           program);
}

int main(int argc, char **argv)
{
    const char *paths[3] = {NULL, NULL, NULL};
    int path_count = 0;
    ce_parity_settings settings = ce_parity_settings_default();
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--tolerance") == 0 && i + 1 < argc) {
            settings.tolerance = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--max-error") == 0 && i + 1 < argc) {
            settings.max_error = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--max-mae") == 0 && i + 1 < argc) {
            settings.max_mean_abs_error = atof(argv[++i]);
        } else if (strcmp(argv[i], "--min-psnr") == 0 && i + 1 < argc) {
            settings.min_psnr = atof(argv[++i]);
        } else if (path_count < 3 && argv[i][0] != '-') {
            paths[path_count++] = argv[i];
        } else {
            fprintf(stderr, "image-diff: unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }
    if (path_count < 2) {
        usage(argv[0]);
        return 2;
    }
    int rw = 0, rh = 0, cw = 0, ch = 0;
    uint8_t *reference = ce_image_load(paths[0], &rw, &rh, NULL);
    uint8_t *candidate = ce_image_load(paths[1], &cw, &ch, NULL);
    if (reference == NULL || candidate == NULL) {
        fprintf(stderr, "image-diff: could not load input image\n");
        free(reference);
        free(candidate);
        return 2;
    }
    ce_parity_report report;
    ce_parity_report_init(&report, rw, rh, &settings);
    bool ok = ce_parity_report_set_reference(&report, reference, rw, rh, "reference") &&
              rw == cw && rh == ch &&
              ce_parity_report_compare_image(&report, reference, candidate, cw, ch,
                                             "candidate", -1, true);
    if (!ok) {
        fprintf(stderr, "image-diff: images are invalid or have different dimensions\n");
        free(reference);
        free(candidate);
        return 2;
    }
    char *text = ce_parity_report_to_text(&report);
    if (text != NULL) {
        fputs(text, stdout);
        free(text);
    }
    if (path_count >= 3 && !ce_parity_report_save(&report, paths[2])) {
        fprintf(stderr, "image-diff: could not write report '%s'\n", paths[2]);
        ok = false;
    }
    bool passed = report.passed;
    free(reference);
    free(candidate);
    return (ok && passed) ? 0 : 1;
}
