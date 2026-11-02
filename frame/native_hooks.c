/* Required title-side integration hooks for a native BLACK generation. */
#define _POSIX_C_SOURCE 200809L
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "recomp_types.h"
#include "sim_clock.h"

int black_sim_steps(uint32_t main_va)
{
    static int enabled = -1;
    static BlackSimClock clock;
    if (enabled < 0) {
        const char *value = getenv("RECOMP_BLACK_REALTIME");
        enabled = value && atoi(value) != 0;
        if (enabled)
            fprintf(stderr, "[SIM clock] fixed 30 Hz world updates; independent renders; max 3 catch-up ticks, 250 ms suspension reset\n");
    }
    if (!enabled)
        return -1;
    /* The verified retail switch table maps state zero to the world branch.
     * All other states retain their original loading/menu lifecycle. */
    int world = MEM32(main_va + 0x21084) == 0;
    float step = MEMF(0x2F3A38);
    if (!(step > 0.033332f && step < 0.033334f))
        world = 0; /* do not apply 30 Hz scheduling to another timer setup */
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
        clock.initialized = 0;
        return -1;
    }
    unsigned steps = black_sim_clock_steps(&clock,
        (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec,
        main_va, MEM32(main_va + 0x21070), world);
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
