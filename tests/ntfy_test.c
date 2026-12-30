#include "ntfy_policy.h"
#include <assert.h>

static void config_test(void)
{
    NtConfig c=nt_defaults();
    assert(nt_config_valid(&c));
    c.enabled=1;
    assert(!nt_config_valid(&c));
    strcpy(c.topic,"private-topic");
    strcpy(c.token,"tk_abc");
    assert(nt_config_valid(&c));
    strcpy(c.url,"http://local:8080");
    c.allow_http=1;
    assert(!nt_config_valid(&c));
    c.token[0]=0;
    assert(nt_config_valid(&c));
    c.allow_http=0;
    assert(!nt_config_valid(&c));
    const char *invalid[]={"https://user@host","https://host:0","https://host:99999",
        "https://host/?q=x","https://host/#x","https://host\\bad","https://host\r\n","https://"};
    for (unsigned i=0;i<sizeof(invalid)/sizeof(*invalid);i++) assert(!nt_url_valid(invalid[i]));
    assert(nt_url_valid("https://ntfy.example.net:8443/base/"));
    c=nt_defaults(); c.error_percent=NAN; assert(!nt_config_valid(&c));
    c=nt_defaults(); c.events=NT_ALL+1; assert(!nt_config_valid(&c));
    c=nt_defaults(); memset(c.topic,'a',sizeof(c.topic)); assert(!nt_config_valid(&c));
}

static void threshold_test(void)
{
    NtCondition asic={0},vr={0};
    for (uint32_t t=10;t<=20;t++) {
        assert(nt_threshold(&asic,t,true,68,65,3,false,10)==(t==20?1:0));
        assert(nt_threshold(&vr,t,true,90,85,3,false,10)==(t==20?1:0));
    }
    for (uint32_t t=21;t<=32;t++) {
        assert(!nt_threshold(&asic,t,true,64,65,3,false,10));
        assert(!nt_threshold(&vr,t,false,0,85,3,false,10));
    }
    for (uint32_t t=33;t<=43;t++) assert(nt_threshold(&asic,t,true,61,65,3,false,10)==(t==43?-1:0));
    NtCondition rate={0};
    assert(!nt_threshold(&rate,1,true,50,75,5,true,10));
    assert(!nt_threshold(&rate,20,true,50,75,5,true,10));
    for (uint32_t t=21;t<=30;t++) assert(nt_threshold(&rate,t,true,50,75,5,true,10)==(t==30?1:0));
    for (uint32_t t=31;t<=42;t++) assert(!nt_threshold(&rate,t,true,76,75,5,true,10));
    for (uint32_t t=43;t<=53;t++) assert(nt_threshold(&rate,t,true,81,75,5,true,10)==(t==53?-1:0));
}

static void queue_test(void)
{
    NtMessage q[NT_QUEUE_SIZE]; unsigned used=0;
    for (unsigned i=0;i<NT_QUEUE_SIZE;i++) nt_enqueue(q,&used,(NtMessage){.event=NT_ASIC,.created=100+i});
    nt_enqueue(q,&used,(NtMessage){.event=NT_BLOCK,.created=120,.count=1});
    assert(used==NT_QUEUE_SIZE);
    int idx=nt_next(q,&used,120);
    assert(idx>=0 && q[idx].event==NT_BLOCK);
    nt_retry(&q[idx],120);
    assert(q[idx].retry==150 && q[idx].attempts==1);
    assert(q[nt_next(q,&used,121)].event==NT_ASIC);
    assert(q[nt_next(q,&used,150)].event==NT_BLOCK);
    assert(q[nt_next(q,&used,5000)].event==NT_BLOCK && used==1);
    assert(nt_next(q,&used,90000)==-1 && !used);
}
int main(void) { config_test(); threshold_test(); queue_test(); return 0; }
