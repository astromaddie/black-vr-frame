#include <fenv.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "recomp_types.h"
#include "xmv_convert.h"

enum {
    TEST_MEMORY_SIZE = 1 << 20,
    TEST_VA_BASE = 0x80000000u,
    TEST_STACK = 0x800F0000u,
    RANDOM_CASES = 64,
    BENCH_TRIALS = 5,
    BENCH_CALIBRATION_ITERATIONS = 32,
    BENCH_MIN_ITERATIONS = 4,
    BENCH_MAX_ITERATIONS = 200000,
};

static const uint32_t BENCH_OUTPUT_VA = TEST_VA_BASE + 0x80000u;
/* Case 0's final store ends at output + 0x7BF (last row, last lane). */
static const size_t BENCH_OUTPUT_BYTES = 0x7C0u;
static const uint64_t BENCH_TARGET_TRIAL_NS = 1000000000u;

RECOMP_TLS RecompRegs _rr[1];
ptrdiff_t g_xbox_mem_offset;
volatile int g_gil_contended;
volatile uint32_t g_icall_trace[ICALL_TRACE_SIZE];
volatile uint32_t g_icall_trace_idx;
volatile uint64_t g_icall_count;

static uint8_t *s_memory;
static uint8_t *s_initial_memory;
static uint8_t *s_expected_memory;
static RecompRegs s_initial_regs;
static RecompRegs s_expected_regs;
static uint32_t s_random = 0x74657374u;
static unsigned s_preempt_calls;

void sub_002401D2_gen(void);

static void fail(const char *message, unsigned case_index)
{
    fprintf(stderr, "xmv differential test case %u: %s\n", case_index, message);
    exit(1);
}

static uint32_t random_u32(void)
{
    uint32_t value = s_random;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    s_random = value;
    return value;
}

static void fill_random(void *buffer, size_t size)
{
    uint8_t *bytes = buffer;
    size_t index;
    for (index = 0; index < size; index++)
        bytes[index] = (uint8_t)random_u32();
}

static uint8_t *guest_pointer(uint32_t address)
{
    return (uint8_t *)XBOX_PTR(address);
}

static void guest_write32(uint32_t address, uint32_t value)
{
    memcpy(guest_pointer(address), &value, sizeof(value));
}

static void set_finite_vector(RecompXmm *vector)
{
    unsigned lane;
    for (lane = 0; lane < 4; lane++) {
        int32_t value = (int32_t)(random_u32() & 0xFFFFu) - 32768;
        vector->f[lane] = (float)value / 16384.0f;
    }
}

static void set_edge_vectors(RecompRegs *regs)
{
    static const uint32_t edge_bits[] = {
        0x00000000u, 0x80000000u, 0x3F800000u, 0xBF800000u,
        0x3F000000u, 0xBF000000u, 0x4EFFFFFFu, 0xCF000000u,
        0x00000001u, 0x80000001u, 0x7F7FFFFFu, 0xFF7FFFFFu,
        0x7F800000u, 0xFF800000u, 0x7FC12345u, 0xFFC54321u,
    };
    unsigned reg;
    unsigned lane;
    for (reg = 0; reg < 8; reg++)
        for (lane = 0; lane < 4; lane++)
            regs->r_xmm[reg].u[lane] = edge_bits[(reg * 4u + lane) & 15u];
}

