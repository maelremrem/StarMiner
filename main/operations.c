#include "ota_trust.h"
#include "operations.h"
#include "miner_health.h"
#include "esp_attr.h"
#include "display.h"
#include "http_server.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "esp_system.h"
#include "psa/crypto.h"
#include <time.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>

#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define LIST(X) X(quiet,1) X(schedule,1) X(start,1439) X(end,1439) X(sleep,1) X(page,3) X(cap,27) X(watchdog,1) X(lock,1) X(efficient,1)
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static OpsSettings settings = {.start=1320,.end=420,.cap=27,.efficient=1};
static AtPoint saved[4];
static AtOptions custom[3] = {{AT_ECO,500,1060,20,1},{AT_BALANCED,575,1060,23,1},{AT_PERFORMANCE,625,1060,25,1}};
static AtResult benchmark_results[24];
static unsigned benchmark_count;
static unsigned benchmark_state;
static atomic_int recall;
static atomic_bool synced, night;
static atomic_uint oled_brightness = 50;
static OledStudio oled_studio = {.pages=15,.interval=10,.start=1320,.end=420,.night_level=15,.idle_level=10};
static CandidateStatus candidates;

void ops_candidate(int height, double difficulty)
{
    portENTER_CRITICAL(&mux);
    candidates.count++;
    candidates.height=height;
    candidates.difficulty=difficulty;
    portEXIT_CRITICAL(&mux);
    ops_log("block_found");
}

CandidateStatus ops_candidates(void)
{
    portENTER_CRITICAL(&mux);
    CandidateStatus copy=candidates;
    portEXIT_CRITICAL(&mux);
    return copy;
}
static uint8_t digest[32];
static int64_t deadline;
static bool approved, unavailable;
static uint32_t code;
typedef struct { uint32_t sec; AtPoint p; float efficiency; const char *name; } Entry;
static Entry journal[48];
static unsigned head, used;

static bool valid(OpsSettings s)
{
#define CHECK(k,max) if(s.k > max) return false;
    LIST(CHECK)
#undef CHECK
    return s.cap >= 18 && (!s.schedule || s.start != s.end);
}

OpsSettings ops_get(void)
{
    portENTER_CRITICAL(&mux);
    OpsSettings copy = settings;
    portEXIT_CRITICAL(&mux);
    return copy;
}

uint16_t ops_brightness(void)
{
    return (uint16_t)atomic_load(&oled_brightness);
}

OledStudio ops_oled_studio(void)
{
    portENTER_CRITICAL(&mux);
    OledStudio copy=oled_studio;
    portEXIT_CRITICAL(&mux);
    return copy;
}

bool ops_oled_night(void)
{
    time_t now=time(NULL);
    return oled_night_active(ops_oled_studio(),synced,(unsigned)(now/60%1440));
}

static bool persist(const char *name, const void *value, size_t size)
{
    nvs_handle_t h;
    if(nvs_open("operation",NVS_READWRITE,&h)!=ESP_OK) return false;
    bool ok = nvs_set_blob(h,name,value,size)==ESP_OK && nvs_commit(h)==ESP_OK;
    nvs_close(h);
    return ok;
}

static RTC_NOINIT_ATTR uint32_t crash_marker;
static bool recovery;
static atomic_uint crashes, health;
static OpsSettings previous_settings;
static uint8_t boot_logo[64];

bool ops_boot_logo(uint8_t pixels[64])
{
    portENTER_CRITICAL(&mux);
    memcpy(pixels,boot_logo,sizeof(boot_logo));
    portEXIT_CRITICAL(&mux);
    for(unsigned i=0;i<64;i++) if(pixels[i]) return true;
    return false;
}

bool ops_recovery(void) { return recovery; }
unsigned ops_health_flags(void) { return atomic_load(&health); }

void ops_check_boot(GlobalState *g)
{
    esp_reset_reason_t reason=esp_reset_reason();
    bool crash=reason==ESP_RST_PANIC || reason==ESP_RST_INT_WDT ||
               reason==ESP_RST_TASK_WDT || reason==ESP_RST_WDT;
    unsigned old=(crash_marker>>8)==0x53544d ? crash_marker & 255 : 0;
    crashes=crash_count(old,crash && POWER_AUTOTUNE_supported(g) && !g->SELF_TEST_MODULE.is_active);
    crash_marker=0x53544d00U | crashes;
    recovery=crashes>=3;
    if(recovery) {
        g->SYSTEM_MODULE.mining_paused=true;
        ops_log("crash_recovery");
    }
}

