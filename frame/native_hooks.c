/* Required title-side integration hooks for a native BLACK generation. */
#define _POSIX_C_SOURCE 200809L
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <fenv.h>
#include <math.h>
#include <string.h>

#include "recomp_types.h"
#include "sim_clock.h"
#include "sim_timing.h"
#include "black_blur.h"

extern void *xbox_GetMemoryBase(void);
extern size_t xbox_GetMappedSize(void);
extern void *xbox_GetPhysicalMemoryBase(void);

static int s_realtime = -1;
static unsigned s_requested_hz = 30, s_active_hz = 30;

static int black_realtime_enabled(void)
{
    if (s_realtime < 0) {
        const char *value = getenv("RECOMP_BLACK_REALTIME");
        s_realtime = value && atoi(value) != 0;
        value = getenv("RECOMP_BLACK_REALTIME_HZ");
        if (value && *value) {
            if (!strcmp(value, "60")) s_requested_hz = 60;
            else if (strcmp(value, "30"))
                fprintf(stderr, "[SIM clock] unsupported REALTIME_HZ=%s; using 30\n", value);
        }
    }
    return s_realtime;
}

unsigned black_sim_hz(void) { return s_active_hz; }

/* Same pre-graphics-init boundary and NTSC guard as the supplied PC hook.
 * No global range constant, vblank frequency or existing timer history is
 * rewritten. Timer resets subsequently pick up the new step. */
void black_timing_init(void)
{
    if (black_realtime_enabled() && s_requested_hz == 60 && s_active_hz == 30 &&
        MEM8(0x2D198C) == 0 && MEM32(0x2F3A38) == 0x3D088889u) {
        MEM32(0x2F3A38) = 0x3C888889u;
        s_active_hz = 60;
        fprintf(stderr, "[SIM timing] 60 Hz activated: step=1/60, oscillator/control/Verlet corrections; vblank unchanged\n");
    }
}

float black_osc_factor(void)
{
    return s_active_hz == 60 ? 0.005f : MEMF(0x295CA8);
}

/* Compose two shorter updates to retain the retail per-30-Hz-step decay.
 * Use native fenv isolation; there is no x86 MXCSR on ARM64. Preserve even
 * non-finite or signed-zero input bits on the untouched path. */
static float black_decay_fraction(float fraction)
{
    uint32_t bits;
    memcpy(&bits, &fraction, sizeof bits);
    if (s_active_hz != 60 || bits == 0 || bits >= 0x3F800000u)
        return fraction;
    fenv_t environment;
    fegetenv(&environment);
    fesetenv(FE_DFL_ENV);
    float result = 1.0f - sqrtf(1.0f - fraction);
    fesetenv(&environment);
    return result;
}

float black_ctl_k(float k) { return black_decay_fraction(k); }
float black_physics_drag(float drag) { return black_decay_fraction(drag); }

static int black_timing_span(uint32_t address, uint32_t bytes)
{
    uint64_t end = (uint64_t)address + bytes;
    return (address >= 0x10000u && xbox_GetMemoryBase() && end <= xbox_GetMappedSize()) ||
        (address >= 0x80000000u && end <= UINT64_C(0x84000000) && xbox_GetPhysicalMemoryBase());
}

static int black_blur_off(const char *name, const char *label, int *cached)
{
    if (*cached < 0) {
        fenv_t environment;
        fegetenv(&environment);
        const char *value = getenv(name);
        const char *xr = getenv("RECOMP_XR");
        *cached = value ? !strcmp(value, "0") : (xr && atoi(xr) != 0);
        fprintf(stderr, "[BLACK blur] %s %s (original guest effect)\n",
                label, *cached ? "off" : "original");
        fesetenv(&environment);
    }
    return *cached;
}

/* Keep camera history, timers and every producer write. Only the strength
 * consumed by the original camera-motion composite is suppressed. */
