/* Bounded, read-only provenance probe for BLACK's actual firing ray.
 * Never performs a collision query or changes guest memory/registers. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fenv.h>
#include <inttypes.h>
#include "recomp_types.h"
#include "nv2a_vk_hand.h"

extern void *xbox_GetMemoryBase(void);
extern size_t xbox_GetMappedSize(void);
extern void *xbox_GetPhysicalMemoryBase(void);

static int span(uint32_t address, uint32_t bytes)
{
    uint64_t end = (uint64_t)address + bytes;
    return (address >= 0x10000u && xbox_GetMemoryBase() && end <= xbox_GetMappedSize()) ||
        (address >= 0x80000000u && end <= UINT64_C(0x84000000) && xbox_GetPhysicalMemoryBase());
}

static uint32_t read32(uint32_t address)
{
    return span(address, 4) ? MEM32(address) : 0;
}

static void vector(const char *name, uint32_t address)
{
    if (span(address, 12))
        fprintf(stderr, " %s=(%.5g,%.5g,%.5g)", name,
                (double)MEMF(address), (double)MEMF(address+4), (double)MEMF(address+8));
}

static int probe_enabled(void)
{
    static int enabled = -1;
    if (enabled < 0) {
        const char *value = getenv("RECOMP_BLACK_AIM_TRACE");
        enabled = value && !strcmp(value, "1");
    }
    return enabled;
}

/* Same first-person owner/material-key provenance as the original PC
 * viewmodel hook. This scope records data only; it never changes a matrix. */
static _Thread_local uint32_t probe_owner;
static _Thread_local int probe_drawing;

void black_aim_probe_owner(uint32_t actor) { probe_owner = actor; }
uint32_t black_aim_probe_draw_begin(uint32_t material)
{
    uint32_t previous = (uint32_t)probe_drawing;
    probe_drawing = probe_owner && material == probe_owner + 0x2C8;
    return previous;
}
void black_aim_probe_draw_end(uint32_t previous) { probe_drawing = (int)previous; }

void black_aim_probe_matrix(uint32_t object)
{
    static unsigned count;
    fenv_t environment;
    fegetenv(&environment);
    if (!probe_drawing || !probe_enabled() || count >= 12 || !span(object, 0x230)) goto done;
    fesetenv(FE_DFL_ENV);
    fprintf(stderr, "[BLACK aim-matrix] n=%u owner=%08x object=%08x", ++count, probe_owner, object);
    const unsigned offsets[] = { 0x70, 0xB0, 0xF0, 0x130, 0x1F0 };
    const char *names[] = { "view", "projection", "vp", "mvp", "model" };
    for (unsigned m = 0; m < 5; ++m) {
        fprintf(stderr, " %s=(", names[m]);
        for (unsigned j = 0; j < 16; ++j)
            fprintf(stderr, "%s%.7g", j ? "," : "", (double)MEMF(object+offsets[m]+4*j));
        fputc(')', stderr);
    }
    fputc('\n', stderr);
done:
    fesetenv(&environment);
}

/* stage 0: after original spread calculation, before origin + range * dir.
 * stage 1: after original world trace, before the original hit branch. The
 * callee returns with its arguments popped; both use the same ESP base. */
