#pragma once
#include "global_state.h"
#include "esp_http_server.h"
#include "cJSON.h"

typedef struct {
    uint16_t quiet, schedule, start, end, sleep, page, cap, watchdog, lock, efficient;
} OpsSettings;
void ops_init(void);
OpsSettings ops_get(void);
void ops_clock_ready(void);
bool ops_quiet(void);
bool ops_confirm(void);
uint32_t ops_challenge(void);
bool ops_authorize(httpd_req_t *req, const cJSON *body);
void ops_log(const char *event);
void ops_tick(GlobalState *g);
void ops_trial(AtPoint point, float efficiency, const char *status);
void ops_save(AtProfile profile, AtPoint point);
bool ops_take_saved(AtProfile profile, AtPoint *point);
esp_err_t ops_http(httpd_req_t *req);
void ops_boot_check(void *arg);
