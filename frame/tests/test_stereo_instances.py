"""Exercise the production pending-run append and stereo projection classifier."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

runtime = Path(sys.argv[1]).resolve()
source = (runtime / 'src/nv2a_vk/nv2a_vk.c').read_text()

def function(name, text=source):
    start = re.search(r'^static int ' + name + r'\(', text, re.M).start()
    return text[start:text.index('\n}', start) + 2]

start = source.index('static struct {\n    int          on;')
pending = source[start:source.index('} s_pend = { .ev = -1 };', start) + len('} s_pend = { .ev = -1 };')]
prefix = r'''
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <time.h>
#include "nv2a_backend.h"
#undef NDEBUG
#include <assert.h>
typedef uint64_t VkDeviceSize;
typedef struct { int cap_pc, rows[4], world; float proj[6], vp[4]; } StEv;
static StEv s_st_ev[1];
static uint32_t s_st_n=1, s_cb_gen=3, s_st_inst, s_st_instance_splits;
static int s_st_rec=1, s_st_have_proj=1, s_inst_why_on;
static uint32_t s_inst_why[9];
static float s_st_last_proj[6];
#define VK_CONST_SIZE (192*16)
#define RING_BYTES 131072
static uint8_t ring[RING_BYTES];
static struct { VkDeviceSize ring_off; } frame;
static typeof(frame) *s_f=&frame;
static VkDeviceSize s_ubo_align=64;
static VkDeviceSize ring_alloc(VkDeviceSize size,VkDeviceSize align,void **p) {
    VkDeviceSize at=(s_f->ring_off+align-1)&~(align-1);
    assert(at+size<=RING_BYTES);*p=ring+at;s_f->ring_off=at+size;return at;
}
'''
body = '\n'.join(function(n) for n in (
    'st_camera_projection', 'st_instance_projection_matches', 'pend_matches', 'pend_append'))
pb_source = (runtime/'src/kernel/nv2a_pb_exec.c').read_text()
body += r'''
static Nv2aBackend backend;
static const Nv2aBackend *s_backend=&backend;
static struct {int on,stats,check;uint32_t draws,tested,culled,inelig_prog,inelig_attr,behind,check_bad;
               uint64_t ns,verts;} s_cull;
static struct {uint32_t prim,clip_x,clip_y,clip_w,clip_h,idx_count;float aa_sx,aa_sy,composite[16],vp_offset[4];} s_gpu;
static struct {float c[192][4];unsigned prog_start;} s_vp;
typedef struct {int ok,fast,row[4],cs,co,rcp,den;} VpcProg;
static VpcProg vp_prog={1,1,{0,1,2,3},58,59,1,-1};
static const VpcProg *vpc_get(void) {return &vp_prog;}
static int cull_bbox(uint32_t lo,uint32_t nv,float *a,float *b) {
    (void)lo;(void)nv;a[0]=1.1f;a[1]=-.1f;a[2]=1.f;b[0]=1.2f;b[1]=.1f;b[2]=1.1f;return 1;
}
static void vpc_eval(const VpcProg *p,const float *a,float *b,float *d) {(void)p;(void)a;(void)b;(void)d;abort();}
static int batch_is_vp(void) {return 1;}
static int batch_is_ffp(void) {return 0;}
static void cull_report(void) {}
static int cull_check(void) {return 0;}
static void cull_merge_stats(uint32_t lo,uint32_t nv) {(void)lo;(void)nv;}
'''
body += '\n'.join(function(n,pb_source) for n in ('cull_env','cull_offscreen','cull_batch'))
body += r'''
static void check_culling(void) {
    s_gpu.prim=5;s_gpu.clip_w=640;s_gpu.clip_h=480;s_gpu.aa_sx=s_gpu.aa_sy=1;
    s_vp.c[0][0]=1.19012f;s_vp.c[1][1]=2.11578f;s_vp.c[3][2]=1;
    s_vp.c[58][0]=320;s_vp.c[58][1]=-240;s_vp.c[59][0]=320;s_vp.c[59][1]=240;
    s_cull.on=1;
    /* Actual stock-camera bbox evaluator rejects this box, whose x/z
     * interval (1.0..1.2) is inside a wider XR eye's +1.5 tangent. */
    assert(cull_offscreen(0,8,1));
    assert(cull_batch(0,8)); /* Flat behavior preserved. */
    backend.flags=NV2A_BACKEND_RAW_REPROJECT;
    uint32_t before=s_cull.tested;
    assert(!cull_batch(0,8));assert(s_cull.tested==before); /* no needless CPU test */
    s_cull.stats=1;before=s_cull.culled;
    assert(!cull_batch(0,8));assert(s_cull.culled==before+1); /* diagnostic retains would-cull count */
    backend.flags=0;assert(cull_batch(0,8));
    s_cull.on=0;assert(!cull_batch(0,8)); /* explicit flat opt-out preserved */
}
'''
suffix = r'''
static float c[192][4];
static uint32_t indices[3]={0,1,2};
static Nv2aRawBatch b;
static void setup(void) {
    memset(c,0,sizeof c);memset(&b,0,sizeof b);memset(&s_pend,0,sizeof s_pend);
    memset(s_st_ev,0,sizeof s_st_ev);memset(ring,0,sizeof ring);
    c[0][0]=1.25f;c[1][1]=2.f;c[2][2]=1.f;c[2][3]=-.125f;c[3][2]=1.f;
    c[58][0]=320.f;c[58][1]=-240.f;c[59][0]=320.f;c[59][1]=240.f;
    b.xform=2;b.vp_consts=c;b.indices=indices;b.index_count=3;b.vertex_count=3;b.prim=4;
    s_pend.on=1;s_pend.n=3;s_pend.count=1;s_pend.max=16;s_pend.cat=0;s_pend.cb_gen=s_cb_gen;
    s_pend.prim=4;s_pend.vertex_count=3;s_pend.index_count=3;s_pend.idx=indices;s_pend.ev=0;
    s_st_ev[0].cap_pc=4;s_st_ev[0].world=1;
    for(int i=0;i<4;i++)s_st_ev[0].rows[i]=i;
    s_st_ev[0].vp[0]=320.f;s_st_ev[0].vp[1]=-240.f;s_st_ev[0].vp[2]=320.f;s_st_ev[0].vp[3]=240.f;
    assert(st_camera_projection(c,s_st_ev[0].rows,s_st_ev[0].proj)==1);
    memcpy(s_st_last_proj,s_st_ev[0].proj,sizeof s_st_last_proj);
    s_st_rec=1;s_st_instance_splits=0;s_st_inst=0;s_f->ring_off=VK_CONST_SIZE;
}
static void rejected(void) {
    assert(pend_matches(&b)); /* Ordinary flat-run predicates really accept it. */
    assert(!pend_append(&b,0));
    assert(s_pend.count==1 && s_f->ring_off==VK_CONST_SIZE && s_st_inst==0);
    assert(s_st_instance_splits==1);
}
int main(void) {
    setup();assert(st_instance_projection_matches(s_st_ev,&b));
    setup();c[3][2]=0;c[3][3]=1;rejected(); /* perspective -> orthographic */
    setup();c[2][3]=-.25f;rejected(); /* same FOV, different near/depth mapping */
    setup();c[58][1]=240;rejected(); /* changes multiview eligibility */
    setup();s_st_ev[0].world=0;rejected(); /* orthographic -> perspective */
    setup();s_pend.ev=-1;rejected(); /* no event to carry the instance */
    setup();c[0][3]=2; /* Translation with identical recovered projection is retained. */
    assert(pend_append(&b,0));assert(s_pend.count==2 && s_st_inst==1);
    assert(!memcmp(ring+VK_CONST_SIZE,c,sizeof c));
    assert(!s_st_instance_splits);
    setup();c[3][3]=16;c[2][3]=15.875f;
    assert(pend_append(&b,0)); /* Z translation, exact same near/depth mapping. */
    setup();s_st_ev[0].world=2;s_st_ev[0].rows[0]=-1;
    assert(pend_append(&b,0)); /* Both use the same borrowed projection. */
    setup();s_st_ev[0].world=2;s_st_ev[0].rows[0]=-1;s_st_last_proj[5]=-.25f;
    rejected(); /* Borrowed depth mapping is part of the run's contract too. */
    setup();c[3][2]=0;c[3][3]=1;s_st_ev[0].world=0;
    rejected(); /* Plain instances must keep independent HUD bounds. */
    setup();s_st_rec=0;c[3][2]=0;c[3][3]=1;
    assert(pend_append(&b,0));assert(s_pend.count==2 && !s_st_instance_splits); /* flat unchanged */
    setup();assert(!pend_append(&b,1));assert(!s_st_instance_splits); /* normal dirty guard retained */
    check_culling();
    puts("stereo instance projection/classification and flat preservation: PASS");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='black-stereo-instances-') as temp:
    path = Path(temp)
    (path/'test.c').write_text(prefix + pending + '\n' + body + suffix)
    subprocess.run([os.environ.get('CC','cc'), '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                    '-I'+str(runtime/'src/kernel'), '-I'+str(runtime/'include'),
                    str(path/'test.c'), '-lm', '-o', str(path/'test')], check=True)
    subprocess.run([str(path/'test')], check=True)
