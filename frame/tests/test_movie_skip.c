#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif

#include <input/xinput_xbox.h>
#include <xbox/recomp_regs.h>
#include <recomp_types.h>

#include "movie_skip.h"

enum {
    TEST_PRIMARY_SIZE = 0x00800000u,
    TEST_MAIN = 0x00200000u,
    TEST_MANAGER = TEST_MAIN + 0x2026Cu,
    TEST_MOVIE = 0x00300000u,
    TEST_DECODER = 0x00310000u,
    TEST_MOVIE2 = 0x00320000u,
    TEST_DECODER2 = 0x00330000u,
    TEST_STACK = 0x00700000u,
    TEST_CONTIG_MAIN = 0x8068D000u,
    TEST_CONTIG_MANAGER = TEST_CONTIG_MAIN + 0x2026Cu,
    TEST_CONTIG_MOVIE = 0x8069D380u,
    TEST_CONTIG_DECODER = 0x8068D180u,
};

#define TEST_MEMORY_SIZE ((size_t)0x84000000u)

RECOMP_TLS RecompRegs _rr[1];
ptrdiff_t g_xbox_mem_offset;

static uint8_t *s_memory;
static int s_physical_memory_available;
static unsigned s_generated_calls;
static int s_xr_connected;
static int s_xr_a_down;
static unsigned s_xr_input_calls;
static void (*s_generated_hook)(void);

static void fail(const char *message)
{
    fprintf(stderr, "movie skip test: %s\n", message);
    exit(1);
}

static uint8_t *guest_ptr(uint32_t address)
{
    if ((uint64_t)address >= TEST_MEMORY_SIZE)
        fail("test tried to access an out-of-range guest address");
    return s_memory + address;
}

static void put8(uint32_t address, uint8_t value)
{
    *guest_ptr(address) = value;
}

static void put32(uint32_t address, uint32_t value)
{
    memcpy(guest_ptr(address), &value, sizeof(value));
}

void *xbox_GetMemoryBase(void) { return s_memory; }
size_t xbox_GetMappedSize(void) { return TEST_PRIMARY_SIZE; }
void *xbox_GetPhysicalMemoryBase(void)
{
    return s_physical_memory_available ? s_memory + 0x80000000u : NULL;
}

static DWORD test_xr_input(DWORD port, XBOX_INPUT_STATE *state)
{
    s_xr_input_calls++;
    if (port != 0 || !s_xr_connected || !state)
        return ERROR_DEVICE_NOT_CONNECTED;
    memset(state, 0, sizeof(*state));
    state->Gamepad.bAnalogButtons[XBOX_BUTTON_A] = s_xr_a_down ? 255 : 0;
    return ERROR_SUCCESS;
}

void sub_000C4570_gen(void)
{
    s_generated_calls++;
    g_eax = 0xA11CEu;
    g_esp += 4u;
    if (s_generated_hook) {
        void (*hook)(void) = s_generated_hook;
        s_generated_hook = NULL;
        hook();
    }
}

void sub_002401D2(void) {}

static void set_env(const char *name, const char *value)
{
    if (value) {
        if (setenv(name, value, 1) != 0)
            fail("could not set test environment variable");
    } else if (unsetenv(name) != 0) {
        fail("could not clear test environment variable");
    }
}

static void movie_env(const char *all, const char *startup)
{
    set_env("RECOMP_BLACK_SKIP_MOVIES", all);
    set_env("RECOMP_BLACK_SKIP_STARTUP_VIDEOS", startup);
    black_movie_skip_test_reset();
    xbox_input_get_hook = NULL;
    s_xr_connected = 1;
    s_xr_a_down = 0;
    s_xr_input_calls = 0;
    s_generated_hook = NULL;
}

static void physical_movie(void)
{
    movie_env(NULL, NULL);
    xbox_input_get_hook = test_xr_input;
    s_xr_connected = 1;
    s_xr_a_down = 0;
    black_movie_skip_test_set_now_ns(1000000000u);
}

