#include "sim_clock.h"
#undef NDEBUG /* These checks also run in release build trees. */
#include <assert.h>
#include <stdio.h>

static void constant_rate(unsigned hz, unsigned sim_hz)
{
    BlackSimClock clock = {0};
    unsigned ticks = black_sim_clock_steps(&clock, 0, 1, 2, 1, sim_hz);
    for (unsigned frame = 1; frame <= hz * 60; ++frame)
        ticks += black_sim_clock_steps(&clock,
            (uint64_t)frame * UINT64_C(1000000000) / hz, 1, 2, 1, sim_hz);
    /* One immediate scene-initialization tick, then exactly 60 real seconds. */
    assert(ticks == sim_hz * 60 + 1);
    printf("%u sim / %u render Hz: %u timed updates in 60 wall seconds\n", sim_hz, hz, ticks - 1);
}

static void check_rate(unsigned sim_hz)
{
    constant_rate(30, sim_hz);
    constant_rate(60, sim_hz);
    constant_rate(90, sim_hz);
    constant_rate(120, sim_hz);
    BlackSimClock clock = {0};
    uint64_t now = 0;
    unsigned ticks = black_sim_clock_steps(&clock, now, 1, 2, 1, sim_hz);
    const uint64_t frames[] = {8333333, 22000000, 11111111, 40000000, 16666667};
    for (unsigned i = 0; now < UINT64_C(60000000000); ++i) {
        uint64_t delta = frames[i % 5];
        if (delta > UINT64_C(60000000000) - now)
            delta = UINT64_C(60000000000) - now;
        now += delta;
        ticks += black_sim_clock_steps(&clock, now, 1, 2, 1, sim_hz);
    }
    assert(ticks == sim_hz * 60 + 1);
    printf("%u sim / variable 25-120 render Hz: %u timed updates in 60 wall seconds\n", sim_hz, ticks - 1);
    assert(black_sim_clock_steps(&clock, now + 200000000, 1, 2, 1, sim_hz) == sim_hz / 10);
    assert(black_sim_clock_steps(&clock, now + 200000001, 1, 2, 1, sim_hz) == 0);
    assert(black_sim_clock_steps(&clock, now + 2000000000, 1, 2, 1, sim_hz) == 1);
    assert(black_sim_clock_steps(&clock, now + 2000000001, 1, 2, 1, sim_hz) == 0);
    assert(black_sim_clock_steps(&clock, now + 2000000002, 1, 3, 1, sim_hz) == 1);
    assert(black_sim_clock_steps(&clock, now + 2000000003, 1, 3, 0, sim_hz) == 1);
    assert(!clock.initialized);
    assert(black_sim_clock_steps(&clock, now + 2000000004, 1, 3, 1, sim_hz) == 1);
    assert(black_sim_clock_steps(&clock, 1, 1, 3, 1, sim_hz) == 1);
    assert(black_sim_clock_steps(&clock, 2, 4, 3, 1, sim_hz) == 1);
    puts("bounded catch-up, suspension, state/object/owner reset and backward clock passed");
    assert(black_sim_clock_steps(&clock, 3, 4, 3, 1, sim_hz == 30 ? 60 : 30) == 1);
}

int main(void) { check_rate(30); check_rate(60); return 0; }
