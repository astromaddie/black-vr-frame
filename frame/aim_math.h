#ifndef BLACK_AIM_MATH_H
#define BLACK_AIM_MATH_H
#include <math.h>
#include <string.h>

/* Row-vector matrices, matching BLACK's 22424 multiply. Real game view
 * matrices contain a handedness reflection: do not substitute RwFrame right.
 * Camera = inverse(actual D3D view). All matrices here are affine until VP. */
static inline void black_aim_mul(float out[16], const float a[16], const float b[16])
{
    float result[16];
    for (int r=0;r<4;++r) for (int c=0;c<4;++c) {
        double v=0;
        for (int k=0;k<4;++k) v+=(double)a[4*r+k]*b[4*k+c];
        result[4*r+c]=(float)v;
    }
    memcpy(out,result,sizeof result);
}

static inline int black_aim_inverse_view(float camera[16], const float view[16])
{
    for (int i=0;i<16;++i) if (!isfinite(view[i])) return 0;
    if (fabsf(view[3])+fabsf(view[7])+fabsf(view[11])+fabsf(view[15]-1.f) > .001f) return 0;
    /* Accept either handedness, but reject non-rigid or scaled matrices. */
    for (int r=0;r<3;++r) for (int c=0;c<3;++c) {
        double d=0;
        for (int k=0;k<3;++k) d+=(double)view[4*r+k]*view[4*c+k];
        if (fabs(d-(r==c ? 1. : 0.)) > .005) return 0;
    }
    memset(camera,0,16*sizeof(float));
    for (int r=0;r<3;++r) for (int c=0;c<3;++c) camera[4*r+c]=view[4*c+r];
    for (int c=0;c<3;++c) for (int k=0;k<3;++k) camera[12+c]-=view[12+k]*camera[4*k+c];
    camera[15]=1.f;
    return 1;
}

static inline void black_aim_point(float out[3], const float point[3], const float m[16], int direction)
{
    float v[3];
    for (int c=0;c<3;++c) {
        double n=direction ? 0. : m[12+c];
        for (int k=0;k<3;++k) n+=(double)point[k]*m[4*k+c];
        v[c]=(float)n;
    }
    memcpy(out,v,sizeof v);
}

/* aim_q is OpenXR x/y/z/w, grip is OpenXR right/up/back metres relative
 * to the same anchor as the eyes. rest_grip is the title model's calibrated
 * grip point in D3D view metres (right/up/forward). No simulation dt enters.
 * One rigid world delta must be used for both visible model and real shot. */
static inline int black_aim_delta(float world[16], const float view[16],
        const float aim_q[4], const float grip[3], float units, const float rest_grip[3])
{
    float camera[16], local[16]={0}, temp[16];
    double norm=0;
    if (!isfinite(units) || units<=0.f || !black_aim_inverse_view(camera,view)) return 0;
    for (int i=0;i<4;++i) norm+=(double)aim_q[i]*aim_q[i];
    if (!isfinite(norm) || fabs(norm-1.)>.01) return 0;
    for (int i=0;i<3;++i)
        if (!isfinite(grip[i]) || !isfinite(rest_grip[i]) || fabsf(grip[i])>3.f) return 0;
    float inverse_norm = (float)(1. / sqrt(norm));
    float x=aim_q[0]*inverse_norm,y=aim_q[1]*inverse_norm,z=aim_q[2]*inverse_norm,w=aim_q[3]*inverse_norm;
    /* Transposed quaternion rotation, reflected at both ends by diag(1,1,-1).
     * This maps XR -Z aim to D3D +Z without mirroring physical right/up. */
    local[0]=1-2*(y*y+z*z); local[1]=2*(x*y+z*w); local[2]=-2*(x*z-y*w);
    local[4]=2*(x*y-z*w); local[5]=1-2*(x*x+z*z); local[6]=-2*(y*z+x*w);
    local[8]=-2*(x*z+y*w); local[9]=-2*(y*z-x*w); local[10]=1-2*(x*x+y*y);
    local[15]=1.f;
    for (int c=0;c<3;++c) {
        local[12+c]=grip[c]*units*(c==2 ? -1.f : 1.f);
        for (int k=0;k<3;++k) local[12+c]-=rest_grip[k]*units*local[4*k+c];
    }
    black_aim_mul(temp,view,local);
    black_aim_mul(world,temp,camera);
    for (int i=0;i<16;++i) if (!isfinite(world[i])) return 0;
    return 1;
}

