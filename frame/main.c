/* Standalone Linux host for the pinned BLACK retail XBE. */
#define _POSIX_C_SOURCE 200809L

#include <openssl/evp.h>

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>

#include <xbox/xboxrecomp.h>
#include <xbox/recomp_regs.h>
#include "ac97.h"
#include "nv2a_vk.h"
#include "ohci.h"

#define BLACK_TITLE_ID       0x45410083u
#define BLACK_ENTRY_POINT    0x00025A3Fu
#define BLACK_XBE_SHA256     "df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6"
#define BLACK_APU_MMIO_BASE  0xFE800000u
#define BLACK_APU_MMIO_END   0xFE880000u
#define BLACK_PATH_LIMIT     259u

typedef void (*recomp_func_t)(void);

extern ptrdiff_t g_xbox_mem_offset;
extern MCPXAPUState *g_apu_state;
extern recomp_func_t recomp_lookup(uint32_t xbox_va);
extern int recomp_dispatch_init(void);
extern void xbox_gil_enter(void);
extern void xbox_gil_leave(void);
extern void xbox_gil_mark_main(void);

static uint8_t *s_xbe_data;
static int s_memory_ready;
static int s_kernel_ready;
static int s_background_runtime_may_be_active;
static int s_cleanup_registered;
static BlackAc97Model s_ac97;

/* The current runtime has no cooperative cancel entry for its guest, OHCI,
 * and renderer threads. Leave process signals at their OS defaults. Once APU
 * startup is attempted, process exit owns the shared runtime state because
 * those threads may still be using it. */

static void usage(const char *program)
{
    fprintf(stderr,
            "Usage: %s [--game-dir DIR] [--save-dir DIR]\n"
            "  BLACK_GAME_DIR / --game-dir: extracted retail disc directory\n"
            "  BLACK_SAVE_DIR / --save-dir: writable console data directory\n",
            program);
}

/* Default-off counterpart of the PC SIMLOG: sample existing guest timer
 * fields under the guest lock every five seconds, never write guest state.
 * This worker shares the process lifetime with the existing APU/OHCI workers. */
static int simlog_span(uint32_t va, uint32_t bytes)
{
    uint64_t end = (uint64_t)va + bytes;
    return (va >= 0x10000u && end <= xbox_GetMappedSize() && xbox_GetMemoryBase())
        || (va >= 0x80000000u && end <= 0x84000000ull && xbox_GetPhysicalMemoryBase());
}

static uint32_t simlog_u32(uint32_t va)
{
    uint32_t value;
    memcpy(&value, (const void *)((uintptr_t)g_xbox_mem_offset + va), sizeof value);
    return value;
}