void ops_snapshot(void)
{
    OpsSettings copy=ops_get();
    copy.lock=0;
    if(unavailable || !persist("beforeota1",&copy,sizeof(copy))) {
        ops_log("backup_failed");
        return;
    }
    portENTER_CRITICAL(&mux);
    previous_settings=copy;
    portEXIT_CRITICAL(&mux);
    ops_log("backup_saved");
}

void ops_init(void)
{
    candidates.boot=esp_random();
    nvs_handle_t h;
    esp_err_t err=nvs_open("operation",NVS_READWRITE,&h);
    if(err==ESP_OK){
        OpsSettings tmp;
        size_t n=sizeof(tmp);
        err=nvs_get_blob(h,"settings1",&tmp,&n);
        if(err==ESP_OK && n==sizeof(tmp) && valid(tmp)) settings=tmp;
        else if(err!=ESP_ERR_NVS_NOT_FOUND) unavailable=true;
        n=sizeof(tmp);
        if(nvs_get_blob(h,"beforeota1",&tmp,&n)==ESP_OK && n==sizeof(tmp) && valid(tmp))
            previous_settings=tmp;
        uint16_t brightness;
        n=sizeof(brightness);
        if(nvs_get_blob(h,"oledbright",&brightness,&n)==ESP_OK &&
           n==sizeof(brightness) && brightness>=10 && brightness<=100)
            atomic_store(&oled_brightness,brightness);
        OledStudio studio;
        n=sizeof(studio);
        if(nvs_get_blob(h,"oledstudio1",&studio,&n)==ESP_OK && n==sizeof(studio) && oled_studio_valid(studio))
            oled_studio=studio;
        AtOptions presets[3];
        n=sizeof(presets);
        if(nvs_get_blob(h,"perfprofiles1",presets,&n)==ESP_OK && n==sizeof(presets) &&
           at_options_valid(presets[0]) && at_options_valid(presets[1]) && at_options_valid(presets[2]))
            memcpy(custom,presets,sizeof(custom));
        n=sizeof(boot_logo);
        if(nvs_get_blob(h,"bootlogo1",boot_logo,&n)!=ESP_OK || n!=sizeof(boot_logo))
            memset(boot_logo,0,sizeof(boot_logo));
        n=sizeof(saved);
        if(nvs_get_blob(h,"stable1",saved,&n)!=ESP_OK || n!=sizeof(saved)) memset(saved,0,sizeof(saved));
        nvs_close(h);
    } else unavailable=true;
    if(unavailable) settings.lock=1;
    ops_log("boot");
}

void ops_benchmark_start(void)
{
    portENTER_CRITICAL(&mux);
    benchmark_count=0;
    benchmark_state=1;
    portEXIT_CRITICAL(&mux);
}

void ops_benchmark_record(AtResult result)
{
    portENTER_CRITICAL(&mux);
    if(benchmark_state==1 && benchmark_count<COUNT(benchmark_results))
        benchmark_results[benchmark_count++]=result;
    portEXIT_CRITICAL(&mux);
}

void ops_benchmark_end(bool complete)
{
    portENTER_CRITICAL(&mux);
    if(benchmark_state==1) benchmark_state=complete?2:3;
    portEXIT_CRITICAL(&mux);
}

void ops_clock_ready(void) { synced=true; }
bool ops_quiet(void) { return night; }

void ops_trial(AtPoint p, float efficiency,const char *name)
{
    Entry e={(uint32_t)(esp_timer_get_time()/1000000),p,efficiency,name};
    portENTER_CRITICAL(&mux);
    journal[head]=e;
    head=(head+1)%COUNT(journal);
    if(used<COUNT(journal)) used++;
    portEXIT_CRITICAL(&mux);
}
void ops_log(const char *name) { ops_trial((AtPoint){0},0,name); }

void ops_save(AtProfile profile,AtPoint p)
{
    if(profile<AT_ECO || profile>AT_PERFORMANCE || !at_point_valid(p)) return;
    AtPoint next[4];
    portENTER_CRITICAL(&mux);
    memcpy(next,saved,sizeof(next));
    portEXIT_CRITICAL(&mux);
    if(next[profile].mhz==p.mhz && next[profile].mv==p.mv) return;
    next[profile]=p;
    if(!persist("stable1",next,sizeof(next))) { ops_log("save_failed"); return; }
    portENTER_CRITICAL(&mux);
    memcpy(saved,next,sizeof(next));
    portEXIT_CRITICAL(&mux);
    ops_trial(p,0,"saved_24h");
}

