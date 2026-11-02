/* BLACK title-owned hand aiming. The frame/flip bridge pairs the guest's
 * optional transforms with the exact XR pose subsequently used for replay. */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <fenv.h>
#include <stdio.h>
#include <inttypes.h>
#include "aim_math.h"
#include "recomp_types.h"
#include "nv2a_vk_hand.h"

extern void *xbox_GetMemoryBase(void);
extern size_t xbox_GetMappedSize(void);
extern void *xbox_GetPhysicalMemoryBase(void);

static _Thread_local Nv2aHandSample hand_frame;
static _Thread_local int hand_frame_valid;
static _Thread_local uint32_t hand_player, hand_scene, hand_owner, hand_weapon, hand_descriptor;
static _Thread_local int hand_drawing, hand_calibrated;
static _Thread_local float hand_pivot[3], hand_shot_world[16], hand_shot_camera[16];
static _Thread_local uint64_t hand_generation, hand_shot_generation;
static _Thread_local Nv2aHandRay hand_ray;
static _Thread_local int hand_rendered;
static _Thread_local int hand_epoch_valid;
/* Opt-in live-path evidence, aggregated across 120 title render iterations.
 * Counts include failed guards: a valid pose alone is not proof of a weapon
 * transform. Never change game state or call XR from these diagnostics. */
static _Thread_local struct {
    unsigned frames, pose, calibrated, owners, scopes, uploads, applied;
    unsigned camera, identity, matrix, shots, resets;
    float low[3], high[3], qlow[4], qhigh[4];
    unsigned samples, lines;
} hand_diag;

static int hand_enabled(void)
{
    static int enabled = -1;
    if (enabled < 0) {
        const char *e = getenv("RECOMP_BLACK_HAND_AIM");
        enabled = e && !strcmp(e, "1");
    }
    return enabled;
}

static int hand_trace(void)
{
    static int enabled=-1;
    if (enabled<0) { const char *e=getenv("RECOMP_BLACK_AIM_TRACE");enabled=e && !strcmp(e,"1"); }
    return enabled;
}

static int hand_span(uint32_t address, uint32_t bytes)
{
    uint64_t end = (uint64_t)address + bytes;
    return (address >= 0x10000u && xbox_GetMemoryBase() && end <= xbox_GetMappedSize()) ||
        (address >= 0x80000000u && end <= UINT64_C(0x84000000) && xbox_GetPhysicalMemoryBase());
}

