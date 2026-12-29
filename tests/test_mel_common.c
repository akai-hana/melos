/* SPDX-License-Identifier: MPL-2.0 */
#include "test_mel_common.h"
#include "test_gen_const.h"

#include <math.h>

void gen_stereo(void *user, float *state, float age_s, float dt,
                       float sample_rate, float pitch, float velocity,
                       float *out_l, float *out_r) {
    (void)user; (void)state; (void)age_s; (void)dt; (void)sample_rate;
    (void)pitch; (void)velocity;
    *out_l = 1.0f;
    *out_r = -1.0f;
}

void gen_bad(void *user, float *state, float age_s, float dt,
                    float sample_rate, float pitch, float velocity,
                    float *out_l, float *out_r) {
    (void)user; (void)state; (void)age_s; (void)dt; (void)sample_rate;
    (void)pitch; (void)velocity;
    *out_l = NAN;
    *out_r = INFINITY;
}

void gen_huge(void *user, float *state, float age_s, float dt,
                     float sample_rate, float pitch, float velocity,
                     float *out_l, float *out_r) {
    (void)user; (void)state; (void)age_s; (void)dt; (void)sample_rate;
    (void)pitch; (void)velocity;
    *out_l = 1.0e30f;
    *out_r = -1.0e30f;
}

void gen_state(void *user, float *state, float age_s, float dt,
                      float sample_rate, float pitch, float velocity,
                      float *out_l, float *out_r) {
    (void)user; (void)age_s; (void)dt; (void)sample_rate; (void)pitch;
    (void)velocity;
    state[0] += 1.0f;
    *out_l = state[0] * 0.01f;
    *out_r = -state[0] * 0.01f;
}

int register_custom(mel_runtime *rt, uint32_t id, uint32_t flags) {
    mel_patch p;
    mel_patch_init(&p, id, MEL_PATCH_CUSTOM);
    p.duration_s = 2.0f;
    p.gain = 0.5f;
    p.decay = 0.01f;
    p.attack_s = 0.0f;
    p.flags = flags;
    p.params.custom.generator = gen_const;
    return mel_runtime_register_patch(rt, &p);
}

int register_kind(mel_runtime *rt, uint32_t id, uint32_t kind,
                         mel_generator_fn fn) {
    mel_patch p;
    mel_patch_init(&p, id, kind);
    p.duration_s = 0.4f;
    if (kind == MEL_PATCH_SAMPLE) p.params.sample.sample_id = 7u;
    if (kind == MEL_PATCH_CUSTOM) p.params.custom.generator = fn;
    return mel_runtime_register_patch(rt, &p);
}