bool ops_take_saved(AtProfile profile,AtPoint *p)
{
    if(atomic_exchange(&recall,0)!=(int)profile || profile<AT_ECO || profile>AT_PERFORMANCE) return false;
    portENTER_CRITICAL(&mux);
    *p=saved[profile];
    portEXIT_CRITICAL(&mux);
    return at_point_valid(*p) && p->mhz<=at_max_mhz(profile);
}

uint32_t ops_challenge(void)
{
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    uint32_t result=(now<deadline && !approved)?code:0;
    portEXIT_CRITICAL(&mux);
    return result;
}

static int64_t visible_since, last_visible;

void ops_prompt(uint32_t token)
{
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    if(!token || token!=code || now>=deadline || approved) visible_since=0;
    else {
        if(!visible_since || now-last_visible>1200000) visible_since=now;
        last_visible=now;
    }
    portEXIT_CRITICAL(&mux);
}

bool ops_confirm(void)
{
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&mux);
    bool active=deadline>now && !approved && visible_since && now-visible_since>=2000000 &&
        now-last_visible<1200000;
    if(active) approved=true;
    portEXIT_CRITICAL(&mux);
    if(active) ops_log("physical_confirmation");
    return active;
}

bool ops_authorize(httpd_req_t *req,const cJSON *body)
{
    if(!ops_get().lock && req->method!=HTTP_POST) return true;
    char *payload=body?cJSON_PrintUnformatted(body):NULL;
    if(body && !payload){ httpd_resp_send_500(req); return false; }
    uint8_t hash[32];
    size_t n=0;
    psa_hash_operation_t op=PSA_HASH_OPERATION_INIT;
    bool ok=psa_hash_setup(&op,PSA_ALG_SHA_256)==PSA_SUCCESS &&
        psa_hash_update(&op,(const uint8_t *)&req->method,sizeof(req->method))==PSA_SUCCESS &&
        psa_hash_update(&op,(const uint8_t *)req->uri,strlen(req->uri)+1)==PSA_SUCCESS &&
        (!payload || psa_hash_update(&op,(uint8_t *)payload,strlen(payload))==PSA_SUCCESS) &&
        psa_hash_finish(&op,hash,sizeof(hash),&n)==PSA_SUCCESS && n==sizeof(hash);
    cJSON_free(payload);
    if(!ok){ psa_hash_abort(&op); httpd_resp_send_500(req); return false; }
    int64_t now=esp_timer_get_time();
    uint32_t token=100000+esp_random()%900000;
    portENTER_CRITICAL(&mux);
    if(now>=deadline){
        memcpy(digest,hash,32);
        deadline=now+45000000;
        code=token;
        visible_since=0;
        approved=false;
    }
    bool match=memcmp(digest,hash,32)==0;
    bool allow=approved && match;
    if(allow){ deadline=0; approved=false; }
    token=code;
    portEXIT_CRITICAL(&mux);
    if(!allow){
        char msg[144];
        if(match) snprintf(msg,sizeof(msg),"Check OLED %06lu, hold BOOT for 2 seconds and retry the identical request within 45 seconds.",(unsigned long)token);
        else snprintf(msg,sizeof(msg),"Another physical confirmation is pending. Wait 45 seconds.");
        HTTP_send_json_error(req,"409 Conflict",msg);
    }
    return allow;
}