static void set_case(unsigned case_index)
{
    uint32_t source = TEST_VA_BASE + 0x10000u;
    uint32_t plane0 = TEST_VA_BASE + 0x30000u;
    uint32_t plane1 = TEST_VA_BASE + 0x40000u;
    uint32_t output = TEST_VA_BASE + 0x80000u;
    uint32_t stride0 = 0x40u + ((case_index & 3u) * 4u);
    uint32_t stride1 = 0x10u + ((case_index & 1u) * 4u);
    uint32_t output_stride = 0x80u + ((case_index & 3u) * 8u);
    unsigned i;

    if ((case_index % 8u) == 1u) {
        source = 0xF0010000u;
        plane0 = 0xF0030000u;
        plane1 = 0xF0040000u;
        output = 0xF0080000u;
    } else if ((case_index % 8u) == 2u) {
        /* A legal in-place overlap exercises reads after earlier stores. */
        output = source + 0x100u;
    }

    fill_random(s_memory, TEST_MEMORY_SIZE);
    fill_random(&s_initial_regs, sizeof(s_initial_regs));
    s_initial_regs.r_ebp = TEST_VA_BASE + 0x70000u;
    s_initial_regs.r_esp = TEST_STACK;
    set_finite_vector(&s_initial_regs.r_xmm[0]);
    set_finite_vector(&s_initial_regs.r_xmm[1]);
    set_finite_vector(&s_initial_regs.r_xmm[2]);
    set_finite_vector(&s_initial_regs.r_xmm[3]);
    set_finite_vector(&s_initial_regs.r_xmm[4]);
    set_finite_vector(&s_initial_regs.r_xmm[5]);
    set_finite_vector(&s_initial_regs.r_xmm[6]);
    set_finite_vector(&s_initial_regs.r_xmm[7]);
    if (case_index == 64u)
        set_edge_vectors(&s_initial_regs);
    _rr[0] = s_initial_regs;

    guest_write32(TEST_STACK + 4u, source);
    guest_write32(TEST_STACK + 8u, plane0);
    guest_write32(TEST_STACK + 12u, plane1);
    guest_write32(TEST_STACK + 16u, stride0);
    guest_write32(TEST_STACK + 20u, stride1);
    guest_write32(TEST_STACK + 24u, output);
    guest_write32(TEST_STACK + 28u, output_stride);
    memcpy(s_initial_memory, s_memory, TEST_MEMORY_SIZE);

    /* Keep constants in the MMX state deterministic as well as varied. */
    for (i = 0; i < 8; i++)
        _rr[0].r_mm[i].q = ((uint64_t)random_u32() << 32) | random_u32();
    s_initial_regs = _rr[0];
}

static int run_and_compare(BlackXmvConvertMode mode, unsigned case_index)
{
    size_t mismatch;
    memcpy(s_memory, s_initial_memory, TEST_MEMORY_SIZE);
    _rr[0] = s_initial_regs;
    g_gil_contended = case_index == 3u;
    s_preempt_calls = 0;
    sub_002401D2_gen();
    {
        unsigned reference_preempt_calls = s_preempt_calls;
        memcpy(s_expected_memory, s_memory, TEST_MEMORY_SIZE);
        s_expected_regs = _rr[0];

        memcpy(s_memory, s_initial_memory, TEST_MEMORY_SIZE);
        _rr[0] = s_initial_regs;
        g_gil_contended = case_index == 3u;
        s_preempt_calls = 0;
        black_xmv_convert_set_mode(mode);
        sub_002401D2();
        if (s_preempt_calls != reference_preempt_calls)
            fail("guest-lock preemption count differs from generated path", case_index);
    }
    if (memcmp(&_rr[0], &s_expected_regs, sizeof(s_expected_regs)) != 0)
        fail("register file differs from generated converter", case_index);
    if (memcmp(s_memory, s_expected_memory, TEST_MEMORY_SIZE) != 0) {
        for (mismatch = 0; mismatch < TEST_MEMORY_SIZE; mismatch++)
            if (s_memory[mismatch] != s_expected_memory[mismatch])
                break;
        fprintf(stderr, "first memory difference at guest 0x%08X\n",
                TEST_VA_BASE + (unsigned)mismatch);
        fail("guest memory differs from generated converter", case_index);
    }
    return 1;
}

static int monotonic_ns(uint64_t *value)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0;
    *value = (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
    return 1;
}