static float simlog_float(uint32_t va)
{
    uint32_t bits = simlog_u32(va);
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static void *simlog_worker(void *unused)
{
    uint64_t last_ns = 0;
    uint32_t last_tick = 0, last_core = 0;
    float last_seconds = 0;
    (void)unused;
    for (;;) {
        struct timespec delay = { 5, 0 }, now;
        uint32_t core, main, tick = 0, state = UINT32_MAX, core_state = UINT32_MAX, active = 0;
        float seconds = 0, step = 0, dt = 0, main_seconds = 0;
        uint32_t object = 0, vtable = 0, callback4 = 0, callback8 = 0;
        uint64_t ns;
        int valid = 0;
        while (nanosleep(&delay, &delay) != 0 && errno == EINTR) { }
        xbox_gil_enter();
        clock_gettime(CLOCK_MONOTONIC, &now);
        ns = (uint64_t)now.tv_sec * 1000000000ull + (uint64_t)now.tv_nsec;
        core = simlog_u32(0x002D45D4u);
        main = simlog_u32(0x002D45F0u);
        if (simlog_span(core, 0x5AE4u)) {
            tick = simlog_u32(0x002F4368u);
            seconds = simlog_float(core + 0x20u);
            step = simlog_float(0x002F3A38u);
            dt = simlog_float(core + 0x1Cu);
            active = *(const uint8_t *)((uintptr_t)g_xbox_mem_offset + core + 0x28u);
            core_state = simlog_u32(core + 0x5AE0u);
            if (simlog_span(main, 0x21088u)) {
                state = simlog_u32(main + 0x21084u);
                main_seconds = simlog_float(main + 0x20140u);
                object = simlog_u32(main + 0x21070u);
                if (simlog_span(object, 4u)) {
                    vtable = simlog_u32(object);
                    if (simlog_span(vtable, 12u)) {
                        callback4 = simlog_u32(vtable + 4u);
                        callback8 = simlog_u32(vtable + 8u);
                    }
                }
            }
            valid = isfinite(seconds) && isfinite(step) && isfinite(dt);
        }
        xbox_gil_leave();
        if (!valid) { last_ns = 0; continue; }
        if (last_ns && last_core == core && ns > last_ns && tick >= last_tick && seconds >= last_seconds) {
            double wall = (double)(ns - last_ns) * 1e-9;
            fprintf(stderr, "[SIM] tick %u (+%u in %.3f s = %.2f/s) core %.3f s (+%.3f = %.3fx real) "
                    "global step %.6f core dt %.6f main %.3f state=%u core_state=%u active=%u "
                    "object=%08X vtable=%08X cb4=%08X cb8=%08X\n",
                    tick, tick - last_tick, wall, (tick - last_tick) / wall, seconds, seconds - last_seconds,
                    (seconds - last_seconds) / wall, step, dt, main_seconds, state, core_state, active, object, vtable, callback4, callback8);
        } else {
            fprintf(stderr, "[SIM] baseline/reset tick=%u core=0x%08X seconds=%.3f step=%.6f dt=%.6f state=%u active=%u\n",
                    tick, core, seconds, step, dt, state, active);
        }
        last_ns = ns; last_tick = tick; last_core = core; last_seconds = seconds;
    }
    return NULL;
}

static void start_simlog(void)
{
    const char *env = getenv("RECOMP_BLACK_SIMLOG");
    const char *gil = getenv("RECOMP_GIL");
    pthread_t thread;
    if (!env || !*env || *env == '0') return;
    if (gil && *gil == '0') {
        fprintf(stderr, "[SIM] disabled: coherent read-only samples require the guest lock\n");
        return;
    }
    if (pthread_create(&thread, NULL, simlog_worker, NULL) == 0) {
        pthread_detach(thread);
        fprintf(stderr, "[SIM] read-only guest timer sampling every 5 seconds (CLOCK_MONOTONIC)\n");
    } else fprintf(stderr, "[SIM] diagnostic thread unavailable\n");
}

static int default_save_dir(char *out, size_t capacity)
{
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    int length;

    if (xdg && xdg[0])
        length = snprintf(out, capacity, "%s/black-vr-frame", xdg);
    else
        length = snprintf(out, capacity, "%s/.local/share/black-vr-frame",
                          (home && home[0]) ? home : ".");
    if (length < 0 || (size_t)length >= capacity) {
        fprintf(stderr, "[FATAL] default save path is too long\n");
        return 0;
    }
    return 1;
}

static int resolve_dirs(int argc, char **argv, char *game_dir,
                        size_t game_capacity, char *save_dir,
                        size_t save_capacity)
{
    const char *game = getenv("BLACK_GAME_DIR");
    const char *save = getenv("BLACK_SAVE_DIR");
    char default_save[4096];
    int i;

    if (!game || !game[0])
        game = "game";
    if (!save || !save[0])
        save = NULL;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--game-dir") == 0 && i + 1 < argc) {
            game = argv[++i];
        } else if (strcmp(argv[i], "--save-dir") == 0 && i + 1 < argc) {
            save = argv[++i];
        } else {
            usage(argv[0]);
            return 0;
        }
    }

    if (!save) {
        if (!default_save_dir(default_save, sizeof(default_save)))
            return 0;
        save = default_save;
    }

    if (strlen(game) > BLACK_PATH_LIMIT || strlen(save) > BLACK_PATH_LIMIT) {
        fprintf(stderr, "[FATAL] game and save paths must be at most %u bytes\n",
                BLACK_PATH_LIMIT);
        return 0;
    }
    if (snprintf(game_dir, game_capacity, "%s", game) >= (int)game_capacity) {
        fprintf(stderr, "[FATAL] game directory path is too long\n");
        return 0;
    }
    if (snprintf(save_dir, save_capacity, "%s", save) >= (int)save_capacity) {
        fprintf(stderr, "[FATAL] save directory path is too long\n");
        return 0;
    }
    return 1;
}

