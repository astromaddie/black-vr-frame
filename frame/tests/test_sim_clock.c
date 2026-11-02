#include "sim_clock.h"
#undef NDEBUG /* These checks also run in release build trees. */
#include <assert.h>
#include <stdio.h>

static void constant_rate(unsigned hz)
{
    BlackSimClock clock = {0};
    unsigned ticks = black_sim_clock_steps(&clock, 0, 1, 2, 1);
    for (unsigned frame = 1; frame <= hz * 60; ++frame)
        ticks += black_sim_clock_steps(&clock,
            (uint64_t)frame * UINT64_C(1000000000) / hz, 1, 2, 1);
    /* One immediate scene-initialization tick, then exactly 60 real seconds. */
    assert(ticks == 1801);
    printf("%u render Hz: %u timed updates in 60 wall seconds\n", hz, ticks - 1);
}

int main(void)
{
    constant_rate(30);
    constant_rate(60);
    constant_rate(90);
    constant_rate(120);
    BlackSimClock clock = {0};
    uint64_t now = 0;
    unsigned ticks = black_sim_clock_steps(&clock, now, 1, 2, 1);
    const uint64_t frames[] = {8333333, 22000000, 11111111, 40000000, 16666667};
    for (unsigned i = 0; now < UINT64_C(60000000000); ++i) {
        uint64_t delta = frames[i % 5];
        if (delta > UINT64_C(60000000000) - now)
            delta = UINT64_C(60000000000) - now;
        now += delta;
        ticks += black_sim_clock_steps(&clock, now, 1, 2, 1);
    }
    assert(ticks == 1801);
    puts("variable 25-120 render Hz: 1800 timed updates in 60 wall seconds");
    assert(black_sim_clock_steps(&clock, now + 200000000, 1, 2, 1) == 3);
    assert(black_sim_clock_steps(&clock, now + 200000001, 1, 2, 1) == 0);
    assert(black_sim_clock_steps(&clock, now + 2000000000, 1, 2, 1) == 1);
    assert(black_sim_clock_steps(&clock, now + 2000000001, 1, 2, 1) == 0);
    assert(black_sim_clock_steps(&clock, now + 2000000002, 1, 3, 1) == 1);
    assert(black_sim_clock_steps(&clock, now + 2000000003, 1, 3, 0) == 1);
    assert(!clock.initialized);
    assert(black_sim_clock_steps(&clock, now + 2000000004, 1, 3, 1) == 1);
    assert(black_sim_clock_steps(&clock, 1, 1, 3, 1) == 1);
    assert(black_sim_clock_steps(&clock, 2, 4, 3, 1) == 1);
    puts("bounded catch-up, suspension, state/object/owner reset and backward clock passed");
    return 0;
}