static void hand_trace_frame(void)
{
    if (!hand_trace() || hand_diag.lines>=240) return;
    ++hand_diag.frames;
    hand_diag.pose += hand_frame_valid != 0;
    hand_diag.calibrated += hand_calibrated != 0;
    if (hand_frame_valid) {
        for (int i=0;i<3;++i) {
            float x=hand_frame.aim_pos[i];
            if (!hand_diag.samples || x<hand_diag.low[i]) hand_diag.low[i]=x;
            if (!hand_diag.samples || x>hand_diag.high[i]) hand_diag.high[i]=x;
        }
        for (int i=0;i<4;++i) {
            float x=hand_frame.aim_quat[i];
            if (!hand_diag.samples || x<hand_diag.qlow[i]) hand_diag.qlow[i]=x;
            if (!hand_diag.samples || x>hand_diag.qhigh[i]) hand_diag.qhigh[i]=x;
        }
        ++hand_diag.samples;
    }
    if (hand_diag.frames<120) return;
    uint32_t active=hand_span(hand_player,0x2A0) ? MEM32(hand_player+0x29C):0;
    uint32_t desc=hand_span(active,0xF8) ? MEM32(active+0xF4):0;
    fprintf(stderr,"[BLACK hand-live] frames=%u pose=%u calibrated=%u owner=%u scope=%u uploads=%u applied=%u reject-camera=%u reject-identity=%u reject-matrix=%u resets=%u shots=%u player=%08x weapon=%08x/%08x descriptor=%08x/%08x epoch=%" PRIu64 " synthetic=%d aim=(%.5g,%.5g,%.5g) q=(%.5g,%.5g,%.5g,%.5g) pos-range=(%.5g,%.5g,%.5g) q-range=(%.5g,%.5g,%.5g,%.5g)\n",
        hand_diag.frames,hand_diag.pose,hand_diag.calibrated,hand_diag.owners,hand_diag.scopes,hand_diag.uploads,hand_diag.applied,
        hand_diag.camera,hand_diag.identity,hand_diag.matrix,hand_diag.resets,hand_diag.shots,
        hand_player,active,hand_weapon,desc,hand_descriptor,hand_frame.sequence,hand_frame.synthetic,
        (double)hand_frame.aim_pos[0],(double)hand_frame.aim_pos[1],(double)hand_frame.aim_pos[2],
        (double)hand_frame.aim_quat[0],(double)hand_frame.aim_quat[1],(double)hand_frame.aim_quat[2],(double)hand_frame.aim_quat[3],
        (double)(hand_diag.high[0]-hand_diag.low[0]),(double)(hand_diag.high[1]-hand_diag.low[1]),(double)(hand_diag.high[2]-hand_diag.low[2]),
        (double)(hand_diag.qhigh[0]-hand_diag.qlow[0]),(double)(hand_diag.qhigh[1]-hand_diag.qlow[1]),(double)(hand_diag.qhigh[2]-hand_diag.qlow[2]),(double)(hand_diag.qhigh[3]-hand_diag.qlow[3]));
    unsigned lines=hand_diag.lines+1;
    memset(&hand_diag,0,sizeof hand_diag);hand_diag.lines=lines;
}

void black_hand_frame_begin(uint32_t main)
{
    hand_frame_valid = 0;
    hand_epoch_valid = 0;
    hand_rendered = 0;
    ++hand_generation;
    if (!hand_enabled()) return;
    fenv_t saved;
    fegetenv(&saved);
    fesetenv(FE_DFL_ENV);
    uint32_t core = hand_span(0x2D45D4, 4) ? MEM32(0x2D45D4) : 0;
    if (hand_span(main, 0x21088) && MEM32(main + 0x21084) == 0 &&
        hand_span(core, 0x400)) {
        uint32_t scene = MEM32(main + 0x21070);
        if (hand_player != core + 0x30 || hand_scene != scene) hand_calibrated = 0;
        hand_player = core + 0x30;
        hand_scene = scene;
        uint32_t weapon = MEM32(hand_player+0x29C);
        if (hand_calibrated && (weapon != hand_weapon || !hand_span(weapon,0xF8) ||
            MEM32(weapon+0xF4) != hand_descriptor)) {
            hand_calibrated = 0;
            if (hand_trace()) ++hand_diag.resets;
        }
        hand_frame_valid = nv2a_vk_hand_epoch_begin(&hand_frame);
        hand_epoch_valid = hand_frame_valid;
    } else {
        hand_player = hand_scene = 0;
        hand_calibrated = 0;
        /* Release the preceding producer reference on world/menu transition. */
        nv2a_vk_hand_epoch_begin(NULL);
    }
    hand_trace_frame();
    fesetenv(&saved);
}

void black_hand_flip_tag(uint32_t address)
{
    if (hand_enabled()) nv2a_vk_hand_epoch_tag_ray(address,
        hand_epoch_valid && hand_frame_valid && hand_rendered ? &hand_ray:NULL);
}

static uint32_t hand_renderer(void)
{
    uint32_t renderer = hand_span(0x2D67F4,4) ? MEM32(0x2D67F4) : 0;
    if (!hand_span(renderer,0xD594) || MEM32(renderer+0xD590) != renderer+0xD450) return 0;
    return renderer;
}
static void hand_read(float *out, uint32_t address, int count)
{
    for (int i=0;i<count;++i) out[i]=MEMF(address+4*i);
}
static void hand_write(const float *in, uint32_t address, int count)
{
    for (int i=0;i<count;++i) MEMF(address+4*i)=in[i];
}

