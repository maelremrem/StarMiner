#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t fan, supply, slow;
    float last_mv;
} MinerHealth;

static inline bool primary_confirmed(int *previous, int current, bool reachable)
{
    bool confirmed=reachable && *previous==current;
    *previous=reachable && !confirmed ? current : -1;
    return confirmed;
}

static inline unsigned crash_count(unsigned previous, bool crash)
{
    return crash ? (previous >= 3 ? 3 : previous + 1) : 0;
}

static inline uint8_t sustained(uint8_t n, bool issue)
{
    return issue ? (n < 60 ? n+1 : 60) : 0;
}

static inline unsigned health_sample(MinerHealth *h, bool active, float rpm, float mv,
                                     float chip, float vr, float rate, float expected)
{
    if (!active) {
        *h=(MinerHealth){0};
        return 0;
    }
    h->fan=sustained(h->fan,!isfinite(rpm) || rpm<300);
    h->supply=sustained(h->supply,!isfinite(mv) || mv<11000 || mv>13000 ||
                        (h->last_mv>0 && fabsf(mv-h->last_mv)>500));
    h->last_mv=mv;
    h->slow=sustained(h->slow,expected>0 && (!isfinite(rate) || rate<expected*0.8f));
    return (h->fan>=5 ? 1U : 0U) | (h->supply>=3 ? 2U : 0U) |
           (h->slow>=60 ? 4U : 0U) | (chip>=65 || vr>=85 ? 8U : 0U) |
           (!isfinite(chip) || !isfinite(vr) || chip<=0 || vr<=0 ? 16U : 0U);
}