static void set_test_time(uint64_t now_ns)
{
    black_movie_skip_test_set_now_ns(now_ns);
}

static void set_stem(uint32_t manager, const char *stem)
{
    memset(guest_ptr(manager + 0x84u), 0, 64u);
    if (stem)
        memcpy(guest_ptr(manager + 0x84u), stem, strlen(stem) + 1u);
}

static void set_path(uint32_t manager, const char *path)
{
    memset(guest_ptr(manager + 0x44u), 0, 64u);
    if (path)
        memcpy(guest_ptr(manager + 0x44u), path, strlen(path) + 1u);
}

static void fixture(const char *stem, int playing)
{
    memset(s_memory, 0, TEST_PRIMARY_SIZE);
    memset(&_rr[0], 0, sizeof(_rr[0]));
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)s_memory;
    s_physical_memory_available = 1;
    g_esi = TEST_MOVIE;
    g_esp = TEST_STACK;
    g_eax = 0x12345678u;
    s_generated_calls = 0;

    put32(0x002D45F0u, TEST_MAIN);
    put32(TEST_MANAGER, TEST_MOVIE);
    put32(TEST_MANAGER + 0x198u, 0);
    put32(TEST_MANAGER + 0x1A8u, playing ? 0x1Cu : 0u);
    put8(TEST_MANAGER + 0x1B8u, 0);
    put8(TEST_MANAGER + 0x1B9u, 0);
    if (stem)
        memcpy(guest_ptr(TEST_MANAGER + 0x84u), stem,
               strlen(stem) + 1u);
    put32(TEST_MOVIE + 0x48u, playing ? 0x1Cu : 0u);
    put32(TEST_MOVIE + 0x4Cu, TEST_DECODER);
}

static void expect_generated(const char *message)
{
    unsigned calls = s_generated_calls;
    g_eax = 0x12345678u;
    g_esp = TEST_STACK;
    sub_000C4570();
    if (s_generated_calls != calls + 1u)
        fail(message);
    if (g_eax != 0xA11CEu || g_esp != TEST_STACK + 4u)
        fail("generated fallback register/stack result was changed by wrapper");
    if (*guest_ptr(TEST_MOVIE + 0x62u))
        fail("generated fallback path marked movie ended");
}

static void expect_generated_preserving_eof_at(uint32_t movie_va,
                                               const char *message)
{
    unsigned calls = s_generated_calls;
    g_eax = 0x12345678u;
    g_esp = TEST_STACK;
    sub_000C4570();
    if (s_generated_calls != calls + 1u)
        fail(message);
    if (g_eax != 0xA11CEu || g_esp != TEST_STACK + 4u)
        fail("generated EOF/teardown path changed register or stack behavior");
    if (!*guest_ptr(movie_va + 0x62u))
        fail("generated EOF/teardown path cleared the native ended byte");
}

static void expect_skipped_at(uint32_t movie_va, const char *message)
{
    unsigned calls = s_generated_calls;
    uint32_t esi = g_esi;
    g_eax = 0x12345678u;
    g_esp = TEST_STACK;
    sub_000C4570();
    if (s_generated_calls != calls)
        fail(message);
    if (g_eax != 0x12345678u || g_esi != esi || g_esp != TEST_STACK + 4u)
        fail("automatic return did not preserve native register/stack behavior");
    if (!*guest_ptr(movie_va + 0x62u))
        fail("eligible movie did not receive its native EOF byte");
}

static void expect_skipped(const char *message)
{
    expect_skipped_at(TEST_MOVIE, message);
}

static void test_default_off_and_zero(void)
{
    const char *values[] = { NULL, "0" };
    unsigned i;
    for (i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
        fixture("LO_n_US", 1);
        movie_env(values[i], NULL);
        expect_generated("unset/zero mode did not call generated pump");
    }

    fixture("LO_n_US", 1);
    movie_env(NULL, "0");
    expect_generated("zero startup-only mode did not call generated pump");
}