static int compare_u64(const void *left, const void *right)
{
    uint64_t a = *(const uint64_t *)left;
    uint64_t b = *(const uint64_t *)right;
    return (a > b) - (a < b);
}

static uint64_t median_u64(const uint64_t *values, size_t count)
{
    uint64_t *sorted = malloc(count * sizeof(*sorted));
    uint64_t result;
    if (!sorted || count == 0) {
        fprintf(stderr, "could not allocate benchmark timing samples\n");
        exit(1);
    }
    memcpy(sorted, values, count * sizeof(*sorted));
    qsort(sorted, count, sizeof(*sorted), compare_u64);
    result = sorted[count / 2u];
    free(sorted);
    return result;
}

static int ranges_overlap(uint32_t left, size_t left_size,
                          uint32_t right, size_t right_size)
{
    uint64_t left_end = (uint64_t)left + left_size;
    uint64_t right_end = (uint64_t)right + right_size;
    return (uint64_t)left < right_end && (uint64_t)right < left_end;
}

static int validate_benchmark_fixture(void)
{
    uint32_t args[7];
    uint32_t i;
    uint32_t source, plane0, plane1, output;

    for (i = 0; i < 7u; i++)
        memcpy(&args[i], guest_pointer(TEST_STACK + 4u + i * 4u), sizeof(args[i]));
    source = args[0];
    plane0 = args[1];
    plane1 = args[2];
    output = args[5];
    if (source != TEST_VA_BASE + 0x10000u
            || plane0 != TEST_VA_BASE + 0x30000u
            || plane1 != TEST_VA_BASE + 0x40000u
            || output != BENCH_OUTPUT_VA
            || args[3] != 0x40u || args[4] != 0x10u || args[6] != 0x80u)
        return 0;
    if ((uint64_t)output + BENCH_OUTPUT_BYTES
                > (uint64_t)TEST_VA_BASE + TEST_MEMORY_SIZE
            || ranges_overlap(output, BENCH_OUTPUT_BYTES, source, 0x10000u)
            || ranges_overlap(output, BENCH_OUTPUT_BYTES, plane0, 0x10000u)
            || ranges_overlap(output, BENCH_OUTPUT_BYTES, plane1, 0x10000u))
        return 0;
    return 1;
}

static void reset_benchmark_call(void)
{
    size_t output_offset = (size_t)(BENCH_OUTPUT_VA - TEST_VA_BASE);
    memcpy(guest_pointer(BENCH_OUTPUT_VA), s_initial_memory + output_offset,
           BENCH_OUTPUT_BYTES);
    _rr[0] = s_initial_regs;
    g_gil_contended = 0;
    s_preempt_calls = 0;
}

static int collect_batch_per_call(BlackXmvConvertMode mode, size_t iterations,
                                  uint64_t *per_call_ns)
{
    size_t i;
    uint64_t start, end;
    black_xmv_convert_set_mode(mode);
    if (!monotonic_ns(&start))
        return 0;
    for (i = 0; i < iterations; i++) {
        reset_benchmark_call();
        sub_002401D2();
    }
    if (!monotonic_ns(&end) || end < start)
        return 0;
    *per_call_ns = (end - start) / iterations;
    return 1;
}

static uint64_t run_benchmark_trial(BlackXmvConvertMode mode,
                                   size_t iterations)
{
    uint64_t per_call_ns;
    if (!collect_batch_per_call(mode, iterations, &per_call_ns)) {
        fprintf(stderr, "monotonic clock failed during XMV benchmark\n");
        exit(1);
    }
    /* Correctness checks and their memory comparisons stay outside timing. */
    run_and_compare(mode, 0u);
    return per_call_ns;
}