static uint8_t *load_file(const char *path, size_t *out_size)
{
    FILE *file = fopen(path, "rb");
    long length;
    uint8_t *data;

    if (!file) {
        fprintf(stderr, "[FATAL] cannot open %s: %s\n", path, strerror(errno));
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) < 0
        || fseek(file, 0, SEEK_SET) != 0) {
        fprintf(stderr, "[FATAL] cannot size %s\n", path);
        fclose(file);
        return NULL;
    }
    data = malloc((size_t)length ? (size_t)length : 1u);
    if (!data) {
        fprintf(stderr, "[FATAL] out of memory loading %s\n", path);
        fclose(file);
        return NULL;
    }
    if (fread(data, 1, (size_t)length, file) != (size_t)length) {
        fprintf(stderr, "[FATAL] short read from %s\n", path);
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return data;
}

static int validate_xbe(const uint8_t *data, size_t size)
{
    uint8_t digest[EVP_MAX_MD_SIZE];
    unsigned int digest_size = 0;
    char hex[EVP_MAX_MD_SIZE * 2 + 1];
    uint32_t base, cert_va, entry, title_id;
    size_t cert_offset;
    unsigned i;

    if (size < 0x12Cu || memcmp(data, "XBEH", 4) != 0) {
        fprintf(stderr, "[BOOT] input is not a complete retail XBE\n");
        return 0;
    }
    base = (uint32_t)data[0x104] | (uint32_t)data[0x105] << 8
         | (uint32_t)data[0x106] << 16 | (uint32_t)data[0x107] << 24;
    cert_va = (uint32_t)data[0x118] | (uint32_t)data[0x119] << 8
            | (uint32_t)data[0x11A] << 16 | (uint32_t)data[0x11B] << 24;
    entry = ((uint32_t)data[0x128] | (uint32_t)data[0x129] << 8
           | (uint32_t)data[0x12A] << 16 | (uint32_t)data[0x12B] << 24)
          ^ 0xA8FC57ABu;
    if (cert_va < base || (size_t)(cert_va - base) > size
        || size - (size_t)(cert_va - base) < 12u) {
        fprintf(stderr, "[BOOT] XBE certificate lies outside the executable\n");
        return 0;
    }
    cert_offset = (size_t)(cert_va - base);
    title_id = (uint32_t)data[cert_offset + 8u]
             | (uint32_t)data[cert_offset + 9u] << 8
             | (uint32_t)data[cert_offset + 10u] << 16
             | (uint32_t)data[cert_offset + 11u] << 24;
    if (title_id != BLACK_TITLE_ID || entry != BLACK_ENTRY_POINT) {
        fprintf(stderr, "[BOOT] wrong XBE: title 0x%08X entry 0x%08X; expected "
                        "0x%08X / 0x%08X\n",
                title_id, entry, BLACK_TITLE_ID, BLACK_ENTRY_POINT);
        return 0;
    }
    if (EVP_Digest(data, size, digest, &digest_size, EVP_sha256(), NULL) != 1
        || digest_size != 32u) {
        fprintf(stderr, "[BOOT] could not compute the XBE SHA-256\n");
        return 0;
    }
    for (i = 0; i < digest_size; i++)
        snprintf(hex + i * 2u, sizeof(hex) - i * 2u, "%02x", digest[i]);
    hex[64] = '\0';
    if (strcmp(hex, BLACK_XBE_SHA256) != 0) {
        fprintf(stderr, "[BOOT] XBE SHA-256 mismatch: got %s\n", hex);
        return 0;
    }
    fprintf(stderr, "[BOOT] verified BLACK title 0x%08X entry 0x%08X SHA-256 %s\n",
            title_id, entry, hex);
    return 1;
}

