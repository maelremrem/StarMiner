#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

#define OLED_PAGE_MASK 255U
#define OLED_GRAPH_POINTS 16
#define OLED_GRAPH_HEADER 10

typedef struct { int x,y,w,h; } OledBar;

static inline bool oled_graph_bar(int width, int height, unsigned slot, float value, float peak, OledBar *bar)
{
    if(slot>=OLED_GRAPH_POINTS || width<64 || height<32 || !isfinite(value) ||
       value<0 || !isfinite(peak) || peak<=0) return false;
    int step=width/OLED_GRAPH_POINTS;
    int h=(int)((height-OLED_GRAPH_HEADER)*fminf(1.0f,value/peak));
    if(h<1) h=1;
    *bar=(OledBar){.x=(int)slot*step,.y=height-h,.w=step-1,.h=h};
    return true;
}

typedef struct {
    uint16_t pages, interval, night, start, end, night_level, idle_seconds, idle_level;
} OledStudio;

static inline bool oled_studio_valid(OledStudio s)
{
    return s.pages > 0 && s.pages <= OLED_PAGE_MASK &&
        s.interval >= 5 && s.interval <= 60 &&
        s.night <= 1 && s.start <= 1439 && s.end <= 1439 &&
        (!s.night || s.start != s.end) &&
        s.night_level >= 10 && s.night_level <= 100 &&
        (s.idle_seconds == 0 || (s.idle_seconds >= 15 && s.idle_seconds <= 600)) &&
        s.idle_level >= 10 && s.idle_level <= 100;
}

static inline bool oled_night_active(OledStudio s, bool synced, unsigned minute)
{
    return s.night && synced && (s.start < s.end ?
        minute >= s.start && minute < s.end : minute >= s.start || minute < s.end);
}

static inline uint16_t oled_effective_level(OledStudio s, uint16_t base, bool night, uint32_t idle_ms, bool attention)
{
    if (attention) return base < 50 ? 50 : base;
    if (night && s.night_level < base) base = s.night_level;
    if (s.idle_seconds && idle_ms >= (uint32_t)s.idle_seconds * 1000U && s.idle_level < base)
        base = s.idle_level;
    return base;
}