static void test_first_frame_and_all_movies(void)
{
    fixture("C_N_Us", 0);
    movie_env("1", NULL);
    expect_generated("first-frame warmup did not use generated pump");
    put32(TEST_MANAGER + 0x1A8u, 0x1Cu);
    put32(TEST_MOVIE + 0x48u, 0x1Cu);
    expect_skipped("first eligible active movie call was not skipped");
}

static void test_startup_stem_is_case_insensitive(void)
{
    fixture("lo_N_uS", 1);
    movie_env(NULL, "1");
    expect_skipped("case-insensitive LO_n_US startup video was not skipped on first call");

    fixture("C_N_Us", 1);
    movie_env(NULL, "1");
    expect_generated("startup-only mode skipped a non-startup movie");

    fixture("LO_n_US", 1);
    movie_env("0", "1");
    expect_skipped("startup-only mode was ignored when all-movies was zero");
}

static void test_physical_a_hold_boundary_and_native_eof(void)
{
    fixture("C_N_Us", 1);
    physical_movie();
    expect_generated("released XR A did not arm the active movie");

    s_xr_a_down = 1;
    set_test_time(1100000000u);
    expect_generated("first physical A hold request ended too early");
    set_test_time(1599999999u);
    expect_generated("physical A hold ended before 500 ms");
    set_test_time(1600000000u);
    expect_skipped("physical A held for 500 ms did not end the movie");
    expect_generated_preserving_eof_at(TEST_MOVIE,
        "duplicate physical request bypassed generated EOF/teardown");
}

static void test_release_to_arm_and_input_source_requirements(void)
{
    fixture("C_N_Us", 1);
    physical_movie();
    s_xr_a_down = 1; /* A can already be down when the movie becomes eligible. */
    set_test_time(1100000000u);
    expect_generated("menu-held XR A auto-skipped a newly eligible movie");
    set_test_time(3000000000u);
    expect_generated("menu-held XR A armed without a release");

    s_xr_a_down = 0;
    expect_generated("release did not arm the current movie");
    s_xr_a_down = 1;
    set_test_time(3100000000u);
    expect_generated("fresh A press skipped before its hold interval");
    set_test_time(3600000000u);
    expect_skipped("release-armed physical A hold did not skip the movie");

    fixture("C_N_Us", 1);
    physical_movie();
    xbox_input_get_hook = NULL; /* No XR hook: no host-pad/keyboard fallback. */
    s_xr_a_down = 1;
    set_test_time(100000000000u);
    expect_generated("missing focused XR hook accepted a host/fake A state");
    if (s_xr_input_calls)
        fail("missing XR hook unexpectedly polled the test input callback");
}

static void test_movie_decoder_and_stem_replacement_disarm_hold(void)
{
    fixture("CUT_ONE", 1);
    physical_movie();
    expect_generated("initial release did not arm the first movie");
    s_xr_a_down = 1;
    set_test_time(1100000000u);
    expect_generated("first movie hold ended too early");
    set_test_time(1400000000u);
    expect_generated("first movie hold unexpectedly completed");

    put32(TEST_MAIN + 0x21084u, 2u);
    set_test_time(1800000000u);
    expect_generated("replacement scene inherited the prior movie hold");

    put32(TEST_MANAGER, TEST_MOVIE2);
    put32(TEST_MOVIE2 + 0x48u, 0x1Cu);
    put32(TEST_MOVIE2 + 0x4Cu, TEST_DECODER2);
    g_esi = TEST_MOVIE2;
    set_path(TEST_MANAGER, "movies/CUT_TWO.xmv");
    set_stem(TEST_MANAGER, "CUT_TWO");
    set_test_time(2000000000u);
    expect_generated("replacement movie inherited the prior movie hold");
    set_test_time(2600000000u);
    expect_generated("held A became armed after pointer replacement");

    set_path(TEST_MANAGER, "alternate/CUT_TWO.xmv");
    set_test_time(2800000000u);
    expect_generated("reused stem/path replacement retained the previous hold");

    /* Reuse the same movie address with new decoder and stem identity. */
    put32(TEST_MOVIE2 + 0x4Cu, TEST_DECODER2 + 0x100u);
    set_stem(TEST_MANAGER, "CUT_THREE");
    set_test_time(3000000000u);
    expect_generated("reused movie pointer/stem retained the previous hold");
    s_xr_a_down = 0;
    expect_generated("release after decoder/stem replacement did not arm");
    s_xr_a_down = 1;
    set_test_time(3100000000u);
    expect_generated("new decoder hold skipped before 500 ms");
    set_test_time(3600000000u);
    expect_skipped_at(TEST_MOVIE2,
        "fresh physical hold did not skip the reused movie object");
}