static uint32_t apu_mmio_read(void *opaque, uint32_t offset, unsigned size)
{
    return (uint32_t)mcpx_apu_mmio_read((MCPXAPUState *)opaque, offset, size);
}

static void apu_mmio_write(void *opaque, uint32_t offset, uint32_t value,
                           unsigned size)
{
    mcpx_apu_mmio_write((MCPXAPUState *)opaque, offset, value, size);
}

static void shutdown_runtime(void)
{
    if (s_background_runtime_may_be_active) {
        /* OHCI/APU/renderer worker threads have no complete stop-and-join
         * path yet. Do not unmap/free state they may still be using; returning
         * from main terminates this owned process and reclaims it all. */
        return;
    }
    if (s_kernel_ready) {
        xbox_kernel_shutdown();
        s_kernel_ready = 0;
    }
    if (g_apu_state) {
        mcpx_apu_shutdown(g_apu_state);
        g_apu_state = NULL;
    }
    if (s_memory_ready) {
        xbox_MemoryLayoutShutdown();
        s_memory_ready = 0;
    }
    free(s_xbe_data);
    s_xbe_data = NULL;
}

static int initialize_runtime(const char *game_dir, const char *save_dir,
                              size_t xbe_size)
{
    if (!xbox_MemoryLayoutInit(s_xbe_data, xbe_size)) {
        fprintf(stderr, "[FATAL] Xbox memory layout initialization failed\n");
        return 0;
    }
    s_memory_ready = 1;
    g_xbox_mem_offset = xbox_GetMemoryOffset();
    fprintf(stderr, "[BOOT] Xbox memory offset %+td\n", g_xbox_mem_offset);

    /* MemoryLayoutInit creates the plain MCPX backing page and sets the
     * codec-ready bit under RECOMP_AC97_READY=plain. Keep that page intact;
     * route guest AC97 accesses through the write-time RR reset model. */
    if (!black_ac97_init(
            &s_ac97,
            (uint8_t *)((uintptr_t)BLACK_AC97_MMIO_BASE
                        + (uintptr_t)g_xbox_mem_offset),
            BLACK_AC97_PAGE_SIZE)) {
        fprintf(stderr, "[FATAL] could not initialize AC97 MMIO backing page\n");
        return 0;
    }

    /* The DSOUND section is generated with MMIO accessors, so its accesses
     * reach the real APU model without host fault traps. */
    /* APU initialization can start worker threads before returning, including
     * on a partial failure. From this point onward the whole process owns
     * reclamation of the shared memory and runtime state. */
    s_background_runtime_may_be_active = 1;
    /* Match XBOX_APU_VECTOR in the original host; vector 6 is AC97. */
    g_apu_state = mcpx_apu_init_standalone((uint8_t *)xbox_GetMemoryBase());
    if (!g_apu_state) {
        fprintf(stderr, "[FATAL] MCPX APU initialization failed\n");
        return 0;
    }
    if (xbox_MmioRegister(BLACK_APU_MMIO_BASE, BLACK_APU_MMIO_END,
                          apu_mmio_read, apu_mmio_write, g_apu_state) != 0) {
        fprintf(stderr, "[FATAL] could not register BLACK APU MMIO window\n");
        return 0;
    }
    if (xbox_MmioRegister(BLACK_AC97_MMIO_BASE,
                          BLACK_AC97_MMIO_BASE + BLACK_AC97_PAGE_SIZE,
                          black_ac97_mmio_read, black_ac97_mmio_write,
                          &s_ac97) != 0) {
        fprintf(stderr, "[FATAL] could not register BLACK AC97 MMIO window\n");
        return 0;
    }

    xbox_InputInit();
    xbox_kernel_init();
    s_kernel_ready = 1;
    xbox_path_init(game_dir, save_dir);
    xbox_kernel_bridge_init();
    nv2a_vk_install();

    /* The retail XPP code polls both OHCI registers and USB input reports. */
    xbox_OhciInit();

    g_esp = XBOX_STACK_TOP;
    if (!recomp_dispatch_init())
        fprintf(stderr, "[BOOT] flat dispatch unavailable; using binary search\n");
    xbox_WatchdogStart();
    return 1;
}

