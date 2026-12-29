/* SPDX-License-Identifier: MPL-2.0 */
#ifndef MEL_TEST_MEL_COMMON_H
#define MEL_TEST_MEL_COMMON_H

#include "mel.h"

void gen_stereo(void *user, float *state, float age_s, float dt,
                float sample_rate, float pitch, float velocity,
                float *out_l, float *out_r);
void gen_bad(void *user, float *state, float age_s, float dt,
             float sample_rate, float pitch, float velocity,
             float *out_l, float *out_r);
void gen_huge(void *user, float *state, float age_s, float dt,
              float sample_rate, float pitch, float velocity,
              float *out_l, float *out_r);
void gen_state(void *user, float *state, float age_s, float dt,
               float sample_rate, float pitch, float velocity,
               float *out_l, float *out_r);
int register_custom(mel_runtime *rt, uint32_t id, uint32_t flags);
int register_kind(mel_runtime *rt, uint32_t id, uint32_t kind,
                  mel_generator_fn fn);

int test_config_errors_limits(void);
int test_patch_validation(void);
int test_event_validation(void);
int test_master_gain_and_controls(void);
int test_voices_stealing_diagnostics(void);
int test_timing_events(void);
int test_generators_samples_and_split(void);
int test_post_process_and_rates(void);
int test_patch_seed_and_split_steal(void);
int test_determinism_partition(void);

#endif
