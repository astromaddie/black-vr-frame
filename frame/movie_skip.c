/* XMV completion reused from BLACK's src/recomp_manual.c. The generated movie
 * pump remains the default and owns all normal decoding and teardown. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "movie_skip.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <input/xinput_xbox.h>
#include <xbox/recomp_regs.h>
#include <recomp_types.h>

extern ptrdiff_t g_xbox_mem_offset;
extern void *xbox_GetMemoryBase(void);
extern size_t xbox_GetMappedSize(void);
extern void *xbox_GetPhysicalMemoryBase(void);
extern void sub_000C4570_gen(void);

enum {
    BLACK_MOVIE_MANAGER_ROOT = 0x002D45F0u,
    BLACK_MOVIE_MANAGER_OFFSET = 0x2026Cu,
    BLACK_MOVIE_MANAGER_BYTES = 0x20428u,
    BLACK_MOVIE_MAIN_SCENE = 0x21084u,
    BLACK_MOVIE_PATH_OFFSET = 0x44u,
    BLACK_MOVIE_PATH_BYTES = 64u,
    BLACK_MOVIE_STEM_OFFSET = 0x84u,
    BLACK_MOVIE_STEM_BYTES = 64u,
    BLACK_MOVIE_LOOP_FLAGS = 0x198u,
    BLACK_MOVIE_STATE = 0x1A8u,
    BLACK_MOVIE_STOP_PENDING = 0x1B8u,
    BLACK_MOVIE_REPLACE_PENDING = 0x1B9u,
    BLACK_MOVIE_OPEN_STATE = 0x48u,
    BLACK_MOVIE_OPEN_FAILED = 0x61u,
    BLACK_MOVIE_ENDED = 0x62u,
    BLACK_MOVIE_DECODER = 0x4Cu,
    BLACK_MOVIE_PLAYING = 0x1Cu,
    BLACK_PRIMARY_MIN = 0x10000u,
    BLACK_CONTIG_BASE = 0x80000000u,
    BLACK_CONTIG_SIZE = 64u * 1024u * 1024u,
    BLACK_MOVIE_SKIP_HOLD_NS = 500000000u,
};

#define BLACK_MOVIE_GUEST8(va) \
    (*(volatile uint8_t *)((uintptr_t)g_xbox_mem_offset + (uint32_t)(va)))
#define BLACK_MOVIE_GUEST32(va) \
    (*(volatile uint32_t *)((uintptr_t)g_xbox_mem_offset + (uint32_t)(va)))

typedef struct BlackMovieIdentity {
    uint32_t main;
    uint32_t scene;
    uint32_t manager;
    uint32_t movie;
    uint32_t decoder;
    uint8_t path[BLACK_MOVIE_PATH_BYTES];
    uint8_t stem[BLACK_MOVIE_STEM_BYTES];
} BlackMovieIdentity;

typedef struct BlackMovieHold {
    BlackMovieIdentity identity;
    uint64_t started_ns;
    int identity_valid;
    int armed;
    int holding;
} BlackMovieHold;

static RECOMP_TLS int s_skip_all = -1;
static RECOMP_TLS int s_skip_startup = -1;
static RECOMP_TLS BlackMovieHold s_hold;

#ifdef BLACK_MOVIE_SKIP_TESTING
static void (*s_test_before_commit_hook)(void);
static uint64_t s_test_now_ns;
#endif

static int black_movie_guest_span(uint32_t address, uint32_t bytes)
{
    const uint64_t end = (uint64_t)address + bytes;

    if (!bytes)
        return 0;
    if (address >= BLACK_PRIMARY_MIN && xbox_GetMemoryBase() != NULL
            && end <= (uint64_t)xbox_GetMappedSize())
        return 1;

    /* The title also stores heap objects in the separately mapped contiguous
     * window. These can be interior objects within a live arena block; prove
     * the mapped window exists and that the whole span stays inside it. Do not
     * fold primary-RAM mirrors or other aliases into this check. */
    return address >= BLACK_CONTIG_BASE
        && end <= (uint64_t)BLACK_CONTIG_BASE + BLACK_CONTIG_SIZE
        && xbox_GetPhysicalMemoryBase() != NULL;
}

static int black_movie_env_enabled(const char *name)
{
    const char *value = getenv(name);
    return value && value[0] && value[0] != '0';
}

static void black_movie_read_env(void)
{
    if (s_skip_all < 0)
        s_skip_all = black_movie_env_enabled("RECOMP_BLACK_SKIP_MOVIES");
    if (s_skip_startup < 0)
        s_skip_startup = black_movie_env_enabled(
            "RECOMP_BLACK_SKIP_STARTUP_VIDEOS");
}

static void black_movie_hold_reset(void)
{
    memset(&s_hold, 0, sizeof(s_hold));
}

