/* SPDX-License-Identifier: MPL-2.0 */
#include "mel.h"

#include <math.h>
#include <stdio.h>

int main(void) {
#ifdef MEL_CONSUMER_EXPECT_CAPACITY
    if (MEL_MAX_VOICES != 8u || MEL_MAX_STEPS != 16u) {
        fprintf(stderr, "consumer: exported capacity macros not propagated\n");
        return 1;
    }
#endif
    mel_limits limits;
    mel_get_limits(&limits);
    if (limits.abi_version != MEL_ABI_VERSION) {
        fprintf(stderr, "consumer: ABI mismatch\n");
        return 1;
    }
#ifdef MEL_CONSUMER_EXPECT_CAPACITY
    if (limits.max_voices != 8u || limits.max_steps != 16u) {
        fprintf(stderr, "consumer: linked capacity mismatch\n");
        return 1;
    }
#endif

    mel_runtime_config config;
    mel_runtime_config_default(&config);
    config.sample_rate = 48000;
    config.master_gain = 0.5f;
    char err[128];
    mel_runtime *rt = mel_runtime_create(&config, err, sizeof(err));
    if (!rt) {
        fprintf(stderr, "consumer: create failed: %s\n", err);
        return 1;
    }

    mel_patch patch;
    mel_patch_init(&patch, 1, MEL_PATCH_TONE);
    patch.duration_s = 0.05f;
    if (mel_runtime_register_patch(rt, &patch) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }
    mel_event event;
    mel_event_init_play(&event, 1, 0.8f, 1.0f, 0, 0, 0, 0, 0);
    if (mel_runtime_post_event(rt, &event) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }
    float block[64 * 2];
    if (mel_runtime_render(rt, block, 64, 0, 0) != MEL_OK) {
        mel_runtime_destroy(rt);
        return 1;
    }
    for (int i = 0; i < 128; ++i) {
        if (!isfinite(block[i]) || block[i] < -1.0f || block[i] > 1.0f) {
            fprintf(stderr, "consumer: unsanitized output\n");
            mel_runtime_destroy(rt);
            return 1;
        }
    }
    mel_runtime_destroy(rt);
    puts("core consumer: ok");
    return 0;
}