int main(int argc, char **argv)
{
    char game_dir[4096];
    char save_dir[4096];
    char xbe_path[8192];
    const char *xbe_name;
    recomp_func_t entry;
    size_t xbe_size = 0;
    int rc = 1;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (!resolve_dirs(argc, argv, game_dir, sizeof(game_dir),
                      save_dir, sizeof(save_dir)))
        return 2;

    xbe_name = getenv("BLACK_XBE_NAME");
    if (!xbe_name || !xbe_name[0])
        xbe_name = "default.xbe";
    if (snprintf(xbe_path, sizeof(xbe_path), "%s/%s", game_dir, xbe_name)
        >= (int)sizeof(xbe_path)) {
        fprintf(stderr, "[FATAL] XBE path is too long\n");
        return 2;
    }

    /* XAPI maps root ports 3,4,1,2 to controller slots 0,1,2,3.
     * Put the first pad on zero-based root port 2 unless explicitly configured. */
    if (setenv("RECOMP_VBLANK", "1", 1) != 0
        || setenv("RECOMP_PB_EXEC", "1", 1) != 0
        || setenv("RECOMP_USB", "1", 1) != 0
        || setenv("RECOMP_USB_NDP", "4", 0) != 0
        || setenv("RECOMP_USB_PORT", "2", 0) != 0
        || setenv("RECOMP_AC97_READY", "plain", 1) != 0) {
        fprintf(stderr, "[FATAL] could not configure required host services: %s\n",
                strerror(errno));
        return 1;
    }

    fprintf(stderr, "=== BLACK (Xbox) native flat host ===\n");
    fprintf(stderr, "[BOOT] game data: %s\n[BOOT] saves: %s\n",
            game_dir, save_dir);
    s_xbe_data = load_file(xbe_path, &xbe_size);
    if (!s_xbe_data || !validate_xbe(s_xbe_data, xbe_size))
        goto done;

    if (atexit(shutdown_runtime) != 0) {
        fprintf(stderr, "[FATAL] could not register runtime cleanup\n");
        goto done;
    }
    s_cleanup_registered = 1;
    if (!initialize_runtime(game_dir, save_dir, xbe_size))
        goto done;

    entry = recomp_lookup(BLACK_ENTRY_POINT);
    if (!entry) {
        fprintf(stderr, "[FATAL] generated dispatch has no entry for 0x%08X\n",
                BLACK_ENTRY_POINT);
        goto done;
    }
    start_simlog();
    fprintf(stderr, "[BOOT] entering retail guest 0x%08X\n", BLACK_ENTRY_POINT);
    xbox_gil_mark_main();
    xbox_gil_enter();
    entry();
    xbox_gil_leave();
    fprintf(stderr, "[BOOT] retail guest returned\n");
    rc = 0;

done:
    if (s_cleanup_registered)
        shutdown_runtime();
    else {
        free(s_xbe_data);
        s_xbe_data = NULL;
    }
    return rc;
}
