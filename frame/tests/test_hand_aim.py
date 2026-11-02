"""Production hand hooks plus the actual private 16F610 temporary-upload ABI."""
from pathlib import Path
import os
import runpy
import subprocess
import sys
import tempfile

frame = Path(__file__).resolve().parents[1]
generated, runtime = (Path(x).resolve() for x in sys.argv[1:3])
hand = runpy.run_path(str(frame/'hand_patch.py'))
sim = runpy.run_path(str(frame/'sim_patch.py'))
for name in set(hand['SITES']) | set(hand['AIM_FUNCTIONS']) | {'0020F6A0'}:
    source = next(p.read_text() for p in generated.glob('recomp_*.c')
                  if f'void sub_{name}(void)\n{{' in p.read_text())
    if name == '0020F6A0': source = sim['patch_world_clock'](source)
    patched = hand['patch_function'](source,name)
    assert hand['patch_function'](patched,name) == patched
    if name == '0016F610':
        start=patched.index('void sub_0016F610(void)\n{')
        upload_body=patched[start:patched.index('\n/**',start)]
    if name in hand['SITES']:
        for header,param in hand['SITES'][name]:
            assert f'black_hand_flip_tag({param});\n    MMIO_WR32({header}, (0x40130));' in patched
    if name == '001DBD50':
        assert 'loc_001DC00D: ;\n    extern void black_hand_ray' in patched
    if name == '000D4A50':
        assert 'black_hand_muzzle(ecx,_black_hand_caller);\n    PUSH32(esp, 0x000D4A9Du);' in patched

original_upload=upload_body.replace('void sub_0016F610(void)', 'void black_original_upload(void)')
for line in ('    /* BLACK_HAND_EPOCH_0016F610 */\n', '    uint32_t _black_hand_object=eax;\n',
             '    extern void black_hand_constants(uint32_t,uint32_t);\n',
             '    black_hand_constants(_black_hand_object,edx);\n'):
    assert original_upload.count(line)==1
    original_upload=original_upload.replace(line,'',1)

