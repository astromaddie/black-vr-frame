#ifndef BLACK_SIM_CLOCK_H
#define BLACK_SIM_CLOCK_H

#include <stdint.h>

/* Keep the retail 30 Hz integrators and count-based timers unchanged.  Phase
 * is in nanoseconds * 30, so rates such as 60/90 Hz do not round the tick. */
typedef struct BlackSimClock {
    uint64_t previous_ns;
    uint64_t phase;
    uint32_t owner;
    uint32_t object;
    int initialized;
} BlackSimClock;

static inline unsigned black_sim_clock_steps(BlackSimClock *clock,
        uint64_t now_ns, uint32_t owner, uint32_t object, int world)
{
    if (!world) {
        clock->initialized = 0;
        clock->phase = 0;
        return 1;
    }
    if (!clock->initialized || clock->owner != owner || clock->object != object ||
        now_ns < clock->previous_ns ||
        now_ns - clock->previous_ns > UINT64_C(250000000)) {
        clock->initialized = 1;
        clock->previous_ns = now_ns;
        clock->owner = owner;
        clock->object = object;
        clock->phase = 0;
        return 1; /* initialize the new scene immediately; no old catch-up */
    }
    clock->phase += (now_ns - clock->previous_ns) * 30;
    clock->previous_ns = now_ns;
    unsigned steps = (unsigned)(clock->phase / UINT64_C(1000000000));
    clock->phase %= UINT64_C(1000000000);
    /* At most 100 ms of simulation per render. Drop excess whole ticks after
     * a hitch rather than accumulating an unbounded catch-up spiral. */
    return steps > 3 ? 3 : steps;
}

#endif
