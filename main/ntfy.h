#pragma once
#include "global_state.h"
#include "esp_http_server.h"

void ntfy_init(GlobalState *g);
void ntfy_clock_synced(void);
esp_err_t ntfy_http(httpd_req_t *req);
