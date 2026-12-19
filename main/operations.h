#pragma once
#include "global_state.h"
#include "esp_http_server.h"
#include "cJSON.h"
#include "oled_studio.h"

typedef struct {
    uint16_t quiet, schedule, start, end, sleep, page, cap, watchdog, lock, efficient;
} OpsSettings;
typedef struct { uint32_t boot, count; int height; double difficulty; } CandidateStatus;
void ops_candidate(int height, double difficulty);
CandidateStatus ops_candidates(void);
void ops_init(void);
bool ops_recovery(void);
unsigned ops_health_flags(void);
void ops_check_boot(GlobalState *g);
void ops_snapshot(void);
bool ops_boot_logo(uint8_t pixels[64]);
OpsSettings ops_get(void);
uint16_t ops_brightness(void);
OledStudio ops_oled_studio(void);
bool ops_oled_night(void);
void ops_clock_ready(void);
bool ops_quiet(void);
void ops_prompt(uint32_t token);
bool ops_confirm(void);
uint32_t ops_challenge(void);
bool ops_authorize(httpd_req_t *req, const cJSON *body);
void ops_log(const char *event);
void ops_tick(GlobalState *g);
void ops_trial(AtPoint point, float efficiency, const char *status);
void ops_benchmark_start(void);
void ops_benchmark_record(AtResult result);
void ops_benchmark_end(bool complete);
void ops_save(AtProfile profile, AtPoint point);
bool ops_take_saved(AtProfile profile, AtPoint *point);
esp_err_t ops_http(httpd_req_t *req);
void ops_boot_check(void *arg);
