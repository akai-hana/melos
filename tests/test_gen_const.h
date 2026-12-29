/* SPDX-License-Identifier: MPL-2.0 */
#ifndef MEL_TEST_GEN_CONST_H
#define MEL_TEST_GEN_CONST_H

#include "mel.h"

static inline void gen_const(void *user, float *state, float age_s, float dt,
                             float sample_rate, float pitch, float velocity,
                             float *out_l, float *out_r) {
    (void)user; (void)state; (void)age_s; (void)dt; (void)sample_rate;
    (void)pitch; (void)velocity;
    *out_l = 1.0f;
    *out_r = 1.0f;
}

#endif
