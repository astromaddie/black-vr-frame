#ifndef BLACK_SIM_TIMING_H
#define BLACK_SIM_TIMING_H
#include <stdint.h>
unsigned black_sim_hz(void);
void black_timing_init(void);
float black_osc_factor(void);
float black_ctl_k(float k);
float black_physics_drag(float drag);
void black_physics_world(uint32_t manager);
#endif