void ops_tick(GlobalState *g)
{
    static int64_t last, stalled;
    int64_t now=esp_timer_get_time();
    if(now-last<1000000) return;
    last=now;
    OpsSettings s=ops_get();
    time_t t=time(NULL);
    int minute=(int)(t/60%1440);
    night=s.quiet || (s.schedule && synced && (s.start<s.end ? minute>=s.start && minute<s.end : minute>=s.start || minute<s.end));
    SystemModule *sys=&g->SYSTEM_MODULE;
    if(now>=300000000 && !recovery && crashes) {
        crash_marker=0;
        crashes=0;
    }
    static MinerHealth monitor;
    PowerManagementModule *m=&g->POWER_MANAGEMENT_MODULE;
    bool active=POWER_AUTOTUNE_supported(g) && g->ASIC_initalized && !g->SELF_TEST_MODULE.is_active &&
        !sys->mining_paused && !sys->pools_unavailable && sys->is_connected &&
        sys->work_received && !sys->is_firmware_update;
    unsigned flags=health_sample(&monitor,active,m->fan_rpm,m->voltage,m->chip_temp_avg,m->vr_temp,
                                 sys->current_hashrate,m->expected_hashrate);
    unsigned old=atomic_exchange(&health,flags);
    if(flags!=old) {
        if(flags & ~old & 1) ops_log("fan_low");
        if(flags & ~old & 2) ops_log("supply_unstable");
        if(flags & ~old & 4) ops_log("low_hashrate");
        if(flags & ~old & 8) ops_log("temperature_high");
        if(flags & ~old & 16) ops_log("sensor_invalid");
        if(!flags) ops_log(active ? "health_clear" : "monitor_idle");
    }
    if(!s.watchdog || !POWER_AUTOTUNE_supported(g) || !g->ASIC_initalized || g->SELF_TEST_MODULE.is_active || sys->mining_paused ||
       sys->pools_unavailable || !sys->is_connected || sys->is_firmware_update || !sys->work_received ||
       sys->hardware_fault || sys->power_fault || sys->overheat_mode) { stalled=0; return; }
    HashrateMonitorModule *hm=&g->HASHRATE_MONITOR_MODULE;
    bool fresh=false;
    if(hm->is_initialized){
        pthread_mutex_lock(&hm->lock);
        uint64_t stamp=hm->total_measurement[0].time_us;
        pthread_mutex_unlock(&hm->lock);
        fresh=stamp && stamp+10000000ULL>(uint64_t)now;
    }
    if(fresh && sys->current_hashrate>0){ stalled=0; return; }
    if(!stalled) stalled=now;
    if(now-stalled>=120000000){
        sys->mining_paused=true;
        ops_log("watchdog_pause");
        stalled=0;
    }
}

static bool read_options(const cJSON *obj, AtOptions *o, unsigned *slot)
{
    if(!cJSON_IsObject(obj)) return false;
    const char *names[]={"profile","maxMHz","minMv","target","adaptive","slot"};
    uint16_t values[6]={0};
    unsigned seen=0;
    cJSON *item;
    cJSON_ArrayForEach(item,obj){
        unsigned i=0;
        while(i<COUNT(names) && strcmp(item->string,names[i])) i++;
        if(i>=COUNT(names) || (seen & (1U<<i)) || !cJSON_IsNumber(item) ||
           item->valuedouble!=item->valueint || item->valueint<0 || item->valueint>UINT16_MAX) return false;
        values[i]=item->valueint;
        seen|=1U<<i;
    }
    if(seen!=(slot?63U:31U)) return false;
    *o=(AtOptions){values[0],values[1],values[2],values[3],values[4]};
    if(slot){
        if(values[5]<1 || values[5]>COUNT(custom)) return false;
        *slot=values[5]-1;
    }
    return at_options_valid(*o);
}

static void add_options(cJSON *obj, AtOptions o)
{
    cJSON_AddNumberToObject(obj,"profile",o.profile);
    cJSON_AddNumberToObject(obj,"maxMHz",o.max_mhz);
    cJSON_AddNumberToObject(obj,"minMv",o.min_mv);
    cJSON_AddNumberToObject(obj,"target",o.target);
    cJSON_AddNumberToObject(obj,"adaptive",o.adaptive);
}

#define OLED_FIELDS(X) X(pages) X(interval) X(night) X(start) X(end) X(night_level) X(idle_seconds) X(idle_level)

static bool read_oled_studio(const cJSON *obj, OledStudio *out)
{
    if(!cJSON_IsObject(obj)) return false;
    OledStudio next={0};
    unsigned count=0;
    cJSON *item;
    cJSON_ArrayForEach(item,obj){
        if(!cJSON_IsNumber(item) || item->valueint!=item->valuedouble ||
           item->valueint<0 || item->valueint>UINT16_MAX) return false;
#define SET_OLED(k) if(!strcmp(item->string,#k)){ if(cJSON_GetObjectItemCaseSensitive(obj,#k)!=item) return false; next.k=item->valueint; count++; continue; }
        OLED_FIELDS(SET_OLED)
#undef SET_OLED
        return false;
    }
    if(count!=8 || !oled_studio_valid(next)) return false;
    *out=next;
    return true;
}