static void test_ineligible_states_reset_hold(void)
{
    static const struct {
        const char *name;
        uint32_t offset;
        uint32_t value;
        int byte;
        int natural_eof;
    } barriers[] = {
        { "opening manager", 0x1A8u, 0u, 0, 0 },
        { "opening movie", 0x48u, 0u, 0, 0 },
        { "failed open", 0x61u, 1u, 1, 0 },
        { "natural EOF", 0x62u, 1u, 1, 1 },
        { "pending stop", 0x1B8u, 1u, 1, 0 },
        { "pending replacement", 0x1B9u, 1u, 1, 0 },
        { "looping background", 0x198u, 1u, 0, 0 },
    };
    unsigned i;

    for (i = 0; i < sizeof(barriers) / sizeof(barriers[0]); ++i) {
        uint32_t base;
        fixture("CUT_GATE", 1);
        physical_movie();
        expect_generated("release did not arm barrier test movie");
        s_xr_a_down = 1;
        set_test_time(1100000000u);
        expect_generated("barrier test hold skipped immediately");
        set_test_time(1500000000u);
        base = (i == 1u || i == 2u || i == 3u) ? TEST_MOVIE : TEST_MANAGER;
        if (barriers[i].byte)
            put8(base + barriers[i].offset, (uint8_t)barriers[i].value);
        else
            put32(base + barriers[i].offset, barriers[i].value);
        if (barriers[i].natural_eof)
            expect_generated_preserving_eof_at(TEST_MOVIE,
                "natural EOF did not remain on generated teardown path");
        else
            expect_generated("ineligible movie state bypassed generated pump");

        if (barriers[i].byte)
            put8(base + barriers[i].offset, 0u);
        else
            put32(base + barriers[i].offset, 0x1Cu);
        expect_generated("A held through an ineligible state carried its hold");
        s_xr_a_down = 0;
        expect_generated("release after ineligible state did not re-arm");
        s_xr_a_down = 1;
        set_test_time(1600000000u);
        expect_generated("fresh barrier-test hold skipped before 500 ms");
        set_test_time(2100000000u);
        expect_skipped("fresh hold after ineligible state did not skip");
    }
}

static void test_focus_loss_resets_and_requires_release(void)
{
    fixture("CUT_FOCUS", 1);
    physical_movie();
    expect_generated("initial focus-test release did not arm");
    s_xr_a_down = 1;
    set_test_time(1100000000u);
    expect_generated("focus-test hold skipped immediately");
    set_test_time(1500000000u);
    s_xr_connected = 0; /* XR pad_get returns disconnected when focus is lost. */
    expect_generated("disconnected XR controller bypassed native pump");
    s_xr_connected = 1;
    set_test_time(3000000000u);
    expect_generated("A held across focus loss resumed its old timer");
    s_xr_a_down = 0;
    expect_generated("focused XR release after loss did not arm");
    s_xr_a_down = 1;
    set_test_time(3100000000u);
    expect_generated("post-focus hold skipped before 500 ms");
    set_test_time(3600000000u);
    expect_skipped("fresh post-focus A hold did not skip");
}

static void generated_reaches_natural_eof(void)
{
    put8(TEST_MOVIE + 0x62u, 1u);
}

