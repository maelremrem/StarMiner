#pragma once
#include <stdint.h>
#include <stdbool.h>

#define OLED_PAGE_MASK 255U
#define OLED_GRAPH_POINTS 16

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