static esp_err_t write_ops(httpd_req_t *req,GlobalState *g,cJSON *root)
{
    if(!cJSON_IsObject(root) || !root->child) goto invalid;
    cJSON *start=cJSON_GetObjectItemCaseSensitive(root,"performanceStart");
    cJSON *bench=cJSON_GetObjectItemCaseSensitive(root,"benchmarkStart");
    cJSON *save=cJSON_GetObjectItemCaseSensitive(root,"performanceSave");
    if(recovery && (start || bench || cJSON_GetObjectItemCaseSensitive(root,"recall"))) goto invalid;
    if(start || bench || save){
        AtOptions options;
        unsigned slot;
        if(root->child->next || !POWER_AUTOTUNE_supported(g) || POWER_AUTOTUNE_busy() ||
           !read_options(start?start:bench?bench:save,&options,save?&slot:NULL)) goto invalid;
        if(save){
            if(unavailable) goto invalid;
            AtOptions next[3];
            portENTER_CRITICAL(&mux);
            memcpy(next,custom,sizeof(next));
            portEXIT_CRITICAL(&mux);
            next[slot]=options;
            if(!persist("perfprofiles1",next,sizeof(next))) return httpd_resp_send_500(req);
            portENTER_CRITICAL(&mux);
            memcpy(custom,next,sizeof(next));
            portEXIT_CRITICAL(&mux);
            ops_log("profile_saved");
        } else if(!POWER_AUTOTUNE_request_options(options,bench!=NULL)) goto invalid;
        return httpd_resp_sendstr(req,"{}");
    }
    cJSON *logo=cJSON_GetObjectItemCaseSensitive(root,"bootLogo");
    if(logo){
        if(root->child->next || unavailable || !display_brightness_supported() ||
           !cJSON_IsString(logo)) goto invalid;
        const char *hex=logo->valuestring;
        uint8_t pixels[64]={0};
        if(*hex){
            if(strlen(hex)!=128 || strspn(hex,"0123456789abcdefABCDEF")!=128) goto invalid;
            for(unsigned i=0;i<64;i++){
                char pair[]={hex[2*i],hex[2*i+1],0};
                pixels[i]=(uint8_t)strtoul(pair,NULL,16);
            }
        }
        uint8_t current[64];
        ops_boot_logo(current);
        if(memcmp(current,pixels,64)){
            if(!persist("bootlogo1",pixels,64)) return httpd_resp_send_500(req);
            portENTER_CRITICAL(&mux);
            memcpy(boot_logo,pixels,64);
            portEXIT_CRITICAL(&mux);
            ops_log("logo_changed");
        }
        return httpd_resp_sendstr(req,"{}");
    }
    cJSON *studio=cJSON_GetObjectItemCaseSensitive(root,"oledStudio");
    if(studio){
        OledStudio next;
        if(root->child->next || !display_brightness_supported() || !read_oled_studio(studio,&next)) goto invalid;
        OledStudio previous=ops_oled_studio();
        if(memcmp(&previous,&next,sizeof(next))!=0){
            if(!persist("oledstudio1",&next,sizeof(next))) return httpd_resp_send_500(req);
            portENTER_CRITICAL(&mux);
            oled_studio=next;
            portEXIT_CRITICAL(&mux);
            ops_log("display_changed");
        }
        return httpd_resp_sendstr(req,"{}");
    }
    cJSON *brightness=cJSON_GetObjectItemCaseSensitive(root,"oledBrightness");
    if(brightness){
        if(root->child->next || !cJSON_IsNumber(brightness) ||
            brightness->valueint!=brightness->valuedouble || brightness->valueint<10 ||
            brightness->valueint>100 || !display_brightness_supported()) goto invalid;
        uint16_t value=brightness->valueint;
        if(value!=ops_brightness()){
            if(!persist("oledbright",&value,sizeof(value))) return httpd_resp_send_500(req);
            atomic_store(&oled_brightness,value);
            ops_log("brightness_changed");
        }
        return httpd_resp_sendstr(req,"{}");
    }
    cJSON *load=cJSON_GetObjectItemCaseSensitive(root,"recall");
    if(load){
        if(root->child->next || !cJSON_IsNumber(load) || load->valueint<1 || load->valueint>3 ||
           load->valueint!=load->valuedouble || !POWER_AUTOTUNE_supported(g) || POWER_AUTOTUNE_busy()) goto invalid;
        int idx=load->valueint;
        portENTER_CRITICAL(&mux);
        AtPoint point=saved[idx];
        portEXIT_CRITICAL(&mux);
        if(!at_point_valid(point) || point.mhz>at_max_mhz(idx)) goto invalid;
        recall=idx;
        if(!POWER_AUTOTUNE_request(idx)){ recall=0; goto invalid; }
        return httpd_resp_sendstr(req,"{}");
    }
    OpsSettings next=ops_get();
    cJSON *item;
    cJSON_ArrayForEach(item,root){
        if(!cJSON_IsNumber(item) || item->valuedouble!=item->valueint || item->valueint<0) goto invalid;
#define SET(k,max) if(!strcmp(item->string,#k) && item->valueint<=max){ next.k=item->valueint; continue; }
        LIST(SET)
#undef SET
        goto invalid;
    }
    if(!valid(next) || unavailable) goto invalid;
    if(next.lock!=ops_get().lock && !ops_authorize(req,root)) return ESP_OK;
    if(!persist("settings1",&next,sizeof(next))) return httpd_resp_send_500(req);
    portENTER_CRITICAL(&mux);
    settings=next;
    portEXIT_CRITICAL(&mux);
    ops_log("controls_changed");
    return httpd_resp_sendstr(req,"{}");
invalid:
    return HTTP_send_json_error(req,"400 Bad Request","Invalid settings, unavailable storage or profile.");
}

