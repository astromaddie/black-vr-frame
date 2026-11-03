"""Actual particle payload through production eye math and generated shaders."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import tempfile

runtime=Path(sys.argv[1]).resolve()
source=(runtime/'src/nv2a_vk/nv2a_vk.c').read_text()
def function(name):
    start=re.search(r'^static (?:void|int) '+name+r'\(',source,re.M).start()
    return source[start:source.index('\n}',start)+2]
prefix=r'''
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gl_vsh.h"
#undef NDEBUG
#include <assert.h>
typedef struct {float pos[3],quat[4],tan[4];} Eye;
typedef struct {float scale;Eye xe;} StEye;
'''
suffix=r'''
static void geometry(void) {
    /* Exact recorded E62D4CB8 first vertex / constants from native trace. */
    const float a[4]={.888696074f,.146034703f,.00809129514f,1};
    const float sc[4]={640,480,-1341930.12f,1},bi[4]={.53125f,.53125f,16777480.f,0};
    const float p[6]={1.19012332f,2.11577487f,0,0,1.00001597f,-.0800018311f};
    float pixel[4],clip[4],m[16],out[4],depth;
    for(int i=0;i<4;i++)pixel[i]=a[i]*sc[i]+bi[i];
    clip[0]=pixel[0]/320.f-1;clip[1]=1-pixel[1]/240.f;
    clip[2]=pixel[2]/16777215.f;clip[3]=1;
    /* Independent double-precision inverse of the original depth plane. */
    double z=(double)p[5]/((double)clip[2]-p[4]);
    double x=clip[0]*z/p[0],y=clip[1]*z/p[1];
    assert(z>100 && z<150); /* not a fixed overlay distance */
    for(int eye=0;eye<2;eye++) {
        StEye e={0};e.scale=1;
        double yaw=.25;
        e.xe.quat[1]=(float)sin(yaw/2);e.xe.quat[3]=(float)cos(yaw/2);
        e.xe.pos[0]=eye?.034f:-.034f;e.xe.pos[1]=.03f;e.xe.pos[2]=-.02f;
        e.xe.tan[0]=eye?-1.20f:-1.65f;e.xe.tan[1]=eye?1.67f:1.22f;
        e.xe.tan[2]=1.17f;e.xe.tan[3]=-1.73f;
        st_xr_matrix(&e,p,0,m);
        for(int r=0;r<4;r++){out[r]=0;for(int c=0;c<4;c++)out[r]+=m[c*4+r]*clip[c];}
        double ax=x-e.xe.pos[0],az=-z-e.xe.pos[2];
        double ex=cos(yaw)*ax-sin(yaw)*az,ez=sin(yaw)*ax+cos(yaw)*az;
        double ed=-ez,l=e.xe.tan[0],r=e.xe.tan[1],u=e.xe.tan[2],d=e.xe.tan[3];
        double nx=2*ex/(r-l)/ed-(r+l)/(r-l);
        double ny=2*(y-e.xe.pos[1])/(u-d)/ed-(u+d)/(u-d);
        assert(fabs(out[0]/out[3]-nx)*864<.2);
        assert(fabs(out[1]/out[3]-ny)*864<.2);
        depth=out[2]/out[3];
        assert(fabs(depth-(p[4]+p[5]/ed))<2e-6);
        assert(depth>0 && depth<1); /* actual world depth, still tested */
        /* Shader's surface-pixel round trip preserves each eye's clip. */
        float sx=(out[0]/out[3]+1)*320,sy=(1-out[1]/out[3])*240,sz=depth*16777215.f;
        assert(fabsf(sx/320-1-out[0]/out[3])<1e-6f);
        assert(fabsf(1-sy/240-out[1]/out[3])<1e-6f);
        assert(fabsf(sz/16777215.f-depth)<1e-6f);
    }
}
int main(int argc,char **argv) {
    assert(argc==2);geometry();
    Nv2aVshStereo st={.capture_pc=-1,.screen_scale=98,.screen_bias=97};
    assert(st_screen_reproject(&st,2,1,1,1));
    assert(!st_screen_reproject(&st,2,0,1,1)); /* HUD / screen copy */
    assert(!st_screen_reproject(&st,2,1,0,1));
    assert(!st_screen_reproject(&st,2,1,1,0));
    assert(!st_screen_reproject(&st,0,1,1,1));
    st.capture_pc=1;assert(!st_screen_reproject(&st,2,1,1,1));st.capture_pc=-1;
    st.screen_scale=-1;assert(!st_screen_reproject(&st,2,1,1,1));
    const uint32_t a[4][4]={{0,0x0020121B,0x0836106C,0x2070F848},
      {0,0x004C401B,0x0836186C,0x2F200FF8},{0,0x006C201B,0x2436106C,0x3070F800},
      {0,0x0020061B,0x0836106C,0x2070F819}};
    char body[32768],path[1024];nv2a_shader_vk=1;nv2a_shader_stereo=1;
    assert(nv2a_gl_vsh_program(a,4,0,body,sizeof body)>0);
    assert(strstr(body,"nv2a_screen_cap = true"));
    uint32_t world[2][4]={{0,(1u<<21)|0x1b,2u<<26,(15u<<12)|(1u<<11)},
       {0,(2u<<21)|(58u<<13)|0x1b,(12u<<28)|(1u<<26)|(3u<<11)|(0x1bu<<17),(15u<<12)|(1u<<11)|1}};
    for(int variant=0;variant<4;variant++) {
        int mv=variant&1;
        if(variant==2) {
            assert(nv2a_gl_vsh_program(world,2,0,body,sizeof body)>0);
            assert(strstr(body,"nv2a_clipc = oPos"));
            assert(!strstr(body,"nv2a_screen_cap = true"));
        }
        snprintf(path,sizeof path,"%s/particle%d.vert",argv[1],variant);
        FILE *f=fopen(path,"w");assert(f);
        fputs(mv?nv2a_gl_vsh_multiview_prelude():nv2a_gl_vsh_prelude(),f);
        fputs(body,f);fputs(mv?nv2a_gl_vsh_multiview_main():nv2a_gl_vsh_main_program(),f);fclose(f);
    }
    nv2a_shader_stereo=0;
    assert(nv2a_gl_vsh_program(a,4,0,body,sizeof body)>0);
    assert(!strstr(body,"nv2a_clipc")); /* ordinary flat shader unchanged */
    puts("screen particle payload: asymmetric stereo, non-neutral head, retained depth and flat path PASS");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='black-stereo-effects-') as tmp:
    path=Path(tmp);(path/'test.c').write_text(prefix+function('st_mul')+function('st_xr_matrix')+function('st_screen_reproject')+suffix)
    subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror',
        '-I'+str(runtime/'src/nv2a_gl'),str(path/'test.c'),str(runtime/'src/nv2a_gl/gl_vsh.c'),
        '-lm','-o',str(path/'test')],check=True)
    subprocess.run([str(path/'test'),str(path)],check=True)
    compiler=shutil.which('glslangValidator');validator=shutil.which('spirv-val')
    if compiler:
        for mv in range(4):
            spv=path/f'particle{mv}.spv'
            subprocess.run([compiler,'-V','--target-env','vulkan1.2',str(path/f'particle{mv}.vert'),'-o',str(spv)],check=True)
            if validator:subprocess.run([validator,'--target-env','vulkan1.2',str(spv)],check=True)
    else:print('SPIR-V check unavailable (glslangValidator not installed); C production-math check ran')