static void test_generated_pump_eof_resets_same_movie_hold(void)
{
    unsigned input_calls;

    fixture("CUT_GENERATED_EOF", 1);
    physical_movie();
    expect_generated("initial release did not arm generated-EOF test movie");
    s_xr_a_down = 1;
    set_test_time(1100000000u);
    expect_generated("generated-EOF test hold skipped immediately");

    set_test_time(1500000000u);
    input_calls = s_xr_input_calls;
    s_generated_hook = generated_reaches_natural_eof;
    expect_generated_preserving_eof_at(TEST_MOVIE,
        "generated pump did not preserve native EOF/register/stack state");
    if (s_xr_input_calls != input_calls + 1u)
        fail("post-generated reconciliation polled the XR input again");

    /* Reopen exactly the same object, decoder, path, stem and scene while A
     * remains down. The generated pump's EOF must have invalidated its hold. */
    put8(TEST_MOVIE + 0x62u, 0u);
    set_test_time(3000000000u);
    expect_generated("reopened same movie inherited its pre-EOF A timer");
}

static void test_loop_stop_and_replace_paths_fall_back(void)
{
    unsigned flag;
    const uint32_t offsets[] = { 0x1B8u, 0x1B9u };

    fixture("LO_n_US", 1);
    movie_env("1", NULL);
    put32(TEST_MANAGER + 0x198u, 1u);
    expect_generated("looping movie did not use generated pump");
    expect_generated("looping movie lost native ownership on later call");

    for (flag = 0; flag < sizeof(offsets) / sizeof(offsets[0]); ++flag) {
        fixture("LO_n_US", 1);
        movie_env("1", NULL);
        put8(TEST_MANAGER + offsets[flag], 1u);
        expect_generated("pending stop/replace path bypassed generated pump");
        put8(TEST_MANAGER + offsets[flag], 0u);
        put32(TEST_MANAGER + 0x1A8u, 0x1Cu);
        put32(TEST_MOVIE + 0x48u, 0x1Cu);
        put32(TEST_MOVIE + 0x4Cu, TEST_DECODER + 0x100u);
        expect_skipped("cleared pending request and stable replacement decoder stayed blocked");
    }
}

static void request_stop_before_commit(void)
{
    put8(TEST_MANAGER + 0x1B8u, 1u);
}

static void replace_decoder_before_commit(void)
{
    put32(TEST_MOVIE + 0x4Cu, TEST_DECODER + 0x100u);
}

static void test_same_call_changes_fall_back_then_recover(void)
{
    fixture("LO_n_US", 1);
    movie_env("1", NULL);
    black_movie_skip_test_set_before_commit_hook(request_stop_before_commit);
    expect_generated("stop request during eligibility check did not fall back");
    put8(TEST_MANAGER + 0x1B8u, 0u);
    expect_skipped("cleared stop request permanently blocked later stable session");

    fixture("LO_n_US", 1);
    movie_env("1", NULL);
    black_movie_skip_test_set_before_commit_hook(replace_decoder_before_commit);
    expect_generated("decoder replacement during eligibility check did not fall back");
    expect_skipped("stable replacement decoder was permanently blocked");
}

static void test_interior_objects_in_mapped_contiguous_window(void)
{
    const size_t main_bytes = 0x20428u;
    uint32_t manager = TEST_CONTIG_MANAGER;

    memset(s_memory, 0, TEST_PRIMARY_SIZE);
    memset(s_memory + TEST_CONTIG_MAIN, 0, main_bytes);
    memset(&_rr[0], 0, sizeof(_rr[0]));
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)s_memory;
    s_physical_memory_available = 1;
    g_esi = TEST_CONTIG_MOVIE;
    g_esp = TEST_STACK;
    g_eax = 0x12345678u;
    s_generated_calls = 0;

    put32(0x002D45F0u, TEST_CONTIG_MAIN);
    put32(manager, TEST_CONTIG_MOVIE);
    put32(manager + 0x198u, 0u);
    put32(manager + 0x1A8u, 0x1Cu);
    put8(manager + 0x1B8u, 0u);
    put8(manager + 0x1B9u, 0u);
    memcpy(guest_ptr(manager + 0x84u), "LO_n_US", sizeof("LO_n_US"));
    put32(TEST_CONTIG_MOVIE + 0x48u, 0x1Cu);
    put32(TEST_CONTIG_MOVIE + 0x4Cu, TEST_CONTIG_DECODER);
    movie_env("1", NULL);

    expect_skipped_at(TEST_CONTIG_MOVIE,
                      "interior contiguous-window objects were rejected");
}