static int black_movie_now_ns(uint64_t *now_ns)
{
#ifdef BLACK_MOVIE_SKIP_TESTING
    *now_ns = s_test_now_ns;
    return 1;
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 || now.tv_sec < 0
            || now.tv_nsec < 0 || now.tv_nsec >= 1000000000L)
        return 0;
    *now_ns = (uint64_t)now.tv_sec * UINT64_C(1000000000)
        + (uint64_t)now.tv_nsec;
    return 1;
#endif
}

/* This callback is the XR controller source installed by the Frame runtime.
 * Call it directly: xbox_InputGetState deliberately falls back to SDL/keyboard
 * when XR is unfocused, which must not arm or complete a physical XR hold. */
static int black_movie_xr_a_down(void)
{
    XBOX_INPUT_STATE state;
    if (!xbox_input_get_hook
            || xbox_input_get_hook(0, &state) != ERROR_SUCCESS)
        return -1;
    return state.Gamepad.bAnalogButtons[XBOX_BUTTON_A]
        >= XBOX_ANALOG_BUTTON_THRESHOLD;
}

static int black_movie_identity(uint32_t movie_va, BlackMovieIdentity *identity)
{
    uint32_t main;
    uint64_t manager64;
    uint32_t manager;

    memset(identity, 0, sizeof(*identity));
    if (!black_movie_guest_span(BLACK_MOVIE_MANAGER_ROOT, 4u)
            || !black_movie_guest_span(movie_va, 0x68u))
        return 0;
    main = BLACK_MOVIE_GUEST32(BLACK_MOVIE_MANAGER_ROOT);
    if (!black_movie_guest_span(main, BLACK_MOVIE_MANAGER_BYTES))
        return 0;
    if ((uint64_t)main + BLACK_MOVIE_MAIN_SCENE > UINT32_MAX
            || !black_movie_guest_span(main + BLACK_MOVIE_MAIN_SCENE, 4u))
        return 0;
    manager64 = (uint64_t)main + BLACK_MOVIE_MANAGER_OFFSET;
    if (manager64 > UINT32_MAX)
        return 0;
    manager = (uint32_t)manager64;
    if (BLACK_MOVIE_GUEST32(manager) != movie_va)
        return 0;

    identity->main = main;
    identity->scene = BLACK_MOVIE_GUEST32(main + BLACK_MOVIE_MAIN_SCENE);
    identity->manager = manager;
    identity->movie = movie_va;
    identity->decoder = BLACK_MOVIE_GUEST32(movie_va + BLACK_MOVIE_DECODER);
    {
        unsigned i;
        for (i = 0; i < BLACK_MOVIE_PATH_BYTES; ++i)
            identity->path[i] = BLACK_MOVIE_GUEST8(
                manager + BLACK_MOVIE_PATH_OFFSET + i);
        for (i = 0; i < BLACK_MOVIE_STEM_BYTES; ++i)
            identity->stem[i] = BLACK_MOVIE_GUEST8(
                manager + BLACK_MOVIE_STEM_OFFSET + i);
    }
    return 1;
}

static int black_movie_startup_stem(uint32_t manager)
{
    static const char expected[] = "lo_n_us";
    unsigned i;

    for (i = 0; i < BLACK_MOVIE_STEM_BYTES; ++i) {
        uint8_t ch = BLACK_MOVIE_GUEST8(manager + BLACK_MOVIE_STEM_OFFSET + i);
        unsigned char folded;
        if (i >= sizeof(expected) - 1u)
            return ch == 0;
        if (!ch)
            return 0;
        folded = ch >= 'A' && ch <= 'Z' ? (unsigned char)(ch + ('a' - 'A')) : ch;
        if (folded != (unsigned char)expected[i])
            return 0;
    }
    return 0; /* A full, unterminated stem is an unknown layout. */
}

static int black_movie_playing_nonlooping(const BlackMovieIdentity *identity)
{
    const uint32_t manager = identity->manager;
    const uint32_t movie = identity->movie;

    if (!identity->decoder
            || !black_movie_guest_span(identity->decoder, 4u)
            || BLACK_MOVIE_GUEST8(manager + BLACK_MOVIE_STOP_PENDING)
            || BLACK_MOVIE_GUEST8(manager + BLACK_MOVIE_REPLACE_PENDING)
            || (BLACK_MOVIE_GUEST32(manager + BLACK_MOVIE_LOOP_FLAGS) & 1u)
            || BLACK_MOVIE_GUEST8(movie + BLACK_MOVIE_OPEN_FAILED)
            || BLACK_MOVIE_GUEST8(movie + BLACK_MOVIE_ENDED)
            || BLACK_MOVIE_GUEST32(manager + BLACK_MOVIE_STATE)
                != BLACK_MOVIE_PLAYING
            || BLACK_MOVIE_GUEST32(movie + BLACK_MOVIE_OPEN_STATE)
                != BLACK_MOVIE_PLAYING)
        return 0;

    return 1;
}