/* BLACK's unparented world RwFrame modelling matrix stores right/up/at/position
 * in three floats per padded row. Its actual D3D camera reflects the right row (confirmed by
 * the native view/RwFrame capture). Build that camera and invert it, independent
 * of whichever HUD/near pass most recently installed renderer+CF70. */
static inline int black_aim_world_view(float view[16], const float rw[16])
{
    float camera[16];
    for (int r=0;r<4;++r) {
        for (int c=0;c<3;++c) camera[4*r+c]=rw[4*r+c]*(r==0 ? -1.f:1.f);
        camera[4*r+3]=r==3 ? 1.f:0.f;
    }
    return black_aim_inverse_view(view,camera);
}

/* First prototype calibration: the measured title muzzle, not a guessed
 * skeleton grip, lands at the tracked aim-pose origin. This rigid correction
 * is also applied to the weapon model/flash before projection. */
static inline int black_aim_muzzle_delta(float world[16], const float view[16],
        const float muzzle[3], const float aim_q[4], const float aim_pos[3], float units)
{
    float pivot[3];
    if (!isfinite(units) || units <= 0.f) return 0;
    for (int i=0;i<3;++i) if (!isfinite(muzzle[i])) return 0;
    black_aim_point(pivot,muzzle,view,0);
    for (int i=0;i<3;++i) pivot[i]/=units;
    return black_aim_delta(world,view,aim_q,aim_pos,units,pivot);
}

/* Invert the actual measured VP product, so the final temporary MVP upload
 * can be corrected in world space even for the identity-model upload branch.
 * Partial pivoting; reject singular/nonfinite inputs before touching output. */
static inline int black_aim_inverse(float out[16], const float m[16])
{
    double a[4][8];
    for (int r=0;r<4;++r) for (int c=0;c<8;++c) {
        a[r][c]=c<4 ? m[4*r+c] : (c-4==r ? 1. : 0.);
        if (!isfinite(a[r][c])) return 0;
    }
    for (int c=0;c<4;++c) {
        int pivot=c;
        for (int r=c+1;r<4;++r) if (fabs(a[r][c])>fabs(a[pivot][c])) pivot=r;
        if (fabs(a[pivot][c])<1e-10) return 0;
        for (int j=0;j<8;++j) { double t=a[c][j];a[c][j]=a[pivot][j];a[pivot][j]=t; }
        double divisor=a[c][c];
        for (int j=0;j<8;++j) a[c][j]/=divisor;
        for (int r=0;r<4;++r) if (r!=c) {
            double factor=a[r][c];
            for (int j=0;j<8;++j) a[r][j]-=factor*a[c][j];
        }
    }
    float result[16];
    for (int r=0;r<4;++r) for (int c=0;c<4;++c) {
        result[4*r+c]=(float)a[r][c+4];
        if (!isfinite(result[4*r+c])) return 0;
    }
    memcpy(out,result,sizeof result);
    return 1;
}

/* RwMatrix uses three floats per 16-byte row. Its padding is flags/garbage,
 * not a homogeneous column. Never consume padding as transform coefficients. */
static inline void black_aim_affine(float out[16], const float rw[16])
{
    for (int r=0;r<4;++r) {
        for (int c=0;c<3;++c) out[4*r+c]=rw[4*r+c];
        out[4*r+3]=r==3 ? 1.f : 0.f;
    }
}
#endif
