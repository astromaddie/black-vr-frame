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

#include <xbox/recomp_regs.h>
#include <recomp_types.h>

#include "movie_skip.h"

enum {
    TEST_PRIMARY_SIZE = 0x00800000u,
    TEST_MAIN = 0x00200000u,
    TEST_MANAGER = TEST_MAIN + 0x2026Cu,
    TEST_MOVIE = 0x00300000u,
    TEST_DECODER = 0x00310000u,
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

void sub_000C4570_gen(void)
{
    s_generated_calls++;
    g_eax = 0xA11CEu;
    g_esp += 4u;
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