static int black_movie_same_identity(const BlackMovieIdentity *expected)
{
    BlackMovieIdentity current;

    if (!black_movie_identity(expected->movie, &current))
        return 0;
    return memcmp(&current, expected, sizeof(current)) == 0;
}

static int black_movie_environment_allows(const BlackMovieIdentity *identity)
{
    return s_skip_all || (s_skip_startup
        && black_movie_startup_stem(identity->manager));
}

static int black_movie_mark_ended(const BlackMovieIdentity *identity,
                                  int require_environment)
{
    volatile uint8_t *movie;

#ifdef BLACK_MOVIE_SKIP_TESTING
    if (s_test_before_commit_hook) {
        void (*hook)(void) = s_test_before_commit_hook;
        s_test_before_commit_hook = NULL;
        hook();
    }
#endif

    /* Re-read the root, manager, movie, decoder, and eligibility fields just
     * before marking EOF. A request or object replacement during this call
     * leaves completion and teardown to the generated pump. */
    if (!black_movie_same_identity(identity)
            || !black_movie_playing_nonlooping(identity)
            || (require_environment
                && !black_movie_environment_allows(identity)))
        return 0;

    movie = (volatile uint8_t *)((uintptr_t)g_xbox_mem_offset + identity->movie);
    movie[BLACK_MOVIE_ENDED] = 1;
    return 1;
}

static int black_movie_input_skip(uint32_t movie_va)
{
    BlackMovieIdentity identity;
    int a_down;
    uint64_t now_ns;

    if (!black_movie_identity(movie_va, &identity)
            || !black_movie_playing_nonlooping(&identity)) {
        black_movie_hold_reset();
        return 0;
    }

    a_down = black_movie_xr_a_down();
    if (a_down < 0) {
        /* Disconnection and XR focus loss require a new observed release. */
        black_movie_hold_reset();
        return 0;
    }

    if (!s_hold.identity_valid
            || memcmp(&s_hold.identity, &identity, sizeof(identity)) != 0) {
        black_movie_hold_reset();
        s_hold.identity = identity;
        s_hold.identity_valid = 1;
    }

    if (!a_down) {
        s_hold.armed = 1;
        s_hold.holding = 0;
        s_hold.started_ns = 0;
        return 0;
    }
    if (!s_hold.armed)
        return 0;
    if (!black_movie_now_ns(&now_ns)) {
        black_movie_hold_reset();
        return 0;
    }
    if (!s_hold.holding) {
        s_hold.started_ns = now_ns;
        s_hold.holding = 1;
        return 0;
    }
    if (now_ns < s_hold.started_ns
            || now_ns - s_hold.started_ns < BLACK_MOVIE_SKIP_HOLD_NS)
        return 0;

    if (!black_movie_mark_ended(&identity, 0))
        return 0;
    black_movie_hold_reset();
    return 1;
}

static void black_movie_hold_reconcile_after_generated(uint32_t movie_va)
{
    BlackMovieIdentity identity;

    if (!s_hold.identity_valid)
        return;
    if (!black_movie_identity(movie_va, &identity)
            || !black_movie_playing_nonlooping(&identity)
            || memcmp(&s_hold.identity, &identity, sizeof(identity)) != 0)
        black_movie_hold_reset();
}

void sub_000C4570(void)
{
    uint32_t movie_va = g_esi;
    BlackMovieIdentity identity;

    black_movie_read_env();
    if ((s_skip_all || s_skip_startup)
            && black_movie_identity(movie_va, &identity)
            && black_movie_playing_nonlooping(&identity)
            && black_movie_environment_allows(&identity)
            && black_movie_mark_ended(&identity, 1)) {
        black_movie_hold_reset();
        g_esp += 4u; /* Plain RET consumes the guest return address. */
        return;
    }
    if (black_movie_input_skip(movie_va)) {
        g_esp += 4u;
        return;
    }
    sub_000C4570_gen();
    /* The generated pump may itself finish or replace the movie. Discard the
     * prior hold when that happened, without polling input or touching its
     * register/stack effects. */
    black_movie_hold_reconcile_after_generated(movie_va);
}

#ifdef BLACK_MOVIE_SKIP_TESTING
void black_movie_skip_test_reset(void)
{
    s_skip_all = -1;
    s_skip_startup = -1;
    s_test_now_ns = 0;
    black_movie_hold_reset();
    s_test_before_commit_hook = NULL;
}

void black_movie_skip_test_set_before_commit_hook(void (*hook)(void))
{
    s_test_before_commit_hook = hook;
}

void black_movie_skip_test_set_now_ns(uint64_t now_ns)
{
    s_test_now_ns = now_ns;
}
#endif