esp_err_t ops_http(httpd_req_t *req)
{
    httpd_resp_set_type(req,"application/json");
    if(req->method==HTTP_POST){
        if(!req->content_len || req->content_len>512) return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Bad size");
        char buf[513];
        size_t n=0;
        while(n<req->content_len){
            int r=httpd_req_recv(req,buf+n,req->content_len-n);
            if(r<=0) return ESP_FAIL;
            n+=r;
        }
        buf[n]=0;
        cJSON *body=cJSON_ParseWithOpts(buf,NULL,true);
        esp_err_t ret=write_ops(req,httpd_get_global_user_ctx(req->handle),body);
        cJSON_Delete(body);
        return ret;
    }
    OpsSettings s=ops_get();
    cJSON *root=cJSON_CreateObject();
    if(!root) return httpd_resp_send_500(req);
    cJSON *cfg=cJSON_AddObjectToObject(root,"settings");
#define ADD(k,max) cJSON_AddNumberToObject(cfg,#k,s.k);
    LIST(ADD)
    portENTER_CRITICAL(&mux);
    s=previous_settings;
    portEXIT_CRITICAL(&mux);
    if(valid(s)) {
        cfg=cJSON_AddObjectToObject(root,"previousSettings");
        LIST(ADD)
    }
#undef ADD
    cJSON_AddNumberToObject(root,"healthFlags",ops_health_flags());
    cJSON_AddNumberToObject(root,"crashes",crashes);
    cJSON_AddBoolToObject(root,"recovery",recovery);
    cJSON *perf=cJSON_AddObjectToObject(root,"performance");
    cJSON_AddBoolToObject(perf,"supported",POWER_AUTOTUNE_supported(httpd_get_global_user_ctx(req->handle)));
    AtState tuning=POWER_AUTOTUNE_status();
    if(tuning.options.target) add_options(cJSON_AddObjectToObject(perf,"active"),tuning.options);
    AtOptions presets[3];
    AtResult results[COUNT(benchmark_results)];
    unsigned count_results, state_results;
    portENTER_CRITICAL(&mux);
    memcpy(presets,custom,sizeof(presets));
    count_results=benchmark_count;
    state_results=benchmark_state;
    memcpy(results,benchmark_results,count_results*sizeof(AtResult));
    portEXIT_CRITICAL(&mux);
    cJSON *slots=cJSON_AddArrayToObject(perf,"profiles");
    for(unsigned i=0;i<COUNT(presets);i++){
        cJSON *row=cJSON_CreateObject();
        add_options(row,presets[i]);
        cJSON_AddItemToArray(slots,row);
    }
    const char *states[]={"idle","running","complete","aborted"};
    cJSON_AddStringToObject(perf,"benchmarkStatus",states[state_results]);
    cJSON *rows=cJSON_AddArrayToObject(perf,"results");
    for(unsigned i=0;i<count_results;i++){
        cJSON *row=cJSON_CreateObject();
        cJSON_AddNumberToObject(row,"mhz",results[i].point.mhz);
        cJSON_AddNumberToObject(row,"mv",results[i].point.mv);
        cJSON_AddNumberToObject(row,"watts",results[i].watts);
        cJSON_AddNumberToObject(row,"hashrate",results[i].hash);
        cJSON_AddNumberToObject(row,"error",results[i].error);
        cJSON_AddNumberToObject(row,"jth",results[i].jth);
        cJSON_AddItemToArray(rows,row);
    }
    OledStudio studio=ops_oled_studio();
    cJSON *oled=cJSON_AddObjectToObject(root,"oledStudio");
#define ADD_OLED(k) cJSON_AddNumberToObject(oled,#k,studio.k);
    OLED_FIELDS(ADD_OLED)
#undef ADD_OLED
    cJSON_AddBoolToObject(root,"oledNightActive",ops_oled_night());
    uint8_t pixels[64];
    cJSON_AddBoolToObject(root,"customLogo",ops_boot_logo(pixels));
    cJSON_AddNumberToObject(root,"oledBrightness",ops_brightness());
    cJSON_AddBoolToObject(root,"oledBrightnessSupported",display_brightness_supported());
    cJSON_AddBoolToObject(root,"quietActive",night);
    cJSON_AddBoolToObject(root,"clockReady",synced);
    cJSON_AddBoolToObject(root,"signedUpdates",ota_trust_enabled());
    cJSON_AddNumberToObject(root,"bootId",ops_candidates().boot);
    cJSON_AddNumberToObject(root,"confirmation",ops_challenge());
    cJSON_AddBoolToObject(root,"storageError",unavailable);
    cJSON *history=cJSON_AddArrayToObject(root,"journal");
    cJSON *points=cJSON_AddArrayToObject(root,"saved");
    portENTER_CRITICAL(&mux);
    unsigned start=head,count=used;
    AtPoint copy[4];
    memcpy(copy,saved,sizeof(copy));
    portEXIT_CRITICAL(&mux);
    for(int i=1;i<=3;i++){
        cJSON *row=cJSON_CreateObject();
        cJSON_AddNumberToObject(row,"mhz",copy[i].mhz);
        cJSON_AddNumberToObject(row,"mv",copy[i].mv);
        cJSON_AddItemToArray(points,row);
    }
    for(unsigned i=0;i<count;i++){
        portENTER_CRITICAL(&mux);
        Entry e=journal[(start+COUNT(journal)-1-i)%COUNT(journal)];
        portEXIT_CRITICAL(&mux);
        cJSON *row=cJSON_CreateObject();
        cJSON_AddNumberToObject(row,"second",e.sec);
        cJSON_AddStringToObject(row,"event",e.name);
        cJSON_AddNumberToObject(row,"mhz",e.p.mhz);
        cJSON_AddNumberToObject(row,"mv",e.p.mv);
        cJSON_AddNumberToObject(row,"jth",e.efficiency);
        cJSON_AddItemToArray(history,row);
    }
    char *data=cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if(!data) return httpd_resp_send_500(req);
    esp_err_t result=httpd_resp_sendstr(req,data);
    cJSON_free(data);
    return result;
}

void ops_boot_check(void *arg)
{
    GlobalState *g=arg;
    const esp_partition_t *running=esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    if(esp_ota_get_state_partition(running,&state)==ESP_OK && state==ESP_OTA_IMG_PENDING_VERIFY){
        for(int i=0;i<90;i++){
            vTaskDelay(pdMS_TO_TICKS(1000));
            if(recovery || g->SYSTEM_MODULE.hardware_fault || g->SYSTEM_MODULE.power_fault) break;
            if(i>=29 && g->POWER_MANAGEMENT_MODULE.voltage>0 &&
               (g->ASIC_initalized || !g->SYSTEM_MODULE.is_connected || g->SYSTEM_MODULE.mining_paused ||
                g->SYSTEM_MODULE.pools_unavailable)){
                if(esp_ota_mark_app_valid_cancel_rollback()==ESP_OK) goto done;
                break;
            }
        }
        ESP_LOGE("operations","OTA health check failed");
        esp_ota_mark_app_invalid_rollback_and_reboot();
    }
done:
    vTaskDelete(NULL);
}