static void benchmark_xmv(void)
{
    uint64_t calibration_generated, calibration_neon;
    uint64_t generated_trials[BENCH_TRIALS];
    uint64_t neon_trials[BENCH_TRIALS];
    uint64_t generated_calibration, neon_calibration, slower_call;
    uint64_t requested_iterations;
    size_t iterations;
    unsigned trial;
    double ratio;

    set_case(0u);
    if (!validate_benchmark_fixture())
        fail("benchmark fixture is not isolated case 0", 100u);

    /* Capture the exact generated result before timing either implementation. */
    run_and_compare(BLACK_XMV_CONVERT_OFF, 0u);
    if (!collect_batch_per_call(BLACK_XMV_CONVERT_OFF,
                                BENCH_CALIBRATION_ITERATIONS,
                                &calibration_generated)
            || !collect_batch_per_call(BLACK_XMV_CONVERT_NEON,
                                       BENCH_CALIBRATION_ITERATIONS,
                                       &calibration_neon)) {
        fprintf(stderr, "monotonic clock failed during XMV benchmark calibration\n");
        exit(1);
    }
    generated_calibration = calibration_generated;
    neon_calibration = calibration_neon;
    slower_call = generated_calibration > neon_calibration
        ? generated_calibration : neon_calibration;
    if (slower_call == 0u)
        fail("benchmark clock returned zero-duration calls", 101u);

    requested_iterations = BENCH_TARGET_TRIAL_NS / slower_call;
    if (requested_iterations < BENCH_MIN_ITERATIONS)
        requested_iterations = BENCH_MIN_ITERATIONS;
    if (requested_iterations > BENCH_MAX_ITERATIONS)
        requested_iterations = BENCH_MAX_ITERATIONS;
    iterations = (size_t)requested_iterations;

    printf("[XMV benchmark] fixture=case0 seed=0x%08X source=0x%08X "
           "planes=0x%08X/0x%08X output=0x%08X strides=0x%X/0x%X/0x%X\n",
           0x74657374u, TEST_VA_BASE + 0x10000u,
           TEST_VA_BASE + 0x30000u, TEST_VA_BASE + 0x40000u,
           BENCH_OUTPUT_VA, 0x40u, 0x10u, 0x80u);
    printf("[XMV benchmark] iterations/trial=%zu trials=%u "
           "timed=production-wrapper+register/output reset; "
           "median of five batch-averaged per-call timings\n",
           iterations, BENCH_TRIALS);

    for (trial = 0; trial < BENCH_TRIALS; trial++) {
        /* Alternate order to reduce systematic drift between the modes. */
        if ((trial & 1u) == 0u) {
            generated_trials[trial] = run_benchmark_trial(
                BLACK_XMV_CONVERT_OFF, iterations);
            neon_trials[trial] = run_benchmark_trial(
                BLACK_XMV_CONVERT_NEON, iterations);
        } else {
            neon_trials[trial] = run_benchmark_trial(
                BLACK_XMV_CONVERT_NEON, iterations);
            generated_trials[trial] = run_benchmark_trial(
                BLACK_XMV_CONVERT_OFF, iterations);
        }
    }

    generated_calibration = median_u64(generated_trials, BENCH_TRIALS);
    neon_calibration = median_u64(neon_trials, BENCH_TRIALS);
    ratio = neon_calibration == 0u ? 0.0
        : (double)generated_calibration / (double)neon_calibration;
    printf("[XMV benchmark] generated_median_ns/call=%" PRIu64
           " neon_median_ns/call=%" PRIu64 " generated_over_neon=%.3fx\n",
           generated_calibration, neon_calibration, ratio);
}

/* The oracle never reaches device apertures in these fixtures. */
uint32_t xbox_mmio_read(uint32_t va, unsigned size)
{
    fprintf(stderr, "unexpected MMIO read 0x%08X size %u\n", va, size);
    abort();
}

void xbox_mmio_write(uint32_t va, uint32_t value, unsigned size)
{
    fprintf(stderr, "unexpected MMIO write 0x%08X value %08X size %u\n",
            va, value, size);
    abort();
}

/* The converter test links the shared manual lookup table but never enters
 * the movie hook. Keep its fallback dependencies inert and explicit. */
