#include "profiles.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cJSON.h"
#include "esp_log.h"

static const char *TAG = "profiles";
static const char *PROFILES_DIR = "/spiffs/profiles";

static void read_int_pair(const cJSON *arr, int out[2]) {
    if (!arr || !cJSON_IsArray(arr)) return;
    int n = cJSON_GetArraySize(arr);
    if (n >= 1) out[0] = (int)cJSON_GetArrayItem(arr, 0)->valuedouble;
    if (n >= 2) out[1] = (int)cJSON_GetArrayItem(arr, n - 1)->valuedouble;
}

static int parse_profile(const char *path, reflow_profile_t *out) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 8192) { fclose(f); return -1; }
    char *buf = malloc(sz + 1);
    if (!buf) { fclose(f); return -1; }
    fread(buf, 1, sz, f);
    buf[sz] = '\0';
    fclose(f);

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) return -1;

    memset(out, 0, sizeof(*out));

    cJSON *title = cJSON_GetObjectItem(root, "title");
    if (title && title->valuestring) {
        strncpy(out->title, title->valuestring, sizeof(out->title) - 1);
    }
    cJSON *alloy = cJSON_GetObjectItem(root, "alloy");
    if (alloy && alloy->valuestring) {
        strncpy(out->alloy, alloy->valuestring, sizeof(out->alloy) - 1);
    }
    cJSON *mp = cJSON_GetObjectItem(root, "melting_point");
    out->melting_point = mp ? (int)mp->valuedouble : 0;

    read_int_pair(cJSON_GetObjectItem(root, "temp_range"), out->temp_range);
    read_int_pair(cJSON_GetObjectItem(root, "time_range"), out->time_range);

    cJSON *stages = cJSON_GetObjectItem(root, "stages");
    read_int_pair(cJSON_GetObjectItem(stages, "preheat"), out->preheat);
    read_int_pair(cJSON_GetObjectItem(stages, "soak"), out->soak);
    read_int_pair(cJSON_GetObjectItem(stages, "reflow"), out->reflow);
    read_int_pair(cJSON_GetObjectItem(stages, "cool"), out->cool);

    cJSON *prof = cJSON_GetObjectItem(root, "profile");
    if (prof && cJSON_IsArray(prof)) {
        int n = cJSON_GetArraySize(prof);
        if (n > PROFILE_MAX_POINTS) n = PROFILE_MAX_POINTS;
        for (int i = 0; i < n; i++) {
            cJSON *pt = cJSON_GetArrayItem(prof, i);
            if (pt && cJSON_IsArray(pt) && cJSON_GetArraySize(pt) >= 2) {
                out->profile[i].time_s = (int)cJSON_GetArrayItem(pt, 0)->valuedouble;
                out->profile[i].temp_c = (int)cJSON_GetArrayItem(pt, 1)->valuedouble;
            }
        }
        out->profile_count = n;
    }

    cJSON_Delete(root);
    return 0;
}

int profiles_load(profile_loader_t *loader, const char *default_alloy) {
    memset(loader, 0, sizeof(*loader));

    DIR *d = opendir(PROFILES_DIR);
    if (!d) {
        ESP_LOGE(TAG, "Cannot open %s", PROFILES_DIR);
        return -1;
    }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        if (loader->count >= PROFILE_MAX_ALLOYS) break;
        size_t len = strlen(ent->d_name);
        if (len < 5 || strcasecmp(ent->d_name + len - 5, ".json") != 0) continue;

        char path[256];
        snprintf(path, sizeof(path), "%s/%s", PROFILES_DIR, ent->d_name);
        if (parse_profile(path, &loader->profiles[loader->count]) == 0) {
            ESP_LOGI(TAG, "Loaded %s (%s)",
                     loader->profiles[loader->count].title,
                     loader->profiles[loader->count].alloy);
            loader->count++;
        } else {
            ESP_LOGW(TAG, "Skipped %s", path);
        }
    }
    closedir(d);

    loader->default_index = 0;
    if (default_alloy) {
        for (int i = 0; i < loader->count; i++) {
            if (strcmp(loader->profiles[i].alloy, default_alloy) == 0) {
                loader->default_index = i;
                break;
            }
        }
    }
    loader->selected_index = loader->default_index;
    return loader->count > 0 ? 0 : -1;
}

void profiles_select(profile_loader_t *loader, int index) {
    if (index >= 0 && index < loader->count) {
        loader->selected_index = index;
    }
}

const reflow_profile_t *profiles_current(const profile_loader_t *loader) {
    if (loader->count <= 0) return NULL;
    return &loader->profiles[loader->selected_index];
}

int profiles_temp_at(const reflow_profile_t *p, int seconds) {
    if (!p || p->profile_count <= 0) return 0;
    int x1 = p->profile[0].time_s;
    int y1 = p->profile[0].temp_c;
    for (int i = 1; i < p->profile_count; i++) {
        int x2 = p->profile[i].time_s;
        int y2 = p->profile[i].temp_c;
        if (x1 <= seconds && seconds < x2) {
            if (x2 == x1) return y1;
            return y1 + (y2 - y1) * (seconds - x1) / (x2 - x1);
        }
        x1 = x2;
        y1 = y2;
    }
    return 0;
}

static void calc_factors(const reflow_profile_t *p, int cw, int ch, int pad,
                         double *x_factor, double *y_factor, double *temp_min_offset) {
    int t_min = p->temp_range[0];
    int t_max = p->temp_range[1];
    int time_max = p->time_range[1];
    if (time_max <= 0) time_max = 1;
    int span = (t_max - t_min) + pad;
    if (span <= 0) span = 1;
    *x_factor = (double)cw / (double)time_max;
    *y_factor = (double)ch / (double)span;
    *temp_min_offset = t_min * (*y_factor);
}

int profiles_chart_points(const reflow_profile_t *p,
                          int cw, int ch, int pad,
                          chart_point_t *out_pts, int max_pts) {
    double xf, yf, tmo;
    calc_factors(p, cw, ch, pad, &xf, &yf, &tmo);
    int n = p->profile_count;
    if (n > max_pts) n = max_pts;
    for (int i = 0; i < n; i++) {
        out_pts[i].x = (int)(p->profile[i].time_s * xf);
        out_pts[i].y = (int)(p->profile[i].temp_c * yf - tmo);
    }
    return n;
}

int profiles_melting_y(const reflow_profile_t *p, int cw, int ch, int pad) {
    double xf, yf, tmo;
    calc_factors(p, cw, ch, pad, &xf, &yf, &tmo);
    (void)xf;
    return (int)(p->melting_point * yf - tmo);
}
