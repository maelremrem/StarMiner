#include <assert.h>
#include <stdio.h>
#include "autotune.h"
#include "../main/miner_health.h"
#include "../main/oled_studio.h"

static AtSample good(AtPoint p) {
    return (AtSample){.chip=58,.vr=72,.vin=12000,.core=p.mv,.current=15000,
        .power=20,.rpm=2500,.hash=p.mhz*2.04f,.error=0,.actual=p.mhz,.fresh=true};
}
static void window(AtState *s) {
    AtPoint p = s->point;
    for (int i=0;i<AT_WINDOW;i++) at_sample(s, good(p));
}
int main(void) {
    assert(crash_count(2,true)==3 && crash_count(3,true)==3 && crash_count(3,false)==0);
    int previous=-1;
    assert(!primary_confirmed(&previous,0,true));
    assert(!primary_confirmed(&previous,0,false));
    assert(!primary_confirmed(&previous,0,true));
    assert(!primary_confirmed(&previous,1,true));
    assert(primary_confirmed(&previous,1,true));
    assert(previous==-1);
    MinerHealth h={0};
    for(int i=1;i<=60;i++){
        unsigned faults=health_sample(&h,true,100,10500,55,60,700,1100);
        assert(faults==((i>=5?1U:0U)|(i>=3?2U:0U)|(i>=60?4U:0U)));
    }
    assert(!health_sample(&h,false,0,0,0,0,0,0));
    assert(!health_sample(&h,true,300,12000,60,80,900,1100));
    assert(health_sample(&h,true,300,12000,65,80,900,1100)==8);
    assert(health_sample(&h,true,300,12000,NAN,80,900,1100)==16);
    for (AtProfile p=AT_ECO;p<=AT_PERFORMANCE;p++) {
        AtState s;
        at_begin(&s,p);
        for (int i=0;i<30 && s.phase==AT_TESTING;i++) {
            assert(at_point_valid(s.point));
            assert(s.point.mhz<=at_max_mhz(p));
            window(&s);
        }
        assert(s.phase==AT_STABLE && s.has_stable);
        assert(s.point.mhz==at_max_mhz(p) && s.point.mv==1060);
    }
    AtState s;
    at_begin(&s,AT_BALANCED);
    window(&s);
    assert(s.stable.mhz==525 && s.point.mhz==550);
    for (int i=0;i<AT_SETTLE;i++) at_sample(&s,good(s.point));
    AtSample bad=good(s.point);bad.hash=100;
    at_sample(&s,bad);
    assert(s.phase==AT_ROLLBACK && s.point.mhz==525);
    window(&s);
    assert(s.phase==AT_STABLE);
    bad=good(s.point);bad.chip=70;
    at_sample(&s,bad);
    assert(s.phase==AT_HALTED);
    at_begin(&s,AT_PERFORMANCE);
    bad=good(s.point);bad.vin=NAN;
    at_sample(&s,bad);
    assert(s.phase==AT_HALTED);
    at_begin(&s,AT_ECO);
    bad=good(s.point);bad.fresh=false;
    for(int i=0;i<20;i++) at_sample(&s,bad);
    assert(s.phase==AT_HALTED);
    at_begin(&s,AT_PERFORMANCE);
    window(&s);
    bad=good(s.point);bad.power=27.5f;
    for(int i=0;i<5;i++) at_sample(&s,bad);
    assert(s.phase==AT_ROLLBACK && s.point.mhz==525);
    at_begin(&s,AT_BALANCED);
    bad=good(s.point);bad.current=22000;
    at_sample(&s,bad);
    assert(s.phase==AT_HALTED);
    at_begin(&s,AT_BALANCED);
    bad=good(s.point);bad.rpm=0;
    for(int i=0;i<20;i++) at_sample(&s,bad);
    assert(s.phase==AT_HALTED);
    at_begin(&s,AT_ECO);
    window(&s);
    window(&s);
    window(&s);
    assert(s.point.mv < s.stable.mv);
    for(int i=0;i<AT_SETTLE;i++) at_sample(&s,good(s.point));
    bad=good(s.point);bad.vr=86;
    at_sample(&s,bad);
    assert(s.phase==AT_HALTED);
    at_begin(&s,AT_ECO);
    s.efficient=true;
    for (int i=0;i<15 && s.phase==AT_TESTING;i++) {
        AtSample sample=good(s.point);
        sample.power=s.point.mhz==450?16:21;
        for(int j=0;j<AT_WINDOW;j++) at_sample(&s,sample);
    }
    assert(s.phase==AT_ROLLBACK && s.point.mhz==450 && s.best_jth>0);
    at_begin(&s,AT_BALANCED);
    s.cap=19;
    for(int j=0;j<5;j++) at_sample(&s,good(s.point));
    assert(s.phase==AT_HALTED);
    at_begin(&s,AT_PERFORMANCE);
    s.quiet=true;
    s.point.mhz=450;
    for(int i=0;i<15 && s.phase==AT_TESTING;i++){
        window(&s);
        assert(s.point.mhz<=450);
    }
    assert(s.phase==AT_STABLE);
    at_begin(&s,AT_ECO);
    bad=good(s.point);
    bad.rpm=NAN;
    for(int i=0;i<15;i++) at_sample(&s,bad);
    assert(s.phase==AT_HALTED);
    AtOptions o={AT_ECO,450,1120,22,1};
    assert(at_options_valid(o));
    assert(!at_options_valid((AtOptions){AT_ECO,525,1100,22,1}));
    assert(!at_options_valid((AtOptions){AT_ECO,450,1050,22,1}));
    assert(!at_options_valid((AtOptions){AT_ECO,450,1100,23,1}));
    assert(!at_options_valid((AtOptions){AT_ECO,449,1100,22,1}));
    at_begin_options(&s,o,true);
    assert(s.point.mhz==400 && s.point.mv==1150 && s.benchmark);
    window(&s);
    assert(s.window_validated && s.result.point.mhz==400 && s.result.watts==20 &&
           s.point.mhz==425 && s.result.jth>0);
    for(int i=0;i<12 && s.phase==AT_TESTING;i++){
        window(&s);
        assert(s.point.mhz<=450 && s.point.mv>=1120);
    }
    assert(s.phase==AT_STABLE && s.point.mhz==450 && s.point.mv==1120);
    for(int i=0;i<AT_SETTLE+15;i++){
        bad=good(s.point);bad.chip=63;
        at_sample(&s,bad);
    }
    assert(s.phase==AT_ROLLBACK && s.point.mhz==425 && !s.has_stable);
    window(&s);
    assert(s.phase==AT_STABLE && s.point.mhz==425);
    window(&s);
    assert(s.point.mhz==425);
    bad=good(s.point);bad.vr=90;
    at_sample(&s,bad);
    assert(s.phase==AT_HALTED);

    o.target=18;
    at_begin_options(&s,o,false);
    for(int i=0;i<AT_SETTLE+15;i++) at_sample(&s,good(s.point));
    assert(s.phase==AT_HALTED);
    o.target=22;
    at_begin_options(&s,o,false);
    s.cap=19;
    for(int i=0;i<5;i++) at_sample(&s,good(s.point));
    assert(s.phase==AT_HALTED);
    at_begin_options(&s,o,false);
    bad=good(s.point);bad.fresh=false;
    for(int i=0;i<20;i++) at_sample(&s,bad);
    assert(s.phase==AT_HALTED);

    at_begin_options(&s,(AtOptions){AT_PERFORMANCE,625,1150,27,0},false);
    s.quiet=true;
    for(int i=0;i<6 && s.phase==AT_TESTING;i++){
        window(&s);
        assert(s.point.mhz<=450);
    }
    assert(s.phase==AT_STABLE);
    OledBar bar;
    assert(oled_graph_bar(128,32,15,1200,1200,&bar));
    assert(bar.x==120 && bar.y==10 && bar.w==7 && bar.h==22);
    assert(oled_graph_bar(128,32,0,50,100,&bar) && bar.h==11 && bar.y==21);
    assert(oled_graph_bar(128,32,1,80,100,&bar) && bar.h==17 && bar.y==15);
    assert(oled_graph_bar(128,32,2,0,100,&bar) && bar.h==1 && bar.y==31);
    assert(!oled_graph_bar(128,32,3,NAN,100,&bar));
    assert(!oled_graph_bar(128,32,16,75,100,&bar));
    for(int width=64;width<=128;width+=64){
        for(int height=32;height<=64;height+=32){
            for(unsigned slot=0;slot<OLED_GRAPH_POINTS;slot++){
                assert(oled_graph_bar(width,height,slot,110,100,&bar));
                assert(bar.x>=0 && bar.w>0 && bar.x+bar.w<=width);
                assert(bar.y>=10 && bar.h>0 && bar.y+bar.h==height);
            }
        }
    }
    OledStudio studio={.pages=15,.interval=10,.night=1,.start=1320,.end=420,
        .night_level=15,.idle_seconds=60,.idle_level=10};
    assert(oled_studio_valid(studio));
    assert(!oled_night_active(studio,false,1380));
    assert(oled_night_active(studio,true,1380));
    assert(oled_night_active(studio,true,0));
    assert(!oled_night_active(studio,true,420));
    assert(oled_effective_level(studio,80,true,0,false)==15);
    assert(oled_effective_level(studio,80,true,60000,false)==10);
    assert(oled_effective_level(studio,10,false,60000,true)==50);
    assert(oled_effective_level(studio,80,true,60000,true)==80);
    assert(oled_effective_level(studio,10,true,0,false)==10);
    studio.pages=0;
    assert(!oled_studio_valid(studio));
    studio.pages=256;
    assert(!oled_studio_valid(studio));
    studio.pages=255;
    assert(oled_studio_valid(studio));
    studio.start=studio.end;
    assert(!oled_studio_valid(studio));
    studio.night=0;
    studio.idle_seconds=14;
    assert(!oled_studio_valid(studio));
    studio.idle_seconds=0;
    assert(oled_studio_valid(studio));
    puts("AutoTune, OLED, failback and health policy tests passed");
}