void black_aim_probe(uint32_t descriptor, uint32_t stack, uint32_t stage, uint32_t hit)
{
    static unsigned rays, results;
    fenv_t environment;
    fegetenv(&environment);
    if (!probe_enabled() || stage > 1 || !span(stack, 0x140)) goto done;
    fesetenv(FE_DFL_ENV);
    uint32_t state = read32(descriptor + 4), owner = state ? read32(state + 0xF0) : 0;
    uint32_t core = read32(0x2D45D4), player = core ? core + 0x30 : 0;
    /* NPCs fire before control reaches the player. They must never exhaust
     * the bounded local-player provenance budget. */
    if (!owner || owner != player || (stage ? results : rays) >= 48) goto done;
    unsigned n = stage ? ++results : ++rays;
    fprintf(stderr, "[BLACK aim-probe] stage=%s n=%u desc=%08x state=%08x owner=%08x player=%08x local=%d",
            stage ? "hit" : "ray", n, descriptor, state, owner, player, owner && owner == player);
    vector("origin", stack+0x30); vector("dir", stack+0x40); vector("muzzle", stack+0x100);
    if (stage) {
        fprintf(stderr, " hit=%u", hit & 255u);
        vector("end", stack+0xB0);
        if (hit & 255u) { vector("point", stack+0x70); vector("normal", stack+0x80); }
    } else {
        uint32_t renderer = read32(0x2D67F4), camera = renderer ? renderer + 0xD450 : 0;
        uint32_t rw = camera ? read32(camera+0x58) : 0, frame = rw ? read32(rw+4) : 0;
        fprintf(stderr, " camera=%08x frame=%08x range=%.5g", camera, frame, (double)MEMF(stack+0x1C));
        if (frame && span(frame, 0x90)) {
            vector("right", frame+0x50); vector("up", frame+0x60);
            vector("at", frame+0x70); vector("camera-pos", frame+0x80);
        }
        Nv2aHandSample hand;
        int tracked = nv2a_vk_hand_sample(&hand);
        fprintf(stderr, " tracked=%d", tracked);
        if (tracked) fprintf(stderr, " hand=%d seq=%" PRIu64 " predicted=%" PRIu64
            " units=%.5g aim=(%.5g,%.5g,%.5g) aq=(%.5g,%.5g,%.5g,%.5g) grip=(%.5g,%.5g,%.5g)",
            hand.hand, hand.sequence, hand.predicted_time, (double)hand.units_per_metre,
            (double)hand.aim_pos[0], (double)hand.aim_pos[1], (double)hand.aim_pos[2],
            (double)hand.aim_quat[0], (double)hand.aim_quat[1], (double)hand.aim_quat[2], (double)hand.aim_quat[3],
            (double)hand.grip_pos[0], (double)hand.grip_pos[1], (double)hand.grip_pos[2]);
    }
    fputc('\n', stderr);
done:
    fesetenv(&environment);
}

/* Both firing arms join the exact ammo-decrement boundary in 1EEFD0.
 * Stage 1 observes cached-hit firing (1D9010); 2/3 bracket clip consumption.
 * 4/5 bracket the original scheduled cached query, never execute another one.
 * Keep a few unknown owners as evidence without letting AI exhaust locals. */
void black_aim_probe_state(uint32_t state, uint32_t stage)
{
    static struct {
        uint32_t owner, query_state, query_tick;
        uint64_t query_serial;
        unsigned count[6];
    } seen[16];
    static uint64_t serial;
    fenv_t environment;
    fegetenv(&environment);
    if (!probe_enabled() || stage < 1 || stage > 5 || !span(state,0x110)) goto done;
    uint32_t owner=read32(state+0xF0), core=read32(0x2D45D4), player=core ? core+0x30 : 0;
    unsigned slot=0;
    while (slot<16 && seen[slot].owner && seen[slot].owner!=owner) ++slot;
    if (!owner || slot==16) goto done;
    seen[slot].owner=owner;
    int local=owner==player;
    uint64_t event_serial = ++serial;
    uint32_t tick = read32(0x2F4368);
    if (stage == 5) {
        seen[slot].query_state = state;
        seen[slot].query_tick = tick;
        seen[slot].query_serial = event_serial;
    }
    if (seen[slot].count[stage] >= (local ? 48u : 4u)) goto done;
    ++seen[slot].count[stage];
    fesetenv(FE_DFL_ENV);
    uint32_t desc=read32(state+0xF4), stats=read32(read32(0x2D12CC));
    fprintf(stderr,"[BLACK aim-state] stage=%u tick=%u state=%08x owner=%08x player=%08x local=%d desc=%08x",
            stage,tick,state,owner,player,local,desc);
    fprintf(stderr," order=%" PRIu64 " query-state=%08x query-tick=%u query-order=%" PRIu64,
            event_serial,seen[slot].query_state,seen[slot].query_tick,seen[slot].query_serial);
    if (span(desc,0x1C)) fprintf(stderr," clip=%u total=%u",(unsigned)MEM16(desc+0x18),read32(desc+0x14));
    if (stats && span(stats,0x4C)) fprintf(stderr," shots=%u",read32(stats+0x48));
    fprintf(stderr," hits=%u",(unsigned)MEM8(state+0x100));
    vector("target",state+0x10);vector("hit1",state+0x40);vector("hit2",state+0x80);vector("muzzle",state+0xC0);
    if (span(owner,0x110)) { vector("head",owner+0x100);vector("forward",owner+0xF0); }
    fputc('\n',stderr);
done:
    fesetenv(&environment);
}