static void test_unknown_layout_and_mismatched_movie_fall_back(void)
{
    fixture("LO_n_US", 1);
    movie_env("1", NULL);
    put32(0x002D45F0u, 0u);
    expect_generated("null manager layout did not use generated pump");

    fixture("LO_n_US", 1);
    movie_env("1", NULL);
    put32(0x002D45F0u, TEST_MEMORY_SIZE - 0x100u);
    expect_generated("out-of-range manager layout did not use generated pump");

    fixture("LO_n_US", 1);
    movie_env("1", NULL);
    put32(TEST_MANAGER, TEST_MOVIE + 0x100u);
    expect_generated("mismatched manager movie did not use generated pump");

    fixture("LO_n_US", 1);
    movie_env("1", NULL);
    put32(TEST_MOVIE + 0x4Cu, 0x84000000u);
    expect_generated("out-of-window decoder did not use generated pump");

    fixture("LO_n_US", 1);
    movie_env("1", NULL);
    s_physical_memory_available = 0;
    put32(TEST_MOVIE + 0x4Cu, 0x8068D180u);
    expect_generated("unmapped contiguous-window decoder did not use generated pump");
}

static void test_replaced_decoder_becomes_eligible_when_stable(void)
{
    fixture("LO_n_US", 0);
    movie_env("1", NULL);
    expect_generated("candidate decoder was not observed by generated pump");
    put32(TEST_MANAGER + 0x1A8u, 0x1Cu);
    put32(TEST_MOVIE + 0x48u, 0x1Cu);
    put32(TEST_MOVIE + 0x4Cu, TEST_DECODER + 0x100u);
    expect_skipped("stable replacement decoder did not become eligible");

    fixture("LO_n_US", 0);
    movie_env("1", NULL);
    expect_generated("initial decoder was not observed by generated pump");
    put32(TEST_MOVIE + 0x4Cu, 0u);
    expect_generated("decoder removal did not preserve generated pump");
    put32(TEST_MANAGER + 0x1A8u, 0x1Cu);
    put32(TEST_MOVIE + 0x48u, 0x1Cu);
    put32(TEST_MOVIE + 0x4Cu, TEST_DECODER);
    expect_skipped("reappeared decoder was permanently blocked after settling");
}

int main(void)
{
    s_memory = mmap(NULL, TEST_MEMORY_SIZE, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (s_memory == MAP_FAILED)
        fail("could not reserve sparse guest RAM fixture");
    memset(s_memory, 0, TEST_PRIMARY_SIZE);

    if (recomp_lookup_manual(0x000C4570u) != sub_000C4570
            || recomp_lookup_manual(0x000C4571u) != NULL)
        fail("manual dispatch does not select only movie pump wrapper");

    test_default_off_and_zero();
    test_first_frame_and_all_movies();
    test_startup_stem_is_case_insensitive();
    test_physical_a_hold_boundary_and_native_eof();
    test_release_to_arm_and_input_source_requirements();
    test_movie_decoder_and_stem_replacement_disarm_hold();
    test_ineligible_states_reset_hold();
    test_focus_loss_resets_and_requires_release();
    test_generated_pump_eof_resets_same_movie_hold();
    test_loop_stop_and_replace_paths_fall_back();
    test_same_call_changes_fall_back_then_recover();
    test_interior_objects_in_mapped_contiguous_window();
    test_unknown_layout_and_mismatched_movie_fall_back();
    test_replaced_decoder_becomes_eligible_when_stable();

    if (munmap(s_memory, TEST_MEMORY_SIZE) != 0)
        fail("could not release sparse guest RAM fixture");
    puts("movie skip production-model checks passed");
    return 0;
}
