/* SPDX-License-Identifier: MPL-2.0 */
/* Minimal core-only example: configure, register one patch, post an event,
 * and render interleaved stereo blocks. */
#include "mel.h"

#include <math.h>
#include <stdio.h>

int main(void) {
    mel_runtime_config config;
    mel_runtime_config_default(&config);
    config.sample_rate = 48000u;
    config.master_gain = 0.8f;

    char err[128];
    mel_runtime *rt = mel_runtime_create(&config, err, sizeof(err));
    if (!rt) {
        fprintf(stderr, "create failed: %s\n", err);
        return 1;
    }

    mel_patch tone;
    mel_patch_init(&tone, 1u, MEL_PATCH_TONE);
    tone.base_freq = 220.0f;
    tone.duration_s = 0.25f;
    tone.gain = 0.3f;
    if (mel_runtime_register_patch(rt, &tone) != MEL_OK) {
        fprintf(stderr, "patch registration failed\n");
        mel_runtime_destroy(rt);
        return 1;
    }

    if (mel_runtime_play(rt, 1u, 1.0f, 1.0f, 0, 0u, 0u, 7u, 0u) != MEL_OK) {
        fprintf(stderr, "event post failed\n");
        mel_runtime_destroy(rt);
        return 1;
    }

    float block[MEL_DEFAULT_BLOCK_FRAMES * 2u];
    uint64_t frame_index = 0;
    double energy = 0.0;
    for (int block_index = 0; block_index < 40; ++block_index) {
        const uint64_t anchor_ns =
            frame_index * 1000000000ull / config.sample_rate;
        if (mel_runtime_render(rt, block, MEL_DEFAULT_BLOCK_FRAMES,
                               frame_index, anchor_ns) != MEL_OK) {
            fprintf(stderr, "render failed\n");
            mel_runtime_destroy(rt);
            return 1;
        }
        for (uint32_t i = 0; i < MEL_DEFAULT_BLOCK_FRAMES * 2u; ++i)
            energy += fabs((double)block[i]);
        frame_index += MEL_DEFAULT_BLOCK_FRAMES;
    }

    mel_runtime_stats stats;
    mel_runtime_get_stats(rt, &stats);
    printf("rendered %llu frames at %u Hz; abs-sum %.4f; dropped events %llu\n",
           (unsigned long long)stats.rendered_frames,
           mel_runtime_sample_rate(rt), energy,
           (unsigned long long)stats.dropped_events);
    mel_runtime_destroy(rt);
    return 0;
}
