"""Execute production XR selection and epoch functions against API boundaries."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

runtime=Path(sys.argv[1]).resolve()
source=(runtime/'src/nv2a_vk/nv2a_vk_xr.c').read_text()
def function(name):
    start=re.search(r'^(?:static )?(?:int|void) '+name+r'\(',source,re.M).start()
    return source[start:source.index('\n}',start)+2]

prefix=r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include "nv2a_vk_hand.h"
#include "nv2a_vk_epoch.h"
#include "nv2a_vk_hand_math.h"
#undef NDEBUG
#include <assert.h>
typedef int64_t XrTime;
typedef uint64_t XrSpaceLocationFlags;
typedef uint32_t XrBool32;
typedef int XrResult;
typedef struct { float x,y,z,w; } Quat;
typedef struct { float x,y,z; } Pos;
typedef struct { Quat orientation;Pos position; } XrPosef;
typedef struct { int stamp; } XrView;
typedef struct { int type,action,subactionPath; } XrActionStateGetInfo;
typedef struct { int type;XrBool32 isActive; } XrActionStatePose;
typedef struct { int type;XrSpaceLocationFlags locationFlags;XrPosef pose; } XrSpaceLocation;
#define XR_TYPE_ACTION_STATE_GET_INFO 1
#define XR_TYPE_ACTION_STATE_POSE 2
#define XR_TYPE_SPACE_LOCATION 3
#define XR_SPACE_LOCATION_POSITION_VALID_BIT 1
#define XR_SPACE_LOCATION_ORIENTATION_VALID_BIT 2
#define XR_SPACE_LOCATION_POSITION_TRACKED_BIT 4
#define XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT 8
#define XR_SUCCESS 0
#define XR_SUCCEEDED(r) ((r)>=0)
#define XR_FAILED(r) ((r)<0)
static struct {
    int dominant_hand,actions_synced,focused,fake_views,session,local;
    int hand_space[2][2],hand_aim,hand_grip,hand[2];
    pthread_mutex_t view_lock;
    Nv2aHandSample latest_hand;
    int latest_hand_valid,latest_valid,anchor_set,latest_gaze_mode;
    uint64_t latest_views_ns;
    XrView latest[2];XrPosef anchor;float latest_gaze[2][2],world_scale;
} s_xr={.view_lock=PTHREAD_MUTEX_INITIALIZER};
static int active[2]={1,1},flags[2]={15,15};
static const char *reason;
static int xrGetActionStatePose(int session,const XrActionStateGetInfo *get,XrActionStatePose *out) {
    (void)session;assert(get->subactionPath==20);out->isActive=active[get->action-1];return 0;
}
static int xrLocateSpace(int space,int local,XrTime time,XrSpaceLocation *out) {
    (void)local;assert(time==123);out->locationFlags=flags[space-1];
    out->pose=(XrPosef){{0,0,0,1},{(float)space,0,0}};return 0;
}
static void hand_location_trace(const char *why,const XrBool32 *a,const XrSpaceLocationFlags *f,const XrResult *r) {
    (void)a;(void)f;(void)r;reason=why;
}
static uint64_t now_ns(void) {return 1000;}
static int nvkxr_gaze_snapshot_fresh(uint64_t now,uint64_t then) {return now==then;}
static int hand_test_pose(Nv2aHandSample *out) {(void)out;return 0;}
typedef struct {
    XrView view[2];XrPosef anchor;float gaze[2][2],scale;int gaze_mode;
    Nv2aHandSample hand;Nv2aHandRay ray;int ray_valid;
} HandEpoch;
static NvkEpochQueue s_hand_epochs;
static HandEpoch s_hand_epoch[NVK_EPOCH_SLOTS],s_render_epoch;
static _Thread_local int s_hand_producer=-1,s_hand_ray_producer=-1,s_hand_ray_published;
static int s_render_epoch_valid;
void nvkxr_hand_epoch_tag_ray(uint32_t,const Nv2aHandRay *);
#define NV2A_VK_XR 1
#define ST_EV_DRAW 1
typedef struct { unsigned w; } VkSurf;
typedef struct {
    VkSurf *s,*src[4];int kind,world,self,xform,cap_pc,rows[4],screen_offset;
    float box[4];unsigned vcount;uint8_t hud,aim_dot;
} StEv;
static StEv events[5],*s_st_ev=events;
static uint32_t s_st_n=5,s_hud_n,s_hud_fades,s_hud_comp;
'''
body='\n'.join(function(name) for name in (
    'locate_hand','nvkxr_hand_epoch_begin','nvkxr_hand_epoch_prepare_ray',
    'nvkxr_hand_epoch_tag_ray','nvkxr_hand_epoch_take','nvkxr_hand_render_ray'))
vk_source=(runtime/'src/nv2a_vk/nv2a_vk.c').read_text()
mark=vk_source.index('static void st_hud_mark(')
body+='\n'+vk_source[mark:vk_source.index('\n}',mark)+2]
suffix=r'''
int main(void) {
    s_xr.dominant_hand=1;s_xr.hand[1]=20;s_xr.hand_aim=1;s_xr.hand_grip=2;
    s_xr.hand_space[1][0]=1;s_xr.hand_space[1][1]=2;
    s_xr.actions_synced=s_xr.focused=1;
    XrPosef pose[2];int grip;
    assert(locate_hand(123,pose,&grip) && grip && pose[1].position.x==2);
    active[1]=0;assert(locate_hand(123,pose,&grip) && !grip && !memcmp(pose,pose+1,sizeof *pose));
    assert(!strcmp(reason,"tracked-aim-grip-fallback"));
    active[1]=1;flags[1]=3;assert(locate_hand(123,pose,&grip) && !grip);
    flags[0]=3;assert(!locate_hand(123,pose,&grip));
    flags[0]=15;active[0]=0;assert(!locate_hand(123,pose,&grip));
    active[0]=1;s_xr.focused=0;assert(!locate_hand(123,pose,&grip));s_xr.focused=1;
    s_xr.latest_hand_valid=s_xr.latest_valid=s_xr.anchor_set=1;
    s_xr.latest_views_ns=1000;s_xr.latest_hand.sequence=42;s_xr.latest[0].stamp=1234;
    Nv2aHandSample sample;Nv2aHandRay a={{.1f,-.2f,-.4f},{0,0,-1}},b=a,out;
    assert(nvkxr_hand_epoch_begin(&sample));assert(sample.sequence==42);
    nvkxr_hand_epoch_tag_ray(0x80000100,NULL);nvkxr_hand_epoch_take(0x100);
    assert(s_render_epoch_valid && !nvkxr_hand_render_ray(&out));
    assert(nvkxr_hand_epoch_prepare_ray(&a));nvkxr_hand_epoch_tag_ray(0x104,&a);
    nvkxr_hand_epoch_tag_ray(0x108,&a);
    int old=s_hand_ray_producer;
    b.origin[0]+=.2f;assert(nvkxr_hand_epoch_prepare_ray(&b));
    assert(s_hand_ray_producer!=old && !memcmp(&s_hand_epoch[old].ray,&a,sizeof a));
    nvkxr_hand_epoch_tag_ray(0x10c,&b);
    nvkxr_hand_epoch_take(0x104);assert(nvkxr_hand_render_ray(&out) && !memcmp(&out,&a,sizeof a));
    nvkxr_hand_epoch_take(0x108);assert(!s_hand_epochs.refs[old]);
    nvkxr_hand_epoch_take(0x10c);assert(nvkxr_hand_render_ray(&out) && !memcmp(&out,&b,sizeof b));
    /* Invalid tracking overwrites an unconsumed alias: no stale active ray. */
    nvkxr_hand_epoch_tag_ray(0x80000110,&b);s_xr.latest_hand_valid=0;
    assert(!nvkxr_hand_epoch_begin(&sample));nvkxr_hand_epoch_tag_ray(0x110,NULL);
    nvkxr_hand_epoch_take(0x80000110);assert(!s_render_epoch_valid);
    for(int i=0;i<NVK_EPOCH_SLOTS;++i)assert(!s_hand_epochs.refs[i]);
    /* Pair reserve failure precedes returning a usable title sample. */
    s_xr.latest_hand_valid=1;
    for(int i=0;i<NVK_EPOCH_SLOTS-1;++i)s_hand_epochs.refs[i]=1;
    assert(!nvkxr_hand_epoch_begin(&sample));assert(!s_hand_epochs.refs[NVK_EPOCH_SLOTS-1]);
    memset(s_hand_epochs.refs,0,sizeof s_hand_epochs.refs);
    assert(nvkxr_hand_epoch_begin(&sample));assert(nvkxr_hand_epoch_prepare_ray(&a));
    nvkxr_hand_epoch_tag_ray(0x114,&a);
    for(int i=0;i<NVK_EPOCH_SLOTS;++i)if(!s_hand_epochs.refs[i])s_hand_epochs.refs[i]=1;
    assert(!nvkxr_hand_epoch_prepare_ray(&b));
    assert(!memcmp(&s_hand_epoch[s_hand_ray_producer].ray,&a,sizeof a));
    b.direction[0]=NAN;assert(!nvkxr_hand_epoch_prepare_ray(&b));
    /* Actual HUD classifier: remove only observed dot; preserve tutorial,
     * health and full-screen fade. Inactive transition clears old flags. */
    VkSurf surface={853},composite={160};
    for(int i=0;i<5;++i) {events[i].s=&surface;events[i].kind=ST_EV_DRAW;
        events[i].xform=2;events[i].screen_offset=191;events[i].cap_pc=-1;events[i].rows[3]=-1;}
    events[0].src[0]=&composite;
    float boxes[4][4]={{-.012f,-.022f,.013f,.022f},{-.859f,-.892f,.875f,-.642f},
        {-.863f,-.712f,.003f,.850f},{-1,-1.333f,1,1.333f}};
    for(int i=1;i<5;++i){memcpy(events[i].box,boxes[i-1],sizeof boxes[0]);events[i].vcount=i==2?256:8;}
    s_render_epoch_valid=1;s_render_epoch.ray_valid=1;st_hud_mark(&surface);
    assert(events[1].aim_dot && events[1].hud && events[2].hud && events[3].hud && !events[4].hud);
    assert(!events[2].aim_dot && !events[3].aim_dot && !events[4].aim_dot);
    /* Existing panel failure only clears hud: the active dot still must be
     * omitted from inline replay while the new eye marker is present. */
    for(int i=0;i<5;++i)events[i].hud=0;
    assert(events[1].aim_dot);
    s_render_epoch.ray_valid=0;st_hud_mark(&surface);assert(!events[1].aim_dot && events[1].hud);
    free(s_hand_epochs.tags);
    puts("actual XR selection and epoch copy-on-write/reuse/fallback functions passed");
}
'''
with tempfile.TemporaryDirectory(prefix='black-hand-runtime-') as temporary:
    p=Path(temporary);c=p/'test.c';exe=p/'test'
    c.write_text(prefix+body+suffix)
    subprocess.run([os.environ.get('CC','cc'),'-std=c11','-w','-I'+str(runtime/'src/nv2a_vk'),
                    str(c),'-lm','-lpthread','-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