void *xbox_GetMemoryBase(void) { return NULL; }
size_t xbox_GetMappedSize(void) { return 0; }
void *xbox_GetPhysicalMemoryBase(void) { return NULL; }
void sub_000C4570_gen(void) {}

void recomp_preempt(void) { s_preempt_calls++; g_gil_contended = 0; }
recomp_func_t recomp_lookup(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_kernel(uint32_t va) { (void)va; return NULL; }

int main(int argc, char **argv)
{
    unsigned case_index;

    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--benchmark") != 0)) {
        fprintf(stderr, "usage: %s [--benchmark]\n", argv[0]);
        return 2;
    }

    if (recomp_lookup_manual(0x002401D2u) != sub_002401D2
            || recomp_lookup_manual(0x002401D3u) != NULL)
        fail("native manual lookup does not select only the converter", 0u);

    s_memory = calloc(1, TEST_MEMORY_SIZE);
    s_initial_memory = malloc(TEST_MEMORY_SIZE);
    s_expected_memory = malloc(TEST_MEMORY_SIZE);
    if (!s_memory || !s_initial_memory || !s_expected_memory) {
        fprintf(stderr, "could not allocate converter test memory\n");
        return 1;
    }
    g_xbox_mem_offset = (ptrdiff_t)((uintptr_t)s_memory - TEST_VA_BASE);
    fill_random(s_memory, TEST_MEMORY_SIZE);
    memcpy(s_initial_memory, s_memory, TEST_MEMORY_SIZE);
    if (fesetround(FE_TONEAREST) != 0) {
        fprintf(stderr, "could not select round-to-nearest for tests\n");
        return 1;
    }

    if (argc == 2) {
        benchmark_xmv();
        free(s_expected_memory);
        free(s_initial_memory);
        free(s_memory);
        return 0;
    }

    for (case_index = 0; case_index < RANDOM_CASES; case_index++) {
        set_case(case_index);
        run_and_compare(BLACK_XMV_CONVERT_NEON, case_index);
    }

    set_case(65u);
    run_and_compare(BLACK_XMV_CONVERT_OFF, 65u);

    set_case(66u);
    run_and_compare((BlackXmvConvertMode)99, 66u);

    set_case(64u);
    run_and_compare(BLACK_XMV_CONVERT_NEON, 64u);

    set_case(80u);
    black_xmv_convert_set_mode(BLACK_XMV_CONVERT_VERIFY);
    black_xmv_convert_test_corrupt_next_candidate();
    run_and_compare(BLACK_XMV_CONVERT_VERIFY, 80u);
    /* A mismatch must leave the generated result and permanently disable the
     * candidate until an explicit mode change. */
    memcpy(s_memory, s_initial_memory, TEST_MEMORY_SIZE);
    _rr[0] = s_initial_regs;
    sub_002401D2_gen();
    memcpy(s_expected_memory, s_memory, TEST_MEMORY_SIZE);
    s_expected_regs = _rr[0];
    memcpy(s_memory, s_initial_memory, TEST_MEMORY_SIZE);
    _rr[0] = s_initial_regs;
    sub_002401D2();
    if (memcmp(&_rr[0], &s_expected_regs, sizeof(s_expected_regs)) != 0
            || memcmp(s_memory, s_expected_memory, TEST_MEMORY_SIZE) != 0)
        fail("verification mismatch did not disable the candidate", 81u);

    if (fesetround(FE_UPWARD) != 0)
        fail("could not select non-default rounding mode", 82u);
    set_case(82u);
    run_and_compare(BLACK_XMV_CONVERT_NEON, 82u);
    if (fesetround(FE_TONEAREST) != 0)
        fail("could not restore round-to-nearest", 83u);

    free(s_expected_memory);
    free(s_initial_memory);
    free(s_memory);
    puts("XMV NEON converter matches generated registers and memory");
    return 0;
}
