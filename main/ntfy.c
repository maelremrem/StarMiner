#include "ntfy.h"
#include "ntfy_policy.h"
#include "operations.h"
#include "ota_pull.h"
#include "http_server.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/idf_additions.h"
#include <stdio.h>
#include <strings.h>
#include <stdatomic.h>

static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static NtConfig config;
static unsigned generation=1, pending;
static bool available, test_requested, wifi_connected;
static uint32_t last_test;
static const char *delivery="idle", *test_status="idle";
static int last_code;
static atomic_bool synced;

static uint32_t seconds(void) { return (uint32_t)(esp_timer_get_time()/1000000); }

void ntfy_clock_synced(void) { atomic_store(&synced,true); }

static const char *const titles[][2]={
    {"High ASIC temperature","Température ASIC élevée"},
    {"High VRM temperature","Température VRM élevée"},
    {"High ASIC error rate","Taux d’erreurs ASIC élevé"},
    {"Low hashrate","Hashrate faible"},
    {"High power consumption","Consommation élevée"},
    {"Low fan speed","Ventilation insuffisante"},
    {"Unstable power supply","Alimentation instable"},
    {"Invalid sensor","Sonde invalide"},
    {"Hardware fault or safety stop","Défaut matériel ou arrêt de sécurité"},
    {"Recovery mode","Mode récupération"},
    {"Pool unavailable","Pool indisponible"},
    {"Wi-Fi connection lost","Connexion Wi-Fi perdue"},
    {"Block candidate found!","Bloc candidat trouvé !"},
    {"New difficulty record","Nouveau record de difficulté"},
    {"Pool failover changed","Basculement de pool"},
    {"Back to normal","Retour à la normale"},
    {"Test notification","Notification de test"}
};
static const char *const tags[]={
    "thermometer","thermometer","warning","chart_with_downwards_trend","zap",
    "warning","zap","warning","rotating_light","warning","warning","warning",
    "tada","trophy","arrows_counterclockwise","white_check_mark","white_check_mark"
};
static const char *const units[]={"°C","°C","%","%","W"};

static void enqueue(const NtConfig *c, NtMessage *q, unsigned *n, NtMessage m)
{
    if (c->events & NT_BIT(m.event)) nt_enqueue(q,n,m);
}

static void transition(const NtConfig *c, NtMessage *q, unsigned *n, NtEvent event,
                       uint32_t now, int change, double value, double limit)
{
    if (!(c->events & NT_BIT(event))) return;
    if (change) enqueue(c,q,n,(NtMessage){.event=change>0?event:NT_RESOLVED,
        .origin=event,.created=now,.value=value,.limit=limit});
}

