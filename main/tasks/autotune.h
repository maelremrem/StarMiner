#ifndef AUTOTUNE_H
#define AUTOTUNE_H

#include <stdbool.h>
#include <stdint.h>
#include <math.h>

typedef enum { AT_OFF, AT_ECO, AT_BALANCED, AT_PERFORMANCE } AtProfile;
typedef enum { AT_IDLE, AT_TESTING, AT_STABLE, AT_ROLLBACK, AT_HALTED } AtPhase;
typedef struct { uint16_t mhz, mv; } AtPoint;
typedef struct { uint16_t profile, max_mhz, min_mv, target, adaptive; } AtOptions;
typedef struct { AtPoint point; float watts, hash, error, jth; } AtResult;
typedef struct {
    AtProfile profile;
    AtPhase phase;
    AtPoint point, stable;
    bool has_stable;
    unsigned seconds, bad_samples;
    float sum_hash, sum_error, sum_watts, last_jth, best_jth, cap;
    AtPoint best;
    bool efficient, quiet;
    AtOptions options;
    bool benchmark, window_validated;
    unsigned warm_samples;
    AtResult result;
    const char *reason;
} AtState;
typedef struct {
    float chip, vr, vin, core, current, power, rpm, hash, error, actual;
    bool fresh;
} AtSample;

#define AT_WINDOW 180
#define AT_SETTLE 60

static inline unsigned at_max_mhz(AtProfile p) {
    return p == AT_ECO ? 500 : p == AT_BALANCED ? 575 : 625;
}

static inline float at_power_limit(AtProfile p) {
    return p == AT_ECO ? 22 : p == AT_BALANCED ? 25 : 27;
}

static inline bool at_point_valid(AtPoint p) {
    return p.mhz >= 400 && p.mhz <= 625 && p.mv >= 1060 && p.mv <= 1150;
}

static inline bool at_options_valid(AtOptions o) {
    return o.profile >= AT_ECO && o.profile <= AT_PERFORMANCE &&
        o.max_mhz >= 400 && o.max_mhz <= at_max_mhz(o.profile) && o.max_mhz % 25 == 0 &&
        o.min_mv >= 1060 && o.min_mv <= 1150 && o.min_mv % 10 == 0 &&
        o.target >= 18 && o.target <= at_power_limit(o.profile) && o.adaptive <= 1;
}

static inline unsigned at_ceiling(const AtState *s) {
    unsigned max = s->options.max_mhz ? s->options.max_mhz : at_max_mhz(s->profile);
    return s->quiet && max > 450 ? 450 : max;
}

static inline void at_reset_window(AtState *s) {
    s->seconds = s->bad_samples = s->warm_samples = 0;
    s->sum_hash = s->sum_error = s->sum_watts = 0;
}

static inline void at_begin(AtState *s, AtProfile profile) {
    *s = (AtState){ .profile = profile, .phase = AT_TESTING,
        .point = { profile == AT_ECO ? 450 : 525, 1150 },
        .reason = "Testing baseline" };
}

static inline void at_begin_options(AtState *s, AtOptions o, bool benchmark) {
    at_begin(s, o.profile);
    if (!at_options_valid(o)) {
        s->phase = AT_HALTED;
        s->reason = "Invalid performance profile";
        return;
    }
    s->options = o;
    s->benchmark = benchmark;
    s->point.mhz = 400;
}

static inline bool at_hard_fault(AtSample m) {
    return !isfinite(m.chip) || !isfinite(m.vr) || !isfinite(m.vin)
        || !isfinite(m.core) || !isfinite(m.current) || !isfinite(m.power)
        || m.chip <= 0 || m.vr <= 0 || m.chip >= 70 || m.vr >= 90
        || m.vin < 11000 || m.vin > 13000 || m.core < 950 || m.core > 1200
        || m.current <= 0 || m.current >= 22000 || m.power <= 5 || m.power >= 28;
}

static inline void at_halt(AtState *s, const char *reason) {
    s->phase = AT_HALTED;
    s->reason = reason;
}

static inline void at_fail(AtState *s, const char *reason) {
    if (!s->has_stable || s->phase == AT_ROLLBACK || s->phase == AT_STABLE) {
        at_halt(s, reason);
        return;
    }
    s->point = s->stable;
    s->phase = AT_ROLLBACK;
    s->reason = reason;
    at_reset_window(s);
}

