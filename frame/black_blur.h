#ifndef BLACK_BLUR_H
#define BLACK_BLUR_H
#include <stdint.h>
/* Original guest effects, distinct from the Windows-only added DoF shader.
 * RECOMP_BLACK_{MOTION,ACTION}_BLUR: 0 off, 1 original; off by default in XR. */
void black_motion_blur_finish(uint32_t effect);
uint32_t black_action_blur_mode(uint32_t original_mode);
#endif