void black_motion_blur_finish(uint32_t effect)
{
    static int off = -1;
    if (black_blur_off("RECOMP_BLACK_MOTION_BLUR", "camera-motion", &off) &&
        black_timing_span(effect, 0x24))
        MEM32(effect + 0x20) = 0;
}

/* 1772E0 reads its mode exactly once before graphics work. Mask that value,
 * taking the same branch as the PC wrapper's temporary zero while never
 * changing the producer's persistent effect state. */
uint32_t black_action_blur_mode(uint32_t original_mode)
{
    static int off = -1;
    return black_blur_off("RECOMP_BLACK_ACTION_BLUR", "action", &off) ? 0 : original_mode;
}

/* Called after DF4B0's final title overrides, on each newly initialized
 * world. Gravity already uses dt squared in the original mission reset. */
void black_physics_world(uint32_t manager)
{
    if (s_active_hz != 60 || !black_timing_span(manager, 4)) return;
    uint32_t handle = MEM32(manager);
    if (!black_timing_span(handle, 0x1C)) return;
    uint32_t world = MEM32(handle + 0x18);
    if (!black_timing_span(world, 0x394)) return;
    fenv_t environment;
    fegetenv(&environment);
    fesetenv(FE_DFL_ENV);
    MEMF(world + 0x390) *= 0.25f;
    MEM32(world + 0x38C) *= 2;
    fesetenv(&environment);
}

int black_sim_steps(uint32_t main_va)
{
    static unsigned logged_hz;
    static BlackSimClock clock;
    if (!black_realtime_enabled())
        return -1;
    unsigned hz = black_sim_hz();
    if (logged_hz != hz) {
        fprintf(stderr, "[SIM clock] fixed %u Hz world updates; independent renders; max %u catch-up ticks, 250 ms suspension reset\n", hz, hz / 10);
        logged_hz = hz;
    }
    /* The verified retail switch table maps state zero to the world branch.
     * All other states retain their original loading/menu lifecycle. */
    int world = MEM32(main_va + 0x21084) == 0;
    if (MEM32(0x2F3A38) != (hz == 60 ? 0x3C888889u : 0x3D088889u))
        world = 0; /* do not schedule another timer setup at this rate */
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
        clock.initialized = 0;
        return -1;
    }
    unsigned steps = black_sim_clock_steps(&clock,
        (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec,
        main_va, MEM32(main_va + 0x21070), world, hz);
    return world ? (int)steps : -1;
}

void sub_002401D2(void);
void sub_000C4570(void);

enum { MAX_DIAGNOSTICS = 50 };

static atomic_uint s_unresolved_calls = ATOMIC_VAR_INIT(0);
static atomic_uint s_non_code_calls = ATOMIC_VAR_INIT(0);
static atomic_uint s_unimplemented_instructions = ATOMIC_VAR_INIT(0);
static atomic_flag s_unresolved_stub_lock = ATOMIC_FLAG_INIT;
static uint32_t s_unresolved_stub_targets[32];
static uint64_t s_unresolved_stub_hits[32];
static unsigned s_unresolved_stub_count;

recomp_func_t recomp_lookup_manual(uint32_t xbox_va)
{
    /* This decoder is a localized, opt-in replacement with generated fallback. */
    if (xbox_va == 0x002401D2u)
        return sub_002401D2;
    if (xbox_va == 0x000C4570u)
        return sub_000C4570;
    (void)xbox_va;
    return NULL;
}

void recomp_icall_fail_log(uint32_t va)
{
    unsigned count = atomic_fetch_add_explicit(
        &s_unresolved_calls, 1, memory_order_relaxed
    );
    if (count < MAX_DIAGNOSTICS) {
        fprintf(stderr,
                "[ICALL] unresolved target 0x%08X (diagnostic %u)\n",
                va, count + 1);
    } else if (count == MAX_DIAGNOSTICS) {
        fprintf(stderr, "[ICALL] further unresolved target diagnostics suppressed\n");
    }
}

