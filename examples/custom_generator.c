/* SPDX-License-Identifier: MPL-2.0 */
/* Core-only custom generator example. The callback runs on the render thread
 * and must remain allocation-free, lock-free, I/O-free, and bounded. */
#include "mel.h"

#include <math.h>
#include <stdio.h>

#define TWO_PI 6.28318530717958647692f

static void sine_generator(void *user, float *state, float age_s, float dt,
                           float sample_rate, float pitch, float velocity,
                           float *out_l, float *out_r) {
    (void)user;
    (void)age_s;
    (void)sample_rate;
    (void)pitch;
    (void)velocity;
    const float frequency = 330.0f;
    state[0] += TWO_PI * frequency * dt;
    if (state[0] > TWO_PI) state[0] -= TWO_PI;
    *out_l = sinf(state[0]);
    *out_r = sinf(state[0]);
}

int main(void) {
    mel_runtime_config config;
    mel_runtime_config_default(&config);
    mel_runtime *rt = mel_runtime_create(&config, NULL, 0);
    if (!rt) return 1;

    mel_patch patch;
    mel_patch_init(&patch, 1u, MEL_PATCH_CUSTOM);
    patch.duration_s = 0.2f;
    patch.gain = 0.25f;
    patch.params.custom.generator = sine_generator;
    patch.params.custom.state[0] = 0.0f;
    if (mel_runtime_register_patch(rt, &patch) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }

    mel_event event;
    mel_event_init_play(&event, 1u, 1.0f, 1.0f, 0, 0u, 0u, 3u, 0u);
    if (mel_runtime_post_event(rt, &event) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }

    float block[128u * 2u];
    double peak = 0.0;
    if (mel_runtime_render(rt, block, 128u, 0u, 0u) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }
    for (uint32_t i = 0; i < 128u * 2u; ++i) {
        const double value = fabs((double)block[i]);
        if (value > peak) peak = value;
    }
    printf("custom generator peak %.4f\n", peak);
    mel_runtime_destroy(rt);
    return 0;
}