/* One call per second, after the current point has been applied. */
static inline void at_sample(AtState *s, AtSample m) {
    s->window_validated = false;
    if (s->phase != AT_TESTING && s->phase != AT_ROLLBACK && s->phase != AT_STABLE) return;
    if (at_hard_fault(m)) { at_halt(s, "Electrical or thermal safety limit"); return; }
    bool invalid = !m.fresh || !isfinite(m.hash) || !isfinite(m.error)
        || !isfinite(m.rpm) || !isfinite(m.actual) || fabsf(m.actual - s->point.mhz) > 5
        || fabsf(m.core - s->point.mv) > 80 || m.rpm < 300;
    float limit=at_power_limit(s->profile);
    if (s->cap>=18 && s->cap<limit) limit=s->cap;
    bool outside = m.chip > 65 || m.vr > 85 || m.power > limit;
    if ((outside && s->has_stable &&
         (s->stable.mv > s->point.mv || s->stable.mhz > s->point.mhz)) ||
        (invalid && s->seconds >= 10 && s->has_stable && s->stable.mv > s->point.mv)) {
        at_halt(s, "Cannot safely restore higher-power point");
        return;
    }
    if (outside || (s->seconds >= 10 && invalid)) {
        if (++s->bad_samples >= 5) {
            at_fail(s, outside ? "Profile thermal/power limit" : "Missing or invalid telemetry");
            return;
        }
    } else {
        s->bad_samples = 0;
    }
    if (++s->seconds <= AT_SETTLE) return;
    if (invalid || outside || m.hash < s->point.mhz * 2.04f * 0.90f || m.error > 0.5f || m.error < 0) {
        at_fail(s, "Hashrate or ASIC errors outside target");
        return;
    }
    if (s->options.target) {
        float target = fminf(s->options.target, limit);
        bool over_target = m.power > target + 0.5f;
        bool warm = s->options.adaptive && (m.chip >= 62 || m.vr >= 82);
        if (over_target || warm) {
            if (++s->warm_samples >= 15) {
                if (s->point.mhz > 400) {
                    s->point.mhz -= 25;
                    s->has_stable = false;
                    s->best_jth = 0;
                    s->best = (AtPoint){0};
                    s->phase = AT_ROLLBACK;
                    s->reason = over_target ? "Power target: reducing frequency" : "Thermal headroom: reducing frequency";
                    at_reset_window(s);
                    return;
                }
                if (over_target) { at_halt(s, "Power target unattainable at 400 MHz"); return; }
            }
        } else {
            s->warm_samples = 0;
        }
    }
    s->sum_hash += m.hash;
    s->sum_error += m.error;
    s->sum_watts += m.power;
    if (s->seconds < AT_WINDOW) return;
    if (s->sum_hash / (AT_WINDOW - AT_SETTLE) < s->point.mhz * 2.04f * 0.95f ||
        s->sum_error / (AT_WINDOW - AT_SETTLE) > 0.1f) {
        at_fail(s, "Stability window failed");
        return;
    }
    s->last_jth = 1000.0f*s->sum_watts/s->sum_hash;
    s->window_validated = true;
    s->result = (AtResult){s->point, s->sum_watts/(AT_WINDOW-AT_SETTLE),
        s->sum_hash/(AT_WINDOW-AT_SETTLE), s->sum_error/(AT_WINDOW-AT_SETTLE), s->last_jth};
    if (!s->best_jth || s->last_jth < s->best_jth) {
        s->best_jth = s->last_jth;
        s->best = s->point;
    }
    s->stable = s->point;
    s->has_stable = true;
    if (s->phase == AT_ROLLBACK || s->phase == AT_STABLE) {
        s->phase = AT_STABLE;
        s->reason = "Stable";
        at_reset_window(s);
        s->seconds = AT_SETTLE;
        return;
    }
    bool headroom = !s->options.target ||
        (s->result.watts < fminf(s->options.target, limit) - 1.0f &&
         (!s->options.adaptive || (m.chip < 62 && m.vr < 82)));
    if (headroom && s->point.mhz < at_ceiling(s)) {
        s->point.mhz += 25;
        s->reason = "Testing higher frequency";
    } else if (!headroom) {
        s->phase = AT_STABLE;
        s->reason = "Holding validated point within target or thermal headroom";
    } else if (s->point.mv > (s->options.min_mv ? s->options.min_mv : 1060)) {
        s->point.mv -= 10;
        s->reason = "Testing lower voltage";
    } else if (!s->options.target && s->efficient && !s->quiet && s->best_jth>0 &&
               (s->best.mv!=s->point.mv || s->best.mhz!=s->point.mhz)) {
        s->point=s->best;
        s->phase=AT_ROLLBACK;
        s->reason="Best measured J/TH";
    } else {
        s->phase = AT_STABLE;
        s->reason = "Search complete";
    }
    at_reset_window(s);
}

#endif
