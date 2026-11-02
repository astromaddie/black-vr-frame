#define _POSIX_C_SOURCE 200809L
#include <recomp_types.h>
#include "sim_timing.h"
#undef NDEBUG
#include <assert.h>
#include <fenv.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma STDC FENV_ACCESS ON

RECOMP_TLS RecompRegs _rr[1];
ptrdiff_t g_xbox_mem_offset;
static unsigned char *memory;
void *xbox_GetMemoryBase(void) { return memory; }
size_t xbox_GetMappedSize(void) { return 0x800000; }
void *xbox_GetPhysicalMemoryBase(void) { return NULL; }
void sub_002401D2(void) {}
void sub_000C4570(void) {}

static uint32_t bits(float value)
{
    uint32_t result;
    memcpy(&result, &value, sizeof result);
    return result;
}

/* Same displacement/drag/gravity units as the supplied PC regression.
 * This checks sleeping thresholds, not collision or ragdoll rendering. */
static int falling_sleeps(unsigned hz, float limit, unsigned quiet_ticks, float drag)
{
    float displacement = -2.0f, previous = 4.0f;
    const float dt = 1.0f / (float)hz;
    unsigned quiet = 0;
    for (unsigned i = 0; i < 2 * hz; ++i) {
        displacement = (displacement - 25.0f * dt * dt) * (1.0f - drag);
        float energy = displacement * displacement;
        if (energy >= limit) quiet = 0;
        else if (previous >= energy && quiet < quiet_ticks) ++quiet;
        previous = energy;
        if (quiet == quiet_ticks) return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *mode = argv[1];
    unsigned expected_hz = !strcmp(mode, "60") ? 60 : 30;
    setenv("RECOMP_BLACK_REALTIME", !strcmp(mode, "off") ? "0" : "1", 1);
    setenv("RECOMP_BLACK_REALTIME_HZ", !strcmp(mode, "off") || !strcmp(mode, "pal") ? "60" : mode, 1);
    memory = calloc(1, 0x800000); assert(memory);
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)memory;
    MEM32(0x2F3A38) = 0x3D088889;
    MEM32(0x295CA8) = 0x3C23D70A;
    MEM32(0x295FC0) = 0x3D088889;
    MEM8(0x2D198C) = !strcmp(mode, "pal");
    memset(_rr, 0x3A, sizeof _rr);
    RecompRegs before = _rr[0];
    black_timing_init();
    assert(black_sim_hz() == expected_hz);
    assert(MEM32(0x2F3A38) == (expected_hz == 60 ? 0x3C888889 : 0x3D088889));
    assert(MEM32(0x295FC0) == 0x3D088889); /* shared spatial constant */
    black_timing_init(); /* cannot apply twice */
    assert(black_sim_hz() == expected_hz);
    assert(black_osc_factor() == (expected_hz == 60 ? 0.005f : 0.01f));

    const float fractions[] = {0.01f, 0.05f, 0.4f, 0.8f};
    for (unsigned i = 0; i < 4; ++i) {
        float native = fractions[i];
        float drag = black_physics_drag(native), control = black_ctl_k(native);
        assert(bits(drag) == bits(control));
        assert(fabsf(powf(1.0f - drag, (float)expected_hz) - powf(1.0f - native, 30.0f)) < 0.00001f);
        if (expected_hz == 30) assert(bits(drag) == bits(native));
    }
    const uint32_t special[] = {0, 0x80000000u, 0xBF800000u, 0x3F800000u,
        0x7F800000u, 0x7FC12345u, 0xFF800000u};
    for (unsigned i = 0; i < sizeof special / sizeof *special; ++i) {
        float value; memcpy(&value, &special[i], sizeof value);
        assert(bits(black_physics_drag(value)) == special[i]);
        assert(bits(black_ctl_k(value)) == special[i]);
    }

    const uint32_t manager = 0x100000, handle = 0x101000, world = 0x102000;
    MEM32(manager) = handle; MEM32(handle + 0x18) = world;
    for (unsigned repeat = 0; repeat < 2; ++repeat) {
        /* DF4B0 writes these fresh title defaults before the hook each time. */
        MEMF(world + 0x390) = 0.01f; MEM32(world + 0x38C) = 20;
        fenv_t environment;
        fegetenv(&environment);
        fesetround(FE_DOWNWARD);
        feraiseexcept(FE_DIVBYZERO);
        int raised = fetestexcept(FE_ALL_EXCEPT);
        black_physics_world(manager);
        (void)black_physics_drag(0.4f);
        (void)black_ctl_k(0.4f);
        assert(fegetround() == FE_DOWNWARD);
        assert(fetestexcept(FE_ALL_EXCEPT) == raised);
        fesetenv(&environment);
        assert(MEMF(world + 0x390) == (expected_hz == 60 ? 0.0025f : 0.01f));
        assert(MEM32(world + 0x38C) == 20 * expected_hz / 30);
        assert(fabsf((float)MEM32(world + 0x38C) / expected_hz - 20.0f / 30) < 0.000001f);
        assert(!falling_sleeps(expected_hz, MEMF(world + 0x390), MEM32(world + 0x38C), black_physics_drag(0.05f)));
    }
    unsigned char *snapshot = malloc(0x800000); assert(snapshot);
    memcpy(snapshot, memory, 0x800000);
    black_physics_world(0);
    black_physics_world(0xFFFFFFF0u);
    black_physics_world(0x7FFFFCu); /* valid manager, invalid null handle */
    assert(!memcmp(snapshot, memory, 0x800000));
    assert(!memcmp(&before, _rr, sizeof before));
    free(snapshot); free(memory);
    printf("timing %s: %u Hz activation, decay, oscillator, fresh world limits, bounds, fenv and guest registers passed\n", mode, expected_hz);
    return 0;
}
