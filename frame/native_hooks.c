/* Required title-side integration hooks for a native BLACK generation. */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "recomp_types.h"

void sub_002401D2(void);
void sub_000C4570(void);

enum { MAX_DIAGNOSTICS = 50 };

static atomic_uint s_unresolved_calls = ATOMIC_VAR_INIT(0);
static atomic_uint s_non_code_calls = ATOMIC_VAR_INIT(0);
static atomic_uint s_unimplemented_instructions = ATOMIC_VAR_INIT(0);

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
