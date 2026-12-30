#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

typedef enum {
    NT_ASIC, NT_VR, NT_ERRORS, NT_HASHRATE, NT_POWER, NT_FAN, NT_SUPPLY,
    NT_SENSOR, NT_FAULT, NT_RECOVERY, NT_POOL, NT_WIFI, NT_BLOCK,
    NT_RECORD, NT_FAILOVER, NT_RESOLVED, NT_EVENT_COUNT, NT_TEST = NT_EVENT_COUNT
} NtEvent;

#define NT_BIT(e) (1U << (e))
#define NT_ALL ((1U << NT_EVENT_COUNT)-1U)
#define NT_DEFAULT (NT_ALL & ~(NT_BIT(NT_POWER)|NT_BIT(NT_RECORD)|NT_BIT(NT_FAILOVER)))
#define NT_QUEUE_SIZE 12

typedef struct {
    char url[192], topic[65], token[128];
    uint32_t events;
    uint16_t duration, asic_temp, vr_temp, hash_percent, power_w;
    float error_percent;
    uint8_t enabled, french, allow_http;
} NtConfig;

static inline NtConfig nt_defaults(void)
{
    return (NtConfig){.url="https://ntfy.sh", .events=NT_DEFAULT, .duration=60,
        .asic_temp=65, .vr_temp=85, .hash_percent=75, .power_w=27, .error_percent=2};
}

static inline bool nt_alnum(char c)
{
    return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9');
}

static inline bool nt_url_valid(const char *url)
{
    const char *p;
    if (!strncmp(url,"https://",8)) p=url+8;
    else if (!strncmp(url,"http://",7)) p=url+7;
    else return false;
    const char *host=p;
    while (nt_alnum(*p)||*p=='.'||*p=='-') ++p;
    if (p==host || !nt_alnum(*host) || !nt_alnum(p[-1])) return false;
    if (*p==':') {
        unsigned port=0, digits=0;
        for (++p; *p>='0'&&*p<='9'; ++p) {
            if (++digits>5) return false;
            port=port*10+(unsigned)(*p-'0');
        }
        if (!digits || !port || port>65535) return false;
    }
    if (*p && *p!='/') return false;
    for (; *p; ++p)
        if (!nt_alnum(*p) && *p!='/' && *p!='-' && *p!='_' && *p!='.') return false;
    return true;
}

static inline bool nt_config_valid(const NtConfig *c)
{
    if (!memchr(c->url,0,sizeof(c->url)) || !memchr(c->topic,0,sizeof(c->topic)) ||
        !memchr(c->token,0,sizeof(c->token))) return false;
    if (!nt_url_valid(c->url) || c->enabled>1 || c->french>1 || c->allow_http>1 ||
        (c->events & ~NT_ALL) || c->duration<10 || c->duration>3600 ||
        c->asic_temp<30 || c->asic_temp>95 || c->vr_temp<40 || c->vr_temp>120 ||
        !isfinite(c->error_percent) || c->error_percent<0.5f || c->error_percent>100 ||
        c->hash_percent<10 || c->hash_percent>95 || c->power_w<5 || c->power_w>100 ||
        (c->enabled && !c->topic[0])) return false;
    if (!strncmp(c->url,"http://",7) && (!c->allow_http || c->token[0])) return false;
    for (const char *p=c->topic; *p; ++p)
        if (!nt_alnum(*p) && *p!='_' && *p!='-') return false;
    for (const char *p=c->token; *p; ++p)
        if (!nt_alnum(*p) && *p!='_' && *p!='-' && *p!='.' && *p!='~') return false;
    return true;
}

typedef struct {
    bool active, pending;
    uint32_t since, last;
} NtCondition;

static inline int nt_condition(NtCondition *s, uint32_t now, bool bad, bool clear, uint16_t delay)
{
    if (now<s->last || now-s->last>10) s->pending=false;
    s->last=now;
    if ((!s->active && bad) || (s->active && clear)) {
        if (!s->pending) { s->pending=true; s->since=now; }
        if (now-s->since>=delay) {
            s->active=!s->active;
            s->pending=false;
            return s->active?1:-1;
        }
    } else s->pending=false;
    return 0;
}

static inline int nt_threshold(NtCondition *s, uint32_t now, bool valid,
                               float value, float limit, float margin, bool low, uint16_t delay)
{
    valid=valid && isfinite(value);
    return nt_condition(s,now,valid&&(low?value<limit:value>=limit),
        valid&&(low?value>=limit+margin:value<=limit-margin),delay);
}

typedef struct {
    NtEvent event, origin;
    uint32_t created, retry, count;
    unsigned attempts;
    int height;
    double value, limit;
} NtMessage;

static inline unsigned nt_priority(NtEvent event)
{
    if (event==NT_BLOCK) return 5;
    if (event==NT_RECORD || event==NT_FAILOVER || event==NT_RESOLVED || event==NT_TEST) return 3;
    return 4;
}

static inline void nt_enqueue(NtMessage q[NT_QUEUE_SIZE], unsigned *used, NtMessage m)
{
    if (*used<NT_QUEUE_SIZE) { q[(*used)++]=m; return; }
    // Preserve block candidates over routine messages. Evict oldest of equal priority.
    unsigned victim=0;
    for (unsigned i=1;i<*used;i++)
        if (nt_priority(q[i].event)<nt_priority(q[victim].event) ||
            (nt_priority(q[i].event)==nt_priority(q[victim].event)&&q[i].created<q[victim].created)) victim=i;
    if (nt_priority(m.event)>=nt_priority(q[victim].event)) {
        q[victim]=m;
    }
}

static inline void nt_remove(NtMessage q[NT_QUEUE_SIZE], unsigned *used, unsigned i)
{
    q[i]=q[--*used];
}

static inline int nt_next(NtMessage q[NT_QUEUE_SIZE], unsigned *used, uint32_t now)
{
    int best=-1;
    for (unsigned i=0;i<*used;) {
        if (now-q[i].created>(q[i].event==NT_BLOCK?86400U:3600U)) { nt_remove(q,used,i); continue; }
        ++i;
    }
    for (unsigned i=0;i<*used;i++)
        if (q[i].retry<=now && (best<0 || nt_priority(q[i].event)>nt_priority(q[best].event) ||
            (nt_priority(q[i].event)==nt_priority(q[best].event)&&q[i].created<q[best].created))) best=(int)i;
    return best;
}

static inline void nt_retry(NtMessage *m, uint32_t now)
{
    unsigned n=m->attempts<7?m->attempts:7;
    uint32_t wait=30U<<n;
    m->retry=now+(wait>3600?3600:wait);
    if (m->attempts<8) ++m->attempts;
}