static int publish(const NtConfig *c, const NtMessage *m)
{
    char title[112], body[256], url[sizeof(c->url)+2], auth[sizeof(c->token)+8];
    unsigned lang=c->french;
    snprintf(title,sizeof(title),"StarMiner · %s",titles[m->event][lang]);
    if (m->event<=NT_POWER)
        snprintf(body,sizeof(body),"%.1f %s (%s %.1f %s)",m->value,units[m->event],
            lang?"seuil":"threshold",m->limit,units[m->event]);
    else if (m->event==NT_BLOCK)
        snprintf(body,sizeof(body),lang?"%lu candidat(s) local(aux), confirmation réseau à vérifier. Hauteur %d, diff. %.4g.":
            "%lu local candidate(s); network acceptance unverified. Latest height %d, diff. %.4g.",
            (unsigned long)m->count,m->height,m->value);
    else if (m->event==NT_RECORD) snprintf(body,sizeof(body),"Diff. %.4g",m->value);
    else if (m->event==NT_RESOLVED) snprintf(body,sizeof(body),"%s",titles[m->origin][lang]);
    else if (m->event==NT_WIFI) snprintf(body,sizeof(body),"%s",lang?
        "Alerte différée jusqu’au retour du réseau.":"Alert delayed until network reconnects.");
    else if (m->event==NT_TEST) snprintf(body,sizeof(body),"%s","ntfy OK");
    else snprintf(body,sizeof(body),"%s",lang?"Vérifier le mineur.":"Check the miner.");
    cJSON *root=cJSON_CreateObject();
    if (!root) return -1;
    cJSON *arr=cJSON_AddArrayToObject(root,"tags");
    bool ok=arr && cJSON_AddItemToArray(arr,cJSON_CreateString(tags[m->event])) &&
        cJSON_AddStringToObject(root,"topic",c->topic) && cJSON_AddStringToObject(root,"title",title) &&
        cJSON_AddStringToObject(root,"message",body) && cJSON_AddNumberToObject(root,"priority",nt_priority(m->event));
    char *payload=ok?cJSON_PrintUnformatted(root):NULL;
    cJSON_Delete(root);
    if (!payload) return -1;
    snprintf(url,sizeof(url),"%s%s",c->url,c->url[strlen(c->url)-1]=='/'?"":"/");
    esp_http_client_config_t options={
        .url=url,.method=HTTP_METHOD_POST,.user_agent="StarMiner-ntfy",
        .crt_bundle_attach=esp_crt_bundle_attach,.disable_auto_redirect=true,
        .timeout_ms=4000,.buffer_size=1024,.buffer_size_tx=1024,
    };
    esp_http_client_handle_t client=esp_http_client_init(&options);
    int status=-1;
    if (client) {
        ok=esp_http_client_set_header(client,"Content-Type","application/json")==ESP_OK;
        if (ok && c->token[0]) {
            snprintf(auth,sizeof(auth),"Bearer %s",c->token);
            ok=esp_http_client_set_header(client,"Authorization",auth)==ESP_OK;
        }
        int len=(int)strlen(payload), sent=0;
        if (ok && esp_http_client_open(client,len)==ESP_OK) {
            while (sent<len) {
                int n=esp_http_client_write(client,payload+sent,len-sent);
                if (n<=0) break;
                sent+=n;
            }
            if (sent==len && esp_http_client_fetch_headers(client)>=0)
                status=esp_http_client_get_status_code(client);
        }
        esp_http_client_cleanup(client);
    }
    cJSON_free(payload);
    return status;
}

static bool network_ready(const GlobalState *g,const NtConfig *c)
{
    return g->SYSTEM_MODULE.is_connected && !g->SYSTEM_MODULE.ap_enabled &&
        !g->SYSTEM_MODULE.is_firmware_update && !ota_pull_active() &&
        (strncmp(c->url,"https://",8) || atomic_load(&synced)) &&
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)>=24576 &&
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)>=8192 &&
        heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)>=65536;
}