/* D2F40 writes frame+10 then 2F700 only marks its hierarchy dirty; the LTM
 * at +50 is synchronized later by 2F760/3A2A0. For an unparented camera the
 * current modelling matrix is already world space. Reject parented cameras
 * rather than reading stale LTM or invoking extra guest update work. */
static int hand_world_view(float view[16])
{
    uint32_t renderer=hand_span(0x2D67F4,4) ? MEM32(0x2D67F4):0;
    if (!hand_span(renderer,0xD4AC)) return 0;
    uint32_t rw=MEM32(renderer+0xD450+0x58);
    if (!hand_span(rw,8)) return 0;
    uint32_t frame=MEM32(rw+4);
    if (!hand_span(frame,0x50) || MEM32(frame+4)) return 0;
    float modelling[16];hand_read(modelling,frame+0x10,16);
    return black_aim_world_view(view,modelling);
}

/* Exact 16B1E0 pre-spin/scale player flash transform: actor+328, model+44
 * bone 1. Read the same translation before any trigger is pressed. This is
 * a visual muzzle calibration, not an invented skeleton grip offset. */
static int hand_rest_muzzle(const float view[16])
{
    if (!hand_span(hand_player,0x32C)) return 0;
    uint32_t weapon=MEM32(hand_player+0x29C), model=MEM32(hand_player+0x328);
    if (!hand_span(weapon,0xF8) || MEM32(weapon+0xF0)!=hand_player || !hand_span(model,0x54)) return 0;
    uint32_t descriptor=MEM32(weapon+0xF4), info=MEM32(model+0x50), bones=MEM32(model+0x44);
    if (!hand_span(descriptor,8) || MEM32(descriptor+4)!=weapon ||
        !hand_span(info,0x50) || (int32_t)MEM32(info+0x4C)<0 || !hand_span(bones,0x80)) return 0;
    float muzzle[3],pivot[3];hand_read(muzzle,bones+0x70,3);
    black_aim_point(pivot,muzzle,view,0);
    float distance=0.f;
    for (int i=0;i<3;++i) { if (!isfinite(pivot[i])) return 0;distance+=pivot[i]*pivot[i]; }
    if (!isfinite(distance) || !(hand_frame.units_per_metre>0.f) ||
        distance>9.f*hand_frame.units_per_metre*hand_frame.units_per_metre) return 0;
    if (!hand_calibrated)
        fprintf(stderr,"[BLACK hand] visual muzzle acquired before trigger; player=%08x model=%08x bone=%08x pivot=(%.5g,%.5g,%.5g) epoch=%" PRIu64 " synthetic=%d\n",
            hand_player,model,bones+0x40,(double)pivot[0],(double)pivot[1],(double)pivot[2],hand_frame.sequence,hand_frame.synthetic);
    memcpy(hand_pivot,pivot,sizeof pivot);hand_weapon=weapon;hand_descriptor=descriptor;hand_calibrated=1;
    return 1;
}

/* Express the actually corrected barrel centerline in the same anchor as
 * this render's eyes. This includes a shot's intervening-camera compensation.
 * Reserve/finalize metadata before writing any guest shot/upload. */
static int hand_prepare_ray(const float view[16], const float world[16])
{
    float camera[16],muzzle[3],forward[3],point[3],direction[3];
    if (!black_aim_inverse_view(camera,view) || !(hand_frame.units_per_metre>0.f)) return 0;
    black_aim_point(muzzle,hand_pivot,camera,0);
    for (int i=0;i<3;++i) forward[i]=camera[8+i];
    black_aim_point(point,muzzle,world,0);black_aim_point(point,point,view,0);
    black_aim_point(direction,forward,world,1);black_aim_point(direction,direction,view,1);
    Nv2aHandRay ray;
    float norm=0.f;
    for (int i=0;i<3;++i) {
        ray.origin[i]=point[i]/hand_frame.units_per_metre*(i==2 ? -1.f:1.f);
        ray.direction[i]=direction[i]*(i==2 ? -1.f:1.f);
        if (!isfinite(ray.origin[i]) || !isfinite(ray.direction[i])) return 0;
        norm+=ray.direction[i]*ray.direction[i];
    }
    if (!isfinite(norm) || norm<.99f || norm>1.01f) return 0;
    for (int i=0;i<3;++i) ray.direction[i]/=sqrtf(norm);
    if (!nv2a_vk_hand_epoch_prepare_ray(&ray)) return 0;
    hand_ray=ray;
    return 1;
}