void recomp_icall_not_code_log(uint32_t va)
{
    unsigned count = atomic_fetch_add_explicit(
        &s_non_code_calls, 1, memory_order_relaxed
    );
    if (count < MAX_DIAGNOSTICS) {
        fprintf(stderr,
                "[ICALL] target 0x%08X is outside executable sections; skipped\n",
                va);
    } else if (count == MAX_DIAGNOSTICS) {
        fprintf(stderr, "[ICALL] further non-code target diagnostics suppressed\n");
    }
}

void recomp_unresolved_stub_log(uint32_t target_va)
{
    uint32_t caller = 0, args[4] = {0, 0, 0, 0};
    uint64_t hit_count;
    unsigned i;

    /* The Windows project hook uses SRWLOCK for this small per-target table.
     * Keep the same bounded hit policy with a portable C11 lock here. */
    while (atomic_flag_test_and_set_explicit(
               &s_unresolved_stub_lock, memory_order_acquire)) {
    }
    for (i = 0; i < s_unresolved_stub_count; ++i) {
        if (s_unresolved_stub_targets[i] == target_va)
            break;
    }
    if (i == s_unresolved_stub_count) {
        if (s_unresolved_stub_count == 32) {
            atomic_flag_clear_explicit(
                &s_unresolved_stub_lock, memory_order_release);
            return;
        }
        s_unresolved_stub_targets[i] = target_va;
        s_unresolved_stub_hits[i] = 0;
        ++s_unresolved_stub_count;
    }
    hit_count = ++s_unresolved_stub_hits[i];
    atomic_flag_clear_explicit(
        &s_unresolved_stub_lock, memory_order_release);

    /* Capture the caller and arguments while ESP still points at the guest
     * return address; the generated stub consumes it immediately afterward. */
    if (g_xbox_mem_offset && g_esp >= 0x10000u && g_esp < 0x03FFF000u) {
        const uint32_t *sp = (const uint32_t *)
            ((uintptr_t)g_xbox_mem_offset + g_esp);
        caller = sp[0];
        for (i = 0; i < 4; ++i)
            args[i] = sp[i + 1];
    }

    /* Match the project logger: first hit, then decimal powers, limiting
     * noise from unresolved stubs that execute in a loop. */
    {
        uint64_t n = hit_count;
        while (n >= 10 && n % 10 == 0)
            n /= 10;
        if (n != 1)
            return;
    }
    fprintf(stderr,
            "[UNRESOLVED_STUB] target=0x%08X hits=%llu caller_ret=0x%08X "
            "eax=%08X ecx=%08X edx=%08X ebx=%08X esi=%08X edi=%08X "
            "esp=%08X args=%08X,%08X,%08X,%08X\n",
            (unsigned)target_va, (unsigned long long)hit_count,
            (unsigned)caller, (unsigned)g_eax, (unsigned)g_ecx,
            (unsigned)g_edx, (unsigned)g_ebx, (unsigned)g_esi,
            (unsigned)g_edi, (unsigned)g_esp, (unsigned)args[0],
            (unsigned)args[1], (unsigned)args[2], (unsigned)args[3]);
    fflush(stderr);
}

void recomp_unimpl(const char *text, uint32_t va)
{
    unsigned count = atomic_fetch_add_explicit(
        &s_unimplemented_instructions, 1, memory_order_relaxed
    );
    const char *trap = getenv("RECOMP_UNIMPL_TRAP");
    int stop = trap && trap[0] && trap[0] != '0';

    if (count < MAX_DIAGNOSTICS || stop) {
        fprintf(stderr,
                "[UNIMPL] reached untranslated instruction `%s` at 0x%08X"
                " (instruction remains a no-op)\n",
                text, va);
        fflush(stderr);
    } else if (count == MAX_DIAGNOSTICS) {
        fprintf(stderr, "[UNIMPL] further untranslated-instruction diagnostics suppressed\n");
    }
    if (stop)
        abort();
}
