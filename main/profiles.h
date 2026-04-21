#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PROFILE_MAX_POINTS 32
#define PROFILE_MAX_ALLOYS 16
#define PROFILE_NAME_LEN  64
#define PROFILE_TITLE_LEN 64

typedef struct {
    int time_s;
    int temp_c;
} profile_point_t;

typedef struct {
    char title[PROFILE_TITLE_LEN];
    char alloy[PROFILE_NAME_LEN];
    int melting_point;
    int temp_range[2];  /* [min, max] */
    int time_range[2];  /* [min, max] */
    /* stages is { preheat:[t,T], soak:[t,T], reflow:[t,T], cool:[t,T] } */
    int preheat[2];
    int soak[2];
    int reflow[2];
    int cool[2];
    profile_point_t profile[PROFILE_MAX_POINTS];
    int profile_count;
} reflow_profile_t;

typedef struct {
    reflow_profile_t profiles[PROFILE_MAX_ALLOYS];
    int count;
    int default_index;
    int selected_index;
} profile_loader_t;

typedef struct { int x, y; } chart_point_t;

int profiles_load(profile_loader_t *loader, const char *default_alloy);
void profiles_select(profile_loader_t *loader, int index);
const reflow_profile_t *profiles_current(const profile_loader_t *loader);

/* Interpolated target temperature at the given elapsed seconds. */
int profiles_temp_at(const reflow_profile_t *p, int seconds);

/* Populates `out_pts` with the ideal-profile polyline (no y-invert).
 * Returns the number of points written. */
int profiles_chart_points(const reflow_profile_t *p,
                          int chart_w, int chart_h, int top_pad,
                          chart_point_t *out_pts, int max_pts);

/* Y pixel (from bottom) of the melting-temp dashed line. */
int profiles_melting_y(const reflow_profile_t *p,
                       int chart_w, int chart_h, int top_pad);

#ifdef __cplusplus
}
#endif