/* A bounded opt-in guard trace distinguishes missing pose, wrong owner and
 * the update-phase camera state. Never relax a guard based on assumptions. */
static void hand_reject(const char *reason, uint32_t descriptor, uint32_t state)
{
    static unsigned count;
    if (!hand_trace() || count>=8 || !hand_span(state,0xF4)) return;
    uint32_t core=hand_span(0x2D45D4,4) ? MEM32(0x2D45D4):0;
    uint32_t owner=MEM32(state+0xF0);
    if (!core || owner!=core+0x30) return;
    ++count;
    fenv_t saved;fegetenv(&saved);fesetenv(FE_DFL_ENV);
    uint32_t renderer=hand_span(0x2D67F4,4) ? MEM32(0x2D67F4):0;
    int have=hand_span(renderer,0xD594);
    fprintf(stderr,"[BLACK hand-guard] reason=%s frame=%d player=%08x owner=%08x desc=%08x state=%08x epoch=%" PRIu64 " synthetic=%d renderer=%08x current=%08x main=%08x",
        reason,hand_frame_valid,hand_player,owner,descriptor,state,hand_frame.sequence,hand_frame.synthetic,
        renderer,have ? MEM32(renderer+0xD590):0,renderer+0xD450);
    if (have) {
        fputs(" view=(",stderr);
        for(int i=0;i<16;++i)fprintf(stderr,"%s%.7g",i ? ",":"",(double)MEMF(renderer+0xCF70+4*i));
        fputc(')',stderr);
    }
    fputc('\n',stderr);fesetenv(&saved);
}

/* Original spread is already calculated. Only the current local player's
 * stack ray is changed; all original collision/damage/AI paths remain intact. */