static void monitor(void *arg)
{
    GlobalState *g=arg;
    SystemModule *s=&g->SYSTEM_MODULE;
    PowerManagementModule *p=&g->POWER_MANAGEMENT_MODULE;
    NtCondition rules[NT_EVENT_COUNT]={0};
    NtMessage queue[NT_QUEUE_SIZE];
    unsigned used=0, seen=0;
    uint32_t last_count=0, next_send=0;
    uint64_t best=0;
    unsigned pool=0;
    bool connected_once=false, was_mining=false;
    uint32_t mining_since=0;
    for (;;) {
        NtConfig c;
        unsigned gen;
        bool testing;
        uint32_t now=seconds();
        bool connected=s->is_connected && !s->ap_enabled;
        portENTER_CRITICAL(&mux);
        c=config; gen=generation; testing=test_requested; wifi_connected=connected;
        portEXIT_CRITICAL(&mux);
        CandidateStatus candidate=ops_candidates();
        unsigned current_pool=s->is_using_fallback ? (unsigned)s->secondary_pool_index+MAX_POOLS : s->primary_pool_index;
        uint64_t record=s->best_nonce_diff;
        if (gen!=seen) {
            seen=gen; used=0;
            memset(rules,0,sizeof(rules));
            last_count=candidate.count; best=record; pool=current_pool;
            connected_once=connected; was_mining=false; next_send=now;
        }
        if (c.enabled && !s->is_firmware_update && !ota_pull_active()) {
            bool fault=s->hardware_fault || s->power_fault || s->overheat_mode;
            AtState tune=POWER_AUTOTUNE_status();
            fault=fault || tune.phase==AT_HALTED;
            bool mining=connected && g->ASIC_initalized && s->work_received &&
                !s->mining_paused && !s->pools_unavailable && !fault && !ops_recovery();
            if (mining && !was_mining) mining_since=now;
            was_mining=mining;
            bool settled=mining && now-mining_since>=300 && tune.phase!=AT_TESTING && tune.phase!=AT_ROLLBACK;
            connected_once|=connected;
            const float values[]={p->chip_temp_avg,p->vr_temp,s->error_percentage,
                p->expected_hashrate>0?100*s->hashrate_1m/p->expected_hashrate:NAN,p->power};
            const float limits[]={c.asic_temp,c.vr_temp,c.error_percent,c.hash_percent,c.power_w};
            const float margins[]={3,3,0.5f,5,1};
            const bool valid[]={values[0]>0,values[1]>0,settled&&values[2]>=0,
                settled&&values[3]>=0,values[4]>0};
            for (unsigned i=0;i<5;i++) {
                int change=nt_threshold(&rules[i],now,valid[i],values[i],limits[i],margins[i],
                    i==NT_HASHRATE,c.duration);
                transition(&c,queue,&used,(NtEvent)i,now,change,values[i],limits[i]);
            }
            unsigned flags=ops_health_flags();
            const bool bad[]={flags&1,flags&2,flags&16,fault,ops_recovery(),s->pools_unavailable,
                connected_once&&!connected};
            const bool clear[]={mining&&!(flags&1),mining&&!(flags&2),mining&&!(flags&16),
                !fault,!ops_recovery(),connected&&!s->pools_unavailable,connected};
            for (unsigned i=NT_FAN;i<=NT_WIFI;i++) {
                unsigned n=i-NT_FAN;
                int change=nt_condition(&rules[i],now,bad[n],clear[n],
                    i==NT_POOL||i==NT_WIFI?c.duration:0);
                transition(&c,queue,&used,(NtEvent)i,now,change,0,0);
            }
            if (candidate.count>last_count)
                enqueue(&c,queue,&used,(NtMessage){.event=NT_BLOCK,.created=now,
                    .count=candidate.count-last_count,.height=candidate.height,.value=candidate.difficulty});
            if (record>best && best)
                enqueue(&c,queue,&used,(NtMessage){.event=NT_RECORD,.created=now,.value=(double)record});
            if (current_pool!=pool)
                enqueue(&c,queue,&used,(NtMessage){.event=NT_FAILOVER,.created=now});
        }
        if (!s->is_firmware_update && !ota_pull_active()) { last_count=candidate.count; best=record; pool=current_pool; }
        int idx=nt_next(queue,&used,now);
        portENTER_CRITICAL(&mux);
        if (generation==seen) {
            pending=used;
            if (test_requested && now>=last_test && now-last_test>120) {
                test_requested=false; test_status="expired"; testing=false;
            }
        } else testing=false;
        bool current=generation==seen;
        portEXIT_CRITICAL(&mux);
        if (current && c.enabled && now>=next_send && (testing||idx>=0) && network_ready(g,&c)) {
            bool test=testing && (idx<0||queue[idx].event!=NT_BLOCK);
            NtMessage message=test?(NtMessage){.event=NT_TEST,.created=now}:queue[idx];
            portENTER_CRITICAL(&mux);
            current=generation==seen;
            if (current) { delivery="sending"; if (test) test_status="sending"; }
            portEXIT_CRITICAL(&mux);
            if (current) {
                int code=publish(&c,&message);
                bool ok=code>=200 && code<300;
                now=seconds(); next_send=now+10;
                if (!test) {
                    if (ok) nt_remove(queue,&used,(unsigned)idx);
                    else nt_retry(&queue[idx],now);
                }
                portENTER_CRITICAL(&mux);
                if (generation==seen) {
                    last_code=code; delivery=ok?"sent":"retry";
                    if (test) { test_requested=false; test_status=ok?"sent":"failed"; if (!ok) delivery="failed"; }
                    pending=used;
                }
                portEXIT_CRITICAL(&mux);
                // Only a generic result is logged, never destination, topic or token.
                if (!ok) ESP_LOGW("ntfy","Delivery failed (%d)",code);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void ntfy_init(GlobalState *g)
{
    config=nt_defaults();
    nvs_handle_t h;
    if (nvs_open("notifications",NVS_READONLY,&h)==ESP_OK) {
        NtConfig saved;
        size_t size=sizeof(saved);
        if (nvs_get_blob(h,"v1",&saved,&size)==ESP_OK && size==sizeof(saved) && nt_config_valid(&saved))
            config=saved;
        nvs_close(h);
    }
    if (g->psram_is_available && xTaskCreateWithCaps(monitor,"ntfy",10240,g,2,NULL,MALLOC_CAP_SPIRAM)==pdPASS)
        available=true;
    else ESP_LOGW("ntfy","Notification worker unavailable");
}

static esp_err_t read_config(httpd_req_t *req)
{
    NtConfig c;
    unsigned n; const char *d,*t; int code; bool ready,connected;
    portENTER_CRITICAL(&mux);
    c=config; n=pending; d=delivery; t=test_status; code=last_code; ready=available; connected=wifi_connected;
    portEXIT_CRITICAL(&mux);
    cJSON *root=cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    cJSON_AddBoolToObject(root,"available",ready);
    cJSON_AddBoolToObject(root,"enabled",c.enabled);
    cJSON_AddBoolToObject(root,"french",c.french);
    cJSON_AddBoolToObject(root,"allowHttp",c.allow_http);
    cJSON_AddStringToObject(root,"url",c.url);
    cJSON_AddBoolToObject(root,"hasTopic",!!c.topic[0]);
    cJSON_AddBoolToObject(root,"hasToken",!!c.token[0]);
    cJSON_AddNumberToObject(root,"events",c.events);
    cJSON_AddNumberToObject(root,"duration",c.duration);
    cJSON_AddNumberToObject(root,"asicTemp",c.asic_temp);
    cJSON_AddNumberToObject(root,"vrTemp",c.vr_temp);
    cJSON_AddNumberToObject(root,"errorPercent",c.error_percent);
    cJSON_AddNumberToObject(root,"hashPercent",c.hash_percent);
    cJSON_AddNumberToObject(root,"powerW",c.power_w);
    cJSON_AddNumberToObject(root,"pending",n);
    cJSON_AddStringToObject(root,"delivery",d);
    cJSON_AddStringToObject(root,"testStatus",t);
    cJSON_AddNumberToObject(root,"httpCode",code);
    cJSON_AddBoolToObject(root,"clockReady",atomic_load(&synced));
    cJSON_AddBoolToObject(root,"connected",connected);
    char *out=cJSON_PrintUnformatted(root); cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req,"application/json");
    httpd_resp_set_hdr(req,"Cache-Control","no-store");
    esp_err_t ret=httpd_resp_sendstr(req,out); cJSON_free(out); return ret;
}

static bool same_origin(httpd_req_t *req)
{
    if (!httpd_req_get_hdr_value_len(req,"Origin")) return true;
    char origin[256], host[192];
    if (httpd_req_get_hdr_value_str(req,"Origin",origin,sizeof(origin))!=ESP_OK ||
        httpd_req_get_hdr_value_str(req,"Host",host,sizeof(host))!=ESP_OK) return false;
    const char *p=!strncmp(origin,"https://",8)?origin+8:!strncmp(origin,"http://",7)?origin+7:NULL;
    return p && !strcasecmp(p,host);
}

static bool read_string(const cJSON *root,const char *name,char *dest,size_t cap,bool required)
{
    const cJSON *v=cJSON_GetObjectItemCaseSensitive(root,name);
    if (!v) return !required;
    if (!cJSON_IsString(v)||!v->valuestring||strlen(v->valuestring)>=cap) return false;
    memset(dest,0,cap); memcpy(dest,v->valuestring,strlen(v->valuestring)); return true;
}

static bool parse_config(const cJSON *root,NtConfig *c)
{
    char old_url[sizeof(c->url)];
    memcpy(old_url,c->url,sizeof(old_url));
    if (!read_string(root,"url",c->url,sizeof(c->url),true)) return false;
    // Never implicitly forward an existing secret to a different server.
    if (strcmp(old_url,c->url)) { memset(c->topic,0,sizeof(c->topic)); memset(c->token,0,sizeof(c->token)); }
    if (!read_string(root,"topic",c->topic,sizeof(c->topic),false) ||
        !read_string(root,"token",c->token,sizeof(c->token),false)) return false;
#define BOOL(json,key) do { const cJSON *v=cJSON_GetObjectItemCaseSensitive(root,json);     if (!cJSON_IsBool(v)) { return false; } c->key=cJSON_IsTrue(v); } while (0)
#define UINT(json,key,max) do { const cJSON *v=cJSON_GetObjectItemCaseSensitive(root,json);     if (!cJSON_IsNumber(v)||!isfinite(v->valuedouble)||v->valuedouble<0||v->valuedouble>max||         floor(v->valuedouble)!=v->valuedouble) { return false; } c->key=(unsigned)v->valuedouble; } while (0)
    BOOL("enabled",enabled); BOOL("french",french); BOOL("allowHttp",allow_http);
    UINT("events",events,NT_ALL); UINT("duration",duration,3600); UINT("asicTemp",asic_temp,95);
    UINT("vrTemp",vr_temp,120); UINT("hashPercent",hash_percent,95); UINT("powerW",power_w,100);
#undef BOOL
#undef UINT
    const cJSON *errors=cJSON_GetObjectItemCaseSensitive(root,"errorPercent");
    if (!cJSON_IsNumber(errors)||!isfinite(errors->valuedouble)||errors->valuedouble<0.5||errors->valuedouble>100) return false;
    c->error_percent=(float)errors->valuedouble;
    return nt_config_valid(c);
}

esp_err_t ntfy_http(httpd_req_t *req)
{
    if (!same_origin(req)) return HTTP_send_json_error(req,"403 Forbidden","Use AxeOS from the miner origin.");
    if (req->method==HTTP_GET) return read_config(req);
    GlobalState *g=httpd_get_global_user_ctx(req->handle);
    if (g->SYSTEM_MODULE.ap_enabled || g->SYSTEM_MODULE.is_firmware_update || ota_pull_active())
        return HTTP_send_json_error(req,"409 Conflict","Connect to Wi-Fi, disable setup AP and finish firmware updates first.");
    char type[64], buf[1025];
    if (!req->content_len || req->content_len>=sizeof(buf) ||
        httpd_req_get_hdr_value_str(req,"Content-Type",type,sizeof(type))!=ESP_OK ||
        strcasecmp(type,"application/json"))
        return HTTP_send_json_error(req,"400 Bad Request","Expected JSON notification settings.");
    size_t n=0;
    while (n<req->content_len) {
        int r=httpd_req_recv(req,buf+n,req->content_len-n);
        if (r<=0) return ESP_FAIL;
        n+=(size_t)r;
    }
    if (memchr(buf,0,n)) return HTTP_send_json_error(req,"400 Bad Request","Invalid JSON.");
    buf[n]=0;
    cJSON *root=cJSON_ParseWithOpts(buf,NULL,true);
    if (!cJSON_IsObject(root)) { cJSON_Delete(root); return HTTP_send_json_error(req,"400 Bad Request","Invalid JSON."); }
    NtConfig next;
    portENTER_CRITICAL(&mux); next=config; portEXIT_CRITICAL(&mux);
    bool test=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root,"test")) && cJSON_GetArraySize(root)==1;
    if (!test && !parse_config(root,&next)) {
        cJSON_Delete(root); return HTTP_send_json_error(req,"400 Bad Request","Invalid server, topic, token or notification settings.");
    }
    if (!ops_authorize(req,root)) { cJSON_Delete(root); return ESP_OK; }
    cJSON_Delete(root);
    if (!available) return HTTP_send_json_error(req,"503 Service Unavailable","Notification worker unavailable.");
    if (test) {
        uint32_t now=seconds();
        portENTER_CRITICAL(&mux);
        bool accept=config.enabled && !test_requested && (!last_test || now-last_test>=30);
        if (accept) { test_requested=true; last_test=now; test_status="pending"; }
        portEXIT_CRITICAL(&mux);
        if (!accept) return HTTP_send_json_error(req,"409 Conflict","Enable and save notifications; wait 30 seconds between tests.");
        return read_config(req);
    }
    portENTER_CRITICAL(&mux);
    bool unchanged=memcmp(&config,&next,sizeof(next))==0;
    portEXIT_CRITICAL(&mux);
    if (unchanged) return read_config(req);
    nvs_handle_t h;
    if (nvs_open("notifications",NVS_READWRITE,&h)!=ESP_OK)
        return HTTP_send_json_error(req,"500 Internal Server Error","Cannot open notification storage.");
    bool ok=nvs_set_blob(h,"v1",&next,sizeof(next))==ESP_OK && nvs_commit(h)==ESP_OK;
    nvs_close(h);
    if (!ok) return HTTP_send_json_error(req,"500 Internal Server Error","Cannot save notification settings.");
    portENTER_CRITICAL(&mux);
    config=next; ++generation; pending=0; test_requested=false;
    delivery=test_status="idle"; last_code=0;
    portEXIT_CRITICAL(&mux);
    return read_config(req);
}
