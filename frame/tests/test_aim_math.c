#include "aim_math.h"
#include "nv2a_vk_hand_math.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>

static void near(float a,float b) { assert(fabsf(a-b)<.0002f); }
static void identity(float m[16]) { memset(m,0,16*sizeof(float)); for(int i=0;i<4;++i)m[5*i]=1; }
int main(void)
{
    /* Actual first-room view basis from the native probe, including its
     * handedness reflection. A pose must use this view, not RwFrame right. */
    float v[16]={-.579838f,0,-.8147318f,0, 0,1,0,0, -.8147318f,0,.579838f,0,
                  40.40552f,-1.116682f,-33.94512f,1};
    float camera[16], w[16], check[16];
    assert(black_aim_inverse_view(camera,v));
    black_aim_mul(check,v,camera);
    for(int i=0;i<16;++i)near(check[i],i%5==0 ? 1.f : 0.f);
    /* Physics-time world camera agrees with the actual renderer view even
     * if another pass owns the renderer. Ignore all four Rw flag pads. */
    float rw_world[16],from_rw[16];memcpy(rw_world,camera,sizeof camera);
    for(int i=0;i<3;++i)rw_world[i]=-rw_world[i];
    rw_world[3]=NAN;rw_world[7]=123;rw_world[11]=-45;rw_world[15]=NAN;
    assert(black_aim_world_view(from_rw,rw_world));
    for(int i=0;i<16;++i)near(from_rw[i],v[i]);
    rw_world[0]=INFINITY;assert(!black_aim_world_view(from_rw,rw_world));
    float q[4]={0,0,0,1}, rest[3]={.18f,-.2f,.3f}, grip[3]={.18f,-.2f,-.3f};
    assert(black_aim_delta(w,v,q,grip,1,rest));
    for(int i=0;i<16;++i)near(w[i],i%5==0 ? 1.f : 0.f);
    /* One metre physical right moves along inverse-view right, not +Rw right. */
    grip[0]+=1;
    assert(black_aim_delta(w,v,q,grip,1,rest));
    float p[3]={1,2,3}, out[3]; black_aim_point(out,p,w,0);
    for(int i=0;i<3;++i)near(out[i]-p[i],camera[i]);
    grip[0]-=1;
    /* XR +90 yaw points left; the corrected barrel and ray rotate together. */
    q[1]=sqrtf(.5f);q[3]=sqrtf(.5f);
    assert(black_aim_delta(w,v,q,grip,1,rest));
    float forward[3]={camera[8],camera[9],camera[10]};
    black_aim_point(out,forward,w,1);
    for(int i=0;i<3;++i)near(out[i],-camera[i]);
    /* Origin, muzzle, direction: transformed line agrees with transformed
     * endpoint. Translation changes origin but never direction/spread. */
    float muzzle[3]={-4,1,53}, direction[3]={.1f,.2f,.9746794f}, end[3], a[3],b[3],d[3];
    for(int i=0;i<3;++i)end[i]=muzzle[i]+direction[i]*20;
    black_aim_point(a,muzzle,w,0); black_aim_point(b,end,w,0);black_aim_point(d,direction,w,1);
    for(int i=0;i<3;++i)near(b[i],a[i]+20*d[i]);
    /* The same rigid correction before projection yields exactly the same
     * point as correcting its original world position; animated model kept. */
    float model[16],vp[16],mw[16],mvp[16];identity(model);identity(vp);
    model[12]=3;model[13]=4;model[14]=5;vp[0]=1.2f;vp[5]=2.1f;
    black_aim_mul(mw,model,w);black_aim_mul(mvp,mw,vp);
    black_aim_point(a,p,model,0);black_aim_point(a,a,w,0);black_aim_point(a,a,vp,0);
    black_aim_point(b,p,mvp,0);for(int i=0;i<3;++i)near(a[i],b[i]);
    /* Measured muzzle calibration lands at the actual XR aim origin, with
     * no invented hand/bone offset, under the reflected real camera. */
    assert(black_aim_muzzle_delta(w,v,muzzle,q,grip,2.f));
    black_aim_point(a,muzzle,w,0);black_aim_point(a,a,v,0);
    for(int i=0;i<3;++i)near(a[i],2*grip[i]*(i==2 ? -1.f:1.f));
    /* Actual perspective VP: undoing only this known VP and correcting the
     * reconstructed model agrees with M * W * VP (including identity M). */
    float projection[16]={1.190123f,0,0,0,0,2.115775f,0,0,0,0,1.000016f,1,0,0,-.08000128f,0};
    float inverse_vp[16], recovered[16], corrected[16], expected[16];
    black_aim_mul(vp,v,projection);assert(black_aim_inverse(inverse_vp,vp));
    black_aim_mul(mvp,model,vp);black_aim_mul(recovered,mvp,inverse_vp);
    black_aim_mul(corrected,recovered,w);black_aim_mul(corrected,corrected,vp);
    black_aim_mul(expected,model,w);black_aim_mul(expected,expected,vp);
    for(int i=0;i<16;++i)assert(fabsf(corrected[i]-expected[i])<.003f);
    memset(check,0,sizeof check);assert(!black_aim_inverse(recovered,check));
    /* Scale changes translation only; padding and invalid tracking rejected. */
    float rw[16];identity(rw);rw[3]=NAN;rw[7]=123;rw[11]=-45;rw[15]=0;
    black_aim_affine(model,rw);for(int i=0;i<16;++i)near(model[i],i%5==0 ? 1.f:0.f);
    q[0]=NAN;assert(!black_aim_delta(w,v,q,grip,1,rest));q[0]=0;
    assert(!black_aim_delta(w,v,q,grip,0,rest));grip[0]=INFINITY;assert(!black_aim_delta(w,v,q,grip,1,rest));grip[0]=0;
    v[0]=2;assert(!black_aim_delta(w,v,q,grip,1,rest));
    /* Production anchor conversion: recentering both eye/hand by a 90 degree
     * yaw preserves their measured separation; matching orientations cancel. */
    float ap[3]={3,2,1}, aq[4]={0,sqrtf(.5f),0,sqrtf(.5f)}, pp[3]={4,2,1}, relative[3],rq[4];
    assert(nvk_hand_relative(relative,rq,ap,aq,pp,aq));
    near(relative[0],0);near(relative[1],0);near(relative[2],1);near(rq[3],1);
    float same[3]={3,2,1};assert(nvk_hand_relative(relative,rq,ap,aq,same,aq));
    for(int i=0;i<3;++i)near(relative[i],0);
    pp[0]=NAN;assert(!nvk_hand_relative(relative,rq,ap,aq,pp,aq));
    Nv2aHandSample synthetic;float testpose[6]={.2f,-.1f,-.4f,90,0,0};
    assert(nvk_hand_synthetic(&synthetic,testpose));assert(synthetic.synthetic);
    near(synthetic.aim_quat[1],sqrtf(.5f));near(synthetic.aim_pos[0],.2f);
    testpose[3]=181;assert(!nvk_hand_synthetic(&synthetic,testpose));
    /* Non-neutral hand and head, asymmetric eyes: inverse-project the
     * marker back into anchor space and verify the shared 20m centerline. */
    float hp[6]={.2f,-.1f,-.4f,25,12,8},ep[6]={0,.04f,.02f,15,-7,0};
    Nv2aHandSample hs,es;assert(nvk_hand_synthetic(&hs,hp));assert(nvk_hand_synthetic(&es,ep));
    float x=hs.aim_quat[0],y=hs.aim_quat[1],z=hs.aim_quat[2],qw=hs.aim_quat[3];
    Nv2aHandRay ray={{hp[0],hp[1],hp[2]},{-2*(x*z+y*qw),-2*(y*z-x*qw),-(1-2*(x*x+y*y))}};
    float fovs[2][4]={{-1.65f,1.22f,1.17f,-1.73f},{-1.2f,1.67f,1.18f,-1.71f}},ndc[2][2];
    for(int eye=0;eye<2;++eye) {
        float eye_pos[3]={eye ? .032f:-.032f,ep[1],ep[2]};
        assert(nvk_hand_project(ndc[eye],&ray,eye_pos,es.aim_quat,fovs[eye]));
        float local[3]={(ndc[eye][0]*(fovs[eye][1]-fovs[eye][0])+fovs[eye][1]+fovs[eye][0])*.5f,
            (-ndc[eye][1]*(fovs[eye][2]-fovs[eye][3])+fovs[eye][2]+fovs[eye][3])*.5f,-1};
        x=es.aim_quat[0];y=es.aim_quat[1];z=es.aim_quat[2];qw=es.aim_quat[3];
        float R[3][3]={{1-2*(y*y+z*z),2*(x*y-z*qw),2*(x*z+y*qw)},
            {2*(x*y+z*qw),1-2*(x*x+z*z),2*(y*z-x*qw)},
            {2*(x*z-y*qw),2*(y*z+x*qw),1-2*(x*x+y*y)}};
        float reconstructed[3]={0},target[3],dot=0,norm=0;
        for(int r=0;r<3;++r) {
            for(int c=0;c<3;++c)reconstructed[r]+=R[r][c]*local[c];
            target[r]=ray.origin[r]+20*ray.direction[r]-eye_pos[r];
            dot+=target[r]*reconstructed[r];norm+=reconstructed[r]*reconstructed[r];
        }
        assert(dot>0);
        for(int i=0;i<3;++i)near(reconstructed[i]*dot/norm,target[i]);
    }
    assert(fabsf(ndc[0][0]-ndc[1][0])>.01f);
    float origin[3]={0},iq[4]={0,0,0,1},symmetric[4]={-1,1,1,-1},pixel[2];
    ray=(Nv2aHandRay){{0,0,0},{0,0,1}};assert(!nvk_hand_project(pixel,&ray,origin,iq,symmetric));
    ray.direction[0]=NAN;assert(!nvk_hand_project(pixel,&ray,origin,iq,symmetric));
    puts("aim math: actual reflected camera, translation/yaw, rigid barrel/ray and preprojection agreement, padding/invalid guards passed");
}