void black_hand_ray(uint32_t descriptor, uint32_t stack)
{
    if (!hand_span(descriptor,8) || !hand_span(stack,0x110)) return;
    uint32_t state = MEM32(descriptor+4);
    if (!hand_frame_valid) { hand_reject("inactive",descriptor,state);return; }
    if (!hand_span(state,0xF4) || MEM32(state+0xF0) != hand_player) {
        hand_reject("owner",descriptor,state);return;
    }
    fenv_t saved;
    fegetenv(&saved); fesetenv(FE_DFL_ENV);
    float view[16], camera[16], world[16], muzzle[3], rest_muzzle[3], direction[3], output[3], pivot[3];
    if (!hand_world_view(view)) { hand_reject("world-camera",descriptor,state);hand_frame_valid=0;goto done; }
    hand_read(muzzle,stack+0x100,3);
    hand_read(direction,stack+0x40,3);
    for (int i=0;i<3;++i) if (!isfinite(direction[i])) { hand_reject("direction",descriptor,state);hand_frame_valid=0;goto done; }
    if (!black_aim_inverse_view(camera,view)) { hand_frame_valid=0;goto done; }
    if (!hand_calibrated) hand_rest_muzzle(view);
    if (hand_calibrated) black_aim_point(rest_muzzle,hand_pivot,camera,0);
    else memcpy(rest_muzzle,muzzle,sizeof rest_muzzle);
    if (!black_aim_muzzle_delta(world,view,rest_muzzle,hand_frame.aim_quat,
                               hand_frame.aim_pos,hand_frame.units_per_metre)) {
        hand_reject("matrix",descriptor,state);hand_frame_valid=0;goto done;
    }
    black_aim_point(pivot,rest_muzzle,view,0);
    memcpy(hand_pivot,pivot,sizeof pivot);
    if (!hand_prepare_ray(view,world)) { hand_frame_valid=0;hand_rendered=0;goto done; }
    float rotated[3];
    black_aim_point(output,rest_muzzle,world,0);
    black_aim_point(rotated,direction,world,1);
    for (int i=0;i<3;++i) if (!isfinite(output[i]) || !isfinite(rotated[i])) {
        hand_reject("nonfinite",descriptor,state);hand_frame_valid=0;goto done;
    }
    hand_write(output,stack+0x30,3); /* actual collision origin at the barrel */
    hand_write(output,stack+0x100,3); /* original tracer/flash origin */
    hand_write(rotated,stack+0x40,3); /* rotate spread, never replace RNG */
    hand_weapon=state;
    hand_descriptor=descriptor;
    memcpy(hand_pivot,pivot,sizeof pivot);
    memcpy(hand_shot_world,world,sizeof world);
    memcpy(hand_shot_camera,camera,sizeof camera);
    hand_shot_generation=hand_generation;
    if (!hand_calibrated)
        fprintf(stderr,"[BLACK hand] muzzle calibration acquired from local shot; pivot=(%.5g,%.5g,%.5g) units, epoch=%" PRIu64 " synthetic=%d\n",
                (double)pivot[0],(double)pivot[1],(double)pivot[2],hand_frame.sequence,hand_frame.synthetic);
    hand_calibrated=1;
    if (hand_trace()) ++hand_diag.shots;
    static unsigned traced;
    if (hand_trace() && traced++<48) {
        fprintf(stderr,"[BLACK hand-shot] epoch=%" PRIu64 " generation=%" PRIu64 " synthetic=%d origin=(%.5g,%.5g,%.5g) dir=(%.5g,%.5g,%.5g)\n",
            hand_frame.sequence,hand_generation,hand_frame.synthetic,(double)MEMF(stack+0x30),(double)MEMF(stack+0x34),(double)MEMF(stack+0x38),
            (double)MEMF(stack+0x40),(double)MEMF(stack+0x44),(double)MEMF(stack+0x48));
        if (traced<=8) {
            fprintf(stderr,"[BLACK hand-shot-context] epoch=%" PRIu64 " aim=(%.7g,%.7g,%.7g) q=(%.7g,%.7g,%.7g,%.7g) units=%.7g input-origin=(%.7g,%.7g,%.7g) input-dir=(%.7g,%.7g,%.7g) view=(",
                hand_frame.sequence,(double)hand_frame.aim_pos[0],(double)hand_frame.aim_pos[1],(double)hand_frame.aim_pos[2],
                (double)hand_frame.aim_quat[0],(double)hand_frame.aim_quat[1],(double)hand_frame.aim_quat[2],(double)hand_frame.aim_quat[3],
                (double)hand_frame.units_per_metre,(double)muzzle[0],(double)muzzle[1],(double)muzzle[2],
                (double)direction[0],(double)direction[1],(double)direction[2]);
            for (int i=0;i<16;++i) fprintf(stderr,"%s%.7g",i ? ",":"",(double)view[i]);
            fputs(")\n",stderr);
        }
    }
done:
    fesetenv(&saved);
}