prefix=r'''
#define _POSIX_C_SOURCE 200809L
#define RECOMP_GENERATED_CODE
#include "recomp_funcs.h"
#include "nv2a_vk_hand.h"
#include "aim_math.h"
#undef NDEBUG
#include <assert.h>
#include <fenv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
RECOMP_TLS RecompRegs _rr[1];
ptrdiff_t g_xbox_mem_offset;
static unsigned char *memory;
static int tracking=1, begins, tags;
static float uploaded[16];
static Nv2aHandSample pose;
static Nv2aHandRay prepared,tagged;
static int prepare_ok=1,tag_active;
void *xbox_GetMemoryBase(void) { return memory; }
size_t xbox_GetMappedSize(void) { return 0x800000; }
void *xbox_GetPhysicalMemoryBase(void) { return NULL; }
int nv2a_vk_hand_epoch_begin(Nv2aHandSample *out) {
    ++begins; if (!out || !tracking) return 0; *out=pose; return 1;
}
void nv2a_vk_hand_epoch_tag(uint32_t address) { assert(address==0x80000400); ++tags; }
void nv2a_vk_hand_epoch_tag_ray(uint32_t address,const Nv2aHandRay *ray) {
    assert(address==0x80000400);++tags;tag_active=ray!=NULL;
    if(ray) { assert(!memcmp(ray,&prepared,sizeof *ray));tagged=*ray; }
}
int nv2a_vk_hand_epoch_prepare_ray(const Nv2aHandRay *ray) {
    if(!prepare_ok)return 0;prepared=*ray;return 1;
}
void black_aim_probe_matrix(uint32_t object) { (void)object; }
extern void black_hand_frame_begin(uint32_t);
extern void black_hand_flip_tag(uint32_t);
extern void black_hand_ray(uint32_t,uint32_t);
extern void black_hand_owner(uint32_t);
extern uint32_t black_hand_draw_begin(uint32_t);
extern void black_hand_draw_end(uint32_t);
extern void black_hand_constants(uint32_t,uint32_t);
extern void black_hand_muzzle(uint32_t,uint32_t);
static void boundary(uint32_t target) {
    assert(target==0x269930 && g_ecx==10);
    for(int i=0;i<16;++i)uploaded[i]=MEMF(g_edx+4*i);
    g_esp+=4;
}
#undef RECOMP_ABI_CALL
#define RECOMP_ABI_CALL(va,fn) boundary(va)
#undef RECOMP_PREEMPT
#define RECOMP_PREEMPT() ((void)0)
'''
suffix=r'''
static void writef(uint32_t address,const float *f,int count) { for(int i=0;i<count;++i)MEMF(address+4*i)=f[i]; }
static void closef(float a,float b) { assert(fabsf(a-b)<.004f); }
int main(int argc,char **argv) {
    assert(argc==2); int on=!strcmp(argv[1],"1");setenv("RECOMP_BLACK_HAND_AIM",argv[1],1);
    memory=calloc(1,0x800000);assert(memory);g_xbox_mem_offset=(ptrdiff_t)(uintptr_t)memory;
    const uint32_t core=0x120000,player=core+0x30,renderer=0x130000,object=renderer+0xCF00;
    const uint32_t state=0x110000,desc=0x100000,stack=0x160000,main=0x180000;
    MEM32(0x2D45D4)=core;MEM32(0x2D67F4)=renderer;MEM32(renderer+0xD590)=renderer+0xD450;
    MEM32(main+0x21070)=0x190000;MEM32(player+0x29C)=state;
    MEM32(desc+4)=state;MEM32(state+0xF0)=player;MEM32(state+0xF4)=desc;
    float view[16]={-.579838f,0,-.8147318f,0,0,1,0,0,-.8147318f,0,.579838f,0,40.40552f,-1.116682f,-33.94512f,1};
    float projection[16]={1.190123f,0,0,0,0,2.115775f,0,0,0,0,1.000016f,1,0,0,-.08000128f,0};
    float camera[16],vp[16],model[16],mvp[16],world[16],expected[16];
    assert(black_aim_inverse_view(camera,view));memcpy(model,camera,sizeof model);
    black_aim_mul(vp,view,projection);black_aim_mul(mvp,model,vp);
    writef(object+0x70,view,16);writef(object+0xF0,vp,16);writef(object+0x130,mvp,16);
    /* Actual native shot phase: no active render camera and CF70 has been
     * reset to reflected identity, while the world RwFrame is retained. */
    MEM32(renderer+0xD590)=0;
    float idle_view[16]={-1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    writef(object+0x70,idle_view,16);
    MEM32(renderer+0xD450+0x58)=0x140000;MEM32(0x140004)=0x150000;
    float rw_world[16];memcpy(rw_world,camera,sizeof camera);
    for(int i=0;i<3;++i)rw_world[i]=-rw_world[i];
    rw_world[3]=NAN;rw_world[7]=123;rw_world[11]=-45;rw_world[15]=NAN;
    writef(0x150010,rw_world,16);
    writef(0x150050,idle_view,16); /* deliberately stale LTM: never used at shot time */
    float muzzle[3]={-4.6355f,1.0423f,52.793f},direction[3]={-.81285f,.0029614f,.58246f};
    writef(stack+0x30,muzzle,3);writef(stack+0x100,muzzle,3);writef(stack+0x40,direction,3);
    pose.aim_pos[0]=.2f;pose.aim_pos[1]=-.1f;pose.aim_pos[2]=-.45f;
    pose.aim_quat[1]=sinf(.2f);pose.aim_quat[3]=cosf(.2f);pose.units_per_metre=1;pose.sequence=42;
    unsigned char *before=malloc(0x800000);assert(before);
    memcpy(before,memory,0x800000);memset(_rr,0x5A,sizeof _rr);RecompRegs registers=_rr[0];
    fesetround(FE_DOWNWARD);feraiseexcept(FE_DIVBYZERO);int flags=fetestexcept(FE_ALL_EXCEPT);
    black_hand_frame_begin(main);black_hand_flip_tag(0x80000400);
    assert(begins==on && tags==on);
    black_hand_ray(desc,stack);
    assert(!memcmp(&registers,_rr,sizeof registers));
    assert(fegetround()==FE_DOWNWARD && fetestexcept(FE_ALL_EXCEPT)==flags);
    fesetenv(FE_DFL_ENV);
    for(unsigned i=0;i<0x800000;++i) {
        int ray=(i>=stack+0x30 && i<stack+0x3C)||(i>=stack+0x40 && i<stack+0x4C)||(i>=stack+0x100 && i<stack+0x10C);
        if (!on || !ray) assert(memory[i]==before[i]);
    }
    assert(black_aim_muzzle_delta(world,view,muzzle,pose.aim_quat,pose.aim_pos,1));
    float moved[3],rotated[3];black_aim_point(moved,muzzle,world,0);black_aim_point(rotated,direction,world,1);
    for(int i=0;i<3;++i){closef(MEMF(stack+0x30+4*i),on?moved[i]:muzzle[i]);closef(MEMF(stack+0x40+4*i),on?rotated[i]:direction[i]);}
    /* A subsequent draw installs its own real view; the game-owned matrix
     * remains untouched by the correction. */
    MEM32(renderer+0xD590)=renderer+0xD450;writef(object+0x70,view,16);
    memcpy(before+object,memory+object,0x170);
    black_hand_owner(player);uint32_t scope=black_hand_draw_begin(player+0x2C8);
    /* Execute the exact lifted transpose/upload/prologue/return, using only
     * its original upload call as a boundary. Guest object stays unchanged. */
    memset(_rr,0,sizeof _rr);g_eax=object;g_esp=0x700000;g_ebp=0x654321;g_esi=0x123456;
    RecompRegs initial=_rr[0];black_original_upload();RecompRegs original=_rr[0];
    _rr[0]=initial;sub_0016F610();
    assert(!memcmp(&original,_rr,sizeof original));
    assert(g_esp==0x700004 && g_esi==0x123456);
    black_aim_mul(expected,model,world);black_aim_mul(expected,expected,vp);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)closef(uploaded[4*c+r],on?expected[4*r+c]:mvp[4*r+c]);
    assert(!memcmp(before+object,memory+object,0x170));
    black_hand_draw_end(scope);
    /* Muzzle flash uses exactly the same world correction, with caller and
     * player guards. Other direct draws are untouched. */
    writef(0x170000,model,16);black_hand_muzzle(0x170000,0x123456);assert(!memcmp(memory+0x170000,model,64));
    black_hand_muzzle(0x170000,0x16B49E);black_aim_mul(expected,model,world);
    for(int i=0;i<16;++i)closef(MEMF(0x170000+4*i),on?expected[i]:model[i]);
    /* Guest camera moves after this generation's shot. The actual uploaded
     * muzzle and marker must remain at the shot's world-space origin. */
    float later_view[16],later_camera[16],later_vp[16],later_mvp[16],compensated[16],temp[16];
    memcpy(later_view,view,sizeof view);later_view[12]+=.08f;later_view[13]-=.04f;
    assert(black_aim_inverse_view(later_camera,later_view));
    black_aim_mul(later_vp,later_view,projection);black_aim_mul(later_mvp,later_camera,later_vp);
    writef(object+0x70,later_view,16);writef(object+0xF0,later_vp,16);writef(object+0x130,later_mvp,16);
    scope=black_hand_draw_begin(player+0x2C8);g_eax=object;g_esp=0x700000;sub_0016F610();black_hand_draw_end(scope);
    black_aim_mul(temp,later_view,camera);black_aim_mul(compensated,temp,world);
    black_aim_mul(expected,later_camera,compensated);black_aim_mul(expected,expected,later_vp);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)closef(uploaded[4*c+r],on?expected[4*r+c]:later_mvp[4*r+c]);
    black_hand_flip_tag(0x80000400);
    if(on) {
        float anchor[3];black_aim_point(anchor,moved,later_view,0);
        for(int i=0;i<3;++i)closef(tagged.origin[i],anchor[i]*(i==2?-1:1));
    }
    writef(object+0x70,view,16);writef(object+0xF0,vp,16);writef(object+0x130,mvp,16);
    /* A zero-update render still follows the newly latched hand pose, using
     * the previous measured muzzle pivot and no extra collision execution. */
    pose.aim_pos[0]+=.1f;++pose.sequence;black_hand_frame_begin(main);
    assert(black_aim_muzzle_delta(world,view,muzzle,pose.aim_quat,pose.aim_pos,1));
    scope=black_hand_draw_begin(player+0x2C8);
    g_eax=object;g_esp=0x700000;sub_0016F610();black_hand_draw_end(scope);
    black_aim_mul(expected,model,world);black_aim_mul(expected,expected,vp);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)closef(uploaded[4*c+r],on?expected[4*r+c]:mvp[4*r+c]);
    writef(0x170000,model,16);
    fesetround(FE_UPWARD);feraiseexcept(FE_DIVBYZERO);flags=fetestexcept(FE_ALL_EXCEPT);registers=_rr[0];
    black_hand_muzzle(0x170000,0x16B49E);
    assert(fegetround()==FE_UPWARD && fetestexcept(FE_ALL_EXCEPT)==flags);
    assert(!memcmp(&registers,_rr,sizeof registers));fesetenv(FE_DFL_ENV);
    /* Simulated samples with the non-synthetic flag must move the lifted
     * upload without another shot. Exercise translation and two rotation
     * axes, not just the synthetic fixture's constant yaw. */
    for(int n=0;n<120;++n) {
        float angle=.001f*n;
        pose.aim_pos[0]=.2f+angle;pose.aim_pos[1]=-.1f+angle*.5f;
        pose.aim_pos[2]=-.45f-angle*.25f;
        pose.aim_quat[0]=sinf(angle)*cosf(angle);
        pose.aim_quat[1]=sinf(angle)*cosf(angle);
        pose.aim_quat[2]=-sinf(angle)*sinf(angle);
        pose.aim_quat[3]=cosf(angle)*cosf(angle);
        ++pose.sequence;assert(!pose.synthetic);black_hand_frame_begin(main);
        scope=black_hand_draw_begin(player+0x2C8);
        g_eax=object;g_esp=0x700000;sub_0016F610();black_hand_draw_end(scope);
        assert(black_aim_muzzle_delta(world,view,muzzle,pose.aim_quat,pose.aim_pos,1));
        black_aim_mul(expected,model,world);black_aim_mul(expected,expected,vp);
        for(int r=0;r<4;++r)for(int c=0;c<4;++c)closef(uploaded[4*c+r],on?expected[4*r+c]:mvp[4*r+c]);
    }
    /* Draw guards are distinct from the shot-phase camera contract. A HUD
     * camera or an unrelated material must not move any temporary upload. */
    MEM32(renderer+0xD590)=0;
    scope=black_hand_draw_begin(player+0x2C8);
    g_eax=object;g_esp=0x700000;sub_0016F610();black_hand_draw_end(scope);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)closef(uploaded[4*c+r],mvp[4*r+c]);
    MEM32(renderer+0xD590)=renderer+0xD450;
    scope=black_hand_draw_begin(player+0x2C8+4);
    g_eax=object;g_esp=0x700000;sub_0016F610();black_hand_draw_end(scope);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)closef(uploaded[4*c+r],mvp[4*r+c]);
    /* Invalid tracking and NPC fire preserve both original ray and draw. */
    tracking=0;black_hand_frame_begin(main);
    writef(stack+0x30,muzzle,3);writef(stack+0x100,muzzle,3);writef(stack+0x40,direction,3);
    memcpy(before,memory,0x800000);black_hand_ray(desc,stack);assert(!memcmp(before,memory,0x800000));
    tracking=1;black_hand_frame_begin(main);MEM32(state+0xF0)=player+0x1000;
    memcpy(before,memory,0x800000);black_hand_ray(desc,stack);assert(!memcmp(before,memory,0x800000));MEM32(state+0xF0)=player;
    /* Missing world-camera data must leave both this shot and its visible
     * gun original, rather than reusing a calibrated render-only correction. */
    MEM32(0x140004)=0;black_hand_frame_begin(main);
    memcpy(before,memory,0x800000);black_hand_ray(desc,stack);assert(!memcmp(before,memory,0x800000));
    writef(0x170000,model,16);black_hand_muzzle(0x170000,0x16B49E);assert(!memcmp(memory+0x170000,model,64));
    MEM32(0x140004)=0x150000;
    MEM32(0x150004)=0x151000;black_hand_frame_begin(main); /* parented camera unsupported */
    memcpy(before,memory,0x800000);black_hand_ray(desc,stack);assert(!memcmp(before,memory,0x800000));
    writef(0x170000,model,16);black_hand_muzzle(0x170000,0x16B49E);assert(!memcmp(memory+0x170000,model,64));
    MEM32(0x150004)=0;
    /* Switching descriptor invalidates the previous muzzle calibration. */
    MEM32(state+0xF4)=desc+0x100;black_hand_frame_begin(main);
    writef(0x170000,model,16);black_hand_muzzle(0x170000,0x16B49E);assert(!memcmp(memory+0x170000,model,64));
    /* New weapon: use the proven flash bone before any shot. Previous
     * descriptor calibration cannot satisfy this check. */
    uint32_t fresh=desc+0x100,bones=0x1A0000,mesh=0x1B0000,info=0x1C0000;
    MEM32(fresh+4)=state;MEM32(player+0x328)=mesh;MEM32(mesh+0x44)=bones;
    MEM32(mesh+0x50)=info;MEM32(info+0x4C)=1;
    float visual[3]={muzzle[0]+.03f,muzzle[1]-.02f,muzzle[2]+.05f};
    writef(bones+0x70,visual,3);
    black_hand_frame_begin(main);scope=black_hand_draw_begin(player+0x2C8);
    g_eax=object;g_esp=0x700000;sub_0016F610();black_hand_draw_end(scope);
    assert(black_aim_muzzle_delta(world,view,visual,pose.aim_quat,pose.aim_pos,1));
    black_aim_mul(expected,model,world);black_aim_mul(expected,expected,vp);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)closef(uploaded[4*c+r],on?expected[4*r+c]:mvp[4*r+c]);
    black_hand_flip_tag(0x80000400);assert(tag_active==on);
    if(on)for(int i=0;i<3;++i)closef(tagged.origin[i],pose.aim_pos[i]);
    /* Reserve failure before any subsequent transform: original upload,
     * original shot, and base metadata for the next recorded frame. */
    prepare_ok=0;pose.aim_pos[0]+=.1f;black_hand_frame_begin(main);
    scope=black_hand_draw_begin(player+0x2C8);
    g_eax=object;g_esp=0x700000;sub_0016F610();black_hand_draw_end(scope);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)closef(uploaded[4*c+r],mvp[4*r+c]);
    memcpy(before,memory,0x800000);black_hand_ray(fresh,stack);assert(!memcmp(before,memory,0x800000));
    black_hand_flip_tag(0x80000400);assert(!tag_active);prepare_ok=1;
    black_hand_ray(0xFFFFFFF0u,stack);black_hand_constants(0,0);black_hand_muzzle(0,0x16B49E);
    free(before);free(memory);puts("production hand: bounded ray/temp writes, spread, lifted upload ABI, flash, NPC/invalid/weapon fallback passed");
}
'''
with tempfile.TemporaryDirectory(prefix='black-hand-test-') as temporary:
    directory=Path(temporary);c=directory/'test.c';exe=directory/'test'
    c.write_text(prefix+original_upload+upload_body+suffix)
    subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-w','-I'+str(frame),'-I'+str(generated),
        '-I'+str(runtime/'include'),'-I'+str(runtime/'src/nv2a_vk'),str(c),str(frame/'hand_aim.c'),'-lm','-o',str(exe)],check=True)
    for mode in ('0','1'):
        result=subprocess.run([str(exe),mode],check=True,capture_output=True,text=True,
                              env={**os.environ,'RECOMP_BLACK_AIM_TRACE':'1'})
        print(result.stdout,end='')
        lines=[line for line in result.stderr.splitlines() if '[BLACK hand-live]' in line]
        if mode=='1':
            assert len(lines)==1 and 'pose=120' in lines[0] and 'synthetic=0' in lines[0],result.stderr
            assert 'applied=120' in lines[0] and 'resets=0' in lines[0],result.stderr
        else:
            assert not lines,result.stderr