static int hand_render_delta(float world[16], const float view[16])
{
    if (!hand_frame_valid || !hand_calibrated) return 0;
    if (!hand_span(hand_player,0x2A0) || MEM32(hand_player+0x29C)!=hand_weapon ||
        !hand_span(hand_weapon,0xF8) || MEM32(hand_weapon+0xF4)!=hand_descriptor) {
        hand_calibrated=0;
        if (hand_trace()) ++hand_diag.identity;
        return 0;
    }
    if (hand_shot_generation == hand_generation) {
        /* A camera update between the real shot and mesh submission must not
         * shift the visible barrel away from that shot's world-space pose. */
        float temp[16];
        black_aim_mul(temp,view,hand_shot_camera);
        black_aim_mul(world,temp,hand_shot_world);
        return 1;
    }
    float camera[16], muzzle[3];
    if (!black_aim_inverse_view(camera,view)) return 0;
    black_aim_point(muzzle,hand_pivot,camera,0);
    return black_aim_muzzle_delta(world,view,muzzle,hand_frame.aim_quat,
                                 hand_frame.aim_pos,hand_frame.units_per_metre);
}

void black_hand_owner(uint32_t actor) {
    hand_owner=actor;
    if (hand_trace() && actor && actor==hand_player) ++hand_diag.owners;
}
uint32_t black_hand_draw_begin(uint32_t material)
{
    uint32_t previous=(uint32_t)hand_drawing;
    hand_drawing=hand_owner && hand_owner==hand_player && material==hand_owner+0x2C8;
    if (hand_trace() && hand_drawing) ++hand_diag.scopes;
    return previous;
}
void black_hand_draw_end(uint32_t previous) { hand_drawing=(int)previous; }

/* The 16F610 upload is the transpose of M*VP, with VP independently retained
 * at object+F0. Reconstruct M using that proven producer, correct it rigidly,
 * and modify only the temporary upload. Never retain a corrected game matrix. */
void black_hand_constants(uint32_t object, uint32_t upload)
{
    if (hand_trace() && hand_drawing) ++hand_diag.uploads;
    if (!hand_drawing || !hand_frame_valid ||
        !hand_span(object,0x170) || !hand_span(upload,64)) return;
    if (!hand_renderer()) { if (hand_trace()) ++hand_diag.camera;return; }
    fenv_t saved;
    fegetenv(&saved); fesetenv(FE_DFL_ENV);
    float view[16], vp[16], inverse[16], mvp[16], model[16], world[16], result[16];
    hand_read(view,object+0x70,16); hand_read(vp,object+0xF0,16);
    if (hand_shot_generation!=hand_generation) hand_rest_muzzle(view);
    if (!hand_render_delta(world,view) || !black_aim_inverse(inverse,vp)) {
        if (hand_trace()) ++hand_diag.matrix;
        goto done;
    }
    if (!hand_prepare_ray(view,world)) { hand_frame_valid=0;hand_rendered=0;goto done; }
    for (int r=0;r<4;++r) for (int c=0;c<4;++c) mvp[4*r+c]=MEMF(upload+4*(4*c+r));
    black_aim_mul(model,mvp,inverse);
    black_aim_mul(result,model,world); black_aim_mul(result,result,vp);
    for (int i=0;i<16;++i) if (!isfinite(result[i])) goto done;
    for (int r=0;r<4;++r) for (int c=0;c<4;++c) MEMF(upload+4*(4*c+r))=result[4*r+c];
    if (hand_trace()) ++hand_diag.applied;
    hand_rendered=1;
done:
    fesetenv(&saved);
}

/* D4A50 local affine copy immediately before M*VP; exact flash caller only. */
void black_hand_muzzle(uint32_t affine, uint32_t caller)
{
    if (caller!=0x0016B49E || hand_owner!=hand_player || !hand_player ||
        !hand_frame_valid || !hand_calibrated || !hand_span(affine,64)) return;
    uint32_t renderer=hand_renderer();
    if (!renderer) return;
    fenv_t saved;
    fegetenv(&saved); fesetenv(FE_DFL_ENV);
    float view[16], world[16], model[16], result[16];
    hand_read(view,renderer+0xCF70,16); hand_read(model,affine,16);
    if (!hand_render_delta(world,view)) goto done;
    black_aim_mul(result,model,world);
    for (int i=0;i<16;++i) if (!isfinite(result[i])) goto done;
    hand_write(result,affine,16);
done:
    fesetenv(&saved);
}
